/* src/pc/cards/battle_models.c: what a bigger mod model's polygons carry once
 * its slot's packets are pointed at the slot's texture bank (stamp, reached
 * through textures, its only caller). The bank bits go into the second
 * corner's page word; the third corner's spare half, which both renderers read
 * as a fade on a banked polygon (soft_gpu.h), must come out 0 whatever the
 * model's record left there (its pad, or a Gouraud quad's first normal).
 *
 * The file is included whole, to reach its static functions; what it calls
 * outside is stubbed below. Stamp's packet walk and textures' choice of bank
 * are run, where a record-sized model of a mod's is drawn, and the limit of a
 * fight: not the model check or the mods. A packet
 * run is addressed by a 32-bit guest address, so it is built for 32-bit
 * targets only (CMakeLists.txt). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pc/cards/battle_models.c"

static int failures;
#define EXPECT(condition)                                                              \
    do {                                                                               \
        if (!(condition)) {                                                            \
            fprintf(stderr, "battle_models_stamp_test:%d: %s\n", __LINE__, #condition); \
            failures++;                                                                \
        }                                                                              \
    } while (0)

/* The calls battle_models.c makes outside itself. */
ModelSlot gModel_aSlots[MODEL_SLOT_COUNT];
s32 gGraphics_pPacketWorkCursor;
u8 gGraphics_bPacketBufferIndex, gGraphics_abPacketBuffers[2 * GRAPHICS_PACKET_BUFFER_SIZE];
s8 gModel_bPresentationPhase;
static int step = 2;
s32 Model_GetFrameStep(void) { return step; }
GsOT *G32 gGraphics_apOrderingTables[4];
static u32 area[0x40000], area_taken;
static int no_area;
int Memories_MapModPackets(void) { return !no_area; }
void *Memories_TakeModPackets(size_t bytes)
{
    void *at = (u8 *)area + area_taken;
    if (area_taken + bytes > sizeof(area)) return NULL;
    area_taken += (u32)bytes;
    return at;
}
uint32_t Memories_ModPacketsUsed(void) { return area_taken; }
static u32 rooms[2 * MODEL_PACKETS_ROOM / 4];
uint32_t Memories_ModPacketsAside(void) { return (u32)(uintptr_t)rooms; }
void Memories_SetModPacketsUsed(uint32_t bytes) { area_taken = bytes; }
static PgxpEdge edges[2]; /* the first is of something before the model */
static unsigned edge_count;
unsigned Pgxp_Edges(void) { return edge_count; }
PgxpEdge *Pgxp_EdgeAt(unsigned index) { return &edges[index]; }
void Pgxp_DropEdges(unsigned from) { edge_count = from; }
/* No model here has a .glb (pc/models/skins.h, tests/pc/skins_test.c): what its body asks for is there for the linkers that keep
 * a function that nothing calls, as those for Windows and macOS do. */
volatile s32 gGraphics_dwSyncedFrameCount, gMain_dwFrameCounter;
MATRIX gGraphics_LightSourceMatrix;
u8 gModel_bBlendRateActive, gModel_bDrawTintBlue;
u16 gModel_wDrawTintRedGreen;
u32 gModel_dwSecondPassClutBits, gModel_dwTpageBlendRateBits;
void GsGetLwUnit(GsCOORDUNIT *unit, MATRIX *world) { (void)unit; memset(world, 0, sizeof(*world)); }
int GpuScene_Wrap(uint32_t cursor, uint32_t first, uint32_t last, uint32_t frame) { (void)cursor; (void)first; (void)last; (void)frame; return -1; }
int Skins_Has(int model) { (void)model; return 0; }
int Skins_Fitted(int model) { (void)model; return 1; }
void Skins_FitBody(int model) { (void)model; }
void Skins_Place(const SkinBody *body, int index) { (void)body; (void)index; }
/* Nothing is drawn by the GPU here. */
void SoftGpu_BankWritten(int bank) { (void)bank; }
s32 gModel_PartMaskAddress;
u32 gModel_dwFogDrawFlags;
static int unmirrored;
int Fields_UnmirrorCentre(void) { return unmirrored; }
static int forgotten[GPU_MODEL_SLOTS], asked = -1;
int GpuModel_ComparesPackets(void) { return 0; }
int GpuModel_Begin(int model, int bank, int fade, int solid, int verify, uint32_t at, uint32_t size)
{
    asked = model;
    (void)bank; (void)fade; (void)solid; (void)verify; (void)at; (void)size;
    return 0;
}
int GpuModel_End(void) { return -1; }
void GpuModel_Compare(void) {}
void GpuModel_LinkLater(void) {}
void GpuModel_Table(uint32_t own, int entries) { (void)own; (void)entries; }
void GpuModel_FrameOver(void) {}
void GpuModel_Forget(int model) { forgotten[model - GPU_MODEL_SLOT(0)]++; }
int Log_Wanted(LogChannel channel) { (void)channel; return 0; }
void Log_Printf(LogChannel channel, const char *format, ...) { (void)channel; (void)format; }
/* Memories_GpuCommandWords is the real one (src/pc/render/packets.c); the
 * guest-memory calls its packet collector makes are not reached. */
uint8_t *Memories_ModPacketBase;
uint32_t Memories_ModPacketPhysical, Memories_ModPacketSize;
uint32_t Memories_ReadLE32(const uint8_t *bytes) { (void)bytes; return 0; }
void *Memories_Resolve(MemoriesMemory *memory, uint32_t address, size_t length, size_t alignment)
{
    (void)memory; (void)address; (void)length; (void)alignment;
    return NULL;
}
static uint16_t vram[SOFT_GPU_WIDTH * 512], banks[2][SOFT_GPU_WIDTH * 512];
static unsigned char page_data[1];
static int windows[2];
static unsigned char arenas[3][0x1000];
static int have_arenas;
unsigned char *Mods_ModelArena(int arena, unsigned *size)
{
    if (size) *size = have_arenas ? sizeof(arenas[0]) : 0;
    return have_arenas ? arenas[arena] : NULL;
}
int Mods_ModelPending(int slot) { (void)slot; return 0; }
const unsigned char *Mods_ModelPages(int slot, int *count) { (void)slot; *count = 0; return page_data; }
int *Mods_ModelWindows(unsigned *size) { *size = sizeof(windows); return windows; }
int *Mods_ModelPendings(unsigned *size) { *size = 0; return NULL; }
const uint16_t *SoftGpu_VramRaw(void) { return vram; }
void SoftGpu_Settle(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
uint16_t *SoftGpu_Bank(int bank) { return bank == 17 || bank == 18 ? banks[bank - 17] : NULL; }
int Memories_StateChunk(MemoriesState *state, const char *tag, const MemoriesStateField *fields, size_t count)
{
    (void)state; (void)tag; (void)fields; (void)count;
    return 0;
}
int Memories_StateLoading(const MemoriesState *state) { (void)state; return 0; }
void Model_InitSlot(s32 slot, u8 *hmd, s32 size, s32 flag) { (void)slot; (void)hmd; (void)size; (void)flag; }

/* A packet run as the game's sort leaves it: each primitive a tag word (its
 * length in words in the top byte) and its GPU words. */
#define JUNK 0xffff1234u   /* the third corner's word: the half that must go, then the texels */
#define PAGE 0x0034u       /* the second corner's page word's own bits, in its upper half */
static u32 run[160];

/* Writes one primitive at `at`; returns its end. `second` and `third` get
 * where the page word (second corner) and the third corner's word are, for a
 * textured one: those hold their own values, the rest a marker per word. */
static unsigned primitive(unsigned at, unsigned op, unsigned *second, unsigned *third)
{
    unsigned length = (unsigned)Memories_GpuCommandWords((u32)op << 24), i, gouraud = (op & 0x10) ? 1 : 0;
    run[at] = length << 24;
    for (i = 1; i <= length; i++) run[at + i] = 0x11110000u + i;   /* a marker per word */
    run[at + 1] = (u32)op << 24;
    if (!(op & 4)) {
        *second = *third = 0;
        return at + 1 + length;
    }
    *second = at + 1 + 4 + gouraud;
    *third = at + 1 + 6 + 2 * gouraud;
    run[*second] = (u32)PAGE << 16 | 0x00ab;
    run[*third] = JUNK;
    return at + 1 + length;
}

static void stamped(int slot)
{
    static const unsigned ops[] = {0x24, 0x2c, 0x34, 0x3c, 0x26, 0x2e, 0x36, 0x3e};   /* flat, Gouraud; tri, quad; semi too */
    unsigned second[8], third[8], at = 0, i, bank = (unsigned)TEXTURE_BANK(slot), ignored;
    u32 copy[160];
    memset(run, 0, sizeof(run));
    for (i = 0; i < 8; i++) at = primitive(at, ops[i], &second[i], &third[i]);
    /* What is not a textured polygon is left as it is: an untextured one
     * (0x20, 0x38: the words the others' halves are in) and a sprite. */
    at = primitive(at, 0x20, &ignored, &ignored);
    at = primitive(at, 0x38, &ignored, &ignored);
    run[at] = 3u << 24;
    run[at + 1] = 0x64u << 24;
    run[at + 2] = JUNK;
    run[at + 3] = JUNK;
    at += 4;
    memcpy(copy, run, sizeof(copy));
    placed[slot] = -2;
    windows[slot] = 0;
    memcpy(edges[0].packet, run, 32);
    memcpy(edges[1].packet, run, 32);
    edge_count = 2;
    edges_from = 1;
    textures(slot, (s32)(uintptr_t)run, (s32)(uintptr_t)(run + at));
    for (i = 0; i < 8; i++) {
        EXPECT((run[third[i]] >> 16) == 0);                                       /* no fade */
        EXPECT((run[third[i]] & 0xffffu) == (JUNK & 0xffffu));                    /* its texels stay */
        EXPECT(run[second[i]] >> 16 == (PAGE | SOFT_GPU_BANK_TPAGE(bank)));       /* the bank, its page kept */
        EXPECT((run[second[i]] & 0xffffu) == 0xabu);                              /* its palette word's half stays */
        EXPECT(SoftGpu_FadeOf(run[third[i]] >> 16) == 0);
    }
    EXPECT(!memcmp(edges[0].packet, copy, 32) && !memcmp(edges[1].packet, run, 32)); /* the model's edge is as its polygons */
    edge_count = 0;
    for (i = 0; i < at; i++) {   /* nothing else changed, the tags included */
        unsigned changed = 0, j;
        for (j = 0; j < 8; j++) changed |= i == second[j] || i == third[j];
        if (!changed) EXPECT(run[i] == copy[i]);
    }
}

/* A mod's record beside a full frame. */
static void beside(void)
{
    const s32 base = (s32)(uintptr_t)gGraphics_abPacketBuffers;
    s32 saved = 0;
    int begun;
    memset(&fight, 0, sizeof(fight));
    for (int i = 0; i < 2; i++) {
        gModel_aSlots[i].is_active = 1;
        gModel_aSlots[i].entries = (void *)(uintptr_t)(PACKETS(i) + 0x1000);
    }
    BattleModels_Windows(10);
    BattleModels_Parsed((const void *)(uintptr_t)PACKETS(0), 29920, 1);
    BattleModels_Parsed((const void *)(uintptr_t)PACKETS(1), 40000, 1);
    EXPECT(fight.packets[0] == 30000 && fight.packets[1] == 40000);
    /* Two of the disc's: as ever, however little is left. */
    gModel_aSlots[0].model_id = 34, gModel_aSlots[1].model_id = 0;
    gGraphics_pPacketWorkCursor = base + 139000;
    EXPECT(BattleModels_BeginSort(0, &saved) == 0 && gGraphics_pPacketWorkCursor == base + 139000);
    /* A mod's in either: in the frame while it holds both and the rest. */
    gModel_aSlots[1].model_id = CARDS_MODEL_MOD_FIRST;
    gGraphics_pPacketWorkCursor = base + 17000;
    EXPECT(BattleModels_BeginSort(0, &saved) == 0);
    gGraphics_pPacketWorkCursor = base + 20000;
    begun = BattleModels_BeginSort(0, &saved);
    EXPECT(begun > 0 && gGraphics_pPacketWorkCursor == (s32)(uintptr_t)area && area_taken == 30000 + DRAW_SLACK);
    gGraphics_pPacketWorkCursor += 12000; /* what it drew stays taken, the rest goes back, and the frame is as it was */
    BattleModels_EndSort(begun, saved);
    EXPECT(gGraphics_pPacketWorkCursor == base + 20000 && area_taken == 12000);
    begun = BattleModels_BeginSort(1, &saved); /* nothing after it but the rest */
    EXPECT(begun == 0);
    gModel_aSlots[1].tint.bytes[3] = 5; /* each polygon twice */
    begun = BattleModels_BeginSort(1, &saved);
    EXPECT(begun > 0 && area_taken == 12000 + 80000 + DRAW_SLACK);
    BattleModels_EndSort(begun, saved);
    EXPECT(area_taken == 12000);
    /* The other buffer is measured from its own start. */
    gGraphics_bPacketBufferIndex = 1;
    gModel_aSlots[1].tint.bytes[3] = 0;
    gGraphics_pPacketWorkCursor = base + GRAPHICS_PACKET_BUFFER_SIZE + 17000;
    EXPECT(BattleModels_BeginSort(0, &saved) == 0);
    /* No area: in the frame while it alone fits, else not at all. */
    no_area = 1;
    gGraphics_pPacketWorkCursor = base + 2 * GRAPHICS_PACKET_BUFFER_SIZE - 33000;
    EXPECT(BattleModels_BeginSort(0, &saved) == 0);
    gGraphics_pPacketWorkCursor = base + 2 * GRAPHICS_PACKET_BUFFER_SIZE - 32000;
    EXPECT(BattleModels_BeginSort(0, &saved) < 0);
    EXPECT(!BattleModels_SortingMonster()); /* no EndSort comes: the field, drawn next, is not taken for a monster */
    no_area = 0;
    /* A model lent to the slot has its own way (model_service.c). */
    gModel_aSlots[0].entries = (void *)(uintptr_t)0x90000100u;
    EXPECT(BattleModels_BeginSort(0, &saved) == 0);
    gModel_aSlots[0].entries = (void *)(uintptr_t)(PACKETS(0) + 0x1000);
    /* A state from before they were counted. */
    memset(&fight, 0, sizeof(fight));
    begun = BattleModels_BeginSort(0, &saved);
    EXPECT(begun > 0 && area_taken == 12000 + UNCOUNTED + DRAW_SLACK);
    BattleModels_EndSort(begun, saved);
    area_taken = 0;
    gGraphics_bPacketBufferIndex = 0;
}

/* A model that reaches further than the game's table: its packets are all there, the furthest first, in the last entry. */
static void deep(void)
{
    static u32 tags[0x1000 + 1], packets[5][2];
    static const unsigned at[5] = {5, 0x1000, 0x3FFF, 0x3FFF, 0xFFF};
    static const int order[5] = {3, 2, 1, 4, -1}; /* of the last entry; what was there comes after */
    GsOT table = {0};
    u32 link;
    int k;
    for (int i = 0; i < 0x1000; i++) tags[i] = i ? (u32)(uintptr_t)&tags[i - 1] & LINK : LINK;
    tags[0x1000] = 0x12345678u;
    table.length = 14, table.org = (GsOT_TAG *)tags;
    gGraphics_apOrderingTables[2] = &table;
    gModel_aSlots[0].is_active = 1, gModel_aSlots[0].model_id = CARDS_MODEL_MOD_FIRST, gModel_aSlots[1].model_id = 3;
    gGraphics_pPacketWorkCursor = (s32)(uintptr_t)packets;
    BattleModels_Deep(0, 1);
    EXPECT((u32 *)table.org != tags);
    for (k = 0; k < 5; k++) { /* as a driver adds one */
        u32 *entry = (u32 *)table.org + at[k];
        packets[k][0] = 1u << 24 | (*entry & LINK);
        *entry = (*entry & ~LINK) | ((u32)(uintptr_t)packets[k] & LINK);
    }
    BattleModels_Deep(0, 0);
    EXPECT((u32 *)table.org == tags && tags[0x1000] == 0x12345678u);
    link = tags[0xFFF];
    for (k = 0; order[k] >= 0; k++) {
        EXPECT((link & LINK) == ((u32)(uintptr_t)packets[order[k]] & LINK));
        link = packets[order[k]][0];
        EXPECT(link >> 24 == 1);
    }
    EXPECT((link & LINK) == ((u32)(uintptr_t)&tags[0xFFE] & LINK)); /* and on through the table */
    EXPECT((tags[5] & LINK) == ((u32)(uintptr_t)packets[0] & LINK) && (packets[0][0] & LINK) == ((u32)(uintptr_t)&tags[4] & LINK));
    gModel_aSlots[0].entries = (void *)(uintptr_t)0x90000100u; /* lent: whoever draws it has a table */
    BattleModels_Deep(0, 1);
    EXPECT((u32 *)table.org == tags);
    gModel_aSlots[0].entries = (void *)(uintptr_t)(PACKETS(0) + 0x1000);
    EXPECT(BattleModels_ModsFight());
    gModel_aSlots[0].is_active = 0;
    EXPECT(!BattleModels_ModsFight());
    gModel_aSlots[0].is_active = 1;
    gModel_aSlots[0].model_id = 3; /* two of the disc's: the game's own table */
    EXPECT(!BattleModels_ModsFight());
    BattleModels_Deep(0, 1);
    EXPECT((u32 *)table.org == tags);
    BattleModels_Deep(0, 0);
    EXPECT((u32 *)table.org == tags);
}

static int steps_until_out(int most)
{
    for (int i = 1; i <= most; i++) {
        BattleModels_Watch();
        if (gModel_bPresentationPhase == PHASE_FADE_OUT) return i;
    }
    return 0;
}

/* A fight that waits for good goes on to its end; the disc's own fights are nobody's business. */
static void watched(void)
{
    memset(&fight, 0, sizeof(fight));
    gModel_aSlots[0].model_id = CARDS_MODEL_MOD_FIRST + 7, gModel_aSlots[1].model_id = 3;
    gModel_aSlots[1].animation_duration_rows[4].max = 400;
    gModel_bPresentationPhase = 17;
    EXPECT(steps_until_out(5000) == 2202); /* the first sees the phase; 4,400 frames of two, and one more */
    gModel_bPresentationPhase = 17; /* a phase that goes on in time, again and again */
    EXPECT(!steps_until_out(1990));
    gModel_bPresentationPhase = 18;
    EXPECT(!steps_until_out(1990));
    step = 1; /* in frames of the game's clock, not in calls */
    gModel_bPresentationPhase = 19;
    EXPECT(steps_until_out(5000) == 4402);
    step = 2;
    for (int phase = -2; phase < PHASE_FIRST; phase++) { /* loading */
        gModel_bPresentationPhase = (s8)phase;
        EXPECT(!steps_until_out(5000));
    }
    gModel_bPresentationPhase = 6;
    gModel_aSlots[1].is_active = 0;
    EXPECT(!steps_until_out(5000));
    gModel_aSlots[1].is_active = 1;
    gModel_aSlots[0].model_id = 700;
    EXPECT(!steps_until_out(5000));
    gModel_bPresentationPhase = 41; /* fading already */
    gModel_aSlots[0].model_id = CARDS_MODEL_MOD_FIRST;
    EXPECT(!steps_until_out(5000));
}

/* Bigger models: each slot draws from the start of its own room in every frame, up to the one limit and twice in the fade. */
static void roomy(void)
{
    const u32 start = (u32)(uintptr_t)rooms;
    s32 saved = 0;
    int i, begun;
    have_arenas = 1;
    for (i = 0; i < 2; i++) {
        gModel_aSlots[i].is_active = 1;
        gModel_aSlots[i].animation_snapshot_buffer = (void *)(arenas[i] + 64);
        BattleModels_Parsed(arenas[i] + 4, MODEL_PACKETS_MOST, 10);
    }
    BattleModels_BeginFrame();
    EXPECT(BattleModels_RoomFrom() == sizeof(rooms)); /* a state has none of it */
    gGraphics_pPacketWorkCursor = 1234;
    begun = BattleModels_BeginSort(1, &saved);
    EXPECT(begun == 2 && gGraphics_pPacketWorkCursor == (s32)(start + MODEL_PACKETS_ROOM));
    gGraphics_pPacketWorkCursor += MODEL_PACKETS_MOST;
    BattleModels_EndSort(begun, saved);
    EXPECT(gGraphics_pPacketWorkCursor == 1234 && BattleModels_RoomFrom() == MODEL_PACKETS_ROOM);
    EXPECT(BattleModels_Insufficient(0, 5) == 0 && BattleModels_Insufficient(0, 1) == 0); /* room for each polygon twice */
    EXPECT(BattleModels_Insufficient(1, 1) == 0 && BattleModels_Insufficient(1, 5) == 1); /* half is taken in this frame */
    gModel_aSlots[1].tint.bytes[7] = 5; /* going over into the fade: a second drawing would pass the room */
    EXPECT(BattleModels_BeginSort(1, &saved) == -1 && gGraphics_pPacketWorkCursor == 1234);
    gModel_aSlots[1].tint.bytes[3] = 1; /* a tint of its own comes first, and draws once */
    begun = BattleModels_BeginSort(1, &saved);
    EXPECT(begun == 2);
    BattleModels_EndSort(begun, saved);
    gModel_aSlots[1].tint.bytes[3] = 5;
    EXPECT(BattleModels_BeginSort(1, &saved) == -1);
    memset(&gModel_aSlots[1].tint, 0, sizeof(gModel_aSlots[1].tint));
    begun = BattleModels_BeginSort(0, &saved);
    EXPECT(begun == 1 && gGraphics_pPacketWorkCursor == (s32)start);
    gGraphics_pPacketWorkCursor += 400;
    BattleModels_EndSort(begun, saved);
    EXPECT(!BattleModels_RoomFrom());
    begun = BattleModels_BeginSort(0, &saved); /* a tint draws some of it again, after the first */
    EXPECT(begun == 1 && gGraphics_pPacketWorkCursor == (s32)start + 400);
    BattleModels_EndSort(begun, saved);
    gGraphics_bPacketBufferIndex ^= 1;
    BattleModels_BeginFrame();
    begun = BattleModels_BeginSort(0, &saved);
    EXPECT(begun == 1 && gGraphics_pPacketWorkCursor == (s32)start); /* the same place in the other buffer's frame */
    BattleModels_EndSort(begun, saved);
    for (i = 0; i < 2; i++) gModel_aSlots[i].animation_snapshot_buffer = NULL;
    have_arenas = 0;
}

/* Slot 2's model, the ground: when it may be a pose, and when what was taken of it is forgotten. */
static int asked_for_the_ground(void)
{
    s32 saved;
    asked = -1;
    EXPECT(BattleModels_BeginSort(2, &saved) == 0);
    BattleModels_EndSort(0, saved);
    return asked == GPU_MODEL_SLOT(2);
}

static void ground(void)
{
    static GsOT table;
    static GsOT_TAG tags[64];
    int before = forgotten[2];
    table.length = 6;
    table.org = tags;
    gModel_aSlots[2].is_active = 1;
    EXPECT(!asked_for_the_ground()); /* no table */
    gGraphics_apOrderingTables[3] = &table;
    EXPECT(asked_for_the_ground());
    gModel_dwFogDrawFlags = 2; /* the board opens, in sorted order */
    EXPECT(!asked_for_the_ground());
    gModel_dwFogDrawFlags = 0;
    unmirrored = 1; /* a mod's field, whose drivers turn a strip's texels round */
    EXPECT(!asked_for_the_ground());
    unmirrored = 0;
    gModel_aSlots[2].is_active = 0;
    EXPECT(!asked_for_the_ground());
    BattleModels_Parsed((const void *)(uintptr_t)PACKETS(0), 1000, 1); /* a monster is loaded beside it */
    EXPECT(forgotten[2] == before);
    BattleModels_Parsed(tags, 1000, 1);
    EXPECT(forgotten[2] == before + 1);
}

int main(void)
{
    stamped(0);   /* bank 17 */
    stamped(1);   /* bank 18 */
    for (s32 slot = 0; slot < 4; slot++) { /* a monster's slot, and not the field's, only while it is sorted */
        s32 kept = 0, begun = BattleModels_BeginSort(slot, &kept);
        EXPECT(begun == 0 && BattleModels_SortingMonster() == (slot < 2));
        BattleModels_EndSort(begun, kept);
        EXPECT(!BattleModels_SortingMonster());
    }
    beside();
    deep();
    watched();
    roomy();
    ground();
    if (failures) return 1;
    puts("battle_models_stamp_test: ok");
    return 0;
}
