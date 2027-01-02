/* src/pc/models/model_service.c without a disc: who may touch what, the
 * limits, what a wrong argument does, what is given back, and what a draw
 * leaves in the ordering table and in its polygons.
 *
 * The unit is included whole; the game's functions it calls are stand-ins
 * below. The stand-in model is one part, and Model_DrawSlot sorts two
 * polygons of it, a triangle and a quad, where the slot was placed. Packets
 * link by 24-bit addresses into RAM, so the packet buffers are mapped where
 * the console has RAM, and the program is a 32-bit one (CMakeLists.txt). */
#include "types.h"
#include "psyq/libgte.h"
#include "psyq/libgpu.h"
#include "psyq/libgs.h"
#include "game/main.h"
#include "game/graphics_frame_buffer.h"
#include "pc/compat/mman.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PACKETS ((u8 *)0x80200000u)
#define gGraphics_abPacketBuffers PACKETS
static int refuse_arena = -1;
static void *map_arena(void *at, size_t size, int prot, int flags, int fd, long offset);
#undef Memories_MapFixed
#define Memories_MapFixed map_arena
#define MODULES_AT ((u8 *)0x8013A000u)

#include "pc/models/model_service.c"

static int failures;
#define EXPECT(condition)                                                        \
    do {                                                                         \
        if (!(condition)) {                                                      \
            fprintf(stderr, "model_service_test:%d: %s\n", __LINE__, #condition); \
            failures++;                                                          \
        }                                                                        \
    } while (0)

/* --- stand-ins ------------------------------------------------------------ */

ModelSlot gModel_aSlots[MODEL_SLOT_COUNT];
u32 gGraphics_pPacketWorkCursor;
MATRIX GsWSMATRIX_ORG, gGraphics_LightSourceMatrix;
GsOT *G32 gGraphics_apOrderingTables[4];
ViewState gViewState_Current;
u8 gFile_abPackageStagingBuffer[0x4000];
u8 *G32 gRuntime_pSharedWorkBase;
u8 gModel_bCameraHoldState, gModel_bHandlerCallbackState;
volatile u8 gGraphics_bFrameStep = 1;
u8 gModel_abTexturePaletteStaging[SECTOR];
/* Memories_GpuCommandWords and the mods' packet area are the real ones
 * (src/pc/render/packets.c, mod_packets.c); what the packet collector asks
 * for is not reached. */
uint32_t Memories_ReadLE32(const uint8_t *bytes) { (void)bytes; return 0; }
void *Memories_Resolve(MemoriesMemory *memory, uint32_t address, size_t length, size_t alignment)
{
    (void)memory; (void)address; (void)length; (void)alignment;
    return NULL;
}
static s32 disc_commands[3]; /* of every record */
static int under_way; /* callbacks of any mod's */
int Mods_CallsUnderWay(int mod) { (void)mod; return under_way; }
int Pgxp_Active, Pgxp_Positions;
static u32 exact_at[512], exact_word[512], exacts, moved_exact;
int Pgxp_FindAt(uint32_t address, uint32_t word, float *x, float *y, float *w)
{
    u32 i;
    for (i = 0; i < exacts; i++) if (exact_at[i] == address) return exact_word[i] == word ? (*x = *y = *w = (float)i, 1) : 0;
    return 0;
}
void Pgxp_StoreAt(uint32_t address, uint32_t word, const float *xyw)
{
    const u32 *there = (const u32 *)(uintptr_t)(0x80000000u | address);
    moved_exact += address >= (gGraphics_pPacketWorkCursor & LINK_MASK) && *there == word && xyw && xyw[0] == (float)moved_exact;
}
static s32 kept_light[8]; /* a state's chunk */
static int state_loading, kept;
int Memories_StateLoading(const MemoriesState *state) { (void)state; return state_loading; }
int Memories_StateChunk(MemoriesState *state, const char *tag, const MemoriesStateField *fields, size_t count)
{
    (void)state;
    if (strcmp(tag, "model-light") || count != 1 || (state_loading && !kept)) return 0;
    if (state_loading) memcpy(fields->data, kept_light, fields->size);
    else memcpy(kept_light, fields->data, fields->size), kept = 1;
    return 1;
}
void (*Mods_ModelsForget)(void);
void (*Mods_ModelsReturned)(int mod);
void (*Mods_ModelsFrame)(void);
static int counted = 200, copies = 1, scribble; /* the model's polygons in bytes, how often they are drawn */
int BattleModels_LastCount(void) { return counted; }
static u8 gte_registers[256];
static struct {
    u32 count;
    GsCOORDUNIT units[2]; /* the root and a limb */
} skeletons[MODEL_SERVICE_MODELS];
#define ROOT(which) skeletons[which].units[0]
#define LIMB(which) skeletons[which].units[1]
static ModelSlotPart sequences[MODEL_SERVICE_MODELS];
static u16 vram[1024 * 512], *banks[SOFT_GPU_BANKS];
static int views, disc_reads, moved, controls, control_answer = EFFECT_SETUP, unmatched, fail_setup, cues, drawings;

static void *map_arena(void *at, size_t size, int prot, int flags, int fd, long offset)
{
    if (((uintptr_t)at - ARENA_BASE) / ARENA_SIZE == (unsigned)refuse_arena) {
        return MAP_FAILED;
    }
    return mmap(at, size, prot, flags, fd, offset);
}
void *Gte_StateData(unsigned *size) { *size = sizeof(gte_registers); return gte_registers; }
int GsSetRefView2(GsRVIEW2 *view) { (void)view; views++; gte_registers[0]++; gGraphics_LightSourceMatrix.t[0]++; return 0; }
void SetGeomScreen(PSXLONG h) { gte_registers[1] = (u8)h; }
void SetGeomOffset(PSXLONG x, PSXLONG y) { gte_registers[2] = (u8)x; gte_registers[3] = (u8)y; }
void SetFarColor(PSXLONG r, PSXLONG g, PSXLONG b) { (void)r; (void)g; (void)b; }
void SetFogNearFar(PSXLONG a, PSXLONG b, PSXLONG h) { (void)a; (void)b; (void)h; }
static int active; /* the buffer of the frame before: the service sorts in it */
int GsGetActiveBuff(void) { return active; }
static int holds, held_clock; /* Platform_ClockHold: one at a time, the next keeps nothing */
void Platform_ClockHold(PlatformClock *saved) { if (!held_clock) memset(saved, 0, sizeof(*saved)), held_clock = 1, holds++; }
void Platform_ClockRelease(const PlatformClock *saved) { EXPECT(held_clock && !saved->next_vblank); held_clock = 0; }
void GsSetWorkBase(PACKET *base) { gGraphics_pPacketWorkCursor = (u32)(uintptr_t)base; }
void GsClearOt(unsigned short offset, unsigned short point, GsOT *table)
{
    u32 *tags = (u32 *)table->org;
    int i, count = 1 << table->length;
    (void)offset;
    (void)point;
    for (i = 1; i < count; i++) tags[i] = (u32)(uintptr_t)&tags[i - 1] & LINK_MASK;
    tags[0] = LINK_MASK;
}
/* As libgs sorts: into entry `depth`, before what is there. */
static void sort_packet(u32 *packet, unsigned words, GsOT *table, unsigned depth)
{
    u32 *entry = (u32 *)table->org + depth;
    packet[0] = words << 24 | (*entry & LINK_MASK);
    *entry = (*entry & ~LINK_MASK) | ((u32)(uintptr_t)packet & LINK_MASK);
}
void GsSortPoly(void *primitive, GsOT *table, unsigned short depth)
{
    u32 *packet = (u32 *)(uintptr_t)gGraphics_pPacketWorkCursor;
    memcpy(packet, primitive, sizeof(POLY_FT4));
    sort_packet(packet, 9, table, depth);
    gGraphics_pPacketWorkCursor += sizeof(POLY_FT4);
}
u_short GetTPage(int tp, int abr, int x, int y) { return getTPage(tp, abr, x, y); }
u_short GetClut(int x, int y) { return getClut(x, y); }
void GsGetLwUnit(GsCOORDUNIT *unit, MATRIX *out) { *out = unit->matrix; }
void GsSetLsMatrix(MATRIX *matrix) { (void)matrix; }
PSXLONG RotTransPers(SVECTOR *v, PSXLONG *sxy, PSXLONG *p, PSXLONG *flag)
{
    *sxy = (PSXLONG)((u32)(u16)(160 + v->vx) | (u32)(u16)(120 + v->vy) << 16);
    *p = *flag = 0;
    return v->vz;
}
static u16 *at(int x, int y) { return vram + y * 1024 + x; }
/* Each word's tag (texture_dump.h). An upload here is never the disc's own:
 * its words lose theirs, as the texture pack's do. */
static u32 tags[1024 * 512];
int LoadImage(RECT *r, u32 *pixels)
{
    int row;
    for (row = 0; row < r->h; row++) {
        memcpy(at(r->x, r->y + row), (u16 *)pixels + row * r->w, (size_t)r->w * 2);
        memset(tags + (r->y + row) * 1024 + r->x, 0, (size_t)r->w * sizeof(*tags));
    }
    return 0;
}
void TextureDump_TagsKeep(int x, int y, int w, int h, uint32_t *kept)
{
    int row;
    for (row = 0; row < h; row++) memcpy(kept + row * w, tags + (y + row) * 1024 + x, (size_t)w * sizeof(*tags));
}
void TextureDump_TagsReturn(int x, int y, int w, int h, const uint32_t *kept)
{
    int row;
    for (row = 0; row < h; row++) memcpy(tags + (y + row) * 1024 + x, kept + row * w, (size_t)w * sizeof(*tags));
}
int StoreImage(RECT *r, u32 *pixels)
{
    int row;
    for (row = 0; row < r->h; row++) memcpy((u16 *)pixels + row * r->w, at(r->x, r->y + row), (size_t)r->w * 2);
    return 0;
}
uint16_t *SoftGpu_Bank(int bank)
{
    /* 13 to 18 are others' (soft_gpu.h). */
    if (bank < 1 || bank > 30 || (bank > 12 && bank < 19)) {
        unmatched++;
        return NULL;
    }
    return banks[bank] ? banks[bank] : (banks[bank] = calloc(1024 * 512, 2));
}
int Log_Wanted(LogChannel channel) { (void)channel; return 0; }
void Log_Printf(LogChannel channel, const char *format, ...) { (void)channel; (void)format; }
int Memories_DiscFileStart(const char *path) { return strstr(path, "MODEL") ? 1000 : 500; }
int Memories_DiscReadSectors(int lba, int sectors, void *out)
{
    int i;
    disc_reads++;
    for (i = 0; i < sectors; i++) {
        memset((u8 *)out + i * SECTOR, lba + i, SECTOR);
        if ((lba + i - 1000) % RECORD_SECTORS == META_SECTOR) memcpy((u8 *)out + i * SECTOR + META_COMMANDS, disc_commands, sizeof(disc_commands));
    }
    return lba == 1000 + 9 * RECORD_SECTORS ? sectors - 1 : sectors; /* card 10's cannot be read */
}
int Mods_ModelRead(int lba, int sectors, void *out) { memset(out, lba & 0x7F, (size_t)sectors * SECTOR); return sectors; }
int Mods_Count(void) { return 3; }
const char *Mods_Id(int mod) { return mod == 0 ? "first" : mod == 1 ? "3d-monsters" : "third"; }
int Cards_ModelSector(int model) { return model == CARDS_MODEL_MOD_FIRST ? 0x1000000 : -1; }
int Cards_ModelStatsIndex(int model) { return model == CARDS_MODEL_MOD_FIRST + 1 ? 4 : -1; }

void Model_InitSlot(s32 slot, u8 *hmd, s32 size, s32 flag)
{
    (void)hmd; (void)size; (void)flag;
    memset(&gModel_aSlots[slot], 0, sizeof(ModelSlot));
}
void Model_LoadMonsterMergeStage(FileTransferDescriptor *descriptor, s32 phase) { (void)descriptor; (void)phase; }
int Model_GetSlotReadiness(int index) { return gModel_aSlots[index].is_active ? 1 : 2; }
void Model_AdvanceSlotLoad(s32 index)
{
    ModelSlot *slot = &gModel_aSlots[index];
    int which = (int)(((u32)(uintptr_t)gRuntime_pSharedWorkBase - ARENA_BASE) / ARENA_SIZE);
    if (fail_setup) return;
    slot->is_active = 1;
    /* As card 396's does: over what the duel's arenas have behind the model data. */
    memset(gRuntime_pSharedWorkBase + 0x30000, 0xEE, 600);
    memset(gModel_abTexturePaletteStaging, 0xEE, SECTOR);
    slot->hmd_unit_count = 2;
    skeletons[which].count = 2;
    slot->entries = &ROOT(which);
    slot->animation_sequence_count = 1;
    slot->animation_sequences[0] = &sequences[which];
    sequences[which].tframe = 40;
    slot->root_coordinate = &ROOT(which);
    slot->hmd_units[0].coord = &ROOT(which);
    slot->hmd_units[1].coord = &LIMB(which);
    LIMB(which).matrix.m[2][2] = 3;
    slot->playback_speed = 8;
    slot->current_animation_row = 1;
    slot->animation_duration_rows[1].max = 30;
    slot->animation_duration_rows[3].max = 20;
    slot->animation_duration_rows[6].max = 10;
    slot->tint.word = 0x808080;
    slot->sound_entries[0].animation_row = 3;
    slot->sound_entries[0].sound_id = 7;
    slot->sound_entries[0].flags = 0x8010;
}
void Model_SetSlotRootTransform(ModelSlot *slot, int x, int y, int z, int yaw)
{
    (void)yaw;
    slot->root_coordinate->matrix.t[0] = x;
    slot->root_coordinate->matrix.t[1] = y;
    slot->root_coordinate->matrix.t[2] = z;
}
void Model_UpdateCoordinateUnitMatrix(GsCOORDUNIT *unit, VECTOR *size) { unit->matrix.m[0][0] = (short)size->vx; unit->matrix.m[1][1] = (short)size->vy; }
static u32 last_tint;
/* The GPU draws models (src/pc/render/gpu_model.c, which tests/pc/gpu_model_test.c is about): here only what the service
 * does with it. Posed, Model_DrawSlot's polygons are kept from the packets, and one marker goes in for them. */
static int gpu, posing, forgotten, written; /* gpu: whether it does; forgotten: places, a bit each */
static struct { u32 at, tag; int bytes, bounds[5], bank, fade, solid, verify, linked; } posed;
int GpuModel_Begin(int model, int bank, int fade, int solid, int verify, uint32_t arena, uint32_t size)
{
    EXPECT(arena == (u32)(uintptr_t)models[model].arena && size == ARENA_SIZE);
    EXPECT(model >= 0 && model < MODEL_SERVICE_MODELS && !posing);
    if (!gpu) return 0;
    memset(&posed, 0, sizeof(posed));
    posed.at = gGraphics_pPacketWorkCursor;
    posed.bank = bank;
    posed.fade = fade;
    posed.solid = solid;
    posed.verify = verify;
    posing = 1;
    return 2;
}
int GpuModel_End(void) { posing = 0; return posed.bytes; }
int GpuModel_Bound(int which) { return posed.bounds[which]; }
void GpuModel_Compare(void) {}
void GpuModel_Forget(int model) { forgotten |= 1 << model; }
void SoftGpu_BankWritten(int bank) { written |= 1 << bank; }
void GpuModel_Link(uint32_t tags, unsigned count, uint32_t end)
{
    u32 *tag = (u32 *)(uintptr_t)tags + posed.tag, *at = (u32 *)(uintptr_t)(posed.at + 28);
    (void)end;
    EXPECT(count == 0x4000 && posed.bytes);
    while ((*tag & LINK_MASK) != ((tags + (posed.tag - 1) * 4) & LINK_MASK)) tag = GUEST_LINK(*tag & LINK_MASK);
    at[0] = 4u << 24 | (*tag & LINK_MASK);
    at[1] = GPU_MODEL_MARK | GPU_MODEL_MARK_WORDS;
    *tag = (*tag & ~LINK_MASK) | ((u32)(uintptr_t)at & LINK_MASK);
    posed.linked++;
}
/* A mod's own scenes (src/pc/render/gpu_scene.c, which tests/pc/gpu_scene_test.c is about): what the service asks for. */
void (*G32 gMain_apFrameServiceCallbacks[4])(void);
void Duel_DrawFieldCards(void) {}
volatile s32 gGraphics_dwSyncedFrameCount = 77;
u32 gModel_dwFogDrawFlags, gSortedEntry_nCount, gSortedEntry_nSortedCount;
static struct { int placed, finished, freed, owners; u32 light[3], tag, frame, cursor, room, field, scene, count, face; int appearing, view; } asked;
int GpuScene_Place(int owner, int handle, uint32_t frame, const void *pose, uint32_t red, uint32_t green, uint32_t blue, int appearing, uint32_t tag)
{
    (void)owner;
    asked.placed++;
    asked.frame = frame, asked.light[0] = red, asked.light[1] = green, asked.light[2] = blue, asked.appearing = appearing, asked.tag = tag;
    asked.view = ((const ScenePose *)pose)->view;
    return handle == 81;
}
uint32_t GpuScene_Finish(uint32_t cursor, uint32_t room, uint32_t frame, uint32_t field, uint32_t scene, uint32_t count, uint32_t face)
{
    asked.finished++;
    asked.frame = frame, asked.cursor = cursor, asked.room = room, asked.field = field, asked.scene = scene, asked.count = count, asked.face = face;
    return 48;
}
int GpuScene_Free(int owner, int handle) { asked.freed++; return owner == 0 && handle == 81; }
void GpuScene_FreeOwner(int owner) { asked.owners |= 1 << owner; }

/* A mod's model with a skin (src/pc/models/skins.h, tests/pc/skins_test.c): its body is a run between two markers. */
static struct { u32 frame; int fitted, on, wanted, placed, wraps; SkinBody body; u32 first, last; } skin;
int Skins_Has(int model) { return skin.on && model == 0; }
int Skins_Fitted(int model) { (void)model; return skin.fitted; }
void Skins_Fit(int model, const SkinRest *rest) { skin.fitted = 1 + (model == 0 && !rest->high[1]); }
unsigned char *Mods_ModelData(int i, size_t *bytes) { (void)i; (void)bytes; return NULL; }
int ModelCheck_Rest(const unsigned char *data, size_t bytes, ModelRest *out) { (void)data; (void)bytes; (void)out; return 0; }
void Skins_Want(int model, uint32_t frame) { skin.wanted += model == 0; skin.frame = frame; }
void Skins_Place(const SkinBody *body, int index) { skin.body = *body; skin.placed += index == 0; }
void BattleModels_SkinBody(int index, SkinBody *body) { memset(body, 0, sizeof(*body)); body->row = 1 + index; body->fade = 200; body->frame = 77; }
int GpuScene_Wrap(uint32_t cursor, uint32_t first, uint32_t last, uint32_t frame)
{
    u32 *to = (u32 *)(uintptr_t)cursor, *end = (u32 *)(uintptr_t)last;
    EXPECT(frame == 77);
    to[0] = 3u << 24 | (first & LINK_MASK);
    to[4] = 3u << 24 | (*end & LINK_MASK);
    to[1] = to[2] = to[3] = to[5] = to[6] = to[7] = 0;
    *end = (*end & ~LINK_MASK) | ((cursor + 16) & LINK_MASK);
    skin.wraps++;
    skin.first = first & LINK_MASK, skin.last = last & LINK_MASK;
    return 0;
}

static int effect_packets; /* the polygons a control module draws */

static int takes; /* a hook of the game's drawing that takes a piece of the packet area for itself */
static s32 dark; /* the light a module gives the field */
static int sprays; /* polygons of the module's own */
static int with_edges; /* and three the drivers leave out for the picture (PgxpEdge): beyond all, in among them, before all */
#define DEEP 400
void Model_DrawSlot(s32 index)
{
    const ModelSlot *slot = &gModel_aSlots[index];
    const MATRIX *m = &slot->root_coordinate->matrix;
    int x = 160 + m->t[0], y = 120 + m->t[1], size = m->m[0][0] / 64, k;
    u32 *packet = (u32 *)(uintptr_t)gGraphics_pPacketWorkCursor;
    last_tint = slot->tint.word;
    drawings++;
    slot->hmd_units[1].coord->matrix.m[2][2] *= 2; /* its parts go a step along, each time */
    slot->animation_sequences[0]->tframe++;
    for (k = 0; k < 2 * copies; k++) { /* POLY_FT3, POLY_GT4: 7 and 12 words */
        unsigned corners = k & 1 ? 4 : 3, corner, word = 1;
        for (corner = 0; corner < corners; corner++) {
            if (!corner) packet[word++] = k & 1 ? 0x3C808080u : 0x24808080u;
            else if (k & 1) packet[word++] = 0x808080u;
            packet[word++] = (u32)(u16)(x + (corner & 1) * size) | (u32)(u16)(y + (corner >> 1) * size) << 16;
            packet[word++] = 0x1234u | (corner == 0 ? (u32)getClut(0x10, 0xF9) << 16
                                       : corner == 1 ? 0x0095u << 16 : 0xBEEF0000u);
        }
        if (!posing) sort_packet(packet, word - 1, gGraphics_apOrderingTables[2], (unsigned)(DEEP + (k & 1) * 8));
        packet += word;
    }
    for (k = 0; k < 3 && with_edges && !posing; k++) {
        static const int entries[3] = {DEEP + 30, DEEP + 8, 3};
        const u32 words[7] = {0x24808080u, 0, 0x12340000u | (u32)k, 0, 0x00950000u, 0, 0};
        float places[4][3] = {{0}};
        Pgxp_Edge(((u32 *)gGraphics_apOrderingTables[2]->org)[entries[k]], words, 7, places, 3);
    }
    if (posing) {
        const int bounds[5] = {x, y, x + size, y + size, DEEP};
        memcpy(posed.bounds, bounds, sizeof(bounds));
        posed.bytes = (int)((u32)(uintptr_t)packet - gGraphics_pPacketWorkCursor);
        posed.tag = DEEP + 8;
        memset((void *)(uintptr_t)gGraphics_pPacketWorkCursor, 0x24, (size_t)posed.bytes); /* nothing may read them */
    }
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)packet;
    if (takes) EXPECT(Memories_TakeModPackets(100) != NULL);
}
/* The parts' sequences begin at the place asked for: as Model_AdvanceSlotLoad above left them. */
void Model_SeekSlotPartAnimation(ModelSlot *slot, s32 part, s32 row, u32 position) { (void)row; (void)position; slot->animation_sequences[part]->tframe = 40; }
void Model_UpdateSlotAnimation(s32 index)
{
    moved++;
    gModel_aSlots[index].animation_position += gModel_aSlots[index].playback_speed;
    Model_SeekSlotPartAnimation(&gModel_aSlots[index], 0, 1, 0);
}
void Model_ControlSlotAnimation(s32 index, s32 row, s32 flag) { (void)flag; gModel_aSlots[index].active_animation_command_row = (u8)row; cues++; }
void Model_SeekSlotAnimation(s32 index, s32 row, s32 frame)
{
    gModel_aSlots[index].current_animation_row = (u8)row;
    gModel_aSlots[index].animation_position = (u16)(frame << 4);
}
void Model_UpdateSlotControl(s32 index)
{
    controls++;
    for (int i = 0; i < sprays; i++) {
        u32 *packet = (u32 *)(uintptr_t)gGraphics_pPacketWorkCursor;
        packet[1] = 0x20808080, packet[2] = packet[3] = packet[4] = 0x00500050;
        sort_packet(packet, 4, gGraphics_apOrderingTables[2], DEEP + 4);
        gGraphics_pPacketWorkCursor += 20;
    }
    if (dark) gModel_aSlots[2].ambient_rgb_scale[0] = dark;
    gModel_aSlots[index].animation_control_state = (u8)control_answer;
    for (int i = 0; i < effect_packets; i++) {
        u32 *packet = (u32 *)(uintptr_t)gGraphics_pPacketWorkCursor;
        packet[1] = 0x24808080u;
        packet[2] = 5u | 300u << 16;
        packet[3] = 0;
        packet[4] = 60u | 310u << 16;
        packet[5] = 0x0015u << 16;
        packet[6] = 7u | 500u << 16;
        packet[7] = 0;
        sort_packet(packet, 7, gGraphics_apOrderingTables[2], (unsigned)(DEEP - 20 + i * 24));
        gGraphics_pPacketWorkCursor += 32;
    }
    if (scribble) MODULES_AT[0x100] ^= 0xFF; /* a module's own words are beside its code */
    gModel_aSlots[1].load_step = 0xFF; /* a battle that is over */
    gModel_aSlots[1].model_id = 999; /* it may do what it likes to the other slot */
}

/* --- the tests -------------------------------------------------------------- */

#define A 0
#define B 1
static GsOT scene;
/* Beside the packets, as all of the game's memory is at addresses of its own: links hold 24 bits of an address, and an array wherever
 * the system puts the program has the packets' 24 bits about once in a hundred runs. */
#define scene_tags ((u32 *)(PACKETS + 0x50000))

static void new_frame(void)
{
    scene.length = 14;
    scene.org = (GsOT_TAG *)scene_tags;
    GsClearOt(0, 0, &scene);
    gGraphics_apOrderingTables[2] = &scene;
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS + GRAPHICS_PACKET_BUFFER_SIZE;
}

/* The scene's packets, its far end first; how many, each and its entry. */
static int listed(u32 **packets, int *entries, int most)
{
    int i, count = 0;
    for (i = (1 << 14) - 1; i > 0; i--) {
        u32 link = scene_tags[i] & LINK_MASK, stop = (u32)(uintptr_t)&scene_tags[i - 1] & LINK_MASK;
        while (link != stop && count < most) {
            packets[count] = GUEST_LINK(link);
            entries[count++] = i;
            link = *GUEST_LINK(link) & LINK_MASK;
        }
    }
    return count;
}

static void ownership(void)
{
    ModelPose pose;
    ModelBounds bounds;
    ModelAnimation now;
    ModelBody body;
    ModelSaved saved;
    ModelSound sounds[4];
    ModelEffect state;
    ModelPlace part;
    u8 sector[SECTOR];
    int one, i, handles[MODEL_SERVICE_MODELS + 1];

    new_frame();
    ModelService_Pose(&pose);
    EXPECT(ModelService_Owner("3d-monsters") == 1 && ModelService_Owner("none") == -1 && ModelService_Owner(NULL) == -1);
    one = ModelService_Load(A, 1, 0);
    EXPECT(one == 1);
    /* Its owner's, and no one else's. */
    for (i = 0; i < 2; i++) {
        int owner = i ? B : -1;
        EXPECT(!ModelService_Draw(owner, one, &pose, NULL) && !ModelService_Bounds(owner, one, &pose, &bounds) &&
               !ModelService_Body(owner, one, 0, &body) && !ModelService_Parts(owner, one, &pose, &part, 1) &&
               !ModelService_Play(owner, one, 1, 100, 0) && !ModelService_Seek(owner, one, 1, 0) &&
               !ModelService_Speed(owner, one, 50) && !ModelService_RowFrames(owner, one, 1) &&
               !ModelService_Animation(owner, one, &now) && !ModelService_Save(owner, one, &saved) &&
               !ModelService_Sounds(owner, one, sounds, 4) && !ModelService_ReadRecord(owner, one, 0, 1, sector) &&
               !ModelService_Effect(owner, one, 0, 0, 0) && !ModelService_EffectState(owner, one, &state) &&
               !ModelService_Free(owner, one));
    }
    EXPECT(ModelService_Draw(A, one, &pose, NULL));
    EXPECT(!ModelService_Free(A, 2) && !ModelService_Free(A, 0) && !ModelService_Free(A, 9999));
    EXPECT(ModelService_Free(A, one) && !ModelService_Free(A, one) && !ModelService_Draw(A, one, &pose, NULL));

    /* The limits, and an owner's together. */
    for (i = 0; i < MODEL_SERVICE_MODELS_EACH; i++) {
        EXPECT((handles[i] = ModelService_Load(A, 2 + i % 8, 0)) != 0);
    }
    EXPECT(!ModelService_Load(A, 2, 0));
    EXPECT(ModelService_Load(B, 2, 0) != 0);
    ModelService_FreeOwner(A);
    EXPECT(ModelHandles_Held(&model_handles, A) == 0 && ModelHandles_Held(&model_handles, B) == 1);
    for (i = 0; i < MODEL_SERVICE_MODELS_EACH; i++) EXPECT(!ModelService_Speed(A, handles[i], 100));
    for (i = 0; i < MODEL_SERVICE_MODELS_EACH; i++) {
        EXPECT(ModelService_Load(A, 2, 0) != 0);
        if (i) EXPECT(ModelService_Load(B, 2, 0) != 0);
    }
    EXPECT(!ModelService_Load(2, 2, 0)); /* the pool is full, others' */
    EXPECT(!unmatched);                  /* and no one else's bank was asked for */
    ModelService_FreeOwner(B);
    EXPECT(ModelService_Load(2, 2, 0) != 0);
    ModelService_FreeOwner(A);
    ModelService_FreeOwner(2);
}

static void loading(void)
{
    static u16 before[1024 * 512];
    static u32 tagged[1024 * 512];
    static u8 staging[sizeof(gFile_abPackageStagingBuffer)], waiting[SECTOR];
    int i, reads, handle;

    for (i = 0; i < 1024 * 512; i++) vram[i] = (u16)(i * 7), tags[i] = (u32)i + 1;
    memcpy(tagged, tags, sizeof(tags));
    for (i = 0; i < (int)sizeof(staging); i++) gFile_abPackageStagingBuffer[i] = (u8)(i * 3);
    memcpy(before, vram, sizeof(vram));
    memcpy(staging, gFile_abPackageStagingBuffer, sizeof(staging));
    memset(&gModel_aSlots[0], 0x5A, sizeof(ModelSlot));
    gRuntime_pSharedWorkBase = (u8 *)0x80012345u;
    memset(waiting, 0x42, SECTOR);
    memcpy(gModel_abTexturePaletteStaging, waiting, SECTOR);

    /* No such model, no such stance, a record that cannot be read or set up:
     * nothing is held after. */
    reads = disc_reads;
    EXPECT(!ModelService_Load(A, 0, 0) && !ModelService_Load(A, -5, 0) && !ModelService_Load(A, 0x7FFF, 0) &&
           !ModelService_Load(A, 1, 2) && !ModelService_Load(A, 1, -1) && !ModelService_Load(-1, 1, 0) &&
           !ModelService_Load(A, CARDS_MODEL_MOD_FIRST + 50, 0));
    EXPECT(disc_reads == reads);
    EXPECT(!ModelService_Load(A, 10, 0));
    fail_setup = 1;
    EXPECT(!ModelService_Load(A, 3, 0));
    fail_setup = 0;
    EXPECT(ModelHandles_Held(&model_handles, A) == 0);
    EXPECT(!memcmp(tagged, tags, sizeof(tags)));

    handle = ModelService_Load(A, 3, 1);
    EXPECT(handle == 1 && models[0].slot.model_id == 2 && models[0].stance == 1);
    /* What it borrowed is as it was: VRAM, where its words came from (or a
     * texture pack's art on a fight's card gives way to the disc's), the
     * staging buffer, slot 0, the work base; and its textures are in its
     * bank. */
    EXPECT(!memcmp(tagged, tags, sizeof(tags)));
    EXPECT(!memcmp(before, vram, sizeof(vram)) && !memcmp(staging, gFile_abPackageStagingBuffer, sizeof(staging)));
    EXPECT(!memcmp(waiting, gModel_abTexturePaletteStaging, SECTOR));
    EXPECT(gModel_aSlots[0].model_id == 0x5A5A && gRuntime_pSharedWorkBase == (u8 *)0x80012345u);
    EXPECT(banks[1] && *(banks[1] + 0x100 * 1024) != before[0x100 * 1024]);
    /* A mod's own, and one too big, whose base stands in. */
    EXPECT(ModelService_Load(A, CARDS_MODEL_MOD_FIRST + 1, 0) == 2);
    EXPECT(ModelService_Load(A, CARDS_MODEL_MOD_FIRST + 2, 0) == 3);
    ModelService_FreeOwner(A);

    /* An arena that is taken: another entry, and that one never again. */
    refuse_arena = -1;
    memset(&gModel_aSlots[0], 0, sizeof(ModelSlot));
}

static void refused_place(void)
{
    /* Before any other test has mapped them. */
    refuse_arena = 5;
    for (int i = 0; i < 6; i++) EXPECT(ModelService_Load(A, 1, 0) == (i < 5 ? i + 1 : 7));
    refuse_arena = -1;
    EXPECT(ModelService_Free(A, 7) && ModelService_Load(A, 1, 0) == 7);
    ModelService_FreeOwner(A);
    model_handles.holder[5] = 0; /* the other tests count on all of them */
}

static void drawing(void)
{
    ModelPose pose;
    ModelBounds drawn, bounds;
    u32 *packets[8], cursor;
    int entries[8], one, two, far_off, i;
    u8 registers[sizeof(gte_registers)];
    ModelSlot slot;

    new_frame();
    one = ModelService_Load(A, 1, 0);
    two = ModelService_Load(B, 2, 0);
    ModelService_Pose(&pose);
    pose.x = 10;
    pose.y = -20;
    pose.nearer = 3;

    /* Measured: nothing of it is left. */
    memcpy(registers, gte_registers, sizeof(registers));
    memset(&gModel_aSlots[0], 0x33, sizeof(ModelSlot));
    slot = gModel_aSlots[0];
    cursor = gGraphics_pPacketWorkCursor;
    moved = 0;
    EXPECT(ModelService_Bounds(A, one, &pose, &bounds));
    EXPECT(bounds.left == 170 && bounds.top == 100 && bounds.right == 234 && bounds.bottom == 164 && bounds.nearest == DEEP);
    EXPECT(gGraphics_pPacketWorkCursor == cursor && listed(packets, entries, 8) == 0 && moved == 0);
    EXPECT(gGraphics_apOrderingTables[2] == &scene);
    EXPECT(!memcmp(registers, gte_registers, sizeof(registers)) && !memcmp(&slot, &gModel_aSlots[0], sizeof(slot)));

    /* The game's drawing takes its parts a step along (ModelService_Settle). */
    EXPECT(LIMB(0).matrix.m[2][2] == 6 && ModelService_Bounds(A, one, &pose, &bounds) && LIMB(0).matrix.m[2][2] == 12);
    EXPECT(!ModelService_Settle(B, one) && ModelService_Settle(A, one) && LIMB(0).matrix.m[2][2] == 3 && sequences[0].tframe == 40);
    LIMB(0).matrix.m[2][2] = 4;
    LIMB(0).super = &ROOT(0);
    LIMB(0).flg = 0, ROOT(0).flg = 9; /* as a Seek leaves them: its parent still has its old place */
    EXPECT(ModelService_Settle(A, one) && LIMB(0).matrix.m[2][2] == 4 && !ROOT(0).flg); /* nothing drawn since */

    /* Drawn at its own depth: whole, in one entry, far part first, its bank
     * on the second corner and no fade on the third. */
    EXPECT(ModelService_Draw(A, one, &pose, &drawn));
    EXPECT(!memcmp(&drawn, &bounds, sizeof(drawn)) && moved == 1);
    EXPECT(!memcmp(registers, gte_registers, sizeof(registers)) && !memcmp(&slot, &gModel_aSlots[0], sizeof(slot)));
    EXPECT(listed(packets, entries, 8) == 2 && entries[0] == DEEP / 4 - 3 && entries[1] == entries[0]);
    EXPECT(packets[0][1] >> 24 == 0x3C && packets[1][1] >> 24 == 0x24);
    EXPECT(packets[1][5] >> 16 == (0x95u | SOFT_GPU_BANK_TPAGE(1)) && packets[1][7] >> 16 == 0 && packets[1][3] >> 16 == getClut(0x10, 0xF9));
    EXPECT(last_tint == 0x808080);

    /* At an entry of its own, faded, in a pass: it moves on once however
     * many times it is drawn there. */
    new_frame();
    pose.depth = 77;
    pose.fade = 90;
    moved = 0;
    EXPECT(ModelService_Begin(A, MODEL_VIEW_FIELD, 1));
    views = 0;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && ModelService_Draw(A, one, &pose, NULL));
    EXPECT(moved == 1 && views == 0);
    cursor = gGraphics_pPacketWorkCursor;
    EXPECT(ModelService_Bounds(A, one, &pose, &bounds) && gGraphics_pPacketWorkCursor == cursor);
    EXPECT(!ModelService_Begin(A, MODEL_VIEW_FIELD, 1) && !ModelService_Begin(B, MODEL_VIEW_FIELD, 1));
    EXPECT(!ModelService_Draw(B, two, &pose, NULL)); /* another's pass */
    ModelService_End(B);
    EXPECT(pass.open);
    pose.view = MODEL_VIEW_SCREEN;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && views == 1);
    ModelService_End(A);
    EXPECT(!pass.open && listed(packets, entries, 8) == 6 && entries[0] == 77 && entries[5] == 77);
    EXPECT(packets[1][7] >> 16 == (SOFT_GPU_FADE | 90u));
    pose.view = MODEL_VIEW_FIELD;

    /* Two models: the near one is in front, whichever is drawn first. */
    new_frame();
    pose.depth = 50;
    EXPECT(ModelService_Draw(A, one, &pose, NULL));
    pose.depth = 60;
    EXPECT(ModelService_Draw(B, two, &pose, NULL));
    EXPECT(listed(packets, entries, 8) == 4 && entries[0] == 60 && entries[3] == 50);
    EXPECT(packets[1][5] >> 16 == (0x95u | SOFT_GPU_BANK_TPAGE(2)));

    /* A tint and a blend are the slot's for the draw alone, and what blends
     * samples the palettes marked for it. */
    new_frame();
    banks[1][0xF9 * 1024 + 0x11] = 0x1234;
    banks[1][0xF9 * 1024 + 0x12] = 0;
    pose.tint = 0x112233;
    pose.blend = MODEL_BLEND_ADD;
    EXPECT(ModelService_Draw(A, one, &pose, NULL));
    EXPECT(last_tint == 0x02332211 && models[0].slot.tint.word == 0x808080);
    listed(packets, entries, 8);
    far_off = packets[1][3] >> 16;
    EXPECT(far_off == getClut(0x210, 0x1F9));
    EXPECT(banks[1][0x1F9 * 1024 + 0x211] == 0x9234 && banks[1][0x1F9 * 1024 + 0x212] == 0);

    /* What it is not told rightly is not drawn. */
    new_frame();
    ModelService_Pose(&pose);
    for (i = 0; i < 6; i++) {
        ModelPose wrong = pose;
        if (i == 0) wrong.table = 4;
        if (i == 1) wrong.table = -1;
        if (i == 2) wrong.table = MODEL_TABLE_FACE; /* not there */
        if (i == 3) wrong.blend = 5;
        if (i == 4) wrong.view = 2;
        if (i == 5) wrong.blend = -1;
        EXPECT(!ModelService_Draw(A, one, &wrong, NULL));
    }
    EXPECT(!ModelService_Draw(A, one, NULL, NULL) && !ModelService_Bounds(A, one, &pose, NULL));
    EXPECT(!ModelService_Begin(-1, MODEL_VIEW_FIELD, 1) && !ModelService_Begin(A, 2, 1));
    EXPECT(listed(packets, entries, 8) == 0 && !pass.open);
    /* An entry past the table's ends is its end. */
    pose.depth = 1 << 20;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && listed(packets, entries, 8) == 2 && entries[0] == (1 << 14) - 1);
    /* No room for its polygons: left out, and it moves on all the same. */
    new_frame();
    gGraphics_pPacketWorkCursor = cursor = (u32)(uintptr_t)PACKETS + 2 * GRAPHICS_PACKET_BUFFER_SIZE - 0x1000;
    moved = 0;
    pose.leave_out = 1;
    EXPECT(!ModelService_Draw(A, one, &pose, &drawn) && drawn.bottom == 0 && moved == 1);
    EXPECT(gGraphics_pPacketWorkCursor == cursor && listed(packets, entries, 8) == 0);
    ModelService_FreeOwner(A);
    ModelService_FreeOwner(B);
    memset(&gModel_aSlots[0], 0, sizeof(ModelSlot));
}

static void pictures_drawn(void)
{
    u8 texels[12] = {1, 2, 3, 4, 5, 0, 7, 8, 9, 10, 11, 0};
    u16 colors[256] = {0, 0x1111, 0x2222};
    ModelQuad quad = {10, 20, 30, 50, 0x405060, MODEL_BLEND_ADD, 0, MODEL_TABLE_SCENE, 9};
    u32 *packets[4];
    int entries[4], first, second, i, sx, sy, depth;

    new_frame();
    EXPECT(!ModelService_Picture(A, NULL, colors, 5, 2) && !ModelService_Picture(A, texels, NULL, 5, 2) &&
           !ModelService_Picture(A, texels, colors, 0, 2) && !ModelService_Picture(A, texels, colors, 257, 2) &&
           !ModelService_Picture(A, texels, colors, 5, 225) && !ModelService_Picture(-1, texels, colors, 5, 2));
    first = ModelService_Picture(A, texels, colors, 5, 2);
    second = ModelService_Picture(A, texels, colors, 5, 2);
    EXPECT(first == 33 && second == 34);
    EXPECT(banks[1][0] == 0x0201 && banks[1][1024] == 0x0807 && banks[1][224 * 1024 + 1] == 0x1111);
    EXPECT(banks[1][0x100] == 0x0201 && banks[1][224 * 1024 + 0x102] == 0x2222);
    EXPECT(!ModelService_DrawPicture(B, second, &quad) && !ModelService_DrawPicture(A, 1, &quad) &&
           !ModelService_DrawPicture(A, second, NULL));
    EXPECT(ModelService_DrawPicture(A, second, &quad));
    EXPECT(listed(packets, entries, 4) == 1 && entries[0] == 9);
    EXPECT(packets[0][1] == 0x2E605040 && packets[0][2] == (20u << 16 | 10) && packets[0][8] == (50u << 16 | 30));
    EXPECT(packets[0][3] >> 16 == getClut(0x100, 224) && packets[0][5] >> 16 == (getTPage(1, 1, 0x100, 0) | SOFT_GPU_BANK_TPAGE(1)));
    EXPECT((packets[0][9] & 0xFFFF) == (1u << 8 | 4) && packets[0][7] >> 16 == 0);
    quad.table = 7;
    EXPECT(!ModelService_DrawPicture(A, first, &quad));
    for (i = 2; i < MODEL_SERVICE_PICTURES_EACH; i++) EXPECT(ModelService_Picture(A, texels, colors, 5, 2));
    EXPECT(!ModelService_Picture(A, texels, colors, 5, 2) && ModelService_Picture(B, texels, colors, 5, 2));
    ModelService_FreeOwner(A);
    EXPECT(!ModelService_DrawPicture(A, first, &quad) && ModelHandles_Held(&picture_handles, B) == 1);
    ModelService_FreeOwner(B);
    EXPECT(ModelService_Project(A, MODEL_VIEW_FIELD, 5, -6, 700, &sx, &sy, &depth) && sx == 165 && sy == 114 && depth == 700);
    EXPECT(ModelService_Project(A, MODEL_VIEW_FIELD, 5, -6, 700, NULL, NULL, NULL) && !ModelService_Project(A, 9, 0, 0, 0, NULL, NULL, NULL));
}

static void moving(void)
{
    ModelAnimation now;
    ModelSaved saved;
    ModelSound sounds[4];
    u8 sector[SECTOR];
    int one = ModelService_Load(A, 1, 0), again;

    EXPECT(ModelService_Animation(A, one, &now) && now.row == 1 && now.position == 0 && now.length == 30 << 4 &&
           now.attack == 3 && !now.stopped);
    EXPECT(ModelService_RowFrames(A, one, MODEL_ROW_ATTACK) == 20 && ModelService_RowFrames(A, one, 5) == 0 &&
           ModelService_RowFrames(A, one, 0) == 0 && ModelService_RowFrames(A, one, 10) == 0);
    EXPECT(!ModelService_Play(A, one, 5, 100, 1) && !ModelService_Play(A, one, 0, 100, 1) &&
           !ModelService_Play(A, one, -2, 100, 1) && !ModelService_Play(A, one, 10, 100, 1));
    cues = 0;
    EXPECT(ModelService_Play(A, one, MODEL_ROW_ATTACK, 200, 1) && cues == 1 &&
           models[0].slot.active_animation_command_row == 3 && models[0].slot.playback_speed == 16);
    EXPECT(ModelService_Play(A, one, 6, 1, 0) && models[0].slot.current_animation_row == 6 && models[0].slot.playback_speed == 1);
    EXPECT(ModelService_Speed(A, one, 0) && models[0].slot.playback_speed == 0);
    EXPECT(ModelService_Speed(A, one, 1000000) && models[0].slot.playback_speed == 255);
    EXPECT(ModelService_Seek(A, one, 6, 10) && !ModelService_Seek(A, one, 6, 11) && !ModelService_Seek(A, one, 6, -1) &&
           !ModelService_Seek(A, one, 77, 0));
    EXPECT(ModelService_Sounds(A, one, sounds, 4) == 1 && sounds[0].row == 3 && sounds[0].note == 7 && sounds[0].voice == 1 &&
           sounds[0].when == 0x10 && ModelService_Sounds(A, one, sounds, 0) == 0);
    EXPECT(ModelService_ReadRecord(A, one, 224, 1, sector) == 1 && sector[0] == (u8)(1000 + 224));
    EXPECT(!ModelService_ReadRecord(A, one, 275, 2, sector) && !ModelService_ReadRecord(A, one, -1, 1, sector) &&
           !ModelService_ReadRecord(A, one, 276, 1, sector) && !ModelService_ReadRecord(A, one, 0, 0x7FFFFFFF, sector));

    /* Saved, and back under its own number, where it was. */
    models[0].slot.animation_position = 37;
    models[0].packets = 5555;
    EXPECT(ModelService_Load(A, 2, 0) == 2 && ModelService_Free(A, one));
    models[0].slot.current_animation_row = 6;
    one = ModelService_Load(A, 4, 1);
    EXPECT(one == 1 && ModelService_Seek(A, one, 6, 2) && ModelService_Speed(A, one, 50));
    models[0].slot.animation_position = 37;
    models[0].packets = 5555;
    models[0].shown_row = 6, models[0].shown = 33;
    EXPECT(ModelService_Save(A, one, &saved) && saved.handle == 1 && saved.model == 4 && saved.stance == 1 &&
           saved.shown_row == 6 && saved.shown == 33);
    EXPECT(!ModelService_Restore(A, &saved)); /* its number is taken */
    ModelService_Forget(A);
    EXPECT(ModelHandles_Held(&model_handles, A) == 0);
    saved.handle = 9;
    memset(PACKETS, 0x3C, GRAPHICS_PACKET_BUFFER_SIZE); /* that game's, still to be drawn */
    drawings = 0;
    holds = 0;
    active = 1; /* as a state is loaded: its frame is where the service sorts */
    memset(PACKETS + GRAPHICS_PACKET_BUFFER_SIZE, 0x3C, GRAPHICS_PACKET_BUFFER_SIZE);
    EXPECT(!ModelService_Begin(A, MODEL_VIEW_SCREEN, 1));
    again = ModelService_Restore(A, &saved);
    EXPECT(PACKETS[GRAPHICS_PACKET_BUFFER_SIZE] == 0x3C && !memcmp(PACKETS + GRAPHICS_PACKET_BUFFER_SIZE, PACKETS + GRAPHICS_PACKET_BUFFER_SIZE + 1, GRAPHICS_PACKET_BUFFER_SIZE - 1));
    active = 0;
    EXPECT(drawings == 1);
    EXPECT(holds == 1 && !held_clock);
    held_clock = 1; /* by the port, for a loaded state */
    saved.handle = 11;
    EXPECT(ModelService_Restore(A, &saved) == 11 && held_clock && ModelService_Free(A, 11));
    held_clock = 0;
    EXPECT(models[8].shown == 33 && PACKETS[0] == 0x3C && !memcmp(PACKETS, PACKETS + 1, GRAPHICS_PACKET_BUFFER_SIZE - 1));
    EXPECT(again == 9 && models[8].slot.current_animation_row == 6 && models[8].slot.animation_position == 37 &&
           models[8].slot.playback_speed == 4 && models[8].packets == 5555 && models[8].stance == 1);
    saved.handle = 0;
    saved.row = 0;
    drawings = 0;
    EXPECT(ModelService_Restore(A, &saved) == 1 && drawings == 0 && models[0].slot.current_animation_row == 1 && models[0].slot.playback_speed == 8);
    saved.row = 200;
    saved.position = -1;
    EXPECT(ModelService_Restore(A, &saved) == 2 && models[1].slot.current_animation_row == 1);
    saved.model = 0;
    EXPECT(!ModelService_Restore(A, &saved) && !ModelService_Restore(A, NULL));
    ModelService_FreeOwner(A);
}

/* A model shown twice a frame has moved on after the first, and the second takes its parts a step from there: the next
 * frame's first drawing goes on from that, after a load too. */
static void drawn_again(void)
{
    ModelPose pose;
    ModelSaved saved;
    ModelBounds bounds;
    int times, one;

    ModelService_Pose(&pose);
    for (times = 0; times < 4; times++) {
        int i;
        new_frame();
        one = ModelService_Load(A, 1, 0);
        EXPECT(ModelService_Begin(A, MODEL_VIEW_FIELD, 1) && ModelService_Draw(A, one, &pose, NULL));
        for (i = 0; i < times; i++) EXPECT(ModelService_Draw(A, one, &pose, NULL));
        ModelService_End(A);
        EXPECT(sequences[0].tframe == 40 + times && ModelService_Save(A, one, &saved));
        EXPECT(times ? saved.shown_row == -times && saved.shown == saved.position : saved.shown_row == 1 && saved.shown == 0);
        ModelService_Forget(A);
        EXPECT(ModelService_Restore(A, &saved) == one && sequences[0].tframe == 40 + times);
        EXPECT(models[0].shown_row == 1 && models[0].shown == saved.shown && models[0].drawn == times);
        ModelService_FreeOwner(A);
    }
    /* One that is only measured does not move on: there is an end to how often a load does it. */
    one = ModelService_Load(A, 1, 0);
    for (times = 0; times < 100; times++) ModelService_Bounds(A, one, &pose, &bounds);
    EXPECT(ModelService_Save(A, one, &saved) && saved.shown_row == -100);
    ModelService_Forget(A);
    drawings = 0;
    EXPECT(ModelService_Restore(A, &saved) == one && drawings == DRAWN_AGAIN);
    ModelService_Forget(A);
    saved.shown_row = (int32_t)0x80000000u; /* nothing a file says takes longer */
    drawings = 0;
    EXPECT(ModelService_Restore(A, &saved) == one && drawings == DRAWN_AGAIN);
    ModelService_FreeOwner(A);
}

static void effects(void)
{
    ModelPose pose;
    ModelEffect state;
    int one = ModelService_Load(A, 1, 0), two = ModelService_Load(A, 2, 0), other = ModelService_Load(B, 2, 0), k;

    memset(MODULES_AT, 0x77, MODULE_SPAN);
    ModelService_Pose(&pose);
    new_frame();
    disc_commands[0] = -1;
    EXPECT(!ModelService_Effect(A, two, 0, 0, 0));       /* it has none */
    EXPECT(MODULES_AT[0] == 0x77);
    disc_commands[0] = 0;
    disc_commands[0] = 0;
    EXPECT(!ModelService_Effect(A, one, other, 0, 0));   /* aimed at another's */
    EXPECT(ModelService_Effect(A, one, two, 0, 0) && MODULES_AT[0] != 0x77);
    EXPECT(!ModelService_Effect(B, other, 0, 0, 0));     /* one at a time */
    EXPECT(ModelService_EffectState(A, one, &state) && state.on && !state.started && !ModelService_EffectState(A, two, &state));
    controls = 0;
    gModel_aSlots[1].model_id = 12;
    gModel_aSlots[1].load_step = 0xFF;
    EXPECT(ModelService_Bounds(A, one, &pose, &(ModelBounds){0}) && controls == 0);
    EXPECT(ModelService_Draw(A, two, &pose, NULL) && controls == 0);
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && controls == 1);
    ModelService_EffectState(A, one, &state);
    EXPECT(!state.started && gModel_aSlots[1].model_id == 12 && gGraphics_bFrameStep == 1 && !gModel_bCameraHoldState);
    control_answer = 4;
    ModelService_Draw(A, one, &pose, NULL);
    ModelService_EffectState(A, one, &state);
    EXPECT(state.started && state.hit && !state.done && state.frames == 1);
    EXPECT(ModelService_Free(A, two) && effect.target == NULL); /* what it aimed at has gone */
    control_answer = EFFECT_OVER;
    ModelService_Draw(A, one, &pose, NULL);
    ModelService_EffectState(A, one, &state);
    EXPECT(state.done && state.frames == 2);
    ModelService_EffectEnd(B);
    EXPECT(effect.model == &models[0]);
    /* Started again in the middle of one, it sets up again; and as it was to do next, it still does. */
    models[0].slot.animation_control_state = 0;
    EXPECT(ModelService_Effect(A, one, 0, 0, 0) && models[0].slot.animation_control_state == EFFECT_SETUP);
    models[0].slot.animation_control_state = EFFECT_ATTACK;
    EXPECT(ModelService_Effect(A, one, 0, 0, 0) && models[0].slot.animation_control_state == EFFECT_ATTACK);
    /* In the middle of the row it waits for the next one. */
    models[0].slot.animation_control_state = 0;
    models[0].slot.current_animation_row = 3;
    EXPECT(ModelService_Effect(A, one, 0, 0, 0) && models[0].slot.animation_control_state == EFFECT_OVER);
    models[0].slot.current_animation_row = 1;
    /* The commands are the record's as it is now. */
    disc_commands[0] = -5;
    EXPECT(!ModelService_Effect(A, one, 0, 0, 0));
    disc_commands[0] = 77;
    EXPECT(ModelService_Effect(A, one, 0, 0, 0) && ((ModelControlCommandView *)&models[0].slot)->commands[0] == 77);
    disc_commands[0] = 0;
    /* Its model given back: the game's memory is as it was. */
    EXPECT(ModelService_Free(A, one) && !effect.model && MODULES_AT[0] == 0x77 && MODULES_AT[MODULE_SPAN - 1] == 0x77);

    /* After a save state was loaded the memory is that game's. */
    one = ModelService_Load(A, 1, 0);
    disc_commands[0] = 0;
    EXPECT(ModelService_Effect(A, one, 0, 5, 6));
    k = MODULES_AT[0]; /* saved while it had the same effects going: the same bytes, and not ours */
    ModelService_Forget(A);
    EXPECT(!effect.model && k != 0x77 && MODULES_AT[0] == k && !ModelService_Draw(A, one, &pose, NULL));
    ModelService_FreeOwner(B);
}

#define BUFFER_END (PACKETS + 2 * GRAPHICS_PACKET_BUFFER_SIZE)
#define ONE_COPY 84u /* a POLY_FT3 and a POLY_GT4 */

/* No drawing or measuring writes past the buffer it is in. */
static void room_for_it(void)
{
    static u32 *packets[4096];
    static int entries[4096];
    ModelPose pose;
    ModelBounds bounds, drawn;
    u32 before;
    int one, i;

    ModelService_Pose(&pose);
    pose.leave_out = 1;
    counted = 134 * ONE_COPY; /* 11,256 bytes */
    copies = 134;
    one = ModelService_Load(A, 1, 0);

    /* Never measured, with less left than it takes but more than is asked
     * for: past the game's buffer, whole, and the game's cursor as if not. */
    new_frame();
    Memories_ModPacketsFrame();
    memset(BUFFER_END, 0x3C, 0x4000);
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)BUFFER_END - 7000;
    EXPECT(ModelService_Draw(A, one, &pose, &drawn) && drawn.bottom);
    for (i = 0; i < 0x4000 && BUFFER_END[i] == 0x3C; i++) {}
    EXPECT(i == 0x4000);
    EXPECT(listed(packets, entries, 4096) == 268);
    EXPECT(gGraphics_pPacketWorkCursor == (u32)(uintptr_t)BUFFER_END - 4 && Memories_ModPacketsUsed() == counted);
    EXPECT(((u32)(uintptr_t)packets[0] & LINK_MASK) >= Memories_ModPacketPhysical);

    /* The same at the end of the first buffer, where the second begins: there is no room after it, not a whole buffer. */
    models[0].packets = 0;
    active = 1;
    new_frame();
    Memories_ModPacketsFrame();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS + GRAPHICS_PACKET_BUFFER_SIZE - 7000;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && packet_room() == 4);
    gGraphics_pPacketWorkCursor += 4;
    EXPECT(packet_room() == 0 && !ModelService_Draw(A, one, &pose, NULL));
    active = 0;

    /* A piece taken by another while it was drawn stays the other's. */
    new_frame();
    Memories_ModPacketsFrame();
    models[0].packets = 0;
    takes = 1;
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)BUFFER_END - 7000;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && Memories_ModPacketsUsed() == (u32)counted + 100);
    takes = 0;

    /* No area to be had. What is counted fits, only the effects' guess does not: in the game's buffer, as ever. */
    disc_commands[0] = 0;
    EXPECT(ModelService_Effect(A, one, 0, 0, 0));
    new_frame();
    Memories_SetModPacketsUsed(Memories_ModPacketSize);
    gGraphics_pPacketWorkCursor = before = (u32)(uintptr_t)BUFFER_END - 20000;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && listed(packets, entries, 4096) == 268);
    EXPECT(gGraphics_pPacketWorkCursor == before + counted);
    models[0].most = 80000; /* more than could be sorted elsewhere first */
    new_frame();
    gGraphics_pPacketWorkCursor = before = (u32)(uintptr_t)BUFFER_END - 90000;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && gGraphics_pPacketWorkCursor == before + counted);
    ModelService_EffectEnd(A);
    /* More is counted than there is room for, but it takes less: there too, sorted elsewhere first. */
    counted = models[0].most = 20000;
    models[0].packets = 0;
    new_frame();
    gGraphics_pPacketWorkCursor = before = (u32)(uintptr_t)BUFFER_END - 12000;
    memset(BUFFER_END, 0x3C, 0x4000);
    EXPECT(ModelService_Draw(A, one, &pose, &bounds) && !memcmp(&bounds, &drawn, sizeof(bounds)));
    EXPECT(listed(packets, entries, 4096) == 268 && gGraphics_pPacketWorkCursor == before + 134 * ONE_COPY);
    for (i = 0; i < 268 && (u32)(uintptr_t)packets[i] >= before && (u32)(uintptr_t)packets[i] < before + 134 * ONE_COPY; i++) {}
    EXPECT(i == 268 && packets[267][5] >> 16 == (0x95u | SOFT_GPU_BANK_TPAGE(1)));
    /* With effects: sorted among it by their depth, moved in their turn, the exact places of the vertices too. */
    EXPECT(ModelService_Effect(A, one, 0, 0, 0));
    models[0].packets = 0;
    new_frame();
    sprays = 20;
    Pgxp_Active = 1;
    exacts = 0, moved_exact = 0;
    for (i = 0; i < 268; i++) { /* the first vertex of each polygon, as the drawing will leave it in the scratch area */
        u32 at = (u32)(uintptr_t)(scratch + PACKETS_AT) + (i / 2) * ONE_COPY + (i & 1) * 32 + 8;
        exact_at[exacts] = at & LINK_MASK, exact_word[exacts++] = 120u << 16 | 160u;
    }
    gGraphics_pPacketWorkCursor = before = (u32)(uintptr_t)BUFFER_END - 12000;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && gGraphics_pPacketWorkCursor == before + 134 * ONE_COPY + 20 * 20);
    EXPECT(listed(packets, entries, 4096) == 288 && moved_exact == 268);
    for (i = 0; i < 288 && packets[i][0] >> 24 == (i < 134 ? 12u : i < 154 ? 4u : 7u); i++) {}
    EXPECT(i == 288);
    for (i = 0; i < 288 && (u32)(uintptr_t)packets[i] - before < 134 * ONE_COPY + 400; i++) {}
    EXPECT(i == 288);
    /* The polygons for the picture alone go along, sorted there and moved, or where they stay: before the first of its
     * packets, before what headed their entry then, and after the last; with its bank. None is left of what is only measured. */
    Pgxp_Positions = with_edges = 1;
    for (int k = 0; k < 2; k++) {
        const PgxpEdge *list;
        const u32 other[7] = {0};
        float places[4][3] = {{0}};
        u32 link;
        size_t place = 0;
        models[0].packets = 0;
        sprays = 0;
        new_frame();
        Pgxp_Edge(0xffffffu, other, 7, places, 3); /* the game's own, before it */
        if (!k) gGraphics_pPacketWorkCursor = (u32)(uintptr_t)BUFFER_END - 12000;
        EXPECT(ModelService_Bounds(A, one, &pose, &bounds) && Pgxp_Edges() == 1);
        models[0].packets = 0; /* as if not measured: it is tried */
        EXPECT(ModelService_Draw(A, one, &pose, NULL) && Pgxp_Edges() == 4);
        EXPECT(Pgxp_EdgeAt(1)->packet[5] >> 16 == (0x95u | SOFT_GPU_BANK_TPAGE(1)));
        EXPECT(Pgxp_EdgesBegin());
        for (i = (1 << 14) - 1; i > 0; i--) {
            const u32 stop = (u32)(uintptr_t)&scene_tags[i - 1] & LINK_MASK;
            for (link = scene_tags[i] & LINK_MASK; link != stop; link = *GUEST_LINK(link) & LINK_MASK) {
                Pgxp_EdgesNode(link, place);
                place += *GUEST_LINK(link) >> 24;
            }
            Pgxp_EdgesNode(stop, place);
        }
        Pgxp_EdgesNode(LINK_END, place);
        EXPECT(Pgxp_EdgesEnd(&list) == 4 && (list[0].packet[3] & 0xffffu) == 0 && list[0].before == 0);
        EXPECT((list[1].packet[3] & 0xffffu) == 1 && list[1].before == 0);
        EXPECT((list[2].packet[3] & 0xffffu) == 2 && list[2].before == 134 * 19 && list[3].before == place);
    }
    Pgxp_Positions = with_edges = 0;
    sprays = 20;
    Pgxp_Active = 0;
    /* More of them than there is room for: the model without them, though they would run past the scratch area behind it. */
    models[0].packets = 0;
    new_frame();
    sprays = 3500; /* 70,000 bytes */
    memset(PACKETS + GRAPHICS_PACKET_BUFFER_SIZE, 0x3C, 1000);
    gGraphics_pPacketWorkCursor = before = (u32)(uintptr_t)BUFFER_END - 12000;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && gGraphics_pPacketWorkCursor == before + 134 * ONE_COPY);
    EXPECT(listed(packets, entries, 4096) == 268);
    for (i = 0; i < 268 && (u32)(uintptr_t)packets[i] - before < 134 * ONE_COPY; i++) {}
    EXPECT(i == 268 && PACKETS[GRAPHICS_PACKET_BUFFER_SIZE] == 0x3C && !memcmp(PACKETS + GRAPHICS_PACKET_BUFFER_SIZE, PACKETS + GRAPHICS_PACKET_BUFFER_SIZE + 1, 999));
    sprays = 0;
    ModelService_EffectEnd(A);
    /* It takes more: nothing of it is there, and nothing past the buffer. */
    models[0].packets = 0;
    new_frame();
    gGraphics_pPacketWorkCursor = before = (u32)(uintptr_t)BUFFER_END - 11000;
    EXPECT(!ModelService_Draw(A, one, &pose, NULL) && listed(packets, entries, 4096) == 0 && gGraphics_pPacketWorkCursor == before);
    EXPECT(BUFFER_END[0] == 0x3C && !memcmp(BUFFER_END, BUFFER_END + 1, 0x3FFF));
    counted = models[0].most = 134 * ONE_COPY;
    models[0].packets = counted;

    /* Now that its size is known it is left out as 3D Monsters' always were,
     * which is said; or not, when that is not asked. */
    new_frame();
    Memories_ModPacketsFrame();
    gGraphics_pPacketWorkCursor = before = (u32)(uintptr_t)BUFFER_END - 7000;
    EXPECT(!ModelService_Draw(A, one, &pose, &drawn) && !drawn.bottom && listed(packets, entries, 4096) == 0);
    pose.leave_out = 0;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && listed(packets, entries, 4096) == 268);
    EXPECT(gGraphics_pPacketWorkCursor == before && Memories_ModPacketsUsed() == counted);

    /* No room anywhere. */
    new_frame();
    Memories_SetModPacketsUsed(Memories_ModPacketSize - 1000);
    gGraphics_pPacketWorkCursor = before;
    EXPECT(!ModelService_Draw(A, one, &pose, NULL) && listed(packets, entries, 4096) == 0);
    EXPECT(gGraphics_pPacketWorkCursor == before && Memories_ModPacketsUsed() == Memories_ModPacketSize - 1000);
    ModelService_Free(A, one);

    /* A model with more polygons than the scratch area holds: measured whole,
     * and the frame's own packets, right after it, as they were. */
    counted = 1000 * ONE_COPY;
    copies = 1000;
    one = ModelService_Load(A, 1, 0);
    new_frame();
    before = Memories_ModPacketsUsed();
    memset(PACKETS + GRAPHICS_PACKET_BUFFER_SIZE, 0x3C, GRAPHICS_PACKET_BUFFER_SIZE);
    EXPECT(!ModelService_Bounds(A, one, &pose, &bounds)); /* no area left */
    Memories_ModPacketsFrame();
    EXPECT(ModelService_Bounds(A, one, &pose, &bounds) && bounds.bottom > bounds.top && models[0].packets == (u32)counted);
    EXPECT(!memcmp(PACKETS + GRAPHICS_PACKET_BUFFER_SIZE, PACKETS + GRAPHICS_PACKET_BUFFER_SIZE + 1, GRAPHICS_PACKET_BUFFER_SIZE - 1));
    EXPECT(Memories_ModPacketsUsed() == 0 && gGraphics_pPacketWorkCursor == (u32)(uintptr_t)PACKETS + GRAPHICS_PACKET_BUFFER_SIZE);
    ModelService_FreeOwner(A);
    counted = 200;
    copies = 1;
}

/* A loaded state: no owner is asked, and nothing of the last game goes into
 * this one. */
static void another_game(void)
{
    ModelPose pose;
    ModelSlot slot;
    u8 texels[4] = {1, 1, 1, 1};
    u16 colors[256] = {0};
    ModelQuad quad = {0, 0, 9, 9, 0x808080, 0, 0, MODEL_TABLE_SCENE, 1};
    int one, two, picture, module;

    Mods_ModelsForget = NULL;
    new_frame();
    ModelService_Pose(&pose);
    one = ModelService_Load(A, 1, 0);
    two = ModelService_Load(B, 2, 0);
    picture = ModelService_Picture(B, texels, colors, 2, 2);
    EXPECT(one && two && picture && Mods_ModelsForget);
    disc_commands[0] = 0;
    memset(MODULES_AT, 0x55, MODULE_SPAN);
    EXPECT(ModelService_Effect(B, two, 0, 0, 0) && ModelService_Begin(A, MODEL_VIEW_FIELD, 1));
    module = MODULES_AT[0]; /* saved with the same effects going */
    memset(&gModel_aSlots[0], 0x22, sizeof(ModelSlot));
    slot = gModel_aSlots[0];
    if (Mods_ModelsForget) Mods_ModelsForget();
    EXPECT(module != 0x55 && MODULES_AT[0] == module && !memcmp(&slot, &gModel_aSlots[0], sizeof(slot)) && !pass.open && !effect.model);
    EXPECT(!ModelService_Draw(A, one, &pose, NULL) && !ModelService_Draw(B, two, &pose, NULL) &&
           !ModelService_DrawPicture(B, picture, &quad));
    EXPECT(!ModelHandles_Held(&model_handles, A) && !ModelHandles_Held(&model_handles, B) && !ModelHandles_Held(&picture_handles, B));
    memset(&gModel_aSlots[0], 0, sizeof(ModelSlot));
}

#define PACKETS_LATER ((u32)(uintptr_t)PACKETS + GRAPHICS_PACKET_BUFFER_SIZE + 0x100)
/* A pass its owner did not end. */
static void left_open(void)
{
    ModelSlot slot;
    int k;
    new_frame();
    for (k = 0; k < 3; k++) {
        under_way = 1;
        memset(&gModel_aSlots[0], 0x44, sizeof(ModelSlot));
        slot = gModel_aSlots[0];
        EXPECT(ModelService_Begin(A, MODEL_VIEW_FIELD, 1));
        memset(&gModel_aSlots[0], 0, sizeof(ModelSlot));
        if (k == 0) {
            Mods_ModelsReturned(B); /* another mod's callback, inside A's */
            EXPECT(pass.open);
            Mods_ModelsReturned(A); /* one of A's own inside it */
            EXPECT(pass.open);
            under_way = 0;
            Mods_ModelsReturned(A);
        } else if (k == 1) {
            /* The game has begun another frame since. */
            gModel_aSlots[0].entries = (struct _GsCOORDUNIT *)(uintptr_t)(ARENA_BASE + 0x84);
            gGraphics_pPacketWorkCursor = PACKETS_LATER;
            memset(gte_registers, 9, sizeof(gte_registers));
            Mods_ModelsReturned(-1);
            EXPECT(gGraphics_pPacketWorkCursor == PACKETS_LATER && gte_registers[1] == 9);
        } else {
            ModelService_FreeOwner(A);
        }
        EXPECT(!memcmp(&slot, &gModel_aSlots[0], sizeof(slot)) && ModelService_Begin(B, MODEL_VIEW_FIELD, 1));
        ModelService_End(B);
    }
    /* Begun in a hook, in no callback: a callback inside it does not end it, the next frame does. */
    under_way = 0;
    EXPECT(ModelService_Begin(A, MODEL_VIEW_FIELD, 1));
    Mods_ModelsReturned(A);
    EXPECT(pass.open);
    Mods_ModelsReturned(-1);
    EXPECT(!pass.open);
    /* Or loaded a model of its own there. */
    EXPECT(ModelService_Begin(A, MODEL_VIEW_FIELD, 1));
    memset(&gModel_aSlots[0], 0x77, sizeof(ModelSlot));
    Mods_ModelsReturned(-1);
    EXPECT(!pass.open && gModel_aSlots[0].model_id == 0x7777);

    EXPECT(ModelService_Begin(A, MODEL_VIEW_FIELD, 1));
    memset(&gModel_aSlots[0], 0x66, sizeof(ModelSlot));
    ModelService_Forget(A);
    EXPECT(!pass.open && gModel_aSlots[0].model_id == 0x6666);
    memset(&gModel_aSlots[0], 0, sizeof(ModelSlot));
}

/* The game's memory under the effects' modules goes back only while they are
 * what is there. */
static void own_modules(void)
{
    int stance, k;
    /* Not while a battle of the game's own has its modules there, or is reading them. */
    for (k = 0; k < 6; k++) {
        int one = ModelService_Load(A, 1, 0);
        ModelSlot *slot = &gModel_aSlots[k & 1];
        disc_commands[0] = 0;
        memset(MODULES_AT, 0x55, MODULE_SPAN);
        memset(slot, 0, sizeof(*slot));
        slot->load_step = k < 2 ? 0xFF : k < 4 ? 0 : 0xFF;
        slot->is_active = k < 2;
        slot->primary_module_data_address = MODULE_AREA;
        if (k == 0) { /* seen through a pass, which has slot 0 lent */
            new_frame();
            EXPECT(ModelService_Begin(A, MODEL_VIEW_SCREEN, 1));
            memset(slot, 0, sizeof(*slot));
        }
        EXPECT(ModelService_Effect(A, one, 0, 0, 0) == (k >= 4) && (MODULES_AT[0] == 0x55) == (k < 4));
        ModelService_FreeOwner(A);
        memset(slot, 0, sizeof(*slot));
    }
    for (stance = 0; stance < 2; stance++) {
        int one = ModelService_Load(A, 1, stance);
        disc_commands[0] = disc_commands[1] = 0;
        EXPECT(ModelService_Effect(A, one, 0, 0, 0));
        /* The record's, whatever the setup wrote in the arena (card 396). */
        EXPECT(MODULES_AT[0] == (u8)(1000 + 220) && MODULES_AT[0xFFF] == (u8)(1000 + 221));
        EXPECT(MODULES_AT[0x1000] == (u8)(1000 + (stance ? 200 : 180)) && MODULES_AT[0x5FFF] == (u8)(1000 + (stance ? 209 : 189)));
        ModelService_FreeOwner(A);
    }
}

/* What its module made of the field's light goes back when it is cut short, and only then. */
static void the_light(void)
{
    ModelPose pose;
    s32 *light = gModel_aSlots[2].ambient_rgb_scale;
    int one = ModelService_Load(A, 1, 0), k;
    ModelService_Pose(&pose);
    gModel_aSlots[2].is_active = 1;
    for (k = 0; k < 8; k++) {
        new_frame();
        light[0] = 2048;
        disc_commands[0] = 0;
        EXPECT(ModelService_Effect(A, one, 0, 0, 0));
        control_answer = 4;
        dark = 100;
        ModelService_Draw(A, one, &pose, NULL);
        if (k == 6) light[0] = 900; /* the game's own, between two of the module's */
        dark = 50;
        if (k == 1) control_answer = EFFECT_OVER;
        ModelService_Draw(A, one, &pose, NULL);
        EXPECT(light[0] == 50);
        dark = 0;
        if (k == 2) light[0] = 777; /* the game's own, since */
        if (k == 3) ModelService_Effect(A, one, 0, 0, 0);
        else if (k == 4) ModelService_Forget(A);
        else if (k == 5) Mods_ModelsForget();
        else if (k == 7) {
            /* Saved now, and loaded in a game that has none of it. */
            kept = state_loading = 0;
            ModelService_State(NULL);
            EXPECT(kept);
            ModelService_EffectEnd(A);
            light[0] = 50;
            Mods_ModelsForget = NULL;
            state_loading = 1;
            ModelService_State(NULL);
            EXPECT(Mods_ModelsForget != NULL && light[0] == 50);
            Mods_ModelsForget();
            one = ModelService_Load(A, 1, 0);
            EXPECT(light[0] == 2048);
            /* A state without, loaded as this game has made one: this light is its own. */
            dark = 50;
            EXPECT(ModelService_Effect(A, one, 0, 0, 0) && ModelService_Draw(A, one, &pose, NULL) && light[0] == 50);
            state_loading = 0;
            ModelService_State(NULL);
            EXPECT(darkened.on);
            state_loading = 1;
            kept = 0;
            ModelService_State(NULL);
            Mods_ModelsForget();
            one = ModelService_Load(A, 1, 0);
            state_loading = 0;
        }
        else ModelService_EffectEnd(A);
        EXPECT(light[0] == (k == 0 || k == 3 ? 2048 : k == 2 ? 777 : k == 6 ? 900 : 50));
        if (k == 4 || k == 5) one = ModelService_Load(A, 1, 0);
        ModelService_EffectEnd(A);
    }
    control_answer = EFFECT_SETUP;
    gModel_aSlots[2].is_active = 0;
}

static void anothers_modules(void)
{
    ModelPose pose;
    ModelEffect state;
    int one = ModelService_Load(A, 1, 0), k;

    ModelService_Pose(&pose);
    new_frame();
    disc_commands[0] = 0;
    /* The module's own words count as ours. */
    memset(MODULES_AT, 0x77, MODULE_SPAN);
    scribble = 1;
    EXPECT(ModelService_Effect(A, one, 0, 0, 0) && ModelService_Draw(A, one, &pose, NULL));
    ModelService_EffectEnd(A);
    EXPECT(MODULES_AT[0] == 0x77 && MODULES_AT[0x100] == 0x77);
    scribble = 0;
    /* The game has loaded a battle's: not written over, and not run. */
    for (k = 0; k < 2; k++) {
        EXPECT(ModelService_Effect(A, one, 0, 0, 0));
        memset(MODULES_AT, 0x99, MODULE_SPAN);
        controls = 0;
        if (k) {
            EXPECT(ModelService_Draw(A, one, &pose, NULL) && !controls && !ModelService_EffectState(A, one, &state) && !state.on);
        } else {
            ModelService_EffectEnd(A);
        }
        EXPECT(MODULES_AT[0] == 0x99 && MODULES_AT[MODULE_SPAN - 1] == 0x99 && !effect.model);
    }
    ModelService_FreeOwner(A);
}

/* The same drawings with the polygons made and with the GPU drawing them: whatever anyone but the renderer sees of
 * them is the same, and what the polygons would have been is there for the marker. */
static void by_the_gpu(void)
{
    ModelPose pose;
    int kind;
    for (kind = 0; kind < 9; kind++) {
        ModelBounds drawn[2] = {{0}};
        ModelSaved saved[2];
        u32 cursor[2], *packets[2][16];
        int entries[2][16], count[2], sorted[2], one, i;
        const int attacks = kind >= 5;
        for (i = 0; i < 2; i++) {
            gpu = i;
            forgotten = written = 0;
            one = ModelService_Load(A, 1, 0);
            EXPECT(forgotten == 1 && written == 1 << 1);
            ModelService_Pose(&pose);
            pose.x = 10 + kind;
            pose.scale = 2048 + 512 * kind;
            pose.leave_out = kind & 1;
            pose.fade = kind == 2 ? 77 : 0;
            pose.blend = kind == 3 ? MODEL_BLEND_HALF : 0;
            pose.depth = kind == 4 ? 60 : MODEL_OWN_DEPTH;
            disc_commands[0] = 0;
            if (attacks) EXPECT(ModelService_Effect(A, one, 0, 0, 0));
            effect_packets = attacks ? kind - 4 : 0;
            new_frame();
            Memories_ModPacketsFrame();
            if (kind >= 7) gGraphics_pPacketWorkCursor = (u32)(uintptr_t)BUFFER_END - (kind == 7 ? 7000 : 3000); /* the area; left out */
            if (kind == 8) pose.leave_out = 1;
            memset(&posed, 0, sizeof(posed));
            sorted[i] = ModelService_Draw(A, one, &pose, &drawn[i]);
            cursor[i] = gGraphics_pPacketWorkCursor;
            count[i] = listed(packets[i], entries[i], 16);
            EXPECT(ModelService_Save(A, one, &saved[i]));
            if (i && sorted[i]) {
                const u32 *effects = (const u32 *)(uintptr_t)(posed.at + (u32)posed.bytes);
                EXPECT(posed.linked == 1 && posed.bank == 1 && posed.fade == pose.fade && posed.solid == (kind == 3) && posed.verify == (attacks ? GPU_MODEL_WRITTEN : GPU_MODEL_AS_TAKEN));
                EXPECT(count[1] == 1 + effect_packets && count[0] == 2 + effect_packets);
                EXPECT(!effect_packets || effects[5] >> 16 == (0x15u | SOFT_GPU_BANK_TPAGE(1))); /* the effects' bank */
            }
            effect_packets = 0;
            ModelService_EffectEnd(A);
            if (i && kind == 5) { /* what its module may have left is looked at for as long as it is loaded, the target's too */
                int other = ModelService_Load(A, 2, 0);
                new_frame();
                ModelService_Draw(A, one, &pose, NULL);
                EXPECT(posed.verify == GPU_MODEL_WAS_WRITTEN);
                ModelService_Draw(A, other, &pose, NULL);
                EXPECT(posed.verify == GPU_MODEL_AS_TAKEN);
                EXPECT(ModelService_Effect(A, one, other, 0, 0));
                ModelService_Draw(A, other, &pose, NULL);
                EXPECT(posed.verify == GPU_MODEL_WRITTEN);
                ModelService_EffectEnd(A);
                ModelService_Draw(A, other, &pose, NULL);
                EXPECT(posed.verify == GPU_MODEL_WAS_WRITTEN);
                other = ModelService_Load(A, 3, 0);
                ModelService_Draw(A, other, &pose, NULL);
                EXPECT(posed.verify == GPU_MODEL_AS_TAKEN);
            }
            ModelService_FreeOwner(A);
        }
        EXPECT(sorted[0] == sorted[1] && sorted[0] == (kind != 8) && cursor[0] == cursor[1]);
        EXPECT(!memcmp(&drawn[0], &drawn[1], sizeof(drawn[0])) && !memcmp(&saved[0], &saved[1], sizeof(saved[0])));
        EXPECT((drawn[0].bottom == 0) == (kind == 8) && entries[0][0] == entries[1][0]);
    }
    gpu = 0;
}

/* A mod's own scene: when it may be drawn, what of the game goes with it, and the markers once, after everyone. */
static void own_scenes(void)
{
    static GsOT field, face;
    static u32 field_tags[64], face_tags[64];
    ScenePose pose;
    u32 cursor;
    int i;
    field.length = face.length = 6;
    field.org = (GsOT_TAG *)field_tags, face.org = (GsOT_TAG *)face_tags;
    new_frame();
    gGraphics_apOrderingTables[3] = &field;
    gGraphics_apOrderingTables[1] = &face;
    memset(&asked, 0, sizeof(asked));
    memset(&gModel_aSlots[2], 0, sizeof(gModel_aSlots[2]));
    ModelService_ScenePose(&pose);
    EXPECT(pose.scale == MODEL_ONE && pose.light == 1 && pose.sky == -1 && !pose.over);
    EXPECT(!ModelService_DrawScene(A, 81, &pose) && !asked.placed); /* there is no field */
    gMain_apFrameServiceCallbacks[3] = Duel_DrawFieldCards;
    EXPECT(!ModelService_DrawScene(A, 81, &pose) && !asked.placed);
    gModel_aSlots[2].is_active = 1;
    gModel_aSlots[2].ambient_rgb_scale[0] = 0x800;
    gModel_aSlots[2].ambient_rgb_scale[1] = -0x1000;
    gModel_aSlots[2].ambient_rgb_scale[2] = -0x400;
    EXPECT(!ModelService_DrawScene(A, 81, NULL) && !ModelService_DrawScene(A, 80, &pose));
    cursor = gGraphics_pPacketWorkCursor;
    Mods_ModelsFrame();
    EXPECT(!asked.finished && gGraphics_pPacketWorkCursor == cursor); /* nothing was drawn */
    EXPECT(ModelService_DrawScene(A, 81, &pose) && !pass.open && asked.frame == 77 && !asked.appearing);
    EXPECT(asked.light[0] == 256 && asked.light[1] == 0 && asked.light[2] == 128 && asked.tag == (u32)(uintptr_t)&scene_tags[(1 << 14) - 1]);
    pose.depth = 5;
    pose.table = MODEL_TABLE_FACE;
    EXPECT(ModelService_DrawScene(A, 81, &pose) && asked.tag == (u32)(uintptr_t)&face_tags[5]);
    pose.depth = 5000;
    EXPECT(ModelService_DrawScene(A, 81, &pose) && asked.tag == (u32)(uintptr_t)&face_tags[63]);
    pose.behind = 1; /* a backdrop has one place */
    EXPECT(ModelService_DrawScene(A, 81, &pose) && asked.tag == (u32)(uintptr_t)&scene_tags[(1 << 14) - 1]);
    pose.behind = 0;
    pose.table = 9;
    EXPECT(!ModelService_DrawScene(A, 81, &pose));
    ModelService_ScenePose(&pose);
    gModel_dwFogDrawFlags = 2, gSortedEntry_nSortedCount = 100, gSortedEntry_nCount = 20;
    EXPECT(ModelService_DrawScene(A, 81, &pose) && asked.appearing == 204);
    gSortedEntry_nCount = 200;
    EXPECT(ModelService_DrawScene(A, 81, &pose) && !asked.appearing);
    gModel_dwFogDrawFlags = 1;
    EXPECT(ModelService_DrawScene(A, 81, &pose) && asked.appearing == 255);
    pose.view = MODEL_VIEW_SCREEN; /* in front of the 3D scene, and in its own light */
    EXPECT(ModelService_DrawScene(A, 81, &pose) && !asked.appearing && asked.light[1] == 256 && asked.tag == (u32)(uintptr_t)scene_tags);
    gModel_dwFogDrawFlags = 0;
    gModel_aSlots[2].is_active = 0;
    pose.view = MODEL_VIEW_FIELD;
    pose.over = 1;
    EXPECT(ModelService_DrawScene(A, 81, &pose) && asked.light[1] == 256); /* over what is there, any time */
    for (i = 0; i < 2; i++) Mods_ModelsFrame();
    EXPECT(asked.finished == 1 && asked.cursor == cursor && gGraphics_pPacketWorkCursor == cursor + 48 && asked.room == packet_room() + 48);
    EXPECT(asked.field == (u32)(uintptr_t)&field_tags[63] && asked.face == (u32)(uintptr_t)&face_tags[63] && asked.scene == (u32)(uintptr_t)scene_tags && asked.count == 1 << 14);
    /* A state leaves it, its owner's end does not. */
    ModelService_Forget(A);
    Mods_ModelsForget();
    EXPECT(!asked.owners);
    ModelService_FreeOwner(A);
    EXPECT(asked.owners == 1 << A && ModelService_Free(A, 81));
    gMain_apFrameServiceCallbacks[3] = NULL;
    gGraphics_apOrderingTables[1] = gGraphics_apOrderingTables[3] = NULL;
}

/* The body of a model with a skin: between the markers, and an attack's effects after them, over the skin. */
static void skinned(void)
{
    ModelPose pose;
    ModelBounds with, without;
    ModelEffect state;
    u32 *packets[16], before;
    int entries[16], one, two, count, i;
    memset(&skin, 0, sizeof(skin));
    new_frame();
    ModelService_Pose(&pose);
    pose.fade = 51;
    two = ModelService_Load(A, CARDS_MODEL_MOD_FIRST + 1, 0);
    EXPECT(two && !skin.wanted && ModelService_Draw(A, two, &pose, &without) && !skin.wraps);
    count = listed(packets, entries, 16);
    ModelService_FreeOwner(A);
    skin.on = 1;
    new_frame();
    one = ModelService_Load(A, CARDS_MODEL_MOD_FIRST + 1, 0);
    EXPECT(one == two && skin.wanted == 1 && ModelService_Draw(A, one, &pose, &with) && skin.wraps == 1 && skin.placed == 1);
    EXPECT(!memcmp(&with, &without, sizeof(with))); /* the game's side is told nothing of it */
    EXPECT(skin.body.model == 0 && skin.body.who == 2 + (int)(model_of(A, one) - models) && skin.body.fade == 160);
    EXPECT(listed(packets, entries, 16) == count + 2 && packets[0] == packets[count + 1] - 4 && !packets[0][1] && !packets[count + 1][1]);
    for (i = 1; i <= count; i++) EXPECT(packets[i][1] && entries[i] == entries[0]);
    /* Another model of the disc's in the same frame has none. */
    two = ModelService_Load(A, 2, 0);
    EXPECT(ModelService_Draw(A, two, &pose, NULL) && skin.wraps == 1);

    disc_commands[0] = 0;
    memset(MODULES_AT, 0x77, MODULE_SPAN);
    EXPECT(ModelService_Effect(A, one, 0, 5, 6));
    control_answer = 0;
    effect_packets = 2;
    ModelService_Draw(A, one, &pose, NULL);
    new_frame();
    before = gGraphics_pPacketWorkCursor;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && gGraphics_pPacketWorkCursor > before);
    EXPECT(listed(packets, entries, 16) == count + 4 && packets[0] == packets[count + 1] - 4);
    EXPECT(packets[count + 2][0] >> 24 == 7 && packets[count + 3][0] >> 24 == 7);
    /* A body that draws nothing leaves no marker, and its effects are there. */
    i = copies;
    copies = 0;
    new_frame();
    skin.wraps = 0;
    EXPECT(ModelService_Draw(A, one, &pose, NULL) && !skin.wraps && listed(packets, entries, 16) == 2);
    copies = i;
    effect_packets = 0;
    ModelService_EffectState(A, one, &state);
    ModelService_FreeOwner(A);
    skin.on = 0;
}

int main(void)
{
    int flags = MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, all = PROT_READ | PROT_WRITE;
    if (mmap(PACKETS, 0x60000, all, flags, -1, 0) != PACKETS || mmap(MODULES_AT, 0x6000, all, flags, -1, 0) != MODULES_AT) {
        puts("model_service_test: no room at the console's RAM: skipped");
        return 77;
    }
    gViewState_Current.projection = 300;
    EXPECT(!ModelService_Begin(A, MODEL_VIEW_FIELD, 1)); /* before the first frame */
    new_frame();
    gViewState_Current.projection = 0; /* before the field's camera: its fog divides by this */
    EXPECT(!ModelService_Begin(A, MODEL_VIEW_FIELD, 1) && ModelService_Begin(A, MODEL_VIEW_SCREEN, 1));
    ModelService_End(A);
    gViewState_Current.projection = 300;
    /* The first frame of a game that starts over is written where the service sorts. */
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS + 64;
    EXPECT(!ModelService_Begin(A, MODEL_VIEW_FIELD, 1));
    { /* What sorts nothing answers there, as in the game's own frame; the rest does not touch it. */
        int one = ModelService_Load(A, 1, 0), sx;
        ModelBody body;
        ModelPlace part;
        ModelPose pose;
        ModelBounds bounds;
        ModelService_Pose(&pose);
        memset(PACKETS, 0x3C, GRAPHICS_PACKET_BUFFER_SIZE);
        EXPECT(ModelService_Body(A, one, 0, &body) && ModelService_Parts(A, one, &pose, &part, 1) &&
               ModelService_Project(A, MODEL_VIEW_FIELD, 5, 0, 9, &sx, NULL, NULL) && sx == 165);
        EXPECT(!ModelService_Bounds(A, one, &pose, &bounds) && !ModelService_Draw(A, one, &pose, NULL));
        EXPECT(PACKETS[0] == 0x3C && !memcmp(PACKETS, PACKETS + 1, GRAPHICS_PACKET_BUFFER_SIZE - 1));
        for (sx = 0x30000 + 600; sx < 0x40000 && !models[0].arena[sx]; sx++) {}
        EXPECT(sx == 0x40000);
        memset(models[0].arena, 0x7E, ARENA_SIZE);
        ModelService_Free(A, one);
        ModelService_Load(A, 1, 0);
        for (sx = 0x30000 + 600; sx < 0x40000 && !models[0].arena[sx]; sx++) {}
        EXPECT(sx == 0x40000); /* nothing of the last one's */
        ModelService_FreeOwner(A);
    }
    active = 1;
    EXPECT(ModelService_Begin(A, MODEL_VIEW_FIELD, 1));
    ModelService_End(A);
    gGraphics_pPacketWorkCursor += GRAPHICS_PACKET_BUFFER_SIZE;
    EXPECT(!ModelService_Begin(A, MODEL_VIEW_FIELD, 1));
    active = 0;
    refused_place();
    loading();
    ownership();
    drawing();
    pictures_drawn();
    moving();
    drawn_again();
    effects();
    room_for_it();
    another_game();
    left_open();
    own_modules();
    the_light();
    anothers_modules();
    by_the_gpu();
    own_scenes();
    skinned();
    EXPECT(!unmatched);
    if (failures) {
        return 1;
    }
    puts("model_service_test: ok");
    return 0;
}
