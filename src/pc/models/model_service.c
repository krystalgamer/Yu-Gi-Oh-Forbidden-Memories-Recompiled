/* The battle's models drawn for mods: model_service.h.
 *
 * The console could not do this: one monster's MODEL.MRG record is a quarter
 * of its RAM and a quarter of its VRAM. The port has neither limit, so each
 * model gets a private arena (mapped outside guest RAM, at a negative address
 * so the pointer-sign idioms in the model code still hold) and a private
 * texture bank in the software GPU (src/pc/render/soft_gpu.h), which is
 * VRAM-shaped memory a primitive selects with bits the hardware leaves unused
 * in its texture-page word.
 *
 * Everything the game owns is borrowed and returned: model slot 0 (the duel
 * field itself only uses slot 2, the arena), the packet work base and, while
 * a model is being loaded, the loader's staging buffer and the model area of
 * VRAM.
 *
 * How a model is loaded, all of it synchronous and beside the game's
 * streaming (Memories_DiscReadSectors), so the game's own transfers are not
 * disturbed:
 *
 * - `Model_LoadMonsterMerge`'s id arithmetic picks the MODEL.MRG record;
 * - the record's seventeen phases are what `Model_LoadMonsterMergeStage`
 *   programs, so its copies are replayed here against this model's arena
 *   instead of the two fixed duel arenas. The phases that a slot flagged
 *   `0x80` skips (the sequence bank and the 50-sector block) are skipped here
 *   too;
 * - the phases that upload to VRAM upload for real, because the palette phase
 *   of the setup below reads them back through the GPU. The game's pixels are
 *   put back afterwards and the model's block is kept in its bank;
 * - `Model_AdvanceSlotLoad` then runs the same eleven setup phases the game
 *   runs, including `Model_InitSlot`'s parse of the HMD data in the arena.
 *   With the three command words at -1 (which the `0x80` flag leaves behind)
 *   no per-monster control module is ever called, so none is loaded.
 *
 * Drawing is `Model_DrawSlot` and `Model_UpdateSlotAnimation`, the pair the
 * Library's card model view already drives, with the slot placed by
 * `Model_SetSlotRootTransform`. All of it came from mods/3d-monsters as it
 * was, calls and their order included. */
#include "model_service.h"
#include "model_handles.h"
#include "types.h"
#include "psyq/libgte.h"
#include "psyq/libgpu.h"
#include "psyq/libgs.h"
#include "psyq/libhmd.h"
#include "ygo_types.h"
#include "game/model.h"
#include "game/ordering_tables.h"
#include "game/view_state_orbit.h"
#include "game/main.h"
#include "game/main_services.h"
#include "game/duel_scene.h"
#include "game/sorted_entry_render.h"
#include "game/graphics_frame_buffer.h"
#define MODEL_SLOT_SETUP_EXPLICIT_TRANSFER_ARGS
#include "game/model_slot_setup.h"
#include "game/model_scene_runtime.h"
#include "game/model_slot_control.h"
#include "game/model_slot_support.h"
#include "game/model_slot_getters.h"
#include "game/file_transfer.h"
#include "game/file_package_staging.h"
#include "game/shared_work_base.h"
#include "game/high_memory_addresses.h"
#include "game/model_camera_effects.h"
#include "pc/cards/battle_models.h"
#include "pc/cards/cards.h"
#include "pc/compat/gte.h"
#include "pc/compat/mman.h"
#include "pc/compat/pgxp.h"
#include "pc/debug/log.h"
#include "pc/guest/state.h"
#include "pc/memory.h" /* the mods' packet area */
#include "pc/mods/mods.h"
#include "pc/models/model_check.h"
#include "pc/models/skins.h"
#include "pc/platform/platform.h"
#include "pc/render/gpu_model.h"
#include "pc/render/gpu_scene.h"
#include "pc/render/packets.h"
#include "pc/render/soft_gpu.h"
#include "pc/render/texture_dump.h"
#include "pc/sdk/disc.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef MEMORIES_TRANSLATED
#include "pc/guest/translated_runtime.h"
#endif

extern u32 gGraphics_pPacketWorkCursor;                    /* GsSetWorkBase */
extern MATRIX GsWSMATRIX_ORG, gGraphics_LightSourceMatrix; /* GsLIGHTWSMATRIX, GsWSMATRIX */

#define say(...) LOG(LOG_MODS, "models: " __VA_ARGS__)

/* One model's private RAM. 96 sectors of model data, then what its setup
 * builds behind them, and the two data words Model_InitSlot stores in the
 * slot. The control modules, which the duel's arenas have right behind the
 * model data, are read from the record when they are to run
 * (ModelService_Effect): the setup of card 396 writes over their start. Mapped where a guest pointer is negative, as PS1 code
 * expects of a real address; the bigger battle models' arenas start at
 * 0x90A00000 (mods.c). */
#define ARENA_DATA_A 0x36000u
#define ARENA_DATA_B 0x37000u
#define ARENA_SIZE 0x40000u
#ifndef ARENA_BASE /* a test's own */
#define ARENA_BASE 0x90000000u
#endif

/* The model area of VRAM for slot 0: the texture block below the two display
 * buffers, and the palette rows beside them. The record also puts one
 * 256-pixel row aside at (0x200, 0xF2). */
#define BLOCK_X 0
#define BLOCK_Y 0xF0
#define BLOCK_W 0x100
#define BLOCK_H (0x200 - 0xF0)
#define ROW_X 0x200
#define ROW_Y 0xF2
#define ROW_W 0x100

/* What else a model's bank holds: two pictures' places above the block
 * (ModelService_Picture), at x 0 and 0x100, their colors in the row under
 * them; the attack's effect sheet from x 0x380 (ModelService_Effect); and
 * its palettes once more, every color marked to blend, below 0x1F0 from
 * x 0x200 (solid_palettes). */
#define PICTURE_W 0x100   /* texels, half as many words */
#define PICTURE_H 0xE0
#define PALETTES_Y 0xF0
#define PALETTES_H 0x10
#define SOLID_X 0x200
#define SOLID_DOWN 0x100

#define SECTOR 2048
#define MODEL_DATA_SECTORS 96 /* of a record: its first stage */
#define RECORD_SECTORS MODEL_MRG_SECTOR_COUNT
#define META_SECTOR 275     /* the record's last sector: sounds, then the */
#define META_COMMANDS 0x110 /* command words, the stance variants' and the primary's */

#define FIRST_PICTURE 33
#define ROW_STOPPED 0x23    /* playback_state of a row that has stopped */
#define SPEED_LARGEST 255

typedef struct {
    int id;          /* one-based; 0 when it holds none */
    int stance;      /* ModelService_Load's star, 0 or 1: the game's guardian_star_selection */
    u8 *arena;
    ModelSlot slot;
    int speed;       /* the slot's own playback_speed */
    unsigned moved;  /* the pass its animation last moved on in */
    int fought;      /* its records may not be as they were loaded: an attack's module had them (ModelService_Effect) */
    int drawn;       /* how many times since it last moved: `still` and `sequences` are how it was before */
    GsCOORDUNIT still[MODEL_SLOT_UNIT_COUNT];
    ModelSlotPart sequences[MODEL_SLOT_PART_COUNT];
    int shown_row, shown; /* the row and place its parts are posed at, row 0 for none */
    u32 packets;     /* the most its packets have taken in one sort */
    u32 most;        /* and could take: all its polygons */
} Model;

static Model models[MODEL_SERVICE_MODELS];
static struct {
    int w, h;
} pictures[MODEL_SERVICE_PICTURES];
static ModelHandles model_handles = {1, MODEL_SERVICE_MODELS, MODEL_SERVICE_MODELS_EACH, {0}};
static ModelHandles picture_handles = {FIRST_PICTURE, MODEL_SERVICE_PICTURES, MODEL_SERVICE_PICTURES_EACH, {0}};

/* The pass under way. */
static struct {
    int open, owner, view, restore;
    int calls;               /* its owner's callbacks under way when it began */
} pass;
static unsigned passes; /* begun so far */

static int mrg_start = -2;

/* The bank of entry `entry`: 1 to 12, then 19 to 30 (soft_gpu.h says who has
 * the others). */
static int bank_of(int entry)
{
    return entry < 12 ? entry + 1 : entry + 7;
}

static Model *model_of(int owner, int handle)
{
    int entry = ModelHandles_Entry(&model_handles, owner, handle);
    return entry >= 0 && models[entry].id ? &models[entry] : NULL;
}

int ModelService_Owner(const char *mod_id)
{
    int i;
    for (i = 0; mod_id && i < Mods_Count(); i++) {
        if (!strcmp(Mods_Id(i), mod_id)) {
            return i;
        }
    }
    return -1;
}

/* What the port calls (mods.h): a save state was loaded, and a mod's callback
 * has returned. Set once anything is asked for, so the mod system alone (its
 * tests) needs no service. */
static void state_loaded(void);
static void callback_returned(int owner);
static void frame_drawn(void);

static void attend(void)
{
    Mods_ModelsFrame = frame_drawn;
    Mods_ModelsForget = state_loaded;
    Mods_ModelsReturned = callback_returned;
}

static u64 now_us(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (u64)now.tv_sec * 1000000u + (u64)now.tv_nsec / 1000u;
}

/* --- loading ------------------------------------------------------------ */

/* The first sector of a model's record, or -1; `own` says it is one of a
 * mod's, read from its own file (pc/cards/cards.h). One of the disc is in
 * MODEL.MRG by Model_LoadMonsterMerge's own arithmetic: the three id ranges
 * with no record are rejected and every id above one is biased down. */
static int record_sector(int model, int *own)
{
    *own = 0;
    if (model >= CARDS_MODEL_MOD_FIRST) {
        /* One bigger than a record, or whose file is gone or changed, has
           none: its base stands in, as it fights in the battle. */
        int sector = Cards_ModelSector(model);
        if (sector < 0) {
            return record_sector(Cards_ModelStatsIndex(model), own);
        }
        *own = 1;
        return sector;
    }
    if (model < 0 || model >= MODEL_MRG_ID_END ||
        (model >= MODEL_MRG_FIRST_GAP_START && model < MODEL_MRG_FIRST_GAP_END) ||
        (model >= MODEL_MRG_SECOND_GAP_START && model < MODEL_MRG_SECOND_GAP_END) ||
        model == MODEL_MRG_SINGLE_GAP_ID) {
        return -1;
    }
    if (model >= MODEL_MRG_LAST_ID) {
        model--;
    }
    if (model >= MODEL_MRG_SECOND_GAP_END) {
        model -= MODEL_MRG_GAP_SIZE;
    }
    if (model >= MODEL_MRG_FIRST_GAP_END) {
        model -= MODEL_MRG_GAP_SIZE;
    }
    if (mrg_start == -2) {
        mrg_start = Memories_DiscFileStart("\\DATA\\MODEL.MRG;1");
        say("MODEL.MRG starts at sector %d", mrg_start);
    }
    return mrg_start < 0 ? -1 : mrg_start + model * RECORD_SECTORS;
}

static int read_record(int id, int first, int sectors, void *out)
{
    int own, start = record_sector(id - 1, &own);
    if (start < 0) {
        return 0;
    }
    return own ? Mods_ModelRead(start + first, sectors, out) : Memories_DiscReadSectors(start + first, sectors, out);
}

static u16 scratch_pixels[BLOCK_W * BLOCK_H];
static u16 saved_block[BLOCK_W * BLOCK_H], saved_row[ROW_W];
/* and where on the disc they came from, which a texture pack goes by: in a
 * fight the attack card's art is among them */
static u32 saved_block_tags[BLOCK_W * BLOCK_H], saved_row_tags[ROW_W];

static void bank_put(u16 *bank, int x, int y, int w, int h, const u16 *pixels)
{
    int row;
    for (row = 0; row < h; row++) {
        memcpy(bank + (size_t)(y + row) * SOFT_GPU_WIDTH + x, pixels + (size_t)row * w, (size_t)w * 2);
    }
}

static void load_rect(int x, int y, int w, int h, const void *pixels)
{
    RECT rect;
    rect.x = (short)x;
    rect.y = (short)y;
    rect.w = (short)w;
    rect.h = (short)h;
    LoadImage(&rect, (u32 *)pixels);
}

static void store_rect(int x, int y, int w, int h, void *pixels)
{
    RECT rect;
    rect.x = (short)x;
    rect.y = (short)y;
    rect.w = (short)w;
    rect.h = (short)h;
    StoreImage(&rect, (u32 *)pixels);
}

/* The record's image phases: one 64x16 block a sector, filling the texture
 * band from the top and stepping a column to the right at its end. This is
 * the file-transfer runtime's phase-2 advance with the x-advance bit clear,
 * which is how the MODEL phases program it. */
static const u8 *upload_blocks(const u8 *at, int sectors, int x)
{
    int y = 0x100, i;
    for (i = 0; i < sectors; i++, at += SECTOR) {
        load_rect(x, y, 0x40, 0x10, at);
        y += 0x10;
        if ((y & 0xFF) == 0) {
            y = (y ^ 0x100) & 0x100;
            x += 0x40;
        }
    }
    return at;
}

/* Replay Model_LoadMonsterMergeStage's seventeen phases for slot 0 into this
 * model's arena. `position` is the record's alternate selector, the Guardian
 * Star, which chooses between the two variants. */
static void run_record(Model *model, const u8 *at, int position)
{
    FileTransferDescriptor descriptor;
    u8 *arena = model->arena;

    memcpy(arena, at, 96 * SECTOR);                       /* 0: model data */
    memset(arena + 96 * SECTOR, 0, ARENA_SIZE - 96 * SECTOR); /* nothing of the last one's behind it */
    at += 96 * SECTOR;
    at = upload_blocks(at, 48, 0);                        /* 1: textures */
    memcpy(gFile_abPackageStagingBuffer, at, 2 * SECTOR); /* 2: palette stage */
    at += 2 * SECTOR;
    load_rect(0, 0xF8, 0x100, 8, gFile_abPackageStagingBuffer); /* 3: palettes */
    memcpy(gModel_abTexturePaletteStaging, at, SECTOR);
    at += SECTOR;
    if (position == 0) {                                  /* 4: stance 0 */
        load_rect(ROW_X, ROW_Y, ROW_W, 1, gModel_abTexturePaletteStaging);
        at = upload_blocks(at, 16, 0xC0);
    } else {
        at += 16 * SECTOR;
    }
    memcpy(gFile_abPackageStagingBuffer, at, SECTOR);     /* 5 */
    at += SECTOR;
    if (position == 1) {                                  /* 6: stance 1 */
        load_rect(ROW_X, ROW_Y, ROW_W, 1, gFile_abPackageStagingBuffer);
        at = upload_blocks(at, 16, 0xC0);
    } else {
        at += 16 * SECTOR;
    }
    at += 10 * SECTOR;                                    /* 7: stance-0 module */
    at += 10 * SECTOR;                                    /* 8: the other slot */
    at += 10 * SECTOR;                                    /* 9: stance-1 module */
    at += 10 * SECTOR;                                    /* 10 */
    at += 2 * SECTOR;                                     /* 11: primary module */
    at += 2 * SECTOR;                                     /* 12 */
    at += SECTOR;                                         /* 13: sequence bank */
    at += 50 * SECTOR;                                    /* 14: voices */
    memcpy(gFile_abPackageStagingBuffer, at, SECTOR);     /* 15: metadata */

    memset(&descriptor, 0, sizeof(descriptor));
    descriptor.position = (u32)position;
    descriptor.callback_data = NULL;                      /* slot 0 */
    Model_LoadMonsterMergeStage(&descriptor, 16);         /* 16: into the slot */
}

/* The model runtime's own setup phases, which end with the slot ready. */
static int run_setup(void)
{
    int guard;
    for (guard = 0; guard < 64; guard++) {
        if (Model_GetSlotReadiness(0) == 1) {
            return 1;
        }
        Model_AdvanceSlotLoad(0);
    }
    return 0;
}

/* Take the block of VRAM the record filled into this model's bank, so that
 * every model keeps its textures at once. Their coordinates are the ones the
 * model's primitives already carry: a bank is VRAM-shaped. */
static void keep_textures(Model *model)
{
    u16 *bank = SoftGpu_Bank(bank_of((int)(model - models)));
    if (!bank) {
        return;
    }
    store_rect(BLOCK_X, BLOCK_Y, BLOCK_W, BLOCK_H, scratch_pixels);
    bank_put(bank, BLOCK_X, BLOCK_Y, BLOCK_W, BLOCK_H, scratch_pixels);
    store_rect(ROW_X, ROW_Y, ROW_W, 1, scratch_pixels);
    bank_put(bank, ROW_X, ROW_Y, ROW_W, 1, scratch_pixels);
    SoftGpu_BankWritten(bank_of((int)(model - models)));
}

/* Put the game's staging buffer and its pixels back. */
static void give_back(const u8 *staging, size_t length)
{
    memcpy(gFile_abPackageStagingBuffer, staging, length);
    load_rect(BLOCK_X, BLOCK_Y, BLOCK_W, BLOCK_H, saved_block);
    load_rect(ROW_X, ROW_Y, ROW_W, 1, saved_row);
    TextureDump_TagsReturn(BLOCK_X, BLOCK_Y, BLOCK_W, BLOCK_H, saved_block_tags);
    TextureDump_TagsReturn(ROW_X, ROW_Y, ROW_W, 1, saved_row_tags);
}

/* `record` is read whole. The model works in the game's slot 0, which the
 * caller puts back. */
static int build(Model *model, const u8 *record, int id, int position)
{
    ModelSlot *slot = &gModel_aSlots[0];
    static u8 staging[0x2000]; /* the loader's own scratch, put back after */
    static u8 waiting[SECTOR]; /* and the palettes that a load of the game's may have waiting */
    u8 *payload_base;
    int ready;

    /* The slot is reset exactly as Model_LoadMonsterMerge resets it, with the
     * flag that skips the sound bank and leaves the three control-module
     * command words at -1 so no module is ever called. */
    Model_InitSlot(0, 0, 0, 4);
    slot->model_id = (u16)(id - 1);
    slot->skip_sound_setup = 0x80;
    slot->attack_compare_override = 0;
    slot->defense_compare_override = 0;
    slot->guardian_star_selection = (u8)position;
    slot->defense_position = 0;
    slot->load_step = 0;

    /* The record's phases fill the loader's staging buffer and the model area
     * of VRAM, both of which belong to the game. Keep what is in them. */
    memcpy(staging, gFile_abPackageStagingBuffer, sizeof(staging));
    memcpy(waiting, gModel_abTexturePaletteStaging, sizeof(waiting));
    store_rect(BLOCK_X, BLOCK_Y, BLOCK_W, BLOCK_H, saved_block);
    store_rect(ROW_X, ROW_Y, ROW_W, 1, saved_row);
    TextureDump_TagsKeep(BLOCK_X, BLOCK_Y, BLOCK_W, BLOCK_H, saved_block_tags);
    TextureDump_TagsKeep(ROW_X, ROW_Y, ROW_W, 1, saved_row_tags);
    run_record(model, record, position);

    /* Model_AdvanceSlotLoad's first phase takes the payload from the slot-0
     * arena word; point it at this model's. The call is synchronous, so
     * nothing else can see the substitution. */
    payload_base = gRuntime_pSharedWorkBase;
    gRuntime_pSharedWorkBase = model->arena;
    ready = run_setup();
    gRuntime_pSharedWorkBase = payload_base;
    memcpy(gModel_abTexturePaletteStaging, waiting, sizeof(waiting));
    if (!ready) {
        give_back(staging, sizeof(staging));
        say("card %d: setup did not finish (phase %d)", id, slot->load_step);
        return 0;
    }

    slot->primary_module_data_address = (s32)(uintptr_t)(model->arena + ARENA_DATA_A); /* the arena is below 4 GB */
    slot->variant_module_data_address = (s32)(uintptr_t)(model->arena + ARENA_DATA_B);
    /* The quiet load leaves the slot's command words at -1, so no module
     * runs; ModelService_Effect takes the record's own. */
    model->slot = *slot;
    model->id = id;
    model->stance = position;
    model->speed = slot->playback_speed;
    model->packets = 0;
    model->most = (u32)BattleModels_LastCount();
    model->moved = 0;
    model->drawn = 0;
    model->shown_row = 0;
    keep_textures(model);
    give_back(staging, sizeof(staging));
    return 1;
}

static int fill(Model *model, int id, int position)
{
    static ModelSlot kept;
    u64 started = now_us();
    u8 *record = malloc(RECORD_SECTORS * SECTOR); /* for the call: no block of it is in a save state */
    int sectors, done = 0;

    if (!record) {
        return 0;
    }
    GpuModel_Forget((int)(model - models));
    model->fought = 0;
    sectors = read_record(id, 0, RECORD_SECTORS, record);
    if (sectors == RECORD_SECTORS) {
        kept = gModel_aSlots[0];
        done = build(model, record, id, position);
        gModel_aSlots[0] = kept;
    } else {
        say("card %d: read %d of %d sectors", id, sectors, RECORD_SECTORS);
    }
    free(record);
    if (done) {
        say("card %d stance %d loaded in %d us: %d units, %d parts, animation %d, %u bytes of polygons", id, position,
            (int)(now_us() - started), model->slot.hmd_unit_count, model->slot.animation_sequence_count,
            model->slot.current_animation_row, (unsigned)model->most);
    }
    return done;
}

/* The entry's own arena, for the life of the process. */
static int own_room(Model *model)
{
    if (!model->arena) {
        uintptr_t wanted = ARENA_BASE + (unsigned)(model - models) * ARENA_SIZE;
        void *got = Memories_MapFixed((void *)wanted, ARENA_SIZE, PROT_READ | PROT_WRITE,
                                      MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (got == MAP_FAILED) {
            say("no arena at %p", (void *)wanted);
            return 0;
        }
        model->arena = got;
    }
    return 1;
}

/* A mod's model with a skin (skins.h): its place among the mods', else -1. */
static int skin_of(const Model *model)
{
    const int place = model->id - 1 - CARDS_MODEL_MOD_FIRST;
    return place >= 0 && Skins_Has(place) ? place : -1;
}

/* skins.h: the body measured as its record has it, the mod's own or its base's of the disc, so that the skin is as large in every
 * place and after any state, whatever the body was doing as it was first seen. Nothing of the game is touched. */
void Skins_FitBody(int place)
{
    SkinRest rest;
    ModelRest found;
    size_t bytes = MODEL_DATA_SECTORS * SECTOR;
    unsigned char *data;
    if (Skins_Fitted(place)) return;
    memset(&found, 0, sizeof(found));
    if (!(data = Mods_ModelData(place, &bytes)) && (data = malloc(bytes)) != NULL &&
        read_record(place + CARDS_MODEL_MOD_FIRST + 1, 0, MODEL_DATA_SECTORS, data) != MODEL_DATA_SECTORS) {
        free(data);
        data = NULL;
    }
    if (!data || !ModelCheck_Rest(data, bytes, &found)) say("the body of the mods' model %d cannot be measured", place);
    free(data);
    memcpy(rest.low, found.low, sizeof(rest.low));
    memcpy(rest.high, found.high, sizeof(rest.high));
    memcpy(rest.middle, found.middle, sizeof(rest.middle));
    Skins_Fit(place, &rest);
}

void Skins_Ready(int place)
{
    Skins_FitBody(place);
    Skins_Want(place, gGraphics_dwSyncedFrameCount);
}

static int load(int owner, int id, int stance, int wanted)
{
    int own, handle, entry;
    attend();
    if (stance < 0 || stance > 1 || id <= 0 || record_sector(id - 1, &own) < 0) {
        return 0;
    }
    while ((handle = ModelHandles_Take(&model_handles, owner, wanted)) != 0) {
        entry = ModelHandles_Entry(&model_handles, owner, handle);
        if (own_room(&models[entry])) {
            if (fill(&models[entry], id, stance)) {
                if (skin_of(&models[entry]) >= 0) {
                    Skins_Ready(skin_of(&models[entry])); /* now, and not as it is first drawn */
                }
                return handle;
            }
            ModelHandles_Release(&model_handles, owner, handle);
            return 0;
        }
        /* The place is taken, as by a build of 3D Monsters from before this
         * service, which kept its models there itself: another entry. */
        ModelHandles_Refuse(&model_handles, entry);
    }
    return 0;
}

int ModelService_Load(int owner, int model, int star)
{
    return load(owner, model, star, 0);
}

static u16 *picture_place(int entry, int *bank, int *x)
{
    *bank = bank_of(entry / 2);
    *x = entry % 2 ? 0x100 : 0;
    return SoftGpu_Bank(*bank);
}

int ModelService_Picture(int owner, const uint8_t *texels, const uint16_t *colors, int w, int h)
{
    int handle, entry, bank, x, row, wide = (w + 1) & ~1;
    u16 *words;
    attend();
    if (!texels || !colors || w < 1 || h < 1 || w > PICTURE_W || h > PICTURE_H) {
        return 0;
    }
    handle = ModelHandles_Take(&picture_handles, owner, 0);
    if (!handle) {
        return 0;
    }
    entry = ModelHandles_Entry(&picture_handles, owner, handle);
    words = picture_place(entry, &bank, &x);
    if (!words) {
        say("no bank %d", bank);
        ModelHandles_Release(&picture_handles, owner, handle);
        return 0;
    }
    for (row = 0; row < h; row++) {
        memcpy(words + (size_t)row * SOFT_GPU_WIDTH + x, texels + (size_t)row * wide, (size_t)wide);
    }
    bank_put(words, x, PICTURE_H, 256, 1, colors);
    SoftGpu_BankWritten(bank);
    pictures[entry].w = w;
    pictures[entry].h = h;
    return handle;
}

/* --- the attack's effects: what the rest needs of them -------------------- */

static struct {
    Model *model, *target;
    int owner, x, z;
    int started, hit, done, frames;
    int lit;                 /* its module has changed the field's light: */
    s32 light[3], left[3];   /* what it was, and what the module made it last */
} effect;
static int module_held;
static void effect_over(void);
static void effect_run(Model *model);

int ModelService_Free(int owner, int handle)
{
    int entry = ModelHandles_Entry(&model_handles, owner, handle);
    if (entry >= 0) {
        if (effect.model == &models[entry]) {
            effect_over();
        }
        if (effect.target == &models[entry]) {
            effect.target = NULL;
        }
        models[entry].id = 0;
        ModelHandles_Release(&model_handles, owner, handle);
        return 1;
    }
    return ModelHandles_Release(&picture_handles, owner, handle) >= 0 || GpuScene_Free(owner, handle);
}

static void free_models(int owner)
{
    int i;
    ModelService_End(owner);
    for (i = 0; i < MODEL_SERVICE_MODELS; i++) {
        ModelService_Free(owner, model_handles.first + i);
    }
    for (i = 0; i < MODEL_SERVICE_PICTURES; i++) {
        ModelService_Free(owner, picture_handles.first + i);
    }
}

void ModelService_FreeOwner(int owner)
{
    free_models(owner);
    GpuScene_FreeOwner(owner);
}

void ModelService_Forget(int owner)
{
    if (pass.open && pass.owner == owner) {
        pass.open = 0; /* what it borrowed was the last game's */
    }
    if (effect.model && effect.owner == owner) {
        module_held = effect.lit = 0; /* the state brought its own RAM and light: what was kept is not put back */
    }
    free_models(owner); /* a scene of its own has nothing of the game in it */
}

/* Every owner's, whether it asks or not: where the arenas are in a state
 * (Android, macOS) a model loaded since would be drawn from another's bytes. */
static struct {
    s32 on, light[3], left[3];
} darkened; /* a state's: made while a module had the field's light changed */

void ModelService_State(struct MemoriesState *state)
{
    MemoriesStateField field = {&darkened, sizeof(darkened)};
    if (Memories_StateLoading(state)) {
        darkened.on = 0;
        if (Memories_StateChunk(state, "model-light", &field, 1)) {
            attend(); /* put back in state_loaded, once all of the game is there */
        }
    } else if (effect.lit && !effect.done) {
        darkened.on = 1;
        memcpy(darkened.light, effect.light, sizeof(darkened.light));
        memcpy(darkened.left, effect.left, sizeof(darkened.left));
        Memories_StateChunk(state, "model-light", &field, 1);
    }
}

static void light_back(const s32 *light, const s32 *left)
{
    if (gModel_aSlots[2].is_active && !memcmp(gModel_aSlots[2].ambient_rgb_scale, left, 3 * sizeof(s32))) {
        memcpy(gModel_aSlots[2].ambient_rgb_scale, light, 3 * sizeof(s32));
    }
}

static void state_loaded(void)
{
    int i;
    pass.open = 0;
    module_held = effect.lit = 0;
    effect_over();
    if (darkened.on) {
        light_back(darkened.light, darkened.left); /* the effects themselves are in no state */
        darkened.on = 0;
    }
    for (i = 0; i < MODEL_SERVICE_MODELS; i++) {
        models[i].id = 0;
        if (model_handles.holder[i] > 0) {
            model_handles.holder[i] = 0;
        }
    }
    for (i = 0; i < MODEL_SERVICE_PICTURES; i++) {
        picture_handles.holder[i] = 0;
    }
}

/* --- the pass ------------------------------------------------------------- */

/* The game sets its projection up once and draws other things through it
 * later, so a pass that restores puts the GTE and the world-screen matrices
 * back as it found them. */
static u8 saved_gte[512];
static MATRIX saved_world_screen, saved_light_world;
static ModelSlot borrowed;

/* The measuring table: the packet area of the frame buffer that is about to
 * be cleared for the next frame, which is free until then. Its packets are
 * read for their screen coordinates and never drawn. */
#define TAGS_BYTES 0x10000
#define TABLE_AT TAGS_BYTES
#define PACKETS_AT (TAGS_BYTES + 0x20)
static u8 *scratch;

/* The buffer that is the last frame's in a frame callback is the one the game
 * writes while it goes about its own frame: in its events and functions
 * nothing can be sorted there. Nor in the first frame after it starts over (a
 * jump to another screen, the return to the title), which is still written to
 * that one. */
static int in_scratch(void)
{
    u32 at = gGraphics_pPacketWorkCursor - (u32)(uintptr_t)gGraphics_abPacketBuffers;
    return at / GRAPHICS_PACKET_BUFFER_SIZE == (u32)GsGetActiveBuff();
}

static void keep_geometry(int restore)
{
    unsigned size;
    void *registers = Gte_StateData(&size);
    size = size < sizeof(saved_gte) ? size : sizeof(saved_gte);
    if (restore) {
        memcpy(registers, saved_gte, size);
        gGraphics_LightSourceMatrix = saved_world_screen;
        GsWSMATRIX_ORG = saved_light_world;
    } else {
        memcpy(saved_gte, registers, size);
        saved_world_screen = gGraphics_LightSourceMatrix;
        saved_light_world = GsWSMATRIX_ORG;
    }
}

/* One of the two, and the field's only once the game has a camera for it. */
static int view_there(int view)
{
    return view == MODEL_VIEW_SCREEN || (view == MODEL_VIEW_FIELD && gViewState_Current.projection);
}

static void set_view(int view)
{
    if (view == MODEL_VIEW_FIELD) {
        /* The projection the duel draws its own field with. */
        GsSetRefView2(&gViewState_Current.view);
        SetGeomScreen(gViewState_Current.projection);
        SetGeomOffset(0xA0, 0x6C);
        SetFarColor(0, 0, 0);
        SetFogNearFar(0x28A, 0x320, gViewState_Current.projection);
    } else {
        GsRVIEW2 straight;
        memset(&straight, 0, sizeof(straight));
        straight.vpz = -MODEL_SCREEN_DISTANCE;
        straight.super = WORLD;
        GsSetRefView2(&straight);
        SetGeomScreen(MODEL_SCREEN_PROJECTION);
        SetGeomOffset(0xA0, 0x78);
        SetFarColor(0, 0, 0);
        SetFogNearFar(MODEL_SCREEN_DISTANCE * 4, MODEL_SCREEN_DISTANCE * 5, MODEL_SCREEN_PROJECTION);
    }
    pass.view = view;
}

static int begin(int owner, int view, int restore)
{
    attend();
    if (pass.open || owner < 0 || !view_there(view) ||
        !gGraphics_pPacketWorkCursor) { /* no frame has begun yet */
        return 0;
    }
    pass.open = 1;
    pass.owner = owner;
    pass.restore = restore != 0;
    pass.calls = Mods_CallsUnderWay(owner);
    passes++;
    if (restore) {
        keep_geometry(0);
    }
    borrowed = gModel_aSlots[0];
    scratch = &gGraphics_abPacketBuffers[GsGetActiveBuff() * GRAPHICS_PACKET_BUFFER_SIZE];
    set_view(view);
    return 1;
}

int ModelService_Begin(int owner, int view, int restore)
{
    return !in_scratch() && begin(owner, view, restore);
}

void ModelService_End(int owner)
{
    if (!pass.open || pass.owner != owner) {
        return;
    }
    gModel_aSlots[0] = borrowed;
    if (pass.restore) {
        keep_geometry(1);
    } else {
        SetGeomOffset(0, 0);
    }
    pass.open = 0;
}

/* A callback of `owner`'s has returned, or, with -1, the frame's first is
 * about to be made: a pass left open would keep everyone else from drawing
 * and the game's slot 0 borrowed. In the second case the game has gone on
 * meanwhile: only a model of ours still in slot 0 makes way for what was
 * there, and the geometry is the game's as it is. */
static void callback_returned(int owner)
{
    if (!pass.open || (owner >= 0 && (owner != pass.owner || Mods_CallsUnderWay(owner) >= pass.calls))) {
        return; /* or one inside the one it began in, or it began in none: a hook's */
    }
    say("a pass of mod %d was left open", pass.owner);
    if (owner >= 0) {
        ModelService_End(owner);
        return;
    }
    if ((u32)(uintptr_t)gModel_aSlots[0].entries - ARENA_BASE < MODEL_SERVICE_MODELS * ARENA_SIZE) {
        gModel_aSlots[0] = borrowed;
    }
    pass.open = 0;
}

/* The owner's pass, with `view`'s camera: 0 when it has none and gets none,
 * 1 its own under way, 2 one made for this call (leave ends it). */
static int enter(int owner, int view)
{
    if (!pass.open) {
        return begin(owner, view, 1) ? 2 : 0;
    }
    if (pass.owner != owner || !view_there(view)) {
        return 0;
    }
    if (pass.view != view) {
        set_view(view);
    }
    return 1;
}

/* For what is sorted, not only worked out. */
static int enter_to_sort(int owner, int view)
{
    return !pass.open && in_scratch() ? 0 : enter(owner, view);
}

static void leave(int entered)
{
    if (entered == 2) {
        ModelService_End(pass.owner);
    }
}

/* --- placing and sorting -------------------------------------------------- */

static int within(int value, int least, int most)
{
    return value < least ? least : value > most ? most : value;
}

/* Every unit's world matrix is cached against the frame counter, so the same
 * model drawn in two places would otherwise be drawn twice in one. */
static void forget_coordinates(ModelSlot *slot)
{
    int i;
    for (i = 0; i < slot->hmd_unit_count; i++) {
        GsCOORDUNIT *unit = (GsCOORDUNIT *)(uintptr_t)slot->hmd_units[i].coord;
        while (unit && unit->flg) {
            unit->flg = 0;
            unit = unit->super;
        }
    }
}

/* `height` of its scale upright (MODEL_ONE is all of it). */
static void place(ModelSlot *slot, int x, int y, int z, int yaw, int scale, int height)
{
    VECTOR size;
    scale = within(scale, 0, 0xFFFF);
    height = within(height, 0, 0x7FFF);
    forget_coordinates(slot);
    Model_SetSlotRootTransform(slot, x, y, z, yaw);
    size.vx = size.vz = scale;
    size.vy = scale * height / MODEL_ONE;
    size.pad = 0;
    Model_UpdateCoordinateUnitMatrix(slot->root_coordinate, &size);
}

/* The bank's palettes once more, every color but the clear one marked to
 * blend (soft_gpu.h: the hardware blends only texels that have bit 15). */
static void solid_palettes(int which)
{
    u16 *bank = SoftGpu_Bank(which), color;
    int from, x, y, changed = 0;
    for (from = 0; from < 2; from++) {
        for (y = PALETTES_Y; y < PALETTES_Y + PALETTES_H; y++) {
            const u16 *colors = bank + (size_t)y * SOFT_GPU_WIDTH + (from ? ROW_X : BLOCK_X);
            u16 *solid = bank + (size_t)(y + SOLID_DOWN) * SOFT_GPU_WIDTH + SOLID_X + from * 0x100;
            for (x = 0; x < 0x100; x++) {
                color = colors[x] ? colors[x] | 0x8000u : 0;
                changed |= solid[x] ^ color;
                solid[x] = color;
            }
        }
    }
    if (changed) {
        SoftGpu_BankWritten(which);
    }
}

/* Point a run of freshly sorted packets at a model's texture bank: bits
 * 10-14 of a primitive's texture-page word (SOFT_GPU_BANK_TPAGE), which the
 * hardware ignores and retail always leaves zero. The page word is the second
 * corner's texture word; the palette word, the first's, needs nothing,
 * because a bank holds the palettes at their own coordinates too, but for a
 * model that blends (`solid`): then it names the solid copy (solid_palettes). */
static void stamp_bank(const u32 *from, const u32 *to, int bank, int fade, int solid)
{
    while (from < to) {
        unsigned words = *from >> 24, at = 1;
        while (at <= words) {
            u32 command = from[at];
            unsigned op = command >> 24, length = Memories_GpuCommandWords(command), corner;
            if (!length || at + length > words + 1) {
                break;
            }
            if (op >= 0x24 && op <= 0x3f && (op & 4)) {
                unsigned corners = (op & 8) ? 4 : 3, index = at + 1;
                for (corner = 0; corner < corners; corner++) {
                    if ((op & 0x10) && corner) {
                        index++;
                    }
                    index++;
                    if (corner == 0 && solid) {
                        ((u32 *)from)[index] = (from[index] & 0xffffu) | GpuModel_SolidClut(from[index] >> 16) << 16;
                    } else if (corner == 1) {
                        ((u32 *)from)[index] |= (u32)SOFT_GPU_BANK_TPAGE(bank) << 16;
                    } else if (corner == 2) {
                        /* The spare half beside the third corner's texels:
                         * how far the polygon fades (soft_gpu.h). */
                        ((u32 *)from)[index] = (from[index] & 0xffffu) |
                                               ((fade ? SOFT_GPU_FADE | (u32)fade : 0u) << 16);
                    }
                    index++;
                }
            }
            at += length;
        }
        from += words + 1;
    }
}

/* The pixels the packets of a run cover. This is the only thing that answers
 * "how big is this model": its parts say where its joints are, not how far
 * its skin reaches, and Korogashi is one big ball around a single joint.
 * `posed`: with them, the polygons of a model the GPU draws, which are no
 * packets (gpu_model.h). */
static void measure(const u32 *from, const u32 *to, int posed, ModelBounds *out)
{
    int top = 0x7fff, bottom = -0x7fff, left = 0x7fff, right = -0x7fff;
    if (posed) {
        left = GpuModel_Bound(GPU_MODEL_LEFT);
        top = GpuModel_Bound(GPU_MODEL_TOP);
        right = GpuModel_Bound(GPU_MODEL_RIGHT);
        bottom = GpuModel_Bound(GPU_MODEL_BOTTOM);
    }
    while (from < to) {
        unsigned words = *from >> 24, at = 1;
        while (at <= words) {
            u32 command = from[at];
            unsigned op = command >> 24, length = Memories_GpuCommandWords(command), corner;
            if (!length || at + length > words + 1) {
                break;
            }
            if (op >= 0x20 && op <= 0x3f) {
                unsigned corners = (op & 8) ? 4 : 3, index = at + 1;
                for (corner = 0; corner < corners; corner++) {
                    int x, y;
                    if ((op & 0x10) && corner) {
                        index++; /* every further corner of a shaded polygon */
                    }
                    x = (short)(from[index] & 0xffff);
                    y = (short)(from[index] >> 16);
                    left = x < left ? x : left;
                    right = x > right ? x : right;
                    top = y < top ? y : top;
                    bottom = y > bottom ? y : bottom;
                    index++;
                    if (op & 4) {
                        index++; /* texture coordinates */
                    }
                }
            }
            at += length;
        }
        from += words + 1;
    }
    if (bottom > top && right > left) {
        out->left = left;
        out->top = top;
        out->right = right;
        out->bottom = bottom;
    }
}

#define LINK_MASK 0xFFFFFFu
#define LINK_END LINK_MASK
#define GUEST_LINK(link) ((u32 *)(uintptr_t)(0x80000000u | (link)))

/* The scratch table, empty, in place of the game's own model table:
 * gGraphics_apOrderingTables[2] is the one Model_DrawSlot uses for slots 0
 * and 1. Returns what entry 0 leads to: the table's tail. */
static u32 scratch_table(void)
{
    GsOT *table = (GsOT *)(scratch + TABLE_AT);
    table->length = 14;
    table->org = (GsOT_TAG *)scratch;
    table->offset = 0;
    table->point = 0;
    GsClearOt(0, 0, table);
    return ((u32 *)scratch)[0] & LINK_MASK;
}

/* The scratch table's entries run from the far end down to entry 0; chain the
 * packets through them, leaving the empty entries out. The last packet, or
 * NULL for none; `first` its first link and `nearest` its nearest entry. */
static u32 *flatten(u32 end, u32 *first, int *nearest)
{
    u32 *tags = (u32 *)scratch, *last = NULL;
    int entries = TAGS_BYTES / 4; /* Model_DrawSlot leaves the length at 12 */
#ifdef MEMORIES_TRANSLATED
    u32 last_guest;
    unsigned closest;
    *first = LINK_END;
    GuestRuntime_FlattenOt(tags, (unsigned)entries, end, first, &last_guest, &closest);
    last = (u32 *)(uintptr_t)last_guest;
    *nearest = last ? (int)closest : 0;
#else
    int i;
    *first = LINK_END;
    *nearest = 0;
    for (i = entries - 1; i >= 0; i--) {
        u32 link = tags[i] & LINK_MASK;
        u32 stop = i ? (u32)(uintptr_t)&tags[i - 1] & LINK_MASK : end;
        while (link != stop) {
            u32 *packet = GUEST_LINK(link);
            if (last) {
                *last = (*last & ~LINK_MASK) | link;
            } else {
                *first = link;
            }
            last = packet;
            *nearest = i;
            link = *packet & LINK_MASK;
        }
    }
#endif
    return last;
}

/* A model's packets go at the end of the game's own packet buffer for the
 * frame, and nothing stops them at its end: the second buffer is followed by
 * the display environment, the ordering-table pointers and the frame service
 * callbacks, so writing past it crashes the next frame. Ten monsters on the
 * field under Raigeki's lightning came to 584 bytes too many.
 *
 * So room is asked for first. In the game's buffer a model takes no more
 * than is left there after it needs the most its packets have taken yet, a
 * quarter as much again and PACKET_SLACK: past that it goes to the mods'
 * packet area (pc/memory.h), or with ModelPose.leave_out is left out of the
 * frame, as 3D Monsters always did. And a model is sorted there at all only
 * if all its polygons would fit, whatever it took before; else into the area,
 * the game's cursor going on as if it had been there.
 *
 * Where there is no area, or it is full, only what is counted has to fit (the
 * effects are a guess); and if that is not sure, the model is sorted in the
 * scratch area, as it is to be measured, and moved to the game's buffer if it
 * turned out to fit. */
#define PACKET_SLACK 0x400u
#define PACKET_FLOOR 0x1000u
#define EFFECT_PACKETS 0x10000u /* the attack's effects, which nothing counts */
#define SCRATCH_ROOM (GRAPHICS_PACKET_BUFFER_SIZE - PACKETS_AT)

static u32 packet_room(void)
{
    u32 base = (u32)(uintptr_t)gGraphics_abPacketBuffers, at = gGraphics_pPacketWorkCursor;
    /* The frame's own buffer, not the scratch one: a cursor at the very end of the first is not in the second. */
    u32 end = base + (GsGetActiveBuff() ? 1 : 2) * GRAPHICS_PACKET_BUFFER_SIZE;
    return at < base || at >= end ? 0 : end - at;
}

/* Where a run of packets goes: `cursor` is the game's while they go to the
 * area, 0 while they go to the game's buffer, or (`moves`) to the scratch
 * area, from where each part is moved to the game's as it is sorted. */
typedef struct {
    u32 cursor, start;
    u32 used, top;   /* the area's use before its piece, and with it */
    int moves;
    int counted; /* the game's cursor goes on by them all the same */
} Room;

static int area_begin(Room *room, u32 most)
{
    void *area;
    room->used = Memories_ModPacketsUsed();
    area = Memories_MapModPackets() ? Memories_TakeModPackets(most) : NULL;
    if (!area) {
        return 0;
    }
    room->top = Memories_ModPacketsUsed();
    room->cursor = gGraphics_pPacketWorkCursor;
    room->start = gGraphics_pPacketWorkCursor = (u32)(uintptr_t)area;
    return 1;
}

/* The first of the edges (PgxpEdge) of the model being sorted. */
static unsigned edges_from;

/* What was sorted from the scratch area's `from` on, to the game's buffer
 * with its links, in the scratch table and its own (what was sorted before it
 * has none into it: each goes ahead in its place). 0, with nothing changed,
 * when it does not fit. */
static int room_move(u32 from, u32 taken)
{
    u32 to = gGraphics_pPacketWorkCursor, by = to - from, *tags = (u32 *)scratch, at, link;
    if (taken >= packet_room()) {
        return 0;
    }
    memcpy((void *)(uintptr_t)to, (const void *)(uintptr_t)from, taken);
    for (at = 0; at < TAGS_BYTES / 4; at++) {
        if ((tags[at] & LINK_MASK) - (from & LINK_MASK) < taken) {
            tags[at] = (tags[at] & ~LINK_MASK) | ((tags[at] + by) & LINK_MASK);
        }
    }
    for (at = to; at < to + taken; at += 4 * ((link >> 24) + 1)) {
        u32 *packet = (u32 *)(uintptr_t)at;
        link = *packet;
        if ((link & LINK_MASK) - (from & LINK_MASK) < taken) {
            *packet = (link & ~LINK_MASK) | ((link + by) & LINK_MASK);
        }
    }
    /* Where its vertices exactly are is kept by the address of their words (pgxp.h). */
    for (at = 0; Pgxp_Active && at < taken; at += 4) {
        const u32 word = *(const u32 *)(uintptr_t)(to + at);
        float xyw[3];
        int known = Pgxp_FindAt((from + at) & LINK_MASK, word, &xyw[0], &xyw[1], &xyw[2]);
        if (known) {
            Pgxp_StoreAt((to + at) & LINK_MASK, word, known > 0 ? xyw : NULL);
        }
    }
    Pgxp_MoveEdges(edges_from, from, taken, by);
    gGraphics_pPacketWorkCursor = to + taken;
    return 1;
}

/* What was sorted from the scratch area's `from` on, out of the table again. */
static void room_drop(u32 from, u32 taken)
{
    u32 *tags = (u32 *)scratch, at;
    for (at = 0; at < TAGS_BYTES / 4; at++) {
        while ((tags[at] & LINK_MASK) - (from & LINK_MASK) < taken) {
            tags[at] = (tags[at] & ~LINK_MASK) | (*GUEST_LINK(tags[at] & LINK_MASK) & LINK_MASK);
        }
    }
}

static void room_end(Room *room, int keep)
{
    if (room->cursor) {
        u32 taken = gGraphics_pPacketWorkCursor - room->start, left;
        /* What it did not take goes back, unless someone has taken a piece after its own meanwhile. */
        if (Memories_ModPacketsUsed() == room->top) {
            Memories_SetModPacketsUsed(room->used + (keep ? taken : 0));
        }
        gGraphics_pPacketWorkCursor = room->cursor;
        left = packet_room();
        if (room->counted) {
            /* Never the very end: that of the first buffer is the start of the second, where the game would then
             * find a whole buffer of room. */
            gGraphics_pPacketWorkCursor += taken < left ? taken : left ? left - 4 : 0;
        }
    }
}

static int room_begin(Room *room, const Model *model, int leave_out)
{
    static unsigned said = ~0u;
    u32 need = model->packets > PACKET_FLOOR ? model->packets : PACKET_FLOOR;
    u32 most = model->most + (model == effect.model ? EFFECT_PACKETS : 0), left = packet_room();
    int fits;
    memset(room, 0, sizeof(*room));
    need += need / 4 + PACKET_SLACK;
    most = most > need ? most : need;
    fits = left >= need;
    if (fits && left > most) {
        return 1;
    }
    room->counted = fits;
    if (fits || !leave_out) {
        if (area_begin(room, most)) {
            return 1;
        }
        if (model->most <= SCRATCH_ROOM) {
            room->moves = 1;
            return 1;
        }
        if (fits && left > model->most) {
            return 1;
        }
    }
    if (said != passes) {
        said = passes;
        if (!fits) {
            say("card %d left out: %u bytes of packets left, it needs %u", model->id, left, need);
        } else {
            say("card %d left out: up to %u bytes of polygons, %u left and no packet area", model->id, model->most, left);
        }
    }
    return 0;
}

static void took(Model *model, u32 from)
{
    if (gGraphics_pPacketWorkCursor - from > model->packets) {
        model->packets = gGraphics_pPacketWorkCursor - from;
    }
}

static GsOT *table_of(int table)
{
    GsOT *of = table >= 0 && table < (int)(sizeof(gGraphics_apOrderingTables) / sizeof(gGraphics_apOrderingTables[0]))
                   ? gGraphics_apOrderingTables[table] : NULL;
    return of && of->org ? of : NULL;
}

/* A model's coordinates: what its record lays out, their number before them
 * (GsMapCoordUnit). */
static int coordinates_of(const Model *model, GsCOORDUNIT **units)
{
    *units = (GsCOORDUNIT *)(uintptr_t)model->slot.entries;
    return *units ? within((int)((const u32 *)*units)[-1], 0, MODEL_SLOT_UNIT_COUNT) : 0;
}

/* Model_DrawSlot poses the parts as it draws them, from their sequences, and
 * those go on by a step (libhmd's interpolation is a primitive of its own):
 * what they were is kept, or put back (ModelService_Settle). */
static void parts_still(Model *model, int back)
{
    GsCOORDUNIT *units;
    int i, count = coordinates_of(model, &units);
    for (i = 0; i < count; i++) {
        if (back) {
            units[i] = model->still[i];
        } else {
            model->still[i] = units[i];
        }
    }
    for (i = 0; i < model->slot.animation_sequence_count && i < MODEL_SLOT_PART_COUNT; i++) {
        ModelSlotPart *part = model->slot.animation_sequences[i];
        if (part && back) {
            *part = model->sequences[i];
        } else if (part) {
            model->sequences[i] = *part;
        }
    }
}

static void draw_slot(Model *model)
{
    if (!model->drawn) {
        parts_still(model, 0);
        model->shown_row = model->slot.current_animation_row;
        model->shown = model->slot.animation_position;
    }
    model->drawn++;
    Model_DrawSlot(0);
}

/* Sorting the model in slot 0 into the game's ordering table is all the
 * drawing there is: the frame it belongs to has not been sent to the GPU yet.
 *
 * The field's cards and a model measure depth differently in that table: a
 * card is sorted at a sixteenth of its distance (Duel_RenderFieldCard3D), a
 * model's primitives at a quarter of theirs. So the model is sorted at its
 * own depth scale into a table of its own (the scratch area; nothing else is
 * in it), which keeps its parts in the order the battle presentation draws
 * them, and that run of packets goes into the game's table whole, at a
 * quarter of its nearest entry -- the card's scale -- and `nearer` entries
 * nearer, which draws it on the card rather than under it. Quartering the
 * GTE's Z factors instead put a monster's parts four to an entry, and parts
 * sharing an entry draw in the order they were sorted rather than by depth:
 * limbs and cloth showed through the body and flickered as the animation
 * carried them across entries.
 *
 * Where the GPU draws models (gpu_model.h) the drivers leave the polygons out,
 * their room in the packets all the same, and markers go into the scratch table
 * for them, among what the effects sorted there. */
/* One part of a model's packets sorted in the scratch area and moved to the
 * game's buffer; 0, and none of it in the table, when it did not fit. */
static int sort_apart(void (*part)(Model *), Model *model)
{
    u32 cursor = gGraphics_pPacketWorkCursor, from = (u32)(uintptr_t)(scratch + PACKETS_AT), taken;
    const unsigned edges = Pgxp_Edges();
    gGraphics_pPacketWorkCursor = from;
    part(model);
    taken = gGraphics_pPacketWorkCursor - from;
    gGraphics_pPacketWorkCursor = cursor;
    if (room_move(from, taken)) {
        return 1;
    }
    room_drop(from, taken);
    Pgxp_DropEdges(edges);
    return 0;
}

static int sort(Model *model, const ModelPose *pose, GsOT *into, ModelBounds *drawn)
{
    const u32 *from;
    GsOT *live = gGraphics_apOrderingTables[2];
    u32 *entry, *last, first, end;
    Room room;
    SkinBody body;
    u32 *body_last = NULL, body_first = 0;
    int body_nearest = 0;
    int nearest, at = pose->depth, bank = bank_of((int)(model - models)), gpu = 0, posed = 0;
    const int skin = skin_of(model);
    unsigned edge;

    if (!room_begin(&room, model, pose->leave_out)) {
        return 0;
    }
    from = (const u32 *)(uintptr_t)gGraphics_pPacketWorkCursor;
    edges_from = Pgxp_Edges();
    end = scratch_table();
    gGraphics_apOrderingTables[2] = (GsOT *)(scratch + TABLE_AT);
    if (pose->blend && SoftGpu_Bank(bank)) {
        solid_palettes(bank);
    }
    if (room.moves && !sort_apart(draw_slot, model)) {
        gGraphics_apOrderingTables[2] = live;
        say("card %d left out: its polygons did not fit, and no packet area", model->id);
        return 0;
    }
    if (skin >= 0) {
        if (!room.moves) {
            draw_slot(model);
        }
        BattleModels_SkinBody(0, &body);
    } else if (!room.moves) {
        /* Not what is to be moved: a marker's pose knows its polygons' place. */
        gpu = GpuModel_Begin((int)(model - models), bank, within(pose->fade, 0, 255), pose->blend != 0,
                             !model->fought ? GPU_MODEL_AS_TAKEN
                             : effect.model && (model == effect.model || model == effect.target) ? GPU_MODEL_WRITTEN
                                                                                                 : GPU_MODEL_WAS_WRITTEN,
                             (u32)(uintptr_t)model->arena, ARENA_SIZE);
        draw_slot(model);
        if (gpu) {
            posed = GpuModel_End();
            posed = posed < 0 ? 0 : posed; /* bytes of the packets that are not there */
        }
    }
    if (skin >= 0) {
        /* A run of its own: what is left out when the skin is shown is not to have the effects in it. */
        Pgxp_DropEdges(edges_from);
        if ((last = flatten(end, &first, &nearest)) != NULL) {
            const int marker = packet_room() >= PACKET_SLACK ? GpuScene_Wrap(gGraphics_pPacketWorkCursor, first, (u32)(uintptr_t)last, body.frame) : -1;
            if (marker >= 0) {
                body.model = skin;
                body.who = 2 + (int)(model - models);
                body.fade = body.fade * (255 - within(pose->fade, 0, 255)) / 255;
                if (!Skins_Fitted(skin)) Skins_FitBody(skin);
                Skins_Place(&body, marker);
                first = gGraphics_pPacketWorkCursor & LINK_MASK;
                last = GUEST_LINK((gGraphics_pPacketWorkCursor + GPU_SCENE_WRAP / 2) & LINK_MASK);
                gGraphics_pPacketWorkCursor += GPU_SCENE_WRAP;
            }
        }
        body_first = first;
        body_last = last;
        body_nearest = nearest;
        end = scratch_table();
    }
    if (model == effect.model) {
        if (room.moves) {
            /* The whole scratch area is the effects' now. What does not fit of them is not seen this frame. */
            sort_apart(effect_run, model);
        } else {
            effect_run(model);
        }
    }
    gGraphics_apOrderingTables[2] = live;
    took(model, (u32)(uintptr_t)from);
    if (posed) {
        GpuModel_Link((u32)(uintptr_t)scratch, TAGS_BYTES / 4, end);
    }
    Pgxp_EdgesFlat(edges_from, (const u32 *)scratch, TAGS_BYTES / 4, end);
    last = flatten(end, &first, &nearest);
    if (skin >= 0 && body_last) { /* its effects over it */
        if (last) {
            *body_last = (*body_last & ~LINK_MASK) | first;
        } else {
            last = body_last;
            nearest = body_nearest;
        }
        first = body_first;
        nearest = body_nearest < nearest ? body_nearest : nearest;
    }
    if (!last) {
        Pgxp_DropEdges(edges_from);
        room_end(&room, 1);
        return 1;
    }
    if (posed && GpuModel_Bound(GPU_MODEL_NEAREST) < nearest) {
        nearest = GpuModel_Bound(GPU_MODEL_NEAREST); /* a marker lies at its farthest polygon's */
    }
    if (at < 0) {
        at = nearest / 4 - pose->nearer;
    }
    at = within(at, 0, (1 << into->length) - 1);
    entry = (u32 *)into->org + at;
    Pgxp_EdgesLast(edges_from, *entry);
    *last = (*last & ~LINK_MASK) | (*entry & LINK_MASK);
    *entry = (*entry & ~LINK_MASK) | first;
    from += posed / 4;
    stamp_bank(from, (const u32 *)(uintptr_t)gGraphics_pPacketWorkCursor, bank, within(pose->fade, 0, 255),
               pose->blend != 0);
    for (edge = edges_from; edge < Pgxp_Edges(); edge++) {
        const u32 *packet = Pgxp_EdgeAt(edge)->packet;
        stamp_bank(packet, packet + 1, bank, within(pose->fade, 0, 255), pose->blend != 0);
    }
    if (gpu) {
        GpuModel_Compare();
    }
    if (drawn) {
        measure(from, (const u32 *)(uintptr_t)gGraphics_pPacketWorkCursor, posed, drawn);
        drawn->nearest = nearest;
    }
    room_end(&room, 1);
    return 1;
}

void ModelService_Pose(ModelPose *pose)
{
    memset(pose, 0, sizeof(*pose));
    pose->scale = pose->height = MODEL_ONE;
    pose->tint = 0x808080;
    pose->table = MODEL_TABLE_SCENE;
    pose->depth = MODEL_OWN_DEPTH;
}

/* The slot's own tint (Model_DrawSlot), as the battle's: red, green, blue and
 * the blend mode, one more than the hardware's. */
static void tint(ModelSlot *slot, const ModelPose *pose)
{
    slot->tint.bytes[0] = (u8)(pose->tint >> 16);
    slot->tint.bytes[1] = (u8)(pose->tint >> 8);
    slot->tint.bytes[2] = (u8)pose->tint;
    slot->tint.bytes[3] = (u8)pose->blend;
}

int ModelService_Draw(int owner, int handle, const ModelPose *pose, ModelBounds *drawn)
{
    Model *model = model_of(owner, handle);
    ModelSlot *slot = &gModel_aSlots[0];
    u8 own_tint[sizeof(slot->tint.bytes)];
    int entered, tinted, sorted;

    if (drawn) {
        memset(drawn, 0, sizeof(*drawn));
    }
    if (!model || !pose || pose->blend < 0 || pose->blend > MODEL_BLEND_ADD_QUARTER || !table_of(pose->table) ||
        !table_of(2) || !(entered = enter_to_sort(owner, pose->view))) {
        return 0;
    }
    tinted = (pose->tint & 0xFFFFFF) != 0x808080 || pose->blend;
    *slot = model->slot;
    place(slot, pose->x, pose->y, pose->z, pose->yaw, pose->scale, pose->height);
    if (tinted) {
        memcpy(own_tint, slot->tint.bytes, sizeof(own_tint));
        tint(slot, pose);
    }
    sorted = sort(model, pose, table_of(pose->table), drawn);
    if (tinted) {
        memcpy(slot->tint.bytes, own_tint, sizeof(own_tint));
    }
    if (model->moved != passes) {
        Model_UpdateSlotAnimation(0);
        model->moved = passes;
        model->drawn = 0;
    }
    model->slot = *slot;
    leave(entered);
    return sorted;
}

int ModelService_Bounds(int owner, int handle, const ModelPose *pose, ModelBounds *out)
{
    Model *model = model_of(owner, handle);
    ModelSlot *slot = &gModel_aSlots[0];
    GsOT *live = gGraphics_apOrderingTables[2];
    u32 base, end, first, packets;
    Room room;
    unsigned edges;
    int entered;

    if (out) {
        memset(out, 0, sizeof(*out));
    }
    if (!model || !pose || !out || !(entered = enter_to_sort(owner, pose->view))) {
        return 0;
    }
    *slot = model->slot;
    place(slot, pose->x, pose->y, pose->z, pose->yaw, pose->scale, pose->height);
    base = gGraphics_pPacketWorkCursor;
    edges = Pgxp_Edges();
    memset(&room, 0, sizeof(room));
    if (model->most > SCRATCH_ROOM) {
        /* More polygons than the scratch area is sure to hold. */
        if (!area_begin(&room, model->most)) {
            leave(entered);
            return 0;
        }
    } else {
        GsSetWorkBase((PACKET *)(scratch + PACKETS_AT));
    }
    packets = gGraphics_pPacketWorkCursor;
    end = scratch_table();
    gGraphics_apOrderingTables[2] = (GsOT *)(scratch + TABLE_AT);
    draw_slot(model);
    gGraphics_apOrderingTables[2] = live;
    measure((const u32 *)(uintptr_t)packets, (const u32 *)(uintptr_t)gGraphics_pPacketWorkCursor, 0, out);
    took(model, packets);
    Pgxp_DropEdges(edges);
    flatten(end, &first, &out->nearest);
    room_end(&room, 0);
    gGraphics_pPacketWorkCursor = base;
    leave(entered);
    return out->bottom > out->top;
}

int ModelService_Parts(int owner, int handle, const ModelPose *pose, ModelPlace *out, int most)
{
    Model *model = model_of(owner, handle);
    ModelSlot *slot = &gModel_aSlots[0];
    int entered, count = 0, i;

    if (!model || !pose || !out || !(entered = enter(owner, pose->view))) {
        return 0;
    }
    *slot = model->slot;
    place(slot, pose->x, pose->y, pose->z, pose->yaw, pose->scale, pose->height);
    for (i = 0; i < slot->hmd_unit_count && count < most; i++) {
        GsCOORDUNIT *unit = (GsCOORDUNIT *)(uintptr_t)slot->hmd_units[i].coord;
        MATRIX world;
        if (!unit) {
            continue;
        }
        GsGetLwUnit(unit, &world);
        out[count].x = world.t[0];
        out[count].y = world.t[1];
        out[count].z = world.t[2];
        count++;
    }
    leave(entered);
    return count;
}

/* A duel model is built around the point between the two duellists, so its
 * body stands some 250 units up the field from the origin, and nothing in the
 * record says by how much: the parts do. The feet are y at its largest. */
int ModelService_Body(int owner, int handle, int yaw, ModelBody *out)
{
    static ModelPlace parts[MODEL_SLOT_UNIT_COUNT];
    ModelPose pose;
    int i, count, x = 0, y = 0, z = 0, feet = -0x7fffffff;

    if (!out) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    ModelService_Pose(&pose);
    pose.yaw = yaw;
    pose.view = pass.open ? pass.view : MODEL_VIEW_SCREEN; /* any: the places are the world's */
    count = ModelService_Parts(owner, handle, &pose, parts, MODEL_SLOT_UNIT_COUNT);
    for (i = 0; i < count; i++) {
        x += parts[i].x;
        y += parts[i].y;
        z += parts[i].z;
        feet = parts[i].y > feet ? parts[i].y : feet;
    }
    if (!count) {
        return 0;
    }
    out->x = x / count;
    out->y = y / count;
    out->z = z / count;
    out->feet = feet;
    out->parts = count;
    return 1;
}

/* A world point to the screen, under the pass's world-screen matrix
 * (GsSetRefView2's own), as Duel_RenderFieldCard3D projects a field card's
 * flattened ground sprite. RotTransPers' own depth: SZ already shifted the
 * way a model's is. */
int ModelService_Project(int owner, int view, int x, int y, int z, int *sx, int *sy, int *depth)
{
    SVECTOR v;
    PSXLONG sxy, p, flag, far_off; /* the Psy-Q long: 32 bits on every target */
    int entered = enter(owner, view);
    if (!entered) {
        return 0;
    }
    v.vx = (short)x;
    v.vy = (short)y;
    v.vz = (short)z;
    v.pad = 0;
    GsSetLsMatrix(&gGraphics_LightSourceMatrix);
    far_off = RotTransPers(&v, &sxy, &p, &flag);
    if (sx) *sx = (short)((u32)sxy & 0xFFFF);
    if (sy) *sy = (short)(((u32)sxy >> 16) & 0xFFFF);
    if (depth) *depth = (int)far_off;
    leave(entered);
    return 1;
}

int ModelService_DrawPicture(int owner, int handle, const ModelQuad *quad)
{
    int entry = ModelHandles_Entry(&picture_handles, owner, handle), bank, x, w, h, entered, fade, sorted;
    GsOT *table;
    POLY_FT4 prim;
    Room room;

    if (entry < 0 || !quad || quad->blend < 0 || quad->blend > MODEL_BLEND_ADD_QUARTER ||
        !(table = table_of(quad->table)) || !(entered = enter_to_sort(owner, pass.open ? pass.view : MODEL_VIEW_SCREEN))) {
        return 0;
    }
    picture_place(entry, &bank, &x);
    w = pictures[entry].w;
    h = pictures[entry].h;
    fade = within(quad->fade, 0, 255);
    memset(&prim, 0, sizeof(prim));
    setPolyFT4(&prim);
    setSemiTrans(&prim, quad->blend != 0);
    prim.r0 = (u8)(quad->tint >> 16);
    prim.g0 = (u8)(quad->tint >> 8);
    prim.b0 = (u8)quad->tint;
    prim.tpage = (u16)(GetTPage(1, quad->blend ? quad->blend - 1 : 0, x, 0) | SOFT_GPU_BANK_TPAGE(bank));
    prim.clut = GetClut(x, PICTURE_H);
    prim.x0 = prim.x2 = (short)quad->left;
    prim.x1 = prim.x3 = (short)quad->right;
    prim.y0 = prim.y1 = (short)quad->top;
    prim.y2 = prim.y3 = (short)quad->bottom;
    prim.u1 = prim.u3 = (u8)(w - 1);
    prim.v2 = prim.v3 = (u8)(h - 1);
    prim.pad2 = (u16)(fade ? SOFT_GPU_FADE | (unsigned)fade : 0); /* the third corner's spare half (soft_gpu.h) */
    memset(&room, 0, sizeof(room));
    sorted = packet_room() >= 2 * sizeof(prim) || area_begin(&room, 2 * sizeof(prim));
    if (sorted) {
        GsSortPoly(&prim, table, (unsigned short)within(quad->depth, 0, (1 << table->length) - 1));
        room_end(&room, 1);
    }
    leave(entered);
    return sorted;
}

/* --- a mod's own scenes ---------------------------------------------------- */

static int scenes_drawn; /* in this frame */

void ModelService_ScenePose(ScenePose *pose)
{
    memset(pose, 0, sizeof(*pose));
    pose->scale = pose->height = MODEL_ONE;
    pose->tint = 0x808080;
    pose->light = 1;
    pose->sky = pose->horizon = pose->edge = -1;
    pose->table = MODEL_TABLE_SCENE;
    pose->depth = MODEL_OWN_DEPTH;
}

/* The game's own field stands where the scene is to: as yfm.model.field(). */
static int field_shown(void)
{
    return gMain_apFrameServiceCallbacks[3] == Duel_DrawFieldCards && gModel_aSlots[2].is_active;
}

/* How bright the game has its field, of 256: it hides it, brings it up and
 * darkens it by the ambient light of slot 2, which is 0x800 mostly and black
 * at -0x1000 (Model_DrawSlot). */
static u32 field_light(int color)
{
    s32 ambient = gModel_aSlots[2].ambient_rgb_scale[color];
    return ambient <= -0x1000 ? 0 : (u32)((ambient + 0x1000) * 256 / 0x1800);
}

/* How much of the field is still drawn as wires, as a duel begins
 * (Model_DrawGt3Primitives' sorted entries), 0 to 255. */
static int field_appearing(void)
{
    if (!(gModel_dwFogDrawFlags & 3)) {
        return 0;
    }
    if (!(gModel_dwFogDrawFlags & 2) || !gSortedEntry_nSortedCount) {
        return 255;
    }
    return gSortedEntry_nCount >= gSortedEntry_nSortedCount ? 0 : 255 - (int)(gSortedEntry_nCount * 255 / gSortedEntry_nSortedCount);
}

int ModelService_DrawScene(int owner, int handle, const ScenePose *pose)
{
    GsOT *table;
    int entered, drawn, at, field, last, backdrop = pose && pose->behind && pose->view == MODEL_VIEW_FIELD; /* that has one place */
    if (!pose || !(table = table_of(backdrop ? MODEL_TABLE_SCENE : pose->table)) || !(entered = enter_to_sort(owner, pose->view))) {
        return 0;
    }
    field = field_shown();
    if (pose->view == MODEL_VIEW_FIELD && !pose->over && !field) {
        leave(entered);
        return 0;
    }
    last = (1 << table->length) - 1;
    at = pose->depth >= 0 && !backdrop ? within(pose->depth, 0, last) : pose->view == MODEL_VIEW_FIELD ? last : 0;
    field = field && pose->view == MODEL_VIEW_FIELD;
    GsSetLsMatrix(&gGraphics_LightSourceMatrix);
    drawn = GpuScene_Place(owner, handle, gGraphics_dwSyncedFrameCount, pose, field ? field_light(0) : 256, field ? field_light(1) : 256,
                           field ? field_light(2) : 256, field ? field_appearing() : 0, (u32)(uintptr_t)table->org + (u32)at * 4);
    leave(entered);
    scenes_drawn |= drawn;
    return drawn;
}

/* All mods have drawn: the scenes' markers go into the game's tables, after
 * everyone's packets, so that it does not matter who drew first. */
static void frame_drawn(void)
{
    GsOT *field = table_of(3), *scene = table_of(MODEL_TABLE_SCENE), *face = table_of(MODEL_TABLE_FACE);
    if (!scenes_drawn) {
        return;
    }
    scenes_drawn = 0;
    if (field && scene && face) {
        gGraphics_pPacketWorkCursor += GpuScene_Finish(
            gGraphics_pPacketWorkCursor, packet_room(), gGraphics_dwSyncedFrameCount, (u32)(uintptr_t)field->org + (4u << field->length) - 4,
            (u32)(uintptr_t)scene->org, 1u << scene->length, (u32)(uintptr_t)face->org + (4u << face->length) - 4);
    }
}

/* --- animation ------------------------------------------------------------ */

/* The model in the game's slot 0, for the functions that work there, and
 * back: the slot's own content is kept meanwhile unless a pass has it. */
static ModelSlot in_slot;

static ModelSlot *to_slot(const Model *model)
{
    in_slot = gModel_aSlots[0];
    gModel_aSlots[0] = model->slot;
    return &gModel_aSlots[0];
}

static void from_slot(Model *model)
{
    model->drawn = 0; /* it was put elsewhere */
    model->slot = gModel_aSlots[0];
    gModel_aSlots[0] = in_slot;
}

static int row_of(const Model *model, int row)
{
    return row == MODEL_ROW_ATTACK ? model->stance + 3 : row >= 1 && row < MODEL_SLOT_ROW_COUNT ? row : 0;
}

static void set_speed(const Model *model, ModelSlot *slot, int percent)
{
    int speed = model->speed * within(percent, 0, 10000) / 100;
    slot->playback_speed = (u8)within(speed, percent > 0, SPEED_LARGEST);
}

int ModelService_Play(int owner, int handle, int row, int percent, int once)
{
    Model *model = model_of(owner, handle);
    ModelSlot *slot;
    if (!model || !(row = row_of(model, row)) ||
        (!model->slot.animation_duration_rows[row].max && row != MODEL_ROW_REST)) {
        return 0;
    }
    slot = to_slot(model);
    if (once && row != MODEL_ROW_REST) {
        set_speed(model, slot, percent);
        Model_ControlSlotAnimation(0, row, 1);
    } else {
        Model_ControlSlotAnimation(0, 0, 0);
        Model_SeekSlotAnimation(0, row, 0);
        set_speed(model, slot, percent);
    }
    from_slot(model);
    return 1;
}

int ModelService_Seek(int owner, int handle, int row, int frame)
{
    Model *model = model_of(owner, handle);
    if (!model || !(row = row_of(model, row)) || frame < 0 || frame > model->slot.animation_duration_rows[row].max) {
        return 0;
    }
    to_slot(model);
    Model_SeekSlotAnimation(0, row, frame);
    from_slot(model);
    return 1;
}

int ModelService_Settle(int owner, int handle)
{
    Model *model = model_of(owner, handle);
    GsCOORDUNIT *units;
    int i, count;
    if (!model) {
        return 0;
    }
    if (model->drawn) {
        parts_still(model, 1);
        model->drawn = 0;
    }
    count = coordinates_of(model, &units);
    for (i = 0; i < count; i++) {
        units[i].flg = 0;
    }
    return 1;
}

int ModelService_Speed(int owner, int handle, int percent)
{
    Model *model = model_of(owner, handle);
    if (!model) {
        return 0;
    }
    set_speed(model, &model->slot, percent);
    return 1;
}

int ModelService_RowFrames(int owner, int handle, int row)
{
    Model *model = model_of(owner, handle);
    return model && (row = row_of(model, row)) ? model->slot.animation_duration_rows[row].max : 0;
}

int ModelService_Animation(int owner, int handle, ModelAnimation *out)
{
    Model *model = model_of(owner, handle);
    if (!model || !out) {
        return 0;
    }
    out->row = model->slot.current_animation_row;
    out->position = model->slot.animation_position;
    out->length = model->slot.animation_duration_rows[within(out->row, 0, MODEL_SLOT_ROW_COUNT - 1)].max << 4;
    out->stopped = model->slot.playback_state == ROW_STOPPED;
    out->attack = row_of(model, MODEL_ROW_ATTACK);
    return 1;
}

int ModelService_Sounds(int owner, int handle, ModelSound *out, int most)
{
    Model *model = model_of(owner, handle);
    int i;
    if (!model || !out) {
        return 0;
    }
    for (i = 0; i < most && i < MODEL_SLOT_SOUND_ENTRY_COUNT && model->slot.sound_entries[i].animation_row; i++) {
        const ModelSlotSoundEntry *entry = &model->slot.sound_entries[i];
        memset(&out[i], 0, sizeof(out[i]));
        out[i].row = entry->animation_row;
        out[i].note = entry->sound_id;
        out[i].voice = entry->flags >> 15;
        out[i].when = entry->flags & 0x7FFF;
    }
    return i;
}

int ModelService_ReadRecord(int owner, int handle, int first, int sectors, void *out)
{
    Model *model = model_of(owner, handle);
    if (!model || !out || first < 0 || first >= RECORD_SECTORS || sectors <= 0 || sectors > RECORD_SECTORS - first) {
        return 0;
    }
    return read_record(model->id, first, sectors, out);
}

/* --- save states ---------------------------------------------------------- */

_Static_assert(sizeof(ModelSaved) == 36, "the saved model has padding");

int ModelService_Save(int owner, int handle, ModelSaved *out)
{
    Model *model = model_of(owner, handle);
    if (!model || !out) {
        return 0;
    }
    out->handle = handle;
    out->model = model->id;
    out->stance = model->stance;
    out->row = model->slot.current_animation_row;
    out->position = model->slot.animation_position;
    out->speed = model->slot.playback_speed;
    out->shown_row = model->drawn ? -model->drawn : model->shown_row;
    out->shown = model->shown;
    out->packets = model->packets;
    return 1;
}

static void pose_at(Model *model, int row, int position)
{
    ModelSlot *slot = to_slot(model);
    int i;
    Model_SeekSlotAnimation(0, row, 0);
    slot->animation_position = (u16)position;
    for (i = 0; i < slot->animation_sequence_count; i++) {
        Model_SeekSlotPartAnimation(slot, i, row, (u32)position);
    }
    from_slot(model);
}

static int row_holds(const Model *model, int row, int position)
{
    return row >= 1 && row < MODEL_SLOT_ROW_COUNT && position >= 0 &&
           position <= model->slot.animation_duration_rows[row].max << 4;
}

/* The parts as `times` drawings at that place left them, posed there, which
 * ModelService_Body goes by, and their sequences as many steps along, with
 * nothing of the drawing left: a loaded state's packets are in the scratch
 * area, still to be drawn, and its frame may still be written there, which is
 * why this does not go by ModelService_Begin. */
static void show_again(int owner, int handle, Model *model, int row, int position, int times)
{
    u8 *kept = malloc(GRAPHICS_PACKET_BUFFER_SIZE);
    ModelPose pose;
    ModelBounds bounds;
    int mine = kept && !pass.open && begin(owner, MODEL_VIEW_SCREEN, 1);

    if (kept && pass.open && pass.owner == owner) {
        ModelService_Pose(&pose);
        pose.view = pass.view;
        pose_at(model, row, position);
        memcpy(kept, scratch, GRAPHICS_PACKET_BUFFER_SIZE);
        while (times-- > 0) {
            ModelService_Bounds(owner, handle, &pose, &bounds);
        }
        memcpy(scratch, kept, GRAPHICS_PACKET_BUFFER_SIZE);
    }
    if (mine) {
        ModelService_End(owner);
    }
    free(kept);
}

/* The most drawings of one place that a load makes again: a model that is
 * measured each frame and never drawn does not move, and has any number. */
#define DRAWN_AGAIN 32

int ModelService_Restore(int owner, const ModelSaved *from)
{
    PlatformClock clock;
    Model *model;
    int handle, held;
    if (!from) {
        return 0;
    }
    /* The game that was saved never waited for this. The clock may be held already (state.c), and then this keeps
     * nothing in `clock` (Platform_ClockHold). */
    memset(&clock, 0xFF, sizeof(clock));
    Platform_ClockHold(&clock);
    held = clock.next_vblank != ~(uint64_t)0;
    handle = load(owner, from->model, from->stance, from->handle);
    if (!handle) {
        if (held) Platform_ClockRelease(&clock);
        return 0;
    }
    model = model_of(owner, handle);
    if (row_holds(model, from->row, from->position)) {
        if (row_holds(model, from->shown_row, from->shown)) {
            show_again(owner, handle, model, from->shown_row, from->shown, 1);
        }
        pose_at(model, from->row, from->position);
        if (from->shown_row < 0) {
            /* Drawn again after it moved on, as one shown twice a frame is: the next drawing starts from there. */
            show_again(owner, handle, model, from->row, from->position,
                       from->shown_row < -DRAWN_AGAIN ? DRAWN_AGAIN : -from->shown_row);
        }
        model->slot.playback_speed = (u8)within(from->speed, 0, SPEED_LARGEST);
    }
    model->packets = from->packets;
    if (held) Platform_ClockRelease(&clock);
    return handle;
}

/* --- the attack's effects --------------------------------------------------
 * The arena's beams, flashes and particles come from each monster's control
 * module, a retail MIPS overlay (notes/pc-build.md, MIPS-only effects). Its
 * primary goes to 0x8013A000 and its stance's variant to 0x8013B000, the
 * addresses slot 0's copies are linked for; what was there is kept and put
 * back when it is over. Its contexts are in its arena. It draws from the
 * arena's effect sheet, which the duel's card thumbnails cover in VRAM, so
 * the sheet goes into the model's bank.
 *
 * It is called the arena's way (Model_UpdateSlotControl), but told the
 * arena's world:
 * - time: on each frame its animation index moves it adds Model_GetFrameStep,
 *   the VBlanks a frame took: 2 in the 30 fps arena, 1 on the 60 fps field,
 *   where it ran at half speed and Blue-Eyes never fired. It is handed 2.
 * - space: it works at the arena's scale around slot 0's arena pose, aims at
 *   the other slot's body center (cached_position, through
 *   Model_CopySlotPosition) and draws camera-facing billboards sized in
 *   view space. So for the call the model stands at that pose, both body
 *   centers are carried into it through the inverse of its root matrix T
 *   (rotation times its scale s, and its position), and the world-screen
 *   matrix (GsWSMATRIX, which GsGetLs reads too) is WS T scaled by 1/s: the
 *   screen positions at the arena's depth, so everything comes out s times
 *   its arena size, as the model does.
 * - camera: its camera requests are refused (gModel_bCameraHoldState and
 *   gModel_bHandlerCallbackState).
 * Its answer (animation_control_state) times the blow: 4, 3 or 1, it lands;
 * 2, it is over. The reactions it starts in slot 1 go with the copy put there
 * for the call. */
#define MODULE_AREA 0x8013A000u
#define MODULE_SPAN 0x6000u
#define MODULE_PRIMARY_BYTES 0x1000u  /* to MODULE_AREA */
#define MODULE_VARIANT_BYTES 0x5000u  /* to MODULE_AREA + MODULE_PRIMARY_BYTES */
#define SU_STAGE_RECORD 0x88          /* stage 0's record in SU.MRG */
#define SHEET_PALETTE 83              /* its effect sheet: the palette sector, */
#define SHEET_SECTORS 33              /* then 32 of texels */
#define SHEET_X 0x380
#define SHEET_PALETTE_X 0x200
#define SHEET_PALETTE_Y 0xF4
#define ARENA_STEP 2
#define EFFECT_OVER 2                 /* the module is done, or not going */
#define EFFECT_SETUP 6                /* before the attack row */
#define EFFECT_ATTACK 7               /* the attack row was asked for: set up next */
#define PRIMARY_SECTOR 220            /* in the record: the primary module, 2 sectors for slot 0, */
#define VARIANT_SECTOR(stance) ((stance) ? 200 : 180) /* and a stance's, 10 */

static u8 module_saved[MODULE_SPAN];
static u8 module_ours[MODULE_SPAN]; /* the area as the service or the module left it last */
static u8 effect_sheet[SHEET_SECTORS * SECTOR];
static int effect_sheet_state; /* 0 not read yet, 1 read, -1 not there */

/* gGraphics_bFrameStep (graphics headers): the VBlanks the last frame took, Model_GetFrameStep */

static int module_there(void)
{
    return !memcmp((const void *)(uintptr_t)MODULE_AREA, module_ours, MODULE_SPAN);
}

static void module_note(void)
{
    memcpy(module_ours, (const void *)(uintptr_t)MODULE_AREA, MODULE_SPAN);
}

static void effect_over(void)
{
    /* Unless the game has put something of its own there since: a 3D battle's
     * modules, which would be running. */
    if (module_held && module_there()) {
        memcpy((void *)(uintptr_t)MODULE_AREA, module_saved, MODULE_SPAN);
    }
    module_held = 0;
    /* A module darkens or colors the field (the light of slot 2) and brings it back as it comes to its end. Ended
     * before, it would stay so for the rest of the duel; if the light is still the module's it goes back. */
    if (effect.lit && !effect.done) {
        light_back(effect.light, effect.left);
    }
    memset(&effect, 0, sizeof(effect));
}

/* Whether its module changed the light in this call, from `before`. */
static void effect_light(const s32 *before)
{
    const s32 *now = gModel_aSlots[2].ambient_rgb_scale;
    if (!memcmp(now, before, sizeof(effect.left))) {
        return;
    }
    if (!effect.lit || memcmp(before, effect.left, sizeof(effect.left))) { /* or the game has changed it since */
        memcpy(effect.light, before, sizeof(effect.light));
        effect.lit = 1;
    }
    memcpy(effect.left, now, sizeof(effect.left));
}

static int effect_sheet_ready(void)
{
    int su;
    if (effect_sheet_state) {
        return effect_sheet_state > 0;
    }
    su = Memories_DiscFileStart("\\DATA\\SU.MRG;1");
    effect_sheet_state = su >= 0 && Memories_DiscReadSectors(su + SU_STAGE_RECORD + SHEET_PALETTE, SHEET_SECTORS,
                                                             effect_sheet) == SHEET_SECTORS ? 1 : -1;
    say("effect sheet %s", effect_sheet_state > 0 ? "read" : "missing");
    return effect_sheet_state > 0;
}

/* The slot's signed command words at +0xD08 through +0xD10 (the decomp's
 * ModelControlCommandView before upstream dropped it). */
typedef struct {
    u8 prefix[0xD08];
    s32 commands[3];
} ModelControlCommandView;

/* A battle of the game's own has a model in slot 0 or 1, or is reading one:
 * the modules' memory is its. Step 0 is waiting for the disc, or a slot that
 * was never set up. */
static int game_battles(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        const ModelSlot *slot = i == 0 && pass.open ? &borrowed : &gModel_aSlots[i];
        if (slot->is_active || (slot->load_step != 0xFF && (slot->load_step || slot->primary_module_data_address))) {
            return 1;
        }
    }
    return 0;
}

/* Its modules into place, its commands on, its contexts cleared and the
 * effect sheet in its bank. */
int ModelService_Effect(int owner, int handle, int target, int x, int z)
{
    Model *model = model_of(owner, handle), *at = target ? model_of(owner, target) : NULL;
    ModelControlCommandView *view;
    static u8 modules[MODULE_SPAN], meta[SECTOR]; /* as the record has them, now */
    s32 commands[3];
    u16 *bank;
    int i;

    if (!model || (target && !at) || (effect.model && effect.owner != owner) || game_battles()) {
        return 0;
    }
    view = (ModelControlCommandView *)&model->slot;
    bank = SoftGpu_Bank(bank_of((int)(model - models)));
    if (!bank || !effect_sheet_ready() || read_record(model->id, META_SECTOR, 1, meta) != 1) {
        return 0;
    }
    memcpy(commands, meta + META_COMMANDS, sizeof(commands));
    if (commands[model->stance] < 0 ||
        read_record(model->id, PRIMARY_SECTOR, MODULE_PRIMARY_BYTES / SECTOR, modules) != MODULE_PRIMARY_BYTES / SECTOR ||
        read_record(model->id, VARIANT_SECTOR(model->stance), MODULE_VARIANT_BYTES / SECTOR,
                    modules + MODULE_PRIMARY_BYTES) != MODULE_VARIANT_BYTES / SECTOR) {
        return 0;
    }
    if (effect.model) {
        effect_over(); /* the same owner's others, or these again */
    }
    if (!module_held || !module_there()) {
        memcpy(module_saved, (const void *)(uintptr_t)MODULE_AREA, MODULE_SPAN);
        module_held = 1;
    }
    memcpy((void *)(uintptr_t)MODULE_AREA, modules, MODULE_SPAN);
    module_note();
    memset(model->arena + ARENA_DATA_A, 0, ARENA_SIZE - ARENA_DATA_A);
    for (i = 0; i < 3; i++) {
        view->commands[i] = commands[i];
    }
    /* Its contexts are empty: of an attack that was going on already, as when its effects are started again in the middle
     * of it, the module would be told to go on with nothing set up, and follow a pointer that is not there. */
    if (model->slot.animation_control_state != EFFECT_ATTACK) {
        /* In the middle of the attack row they wait for the next one: set up now they would run late against it. */
        int attack = row_of(model, MODEL_ROW_ATTACK);
        model->slot.animation_control_state =
            model->slot.current_animation_row == attack || model->slot.active_animation_command_row == attack
                ? EFFECT_OVER : EFFECT_SETUP;
    }
    bank_put(bank, SHEET_PALETTE_X, SHEET_PALETTE_Y, 0x100, 2, (const u16 *)effect_sheet);
    for (i = 0; i < SHEET_SECTORS - 1; i++) {
        bank_put(bank, SHEET_X + (i / 16) * 0x40, (i % 16) * 0x10, 0x40, 0x10,
                 (const u16 *)(effect_sheet + (i + 1) * SECTOR));
    }
    SoftGpu_BankWritten(bank_of((int)(model - models)));
    memset(&effect, 0, sizeof(effect));
    effect.model = model;
    effect.target = at;
    model->fought = 1;
    if (at) {
        at->fought = 1; /* its slot is lent to the module, which may write in its arena too */
    }
    effect.owner = owner;
    effect.x = x;
    effect.z = z;
    say("effect: card %d, commands %d %d %d", model->id, commands[0], commands[1], commands[2]);
    return 1;
}

int ModelService_EffectState(int owner, int handle, ModelEffect *out)
{
    Model *model = model_of(owner, handle);
    if (!out) {
        return 0;
    }
    memset(out, 0, sizeof(*out));
    if (!model || model != effect.model) {
        return 0;
    }
    out->on = 1;
    out->started = effect.started;
    out->hit = effect.hit;
    out->done = effect.done;
    out->frames = effect.frames;
    return 1;
}

void ModelService_EffectEnd(int owner)
{
    if (effect.model && effect.owner == owner) {
        effect_over();
    }
}

static u32 isqrt(u64 value)
{
    u64 root = 0, bit = (u64)1 << 62;
    while (bit > value) {
        bit >>= 2;
    }
    while (bit) {
        if (value >= root + bit) {
            value -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return (u32)root;
}

/* A field point into the model's arena space: T^-1, with T rotation times
 * uniform scale, then its position. */
static void effect_to_arena(const MATRIX *t, s16 *p)
{
    s64 d[3], s2 = 0, out;
    int i, k;
    for (i = 0; i < 3; i++) {
        d[i] = (s64)p[i] - t->t[i];
        s2 += (s64)t->m[i][0] * t->m[i][0];
    }
    for (i = 0; i < 3; i++) {
        out = 0;
        for (k = 0; k < 3; k++) {
            out += t->m[k][i] * d[k];
        }
        p[i] = (s16)(s2 > 0 ? out * 4096 / s2 : out / 4096);
    }
}

/* `value` over the square root of `s2`, towards zero; over 4096 when `s2`
 * is 0 (no scale to take out). */
static int over_root(s64 value, u64 s2)
{
    u64 magnitude = value < 0 ? (u64)-value : (u64)value;
    int whole;
    if (!s2) {
        return (int)(value / 4096);
    }
    while (magnitude >> 32) { /* so that its square fits */
        magnitude >>= 1;
        s2 = s2 >> 2 ? s2 >> 2 : 1;
    }
    whole = (int)isqrt(magnitude * magnitude / s2);
    return value < 0 ? -whole : whole;
}

/* The world-screen matrix the module is handed: WS T, scaled by 1/s. */
static void effect_view(const MATRIX *ws, const MATRIX *t, MATRIX *m)
{
    u64 s2 = 0;
    int i, j, n;
    for (i = 0; i < 3; i++) {
        s2 += (s64)t->m[i][0] * t->m[i][0];
    }
    for (i = 0; i < 3; i++) {
        s64 tt = 0;
        for (j = 0; j < 3; j++) {
            s64 v = 0;
            for (n = 0; n < 3; n++) {
                v += (s64)ws->m[i][n] * t->m[n][j];
            }
            m->m[i][j] = (s16)over_root(v, s2);
            tt += (s64)ws->m[i][j] * t->t[j];
        }
        m->t[i] = over_root(tt + (s64)ws->t[i] * 4096, s2);
    }
}

/* Right after the model is sorted, while the scratch table is live, so the
 * effects' packets go with the model's and draw from its texture bank. */
static void effect_run(Model *model)
{
    static ModelSlot kept; /* slot 1, put back after the call */
    ModelSlot *slot = &gModel_aSlots[0], *other = &gModel_aSlots[1];
    GsCOORDUNIT *root = (GsCOORDUNIT *)(uintptr_t)slot->root_coordinate;
    MATRIX field_root, ws = gGraphics_LightSourceMatrix;
    SVECTOR field_rot;
    s32 light[3];
    s16 own[4];
    u8 camera = gModel_bCameraHoldState, camera_too = gModel_bHandlerCallbackState, step = gGraphics_bFrameStep;
    int i, state;

    (void)model; /* effect.model */
    if (!root) {
        return;
    }
    if (!module_there()) {
        effect_over(); /* another's code is there: neither to be run nor written over */
        return;
    }
    kept = *other;
    *other = effect.target ? effect.target->slot : *slot;
    if (!effect.target) {
        other->cached_position[0] = (s16)effect.x; /* that place, at its height */
        other->cached_position[2] = (s16)effect.z;
    }
    field_root = root->matrix;
    field_rot = root->rot;
    for (i = 0; i < 4; i++) {
        own[i] = slot->cached_position[i];
    }
    effect_view(&ws, &field_root, &gGraphics_LightSourceMatrix);
    effect_to_arena(&field_root, slot->cached_position);
    effect_to_arena(&field_root, other->cached_position);
    forget_coordinates(slot);
    Model_SetSlotRootTransform(slot, 0, 0, 0, 0);
    gModel_bCameraHoldState = gModel_bHandlerCallbackState = 1;
    gGraphics_bFrameStep = ARENA_STEP;

    memcpy(light, gModel_aSlots[2].ambient_rgb_scale, sizeof(light));
    Model_UpdateSlotControl(0);
    effect_light(light);
    module_note(); /* it keeps words of its own beside its code */

    gGraphics_bFrameStep = step;
    gModel_bCameraHoldState = camera;
    gModel_bHandlerCallbackState = camera_too;
    gGraphics_LightSourceMatrix = ws;
    root->rot = field_rot;
    root->matrix = field_root;
    forget_coordinates(slot);
    for (i = 0; i < 4; i++) {
        slot->cached_position[i] = own[i];
    }
    *other = kept;

    state = slot->animation_control_state;
    if (state != EFFECT_OVER && state != EFFECT_SETUP) {
        effect.started = 1;
    }
    if (!effect.started) {
        return;
    }
    effect.frames++;
    if (!effect.hit && (state == 4 || state == 3 || state == 1)) {
        effect.hit = 1;
        say("effect: card %d lands after %d frames", effect.model->id, effect.frames);
    }
    if (!effect.done && state == EFFECT_OVER) {
        effect.done = 1;
        say("effect: card %d over after %d frames", effect.model->id, effect.frames);
    }
}
