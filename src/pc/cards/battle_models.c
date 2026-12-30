/* A mod's model bigger than a MODEL.MRG record in the battle: battle_models.h. */
#include "battle_models.h"
#include "pc/cards/cards.h"
#include "pc/cards/fields.h"
#include "pc/compat/pgxp.h"
#include "pc/memory.h"
#include "pc/models/model_check.h"
#include "pc/models/skins.h"
#include "pc/render/gpu_scene.h"
#include "pc/mods/mods.h"
#include "pc/guest/state.h"
#include "pc/debug/log.h"
#include "pc/render/gpu_model.h"
#include "pc/render/packets.h"
#include "pc/render/soft_gpu.h"
#include "psyq/libgte.h"
#include "psyq/libgpu.h"
#include "psyq/libgs.h"
#include "psyq/libhmd.h"
#include "game/graphics_frame_buffer.h"
#include "game/main.h"
#include "game/model.h"
#include "game/model_slot_getters.h"
#define MODEL_SLOT_SETUP_EXPLICIT_TRANSFER_ARGS
#include "game/model_slot_setup.h"
#include "game/model_slot_control.h"
#include "game/model_handler_state.h"
#include "game/primitive_handler_modes.h"
#include "game/sorted_entry_render.h"
#include <stdint.h>
#include <string.h>

extern GsOT *G32 gGraphics_apOrderingTables[4];
extern s32 gGraphics_pPacketWorkCursor;   /* GsSetWorkBase's cursor */
extern u8 gGraphics_bPacketBufferIndex;    /* the frame's half of the packet buffers */

#define ARENAS 3                          /* slot 0's, slot 1's, the check's */
#define PACKETS(slot) (0x80100000u + (unsigned)(slot) * 0x40000u)
#define PACKET_AREA 0x35000u              /* the record's model data and what follows it */
_Static_assert(2 * MODEL_PACKETS_MOST + 0x800 + MODEL_DATA_MIN_FREE_BYTES <= MODEL_PACKETS_ROOM, "each polygon twice, and the shadow");
#define WORK_PARTS (MODEL_SLOT_PART_COUNT * 0x14)   /* Model_AdvanceSlotLoad's phase 4, at most */
/* A model's own texture pages: its slot samples texture bank 17 or 18
 * (soft_gpu.h; not 16, which a stray bit 10 alone would name), which holds
 * the slot's VRAM block (256x256 halfwords at slot * 256, 256), its palette
 * rows and the pages. A page is 64x256 halfwords where tent_Model_RebaseTexturedPrimitives puts
 * the page its polygons were authored on: column - 10 + slot * 4. The disc's
 * models use authored columns 10-13 of the lower row; a model's pages are,
 * in order, 14 and 15 of the lower row, then 10 to 15 of the upper. */
#define TEXTURE_BANK(slot) (17 + (slot))
#define PAGE_W 64
#define PAGE_H 256
static const unsigned char page_places[][2] = {{14, 1}, {15, 1}, {10, 0}, {11, 0}, {12, 0}, {13, 0}, {14, 0}, {15, 0}};

/* What Model_InitSlot counted of the model each arena holds, for the cursor
 * of the room each slot draws into. */
static struct {
    s32 packets[ARENAS], normals[ARENAS];
} parsed;
static s32 cursor[2];
static int begun[2], too_many_parts, refused_draw[2], drawn[2];
/* The check's parse (BattleModels_Page, BattleModels_Image): its slot, or
 * -1; its model's pages; the first page or image it refused. */
static int checking = -1, checking_pages, refused_page = -1, refused_image;
/* Which window's pages are in each slot's bank (Mods_ModelWindows), -2 for none. */
static int placed[2] = {-2, -2};

static int arena_of(const void *at)
{
    for (int k = 0; k < ARENAS; k++) {
        unsigned size;
        const unsigned char *arena = Mods_ModelArena(k, &size);
        /* Strictly inside: the arenas are contiguous, and a model's data
         * ends before its arena does (BattleModels_Check). */
        if (arena && (uintptr_t)at >= (uintptr_t)arena && (uintptr_t)at - (uintptr_t)arena < size) return k;
    }
    return -1;
}

/* The battle slot of index `index` if it holds a bigger model: its arena. */
static int slot_arena(int index)
{
    int k;
    if (index < 0 || index >= 2) return -1;
    k = arena_of((const void *)(uintptr_t)gModel_aSlots[index].animation_snapshot_buffer);
    return k < 2 ? k : -1;
}

/* Slot k's room for packets, from its start in each frame: DrawOTag copies the last one's list as it draws it. */
static u32 room_of(int k) { return Memories_ModPacketsAside() + (u32)k * MODEL_PACKETS_ROOM; }
static void begin_frame(int k)
{
    if (!begun[k]) {
        begun[k] = 1;
        cursor[k] = (s32)room_of(k);
        refused_draw[k] = 0;
    }
}

void BattleModels_BeginFrame(void)
{
    begun[0] = begun[1] = 0;
    GpuModel_FrameOver();
}

static s32 room(int k)
{
    begin_frame(k);
    return (s32)(room_of(k) + MODEL_PACKETS_ROOM) - cursor[k];
}

/* How far into what is set aside the first packet of this frame lies; all of it when there is none. */
u32 BattleModels_RoomFrom(void)
{
    int k;
    for (k = 0; k < 2; k++)
        if (begun[k] && (u32)cursor[k] > room_of(k)) return (u32)k * MODEL_PACKETS_ROOM;
    return 2 * MODEL_PACKETS_ROOM;
}

/* A fight with a record-sized model of a mod's: the polygons' bytes in each slot, and how long it has been in its phase. Zeros
 * are no count and no time. */
static struct {
    s32 packets[2], phase, frames;
} fight;
static int window_polygons; /* of the model being parsed */

static int last_count;
int BattleModels_LastCount(void) { return last_count; }

void BattleModels_Parsed(const void *hmd, int packet_bytes, int normals)
{
    int k = hmd ? arena_of(hmd) : -1, slot, monster = k >= 0;
    packet_bytes += window_polygons * 8;
    window_polygons = 0;
    last_count = packet_bytes;
    for (slot = 0; slot < 2; slot++)
        if ((uintptr_t)hmd == PACKETS(slot)) {
            fight.packets[slot] = packet_bytes;
            monster = 1;
            GpuModel_Forget(GPU_MODEL_SLOT(slot));
        }
    if (k == 0 || k == 1) GpuModel_Forget(GPU_MODEL_SLOT(k));
    if (!monster) GpuModel_Forget(GPU_MODEL_SLOT(2)); /* the ground of the screen that is beginning, or a model of the service's */
    if (k >= 0) {
        parsed.packets[k] = packet_bytes;
        parsed.normals[k] = normals;
    }
}

void BattleModels_Windows(int polygons) { window_polygons += polygons; }
void BattleModels_TooManyParts(void) { too_many_parts = 1; }

/* Whether authored page `column` of `row` is the record's or one of the
 * model's own pages. */
static int page_given(int column, int row)
{
    int i;
    if (column >= 10 && column <= 13 && row == 1) return 1;
    for (i = 0; i < checking_pages; i++)
        if (page_places[i][0] == column && page_places[i][1] == row) return 1;
    return 0;
}

void BattleModels_Page(unsigned authored)
{
    /* A polygon reads its page and, at 8 and 15 bits, the next one or three
     * (an 8-bit page is 128 halfwords across). */
    int column = (int)(authored & 15), row = (int)(authored >> 4 & 1), depth = (int)(authored >> 7 & 3), i;
    int columns = depth == 0 ? 1 : depth == 1 ? 2 : 4;
    if (checking < 0 || refused_page >= 0) return;
    if (authored & 0x7C00) { /* a texture bank of its own: the slot's is ORed in (stamp) */
        refused_page = 0x100 | (int)(authored & 0x1F);
        return;
    }
    for (i = 0; i < columns; i++)
        if (column + i > 15 || !page_given(column + i, row)) {
            refused_page = (column + i) | row << 4;
            return;
        }
}

int BattleModels_Image(int clut, int slot, int x, int y, int w, int h)
{
    int left = slot * 256;
    int inside = w > 0 && h > 0 && x >= left && x + w <= left + 256 &&
                 (clut ? y >= 0xF8 && y + h <= 0x100 : y >= 256 && y + h <= 512);
    if (checking < 0 && slot_arena(slot) < 0) return 1;   /* the disc's and record-sized models upload as ever */
    if (!inside && checking >= 0 && !refused_image) {
        refused_image = 1;
        LOG(LOG_MODS, "battle slot %d: a model's %s at %d,%d, %dx%d, is outside the slot's (x %d to %d, y %s); it fights as its base",
            slot, clut ? "palette" : "picture", x, y, w, h, left, left + 255, clut ? "248 to 255" : "256 to 511");
    }
    return inside;
}

/* 1: the bank had others there. */
static int bank_rect(uint16_t *bank, const uint16_t *from, int x, int y, int w, int h)
{
    int changed = 0;
    for (int row = 0; row < h; row++) {
        const size_t at = (size_t)(y + row) * SOFT_GPU_WIDTH + x, size = (size_t)w * sizeof(*bank);
        if (!memcmp(bank + at, from + at, size)) continue;
        memcpy(bank + at, from + at, size);
        changed = 1;
    }
    return changed;
}

/* Points a run of the slot's sorted packets at its texture bank: the page
 * word, the second corner's texture word (3D Monsters' stamp_bank too). */
static void stamp(u32 *from, const u32 *to, int bank)
{
    u32 bits = (u32)SOFT_GPU_BANK_TPAGE(bank) << 16;
    while (from < to) {
        unsigned words = *from >> 24, at = 1;
        while (at <= words) {
            u32 command = from[at];
            unsigned op = command >> 24, length = (unsigned)Memories_GpuCommandWords(command);
            if (!length || at + length > words + 1) break;
            if (op >= 0x24 && op <= 0x3f && (op & 4)) {
                unsigned gouraud = (op & 0x10) ? 1 : 0;
                from[at + 4 + gouraud] |= bits;
                /* The third corner's spare half is a banked polygon's fade
                 * (soft_gpu.h): the record's pad, or a Gouraud quad's first
                 * normal, must not fade it. */
                from[at + 6 + 2 * gouraud] &= 0xffffu;
            }
            at += length;
        }
        from += words + 1;
    }
}

/* A slot whose model has texture pages: its bank has the pages, and its VRAM
 * block and palette rows as the frame left them (the game tints and flashes
 * the rows as it draws), and its packets sample it. */
static unsigned edges_from; /* the picture's own polygons (PgxpEdge) there were before the model's */
static void textures(int k, s32 from, s32 to)
{
    unsigned edge;
    int count, i, row, changed = 0;
    unsigned size;
    const unsigned char *pages = Mods_ModelPages(k, &count);
    const int *windows = Mods_ModelWindows(&size);
    const uint16_t *vram = SoftGpu_VramRaw();
    uint16_t *bank;
    if (!pages || !(bank = SoftGpu_Bank(TEXTURE_BANK(k)))) return;
    if (placed[k] != windows[k]) {
        for (i = 0; i < count; i++) {
            int x = (page_places[i][0] - 10 + k * 4) * PAGE_W, y = page_places[i][1] * PAGE_H;
            for (row = 0; row < PAGE_H; row++)
                memcpy(bank + (size_t)(y + row) * SOFT_GPU_WIDTH + x, pages + ((size_t)i * PAGE_H + row) * PAGE_W * 2,
                       PAGE_W * 2);
        }
        placed[k] = windows[k];
        changed = 1;
        LOG(LOG_MODS, "battle slot %d: %d texture pages of its own, in texture bank %d", k, count, TEXTURE_BANK(k));
    }
    SoftGpu_Settle(k * 256, 256, 256, 256);
    SoftGpu_Settle(k * 256, 0xF0, 256, 16);
    SoftGpu_Settle(0x200, 0xF0, 256, 4);
    changed |= bank_rect(bank, vram, k * 256, 256, 256, 256);
    changed |= bank_rect(bank, vram, k * 256, 0xF0, 256, 16);
    changed |= bank_rect(bank, vram, 0x200, 0xF0, 256, 4);
    if (changed) SoftGpu_BankWritten(TEXTURE_BANK(k)); /* what a pose of it reads (gpu_model.h) */
    stamp((u32 *)(uintptr_t)(u32)from, (const u32 *)(uintptr_t)(u32)to, TEXTURE_BANK(k));
    for (edge = edges_from; edge < Pgxp_Edges(); edge++) {
        u32 *packet = Pgxp_EdgeAt(edge)->packet;
        stamp(packet, packet + 1, TEXTURE_BANK(k));
    }
}

int BattleModels_Check(int slot)
{
    static ModelSlot keep;
    unsigned size;
    unsigned char *arena = Mods_ModelArena(slot, &size), *check = Mods_ModelArena(2, NULL);
    ModelSlot *p;
    s32 hmd_size, work;
    u32 units;
    int parts, inside, ok;
    if (slot < 0 || slot >= 2 || !arena || !check || !Mods_ModelPending(slot)) return 0;
    /* Parsed in a copy, which the parse rewrites, with the slot as it is. */
    memcpy(check, arena, size);
    hmd_size = *(s32 *)check ? *(s32 *)check : 0xC000;
    if (hmd_size <= 0 || (unsigned)hmd_size >= size) {
        LOG(LOG_MODS, "battle slot %d: a bigger model's data says it is %d bytes, more than its arena; "
                      "it fights as its base", slot, hmd_size);
        return 0;
    }
    /* Model_InitSlot takes 60 units and drops the rest, as a byte. */
    units = *(u32 *)(check + 0xC);
    if (units > 0x3C) {
        LOG(LOG_MODS, "battle slot %d: a bigger model has %u units (60 at most); it fights as its base", slot,
            units);
        return 0;
    }
    p = &gModel_aSlots[slot];
    keep = *p;
    too_many_parts = 0;
    parsed.packets[2] = parsed.normals[2] = 0;
    Mods_ModelPages(slot, &checking_pages);
    refused_page = -1;
    refused_image = 0;
    checking = slot;
    Model_InitSlot(slot, check, hmd_size, -1);
    checking = -1;
    parts = p->animation_sequence_count;
    /* Its work area, from its type-2 unit on, must be in the arena: the
       slot's draws are told from others' by it (slot_arena). */
    inside = (uintptr_t)p->animation_snapshot_buffer >= (uintptr_t)check && (uintptr_t)p->animation_snapshot_buffer - (uintptr_t)check < size;
    work = inside ? (s32)((uintptr_t)p->animation_snapshot_buffer - (uintptr_t)check) + WORK_PARTS + parsed.normals[2] * 4 : -1;
    *p = keep;
    if (refused_page >= 0x100)
        LOG(LOG_MODS, "battle slot %d: a bigger model's polygons name a texture bank of their own in their page "
                      "words (bits 10-14); it fights as its base", slot);
    else if (refused_page >= 0)
        LOG(LOG_MODS, "battle slot %d: a bigger model's polygons use texture page %d of row %d, which is neither "
                      "the record's (10 to 13 of row 1) nor one of its %d pages; it fights as its base", slot,
            refused_page & 15, refused_page >> 4, checking_pages);
    if (refused_page < 0 && checking_pages && !SoftGpu_Bank(TEXTURE_BANK(slot))) {
        refused_page = 0x200;
        LOG(LOG_MODS, "battle slot %d: no memory for texture bank %d, for a model's own pages; it fights as its "
                      "base", slot, TEXTURE_BANK(slot));
    }
    ok = refused_page < 0 && !refused_image && !too_many_parts && inside && parsed.normals[2] <= 0xFFFF &&
         parsed.packets[2] <= MODEL_PACKETS_MOST && work <= (s32)size && Memories_ModPacketsAside();
    if (ok) {
        LOG(LOG_MODS, "battle slot %d: a bigger model, %d bytes of model data, %d parts, %d bytes of packets, "
                      "drawn from its slot's own room", slot, hmd_size, parts, parsed.packets[2]);
        drawn[slot] = 0;
    } else if (refused_page < 0 && !refused_image)   /* those are said above */
        LOG(LOG_MODS, "battle slot %d: a bigger model does not fit: %s%d parts (%d at most), %d bytes of "
                      "packets (%d at most), %d normals (65535 at most), %s%d bytes with its work area (%u at "
                      "most); it fights as its base", slot, too_many_parts ? "over " : "", parts,
            MODEL_SLOT_PART_COUNT, parsed.packets[2], MODEL_PACKETS_MOST, parsed.normals[2],
            inside ? "" : "no type-2 unit in its data, ", work, size);
    too_many_parts = 0;
    return ok;
}

/* --- a record-sized model beside what else the frame has -------------------- */

#define IN_AREA 16                        /* what BeginSort gives for one, more its slot */
#define FRAME_REST 48000                  /* the arena, the effects and the background, after the monsters */
#define DRAW_SLACK 0x800                  /* the shadow, and what a driver writes ahead */
#define UNCOUNTED 0x50000                 /* a state from before they were counted */
static u32 area_used, area_top, area_start;
static int area_said, left_out_said;

int BattleModels_ModsFight(void)
{
    int slot;
    for (slot = 0; slot < 2; slot++)
        if (gModel_aSlots[slot].is_active && gModel_aSlots[slot].model_id >= CARDS_MODEL_MOD_FIRST) return 1;
    return 0;
}
/* Its own data, a record's or a bigger model's, and not a model lent to the slot (model_service.c). */
static int own_data(int slot)
{
    return (u32)(uintptr_t)gModel_aSlots[slot].entries - PACKETS(slot) < PACKET_AREA || slot_arena(slot) >= 0;
}
static int mods_model(int slot) { return gModel_aSlots[slot].model_id >= CARDS_MODEL_MOD_FIRST; }

/* The most that slot `slot` draws in a frame: each polygon twice in the fade that shines through (blend mode 5). */
static s32 drawing(int slot)
{
    const ModelSlot *s = &gModel_aSlots[slot];
    s32 bytes = fight.packets[slot] ? fight.packets[slot] : UNCOUNTED;
    if (!s->is_active || slot_arena(slot) >= 0) return 0;
    return bytes * (s->tint.bytes[3] == 5 || s->tint.bytes[7] == 5 ? 2 : 1) + DRAW_SLACK;
}

static int shared_begin(int index, s32 *saved)
{
    s32 need, left = (s32)((u32)(uintptr_t)gGraphics_abPacketBuffers + (gGraphics_bPacketBufferIndex + 1u) * GRAPHICS_PACKET_BUFFER_SIZE -
                           (u32)gGraphics_pPacketWorkCursor);
    void *area;
    if (index < 0 || index > 1 || !gModel_aSlots[index].is_active || !(mods_model(0) || mods_model(1))) return 0;
    /* Its own data, not a model lent to the slot, and the frame's own buffer. */
    if ((u32)(uintptr_t)gModel_aSlots[index].entries - PACKETS(index) >= PACKET_AREA || left < 0 || left > GRAPHICS_PACKET_BUFFER_SIZE) return 0;
    need = drawing(index);
    if (left >= need + (index ? 0 : drawing(1)) + FRAME_REST) return 0;
    area_used = Memories_ModPacketsUsed();
    if ((area = Memories_MapModPackets() ? Memories_TakeModPackets((size_t)need) : NULL) != NULL) {
        if (!area_said) LOG(LOG_MODS, "battle slot %d: up to %d bytes of polygons with %d left in the frame: drawn in the mods' packet area", index, need, left);
        area_said = 1;
        area_top = Memories_ModPacketsUsed();
        area_start = (u32)(uintptr_t)area;
        *saved = gGraphics_pPacketWorkCursor;
        gGraphics_pPacketWorkCursor = (s32)area_start;
        return IN_AREA + index;
    }
    if (left >= need) return 0;
    if (!left_out_said) LOG(LOG_MODS, "battle slot %d: up to %d bytes of polygons, %d left in the frame and no packet area: not drawn", index, need, left);
    left_out_said = 1;
    return -1;
}

/* Back to the game's buffer, and what was not taken of the area with it. */
static void shared_end(s32 saved)
{
    const u32 used = area_used + ((u32)gGraphics_pPacketWorkCursor - area_start);
    if (Memories_ModPacketsUsed() == area_top && used <= area_top) Memories_SetModPacketsUsed(used);
    gGraphics_pPacketWorkCursor = saved;
}

/* --- a model that reaches far away ------------------------------------------ */

#define DEPTHS 0x4000u                    /* all that the GTE's average gives */
#define TABLE 0x1000u                     /* the entries of the game's table 2 */
#define LINK 0x00FFFFFFu

/* --- a model with a skin ---------------------------------------------------- */

extern MATRIX gGraphics_LightSourceMatrix; /* GsWSMATRIX */

int BattleModels_Skin(int index)
{
    const int model = gModel_aSlots[index].model_id - CARDS_MODEL_MOD_FIRST;
    return model >= 0 && Skins_Has(model) ? model : -1;
}

void BattleModels_SkinBody(int index, struct SkinBody *b)
{
    const ModelSlot *slot = &gModel_aSlots[index];
    const u8 *tint = (const u8 *)&gModel_wDrawTintRedGreen;
    const s32 row = slot->current_animation_row;
    MATRIX world;
    s32 sum[3] = {0, 0, 0};
    int i, k, count = 0;
    memset(b, 0, sizeof(*b));
    b->row = row;
    b->position = slot->animation_position;
    b->length = row >= 0 && row < MODEL_SLOT_ROW_COUNT ? slot->animation_duration_rows[row].max << 4 : 0;
    b->frame = gGraphics_dwSyncedFrameCount;
    b->step = Model_GetFrameStep();
    b->unseen = gModel_PartMaskAddress != 0;
    GsGetLwUnit(slot->root_coordinate, &world);
    for (i = 0; i < 3; i++) {
        for (k = 0; k < 3; k++) {
            b->camera[i][k] = gGraphics_LightSourceMatrix.m[i][k];
            b->root[i][k] = world.m[i][k];
        }
        b->camera_at[i] = gGraphics_LightSourceMatrix.t[i];
        b->root_at[i] = world.t[i];
    }
    b->top = 0x7fffffff;
    b->feet = -0x7fffffff;
    for (i = 0; i < slot->hmd_unit_count; i++) {
        const ModelSlotHeadEntry *unit = &slot->hmd_units[i];
        if (!unit->coord || !unit->primitive_data) continue;
        GsGetLwUnit((GsCOORDUNIT *)(uintptr_t)unit->coord, &world);
        for (k = 0; k < 3; k++) sum[k] += world.t[k];
        if (world.t[1] < b->top) b->top = world.t[1];
        if (world.t[1] > b->feet) b->feet = world.t[1];
        count++;
    }
    for (k = 0; k < 3; k++) b->middle[k] = count ? sum[k] / count : b->root_at[k];
    for (i = 0; i < slot->hmd_unit_count; i++) {
        const ModelSlotHeadEntry *unit = &slot->hmd_units[i];
        if (!unit->coord || !unit->primitive_data) continue;
        GsGetLwUnit((GsCOORDUNIT *)(uintptr_t)unit->coord, &world);
        for (k = 0; k < 3; k += 2) {
            const s32 away = world.t[k] < b->middle[k] ? b->middle[k] - world.t[k] : world.t[k] - b->middle[k];
            if (away > b->broad) b->broad = away;
        }
    }
    if (!count) b->top = b->feet = b->root_at[1];
    b->fade = 255;
    if (gModel_dwSecondPassClutBits) { /* the fade that shines through, by which a fight brings its monsters in and out */
        const int most = tint[0] > tint[1] ? tint[0] > gModel_bDrawTintBlue ? tint[0] : gModel_bDrawTintBlue
                                           : tint[1] > gModel_bDrawTintBlue ? tint[1] : gModel_bDrawTintBlue;
        b->fade = most >= 0x80 ? 255 : most * 2;
    } else if (gModel_bBlendRateActive) {
        b->blend = (gModel_dwTpageBlendRateBits >> 21 & 3) + 1;
    }
    for (k = 0; k < 3; k++) {
        const s32 ambient = slot->ambient_rgb_scale[k], light = ambient <= -0x1000 ? 0 : (ambient + 0x1000) * 256 / 0x1800;
        const s32 of = gModel_dwSecondPassClutBits ? 0x80 : k == 2 ? gModel_bDrawTintBlue : tint[k];
        b->light[k] = light * of / 0x80;
    }
}

/* The packets that slot `index` was given since its table was `before`, taken out of `now`'s entries: the run of them, farthest
 * first, between the skin's markers and at the entry in its middle; the farthest entry's stay, which are the shadow's. */
static void skin_run(int index, u32 *own, const u32 *now, u32 first)
{
    SkinBody body;
    u32 *last = NULL, *packet, head = LINK, i;
    int count = 0, half = 0, at = -1, k;
    own[TABLE - 1] = now[TABLE - 1];
    for (k = 0; k < 2; k++) { /* how many, then where the middle is */
        for (i = DEPTHS; i-- > 0;) {
            const u32 stop = i < TABLE ? own[i] & LINK : LINK;
            u32 link = now[i] & LINK;
            if (i == TABLE - 1) continue;
            for (; link != stop; link = *packet & LINK) {
                packet = (u32 *)(uintptr_t)(first + ((link - first) & LINK));
                if (!k) count++;
                else if (at < 0 && ++half * 2 >= count) at = (int)(i < TABLE ? i : TABLE - 2);
            }
        }
    }
    if (!count) return;
    for (i = DEPTHS; i-- > 0;) {
        const u32 stop = i < TABLE ? own[i] & LINK : LINK;
        u32 link = now[i] & LINK;
        if (i == TABLE - 1) continue;
        while (link != stop) {
            packet = (u32 *)(uintptr_t)(first + ((link - first) & LINK));
            if (last) *last = (*last & ~LINK) | link;
            else head = link;
            last = packet;
            link = *packet & LINK;
        }
    }
    BattleModels_SkinBody(index, &body);
    body.model = BattleModels_Skin(index);
    body.who = index;
    k = GpuScene_Wrap((u32)gGraphics_pPacketWorkCursor, first + ((head - first) & LINK), (u32)(uintptr_t)last, body.frame);
    if (k >= 0) {
        Skins_Place(&body, k);
        head = (u32)gGraphics_pPacketWorkCursor & LINK;
        last = (u32 *)(uintptr_t)((u32)gGraphics_pPacketWorkCursor + GPU_SCENE_WRAP / 2);
        gGraphics_pPacketWorkCursor += GPU_SCENE_WRAP;
    }
    *last = (*last & ~LINK) | (own[at] & LINK);
    own[at] = (own[at] & ~LINK) | head;
}

void BattleModels_Deep(int index, int begin)
{
    static u32 wide[DEPTHS];
    static u32 *own, first; /* the game's entries, and where this drawing's packets begin */
    static int skin;
    GsOT *table;
    u32 i, chain;
    if (begin) {
        own = NULL;
        if (index < 0 || index > 1 || !gModel_aSlots[index].is_active || !(mods_model(0) || mods_model(1)) || !own_data(index)) return;
        skin = BattleModels_Skin(index) >= 0;
        table = gGraphics_apOrderingTables[2];
        if (!table || !table->org) return;
        own = (u32 *)table->org;
        first = (u32)gGraphics_pPacketWorkCursor;
        memcpy(wide, own, TABLE * sizeof(*wide));
        for (i = TABLE; i < DEPTHS; i++) wide[i] = LINK;
        table->org = (GsOT_TAG *)wide;
        return;
    }
    if (!own) return;
    gGraphics_apOrderingTables[2]->org = (GsOT_TAG *)own;
    if (skin) {
        Pgxp_DropEdges(edges_from); /* they are drawn where their packets were */
        skin_run(index, own, wide, first);
        own = NULL;
        return;
    }
    chain = wide[TABLE - 1] & LINK; /* the furthest is drawn first */
    for (i = TABLE; i < DEPTHS; i++) {
        u32 at = wide[i] & LINK, *packet;
        if (at == LINK) continue;
        for (;;) { /* links are the low 24 bits of an address */
            packet = (u32 *)(uintptr_t)(first + ((at - first) & LINK));
            if ((*packet & LINK) == LINK) break;
            at = *packet & LINK;
        }
        *packet = (*packet & ~LINK) | chain;
        chain = wide[i] & LINK;
    }
    wide[TABLE - 1] = (wide[TABLE - 1] & ~LINK) | chain;
    memcpy(own, wide, TABLE * sizeof(*wide));
    own = NULL;
}

/* --- a fight that does not end ---------------------------------------------- */

#define PHASE_FIRST 5                     /* the first after the models are there */
#define PHASE_FADE_OUT 0x28               /* Model_UpdateAnimatedBattle's last steps: the fade, and the scene is over */
#define PHASE_FRAMES 3600                 /* a minute of VBlanks */

void BattleModels_Watch(void)
{
    const s32 phase = gModel_bPresentationPhase;
    s32 longest = 0;
    int slot, row;
    if (phase != fight.phase || phase < PHASE_FIRST || phase >= PHASE_FADE_OUT || !gModel_aSlots[0].is_active ||
        !gModel_aSlots[1].is_active || !(mods_model(0) || mods_model(1))) {
        fight.phase = phase;
        fight.frames = 0;
        return;
    }
    fight.frames += Model_GetFrameStep();
    for (slot = 0; slot < 2; slot++)
        for (row = 1; row < MODEL_SLOT_ROW_COUNT; row++)
            if (gModel_aSlots[slot].animation_duration_rows[row].max > longest) longest = gModel_aSlots[slot].animation_duration_rows[row].max;
    if (fight.frames <= PHASE_FRAMES + 2 * longest) return; /* at its usual speed a row takes two VBlanks for a frame */
    LOG(LOG_MODS, "a 3D battle of models %d and %d waited %d frames in phase %d (rows %d and %d): it is ended",
        gModel_aSlots[0].model_id + 1, gModel_aSlots[1].model_id + 1, fight.frames, phase,
        gModel_aSlots[0].active_animation_command_row, gModel_aSlots[1].active_animation_command_row);
    gModel_bPresentationPhase = PHASE_FADE_OUT;
    fight.frames = 0;
}

void BattleModels_FightState(struct MemoriesState *state)
{
    MemoriesStateField field = {&fight, sizeof(fight)};
    if (!Memories_StateChunk(state, "mod-fight", &field, 1) && Memories_StateLoading(state)) memset(&fight, 0, sizeof(fight));
}

/* --- a model of the game's that the GPU draws (notes/gpu-models.md, "The game's own") --------- */

/* The model of slot 0 or 1, wherever the game draws it into table 2: the battles, the Library, Exodia. A mod's too, the bigger
 * ones from their own arena and bank. Not the parts that a tint draws again (gModel_PartMaskAddress), nor a model lent to the
 * slot (model_service.c). Its records are read again each time: nobody says when they are written.
 * And slot 2's in table 3: the campaign map, the arena, the duel's board. Not while the board opens, in sorted order and partly
 * as lines (gModel_dwFogDrawFlags), nor a mod's field whose drivers turn a strip's texels round (Fields_UnmirrorQuadUV). */
static int gpu_drawing;
static void gpu_begin(int index, int k)
{
    unsigned size = PACKET_AREA;
    const void *data = (const void *)(uintptr_t)PACKETS(index);
    int bank = 0, pages;
    gpu_drawing = 0;
    if (index == 2) {
        const GsOT *table = gGraphics_apOrderingTables[3];
        if (!gModel_aSlots[2].is_active || gModel_PartMaskAddress || gModel_dwFogDrawFlags || Fields_UnmirrorCentre() || !table || !table->org) return;
        gpu_drawing = GpuModel_Begin(GPU_MODEL_SLOT(2), 0, 0, 0, GPU_MODEL_WAS_WRITTEN, 0x80000000u, 0x200000u);
        if (gpu_drawing) GpuModel_Table((u32)(uintptr_t)table->org, 1 << table->length);
        return;
    }
    if (index < 0 || index > 1 || !gModel_aSlots[index].is_active || !own_data(index) || gModel_PartMaskAddress || BattleModels_Skin(index) >= 0 ||
        !gGraphics_apOrderingTables[2] || !gGraphics_apOrderingTables[2]->org) return;
    if (k >= 0) {
        data = Mods_ModelArena(k, &size);
        if (Mods_ModelPages(k, &pages)) bank = TEXTURE_BANK(k);
        if (bank && placed[k] < 0) return; /* its bank is filled as it is first drawn */
    }
    gpu_drawing = GpuModel_Begin(GPU_MODEL_SLOT(index), bank, 0, 0, GPU_MODEL_WAS_WRITTEN, (u32)(uintptr_t)data, size);
    if (gpu_drawing) GpuModel_Table((u32)(uintptr_t)gGraphics_apOrderingTables[2]->org, TABLE);
}

/* The bytes that its polygons would have, from where the slot's packets begin: there are none there. */
static s32 gpu_end(void)
{
    s32 bytes = gpu_drawing ? GpuModel_End() : 0;
    return bytes > 0 ? bytes : 0;
}

/* Once what the slot drew has its bank's stamp. */
static void gpu_later(s32 bytes)
{
    if (!gpu_drawing) return;
    gpu_drawing = 0;
    GpuModel_Compare();
    if (bytes > 0) GpuModel_LinkLater();
}

/* Whether Model_DrawSlot draws it in the fade that shines through, each polygon twice: by the tint, or by the one it goes
 * over from. */
static int fades(const ModelSlot *s) { return (s->tint.bytes[3] ? s->tint.bytes[3] : s->tint.bytes[7]) == 5; }

static int sorting_monster;
int BattleModels_SortingMonster(void) { return sorting_monster; }

int BattleModels_BeginSort(int index, s32 *saved)
{
    int k = slot_arena(index);
    edges_from = Pgxp_Edges();
    sorting_monster = index == 0 || index == 1;
    if (k < 0) {
        const int begun = shared_begin(index, saved);
        if (begun < 0) sorting_monster = 0; /* no EndSort comes */
        else gpu_begin(index, -1);
        return begun;
    }
    if (room(k) - parsed.packets[k] * (fades(&gModel_aSlots[index]) ? 2 : 1) < MODEL_DATA_MIN_FREE_BYTES) {
        if (!refused_draw[k]) LOG(LOG_MODS, "battle slot %d: no room left this frame for its model's packets", k);
        refused_draw[k] = 1;
        sorting_monster = 0;
        return -1;
    }
    *saved = gGraphics_pPacketWorkCursor;
    gGraphics_pPacketWorkCursor = cursor[k];
    gpu_begin(index, k);
    return k + 1;
}

void BattleModels_EndSort(int begun, s32 saved)
{
    int k = begun - 1;
    const s32 posed = gpu_end();
    sorting_monster = 0;
    if (begun > 0 && begun < IN_AREA) textures(k, cursor[k] + posed, gGraphics_pPacketWorkCursor);
    gpu_later(posed);
    if (begun <= 0) return;
    if (begun >= IN_AREA) {
        shared_end(saved);
        return;
    }
    if (!drawn[k] && gGraphics_pPacketWorkCursor > cursor[k]) {   /* once a load, when it is first seen */
        LOG(LOG_MODS, "battle slot %d: %d bytes of packets drawn in its own room", k, gGraphics_pPacketWorkCursor - cursor[k]);
        drawn[k] = 1;
    }
    cursor[k] = gGraphics_pPacketWorkCursor;
    gGraphics_pPacketWorkCursor = saved;
}

int BattleModels_Insufficient(int index, int type)
{
    int k = slot_arena(index);
    if (k < 0) return -1;
    return room(k) - parsed.packets[k] * (type == 5 ? 2 : 1) < MODEL_DATA_MIN_FREE_BYTES;
}

/* The arenas as the game left them (parsed in place, with absolute pointers
 * the slots in RAM keep), their counts, and which slot's load has not
 * parsed yet: after the windows' chunk, whose Mods_ModelRebind clears that. */
void BattleModels_State(struct MemoriesState *state)
{
    MemoriesStateField fields[4];
    unsigned size;
    fields[0].data = &parsed;
    fields[0].size = sizeof(parsed);
    fields[1].data = Mods_ModelPendings(&size);
    fields[1].size = size;
    fields[2].data = Mods_ModelArena(0, &size);
    fields[2].size = size;
    fields[3].data = Mods_ModelArena(1, &size);
    fields[3].size = size;
    if (!fields[2].data || !fields[3].data) return;
    Memories_StateChunk(state, "mod-arenas", fields, 4);
    if (Memories_StateLoading(state)) {
        BattleModels_BeginFrame();   /* the rooms start over */
        placed[0] = placed[1] = -2;  /* and the banks take the pages again */
    }
}
