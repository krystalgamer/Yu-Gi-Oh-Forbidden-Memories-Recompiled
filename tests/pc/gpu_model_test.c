/* Models the GPU draws (src/pc/render/gpu_model.c) without a disc: models made
 * of random records of every kind the game's drivers know go through the real
 * drivers (src/pc/overrides/model_polygon_drivers.c) as ever, then as a mesh is
 * taken from them, then as poses. What a pose stands for must be what the
 * drivers left: the packet cursor, the packets of a save state byte for byte,
 * the list the GPU is sent, and VRAM, whether the marker is rastered as it comes
 * or held and settled (src/pc/render/soft_gpu.c).
 *
 * Packets link by 24-bit addresses, so they are mapped where the console has
 * RAM, and the program is a 32-bit one (CMakeLists.txt). */
#include "types.h"
#include "pc/compat/gte.h"
#include "pc/compat/pgxp.h"
#include "pc/render/gpu_model.h"
#include "pc/render/soft_gpu.h"
#include "pc/render/texture_dump.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static int failures;
#define EXPECT(condition)                                                        \
    do {                                                                         \
        if (!(condition)) {                                                      \
            if (failures++ < 20) fprintf(stderr, "gpu_model_test:%d: %s\n", __LINE__, #condition); \
        }                                                                        \
    } while (0)

/* --- what the units need of the rest ------------------------------------- */
u32 gGraphics_pPacketWorkCursor;
u32 gModel_dwPolyFt3Template, gModel_dwPolyFt4Template, gModel_dwPolyGt3Template, gModel_dwPolyGt4Template;
u32 gModel_dwPolyFt3SemiTemplate, gModel_dwPolyFt4SemiTemplate, gModel_dwPolyGt3SemiTemplate, gModel_dwPolyGt4SemiTemplate;
u32 gModel_dwTpageBlendRateBits, gModel_dwSecondPassClutBits, gModel_dwLitColorCacheBase;
u32 gModel_dwLineF3Template, gModel_dwLineF4Template, gModel_dwDrawModeTemplate;
s8 gModel_bCurrentDrawMode, gModel_bBlendRateActive;
/* A mod's field whose centre is not mirrored: the texels of the field's quads are turned, not a monster's. */
int Fields_UnmirrorCentre(void) { return 1; }
int BattleModels_SortingMonster(void) { return 1; }
void Fields_UnmirrorQuadUV(unsigned short *uv, const int *z) { (void)z; uv[0] ^= 0x1111; }
int TextureDump_Enabled;
int (*TextureDump_Prepare)(int page_x, int page_y, int depth, int clut_x, int clut_y, int u, int v);
uint32_t *TextureDump_Tags;
uint8_t TextureDump_Clean[TEXTURE_CLEAN_COLUMNS * SOFT_GPU_HEIGHT];
uint16_t *TextureDump_Shadow;
unsigned TextureDump_TouchCount(void) { return 0; }
void TextureDump_Init(void) {}

void Model_GpuUnit(const u32 *ot, u32 shift);
#define KINDS(X) \
    X(Model_DrawFt3Primitives, 0) X(Model_DrawGt3Primitives, 1) X(Model_DrawFt4Primitives, 2) X(Model_DrawGt4Primitives, 3) \
    X(Model_DrawFt3WindowRecordPrimitives, 4) X(Model_DrawGt3WindowRecordPrimitives, 5) \
    X(Model_DrawFt4WindowRecordPrimitives, 6) X(Model_DrawGt4WindowRecordPrimitives, 7) \
    X(Model_DrawTwoSidedFt3Primitives, 0) X(Model_DrawTwoSidedGt3Primitives, 1) \
    X(Model_DrawTwoSidedFt4Primitives, 2) X(Model_DrawTwoSidedGt4Primitives, 3) \
    X(Model_DrawTwoSidedFt3WindowRecordPrimitives, 4) X(Model_DrawTwoSidedGt3WindowRecordPrimitives, 5) \
    X(Model_DrawTwoSidedFt4WindowRecordPrimitives, 6) X(Model_DrawTwoSidedGt4WindowRecordPrimitives, 7) \
    X(Model_DrawSemiFt3Primitives, 0) X(Model_DrawSemiGt3Primitives, 1) X(Model_DrawSemiFt4Primitives, 2) \
    X(Model_DrawSemiGt4Primitives, 3) X(Model_DrawSemiFt3WindowRecordPrimitives, 4) \
    X(Model_DrawSemiGt3WindowRecordPrimitives, 5) X(Model_DrawSemiFt4WindowRecordPrimitives, 6) \
    X(Model_DrawSemiGt4WindowRecordPrimitives, 7) X(Model_DrawTwoSidedSemiFt3Primitives, 0) \
    X(Model_DrawTwoSidedSemiGt3Primitives, 1) X(Model_DrawTwoSidedSemiFt4Primitives, 2) \
    X(Model_DrawTwoSidedSemiGt4Primitives, 3) X(Model_DrawTwoSidedSemiFt3WindowRecordPrimitives, 4) \
    X(Model_DrawTwoSidedSemiGt3WindowRecordPrimitives, 5) X(Model_DrawTwoSidedSemiFt4WindowRecordPrimitives, 6) \
    X(Model_DrawTwoSidedSemiGt4WindowRecordPrimitives, 7) \
    X(Model_DrawSharedGt3Primitives, 9) X(Model_DrawSharedGt4Primitives, 11) \
    X(Model_DrawSharedGt3WindowRecordPrimitives, 13) X(Model_DrawSharedGt4WindowRecordPrimitives, 15) \
    X(Model_DrawSharedTwoSidedGt3Primitives, 9) X(Model_DrawSharedTwoSidedGt4Primitives, 11) \
    X(Model_DrawSharedTwoSidedGt3WindowRecordPrimitives, 13) X(Model_DrawSharedTwoSidedGt4WindowRecordPrimitives, 15) \
    X(Model_DrawSharedSemiGt3Primitives, 9) X(Model_DrawSharedSemiGt4Primitives, 11) \
    X(Model_DrawSharedSemiGt3WindowRecordPrimitives, 13) X(Model_DrawSharedSemiGt4WindowRecordPrimitives, 15) \
    X(Model_DrawSharedTwoSidedSemiGt3Primitives, 9) X(Model_DrawSharedTwoSidedSemiGt4Primitives, 11) \
    X(Model_DrawSharedTwoSidedSemiGt3WindowRecordPrimitives, 13) X(Model_DrawSharedTwoSidedSemiGt4WindowRecordPrimitives, 15)
#define DECLARE(name, shape) u32 *name(u32 *scratch);
KINDS(DECLARE)
#undef DECLARE
u32 *Model_PrepareSharedPrimitiveCaches(u32 *scratch);
u32 *Model_DrawFt3Wireframes(u32 *scratch);
/* `shape`: 1 a normal a corner, 2 a quad, 4 a window, 8 shared. */
static const struct Driver { u32 *(*draw)(u32 *); int shape; } drivers[] = {
#define ROW(name, shape) {name, shape},
    KINDS(ROW)
#undef ROW
};
#define DRIVERS ((int)(sizeof(drivers) / sizeof(drivers[0])))

/* --- a model --------------------------------------------------------------- */
#define RAM ((u8 *)0x80200000u)
#define RAM_SIZE 0x200000u
#define TAGS ((u32 *)RAM)
#define OWN_TAGS ((u32 *)(RAM + 0x110000)) /* the game's table, where the drivers sort into a longer copy of it (BattleModels_Deep) */
static u32 *sort_into = TAGS, *own_table = TAGS;
#define ENTRIES 0x4000
#define PACKETS (RAM + 0x10020)
#define PACKETS_SIZE 0xF0000u
#define ARENA (RAM + 0x140000)
#define BANK 5
static int bank_now = BANK; /* 0: VRAM's textures, as the game's own monsters have them, and nothing stamps their packets */
#define LINK 0xffffffu
#define OWN 0x1000 /* the entries of the game's own table */
#define END LINK

enum { UNITS = 7, VECTORS = 24, BLOCKS = 4, RECORDS = 9, RESULTS = 64 };
typedef struct Unit {
    s16 vertices[VECTORS][4], normals[VECTORS][4];
    u32 pre[8]; /* a driver's word and the pre-pass's primitive */
    int blocks, driver[BLOCKS], count[BLOCKS];
    u32 primitive[BLOCKS][2];
    u8 records[BLOCKS][RECORDS * 32] __attribute__((aligned(4)));
    u32 matrix[13];
} Unit;
static Unit *units;
static u32 *projected, *lit; /* the pre-pass's results, all the units' */
static u32 *cache;           /* the lights a slot keeps, by the normal's number (gModel_dwLitColorCacheBase) */
static int kept_light;       /* mode 0: they are kept from when it was lit (mode 1), as a battle's monsters' are */
static u32 view[14];

static uint32_t seed = 1;
static int any(int n)
{
    seed = seed * 1664525u + 1013904223u;
    return (int)((seed >> 8) % (unsigned)n);
}
static int between(int a, int b) { return a + any(b - a + 1); }

static void put16(u8 *p, int v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }

/* A vector's number as a polygon of unit `u` has it: its own, or a result of a pre-pass so far. */
static int corner(int u) { return u % 2 ? (1 + 2 * any(u / 2 + 1)) * VECTORS + any(VECTORS) : any(VECTORS); }

static int no_low_pages; /* no texture where the picture is drawn */
static int few_looks;    /* as many palettes, pages and windows as a mesh keeps what it reads of (GPU_MODEL_READS) */
/* `wild`: matrices and depths past what a model on the field has, so that every
 * flag of the GTE is met. */
static void make_model(int wild)
{
    int u, b, i, k;
    for (u = 0; u < UNITS; u++) {
        Unit *unit = &units[u];
        const int joined = u % 2; /* its polygons take corners from the units before it */
        memset(unit, 0, sizeof(*unit));
        for (i = 0; i < VECTORS; i++) {
            const int reach = wild && !any(6) ? 32767 : 220;
            for (k = 0; k < 3; k++) {
                unit->vertices[i][k] = (s16)between(-reach, reach);
                unit->normals[i][k] = (s16)between(-4096, 4096);
            }
        }
        unit->pre[1] = VECTORS;
        unit->pre[3] = (u32)(u * VECTORS);
        unit->pre[4] = VECTORS;
        unit->pre[6] = (u32)(u * VECTORS);
        unit->blocks = between(1, BLOCKS);
        for (b = 0; b < unit->blocks; b++) {
            int shape;
            do unit->driver[b] = any(DRIVERS); while ((drivers[unit->driver[b]].shape >= 8) != joined);
            shape = drivers[unit->driver[b]].shape;
            unit->count[b] = between(1, RECORDS);
            unit->primitive[b][0] = (u32)unit->count[b] << 16;
            unit->primitive[b][1] = (u32)(unit->records[b] - (u8 *)unit) / 4;
            for (i = 0; i < unit->count[b]; i++) {
                const int quad = shape >> 1 & 1, gouraud = shape & 1, corners = quad ? 4 : 3;
                u8 *r = unit->records[b] + i * ((quad ? (gouraud ? 0x1c : 0x18) : (gouraud ? 0x18 : 0x14)) + (shape & 4));
                int last[4];
                if (shape & 4) {
                    u32 window = 0xe2000000u | (u32)any(4) | (u32)any(4) << 5 | (u32)any(4) << 10 | (u32)any(4) << 15;
                    if (few_looks) window = 0xe2000000u | 1u | 2u << 5 | 1u << 10 | 2u << 15;
                    memcpy(r, &window, 4);
                    r += 4;
                }
                for (k = 0; k < corners; k++) put16(r + k * 4, any(0x10000));
                put16(r + 2, (0xF0 + any(16)) << 6 | (any(2) ? 0x20 : 0) | any(2) * 16 % 16);
                if (few_looks) put16(r + 2, (0xF0 + any(4)) << 6 | (any(2) ? 0x20 : 0));
                put16(r + 6, any(few_looks ? 2 : 4) | (any(4) || no_low_pages ? 0x10 : 0) | (any(4) ? 0 : any(4) << 5) | (any(5) ? 0x80 : 0));
                put16(r + 10, (int)(seed >> 9)); /* beside the third corner's texels: a bank's are stamped over it */
                for (k = 0; k < corners; k++) last[k] = corner(u);
                if (gouraud) {
                    for (k = 0; k < corners; k++) {
                        put16(r + 2 * (quad && k == 0 ? 5 : 6 + k * 2), corner(u));
                        put16(r + 2 * (7 + k * 2), last[k]);
                    }
                } else {
                    put16(r + 2 * (quad ? 7 : 6), corner(u));
                    for (k = 0; k < corners; k++) put16(r + 2 * ((quad ? 8 : 7) + k), last[k]);
                }
            }
        }
    }
}

static u32 pair(int a, int b) { return (u16)a | (u32)(u16)b << 16; }

static int far_away;
static void make_pose(int wild)
{
    int u, i;
    for (u = 0; u < UNITS; u++) {
        u32 *m = units[u].matrix;
        const int reach = wild && !any(5) ? 32767 : far_away ? 500 : 4096;
        for (i = 0; i < 4; i++) {
            m[i] = pair(between(-reach, reach), between(-reach, reach));
            m[8 + i] = pair(between(-4096, 4096), between(-4096, 4096));
        }
        m[4] = (u32)between(-reach, reach);
        m[12] = (u32)between(-4096, 4096);
        m[5] = (u32)between(-300, 300);
        m[6] = (u32)between(-200, 200);
        m[7] = (u32)(wild && !any(4) ? between(-900, 40000) : far_away ? between(9000, 15000) : between(500, 2600));
    }
    view[0] = pair(between(-4096, 4096), between(-4096, 4096)); /* the lights' colours */
    for (i = 1; i < 4; i++) view[i] = pair(between(0, 4096), between(0, 4096));
    view[4] = (u32)between(0, 4096);
    for (i = 5; i < 8; i++) view[i] = (u32)between(0, 0x900);
    view[8] = 160u << 16;
    view[9] = 108u << 16;
    view[10] = (u32)(wild ? between(100, 60000) : 512);
    view[11] = (u32)between(-3000, 3000);
    view[12] = (u32)(!wild ? 0x1400000 : any(2) ? any(0x7fffffff) : 0x7fffffff - any(0x1000000)); /* a cue that overflows */
    view[13] = pair(0x555, 0x400);
}

/* The slot's tint, as Model_DrawSlot has it (MODEL_STAMP_TEMPLATES). `blend` 0 none, 1 to 4 the console's modes, 5 twice. */
static void tint(u32 color, int blend)
{
    static const u32 bits[6] = {0, 0, 0x200000, 0x400000, 0x600000, 0x200000};
    color |= blend ? 0x02000000u : 0;
    gModel_dwPolyFt3Template = color | 0x24000000u;
    gModel_dwPolyFt4Template = color | 0x2C000000u;
    gModel_dwPolyGt3Template = color | 0x34000000u;
    gModel_dwPolyGt4Template = color | 0x3C000000u;
    gModel_dwPolyFt3SemiTemplate = color | 0x26000000u;
    gModel_dwPolyFt4SemiTemplate = color | 0x2E000000u;
    gModel_dwPolyGt3SemiTemplate = color | 0x36000000u;
    gModel_dwPolyGt4SemiTemplate = color | 0x3E000000u;
    gModel_dwLineF3Template = color | 0x4A000000u;
    gModel_dwLineF4Template = color | 0x4E000000u;
    gModel_dwTpageBlendRateBits = bits[blend];
    gModel_dwSecondPassClutBits = blend == 5 ? 0x3C200000u : 0;
    gModel_bBlendRateActive = blend >= 1 && blend <= 4;
}

/* --- drawing it ------------------------------------------------------------ */
static void clear_table(void)
{
    int i;
    for (i = 1; i < ENTRIES; i++) TAGS[i] = (u32)(uintptr_t)&TAGS[i - 1] & LINK;
    TAGS[0] = END;
}

/* A driver that leaves out what is turned from us, and the one that has two sides instead (KINDS' order). */
static int cull_of(int driver) { return driver < 32 ? !(driver & 8) : !((driver - 32) & 4); }
static int twin_of(int driver) { return driver < 32 ? driver | 8 : ((driver - 32) | 4) + 32; }
static int two_sided; /* all are drawn by those */
static void drew_block(u32 from, int driver, int joined);

static int unknown_at = -1; /* the unit after whose first block the drivers have the model after all */
static int outline_at = -1; /* the unit an outline is drawn in, which nothing takes for a model */

/* What GsSortUnit does over Model_DrawSlot's units. */
static void draw_model(void)
{
    u32 table[5] = {14, (u32)(uintptr_t)sort_into, 0, 0, 0}, scratch[16];
    int u, b, i;
    for (u = 0; u < UNITS; u++) {
        Unit *unit = &units[u];
        const int joined = u % 2;
        for (i = 0; i < 13; i++) Memories_GteWriteControl((unsigned)i, unit->matrix[i]);
        for (i = 0; i < 3; i++) Memories_GteWriteControl(13u + (unsigned)i, view[5 + i]);
        for (i = 0; i < 5; i++) Memories_GteWriteControl(16u + (unsigned)i, view[i]);
        Memories_GteWriteControl(24, view[8]);
        Memories_GteWriteControl(25, view[9]);
        Memories_GteWriteControl(26, view[10]);
        Memories_GteWriteControl(27, view[11]);
        Memories_GteWriteControl(28, view[12]);
        Memories_GteWriteControl(29, view[13] & 0xffffu);
        Memories_GteWriteControl(30, view[13] >> 16);
        memset(scratch, 0, sizeof(scratch));
        scratch[1] = (u32)(uintptr_t)table;
        scratch[2] = 0;
        scratch[4] = gGraphics_pPacketWorkCursor;
        Model_GpuUnit(table, scratch[2]);
        if (joined) { /* vertices, results, normals, results */
            u32 *next;
            scratch[0] = (u32)(uintptr_t)unit->pre;
            scratch[6] = (u32)(uintptr_t)unit->vertices;
            scratch[7] = (u32)(uintptr_t)projected;
            scratch[8] = (u32)(uintptr_t)unit->normals;
            scratch[9] = (u32)(uintptr_t)lit;
            next = Model_PrepareSharedPrimitiveCaches(scratch);
            EXPECT(next == unit->pre + 7);
        }
        for (b = 0; b < unit->blocks; b++) {
            u32 *next;
            scratch[0] = (u32)(uintptr_t)unit->primitive[b];
            scratch[4] = gGraphics_pPacketWorkCursor;
            scratch[5] = (u32)(uintptr_t)unit;
            scratch[6] = joined ? 0 : (u32)(uintptr_t)unit->vertices;
            scratch[7] = joined ? (u32)(uintptr_t)projected : (u32)(uintptr_t)unit->normals;
            scratch[9] = (u32)(uintptr_t)lit;
            next = drivers[two_sided ? twin_of(unit->driver[b]) : unit->driver[b]].draw(scratch);
            if (two_sided) drew_block(scratch[4], unit->driver[b], joined);
            EXPECT(next == unit->primitive[b] + 2);
            if (u == unknown_at && !b) GpuModel_Unknown();
        }
        if (u == outline_at && !joined) {
            u32 none[2] = {1u << 16, unit->primitive[0][1]};
            scratch[0] = (u32)(uintptr_t)none;
            scratch[4] = gGraphics_pPacketWorkCursor;
            Model_DrawFt3Wireframes(scratch);
        }
    }
}

static void light_mode(void)
{
    gModel_bCurrentDrawMode = kept_light ? 0 : 4;
    gModel_dwLitColorCacheBase = kept_light ? (u32)(uintptr_t)cache : 0;
}

/* The game lights the model and keeps it; nothing is drawn. */
static void keep_lights(void)
{
    const u32 cursor = gGraphics_pPacketWorkCursor;
    gModel_bCurrentDrawMode = 1;
    gModel_dwLitColorCacheBase = (u32)(uintptr_t)cache;
    draw_model();
    EXPECT(gGraphics_pPacketWorkCursor == cursor);
    light_mode();
}

/* As an attack's effects: flat triangles in entries of their own choosing, sorted after the model. */
static struct { int entry; u32 color; } extras[300];
static int extra_count;
static void draw_extras(void)
{
    int i;
    for (i = 0; i < extra_count; i++) {
        u32 *p = (u32 *)(uintptr_t)gGraphics_pPacketWorkCursor, *tag = &own_table[extras[i].entry];
        p[0] = 4u << 24 | (*tag & LINK);
        p[1] = 0x20000000u | extras[i].color;
        p[2] = pair(60 + i % 12 * 8, 40);
        p[3] = pair(140 + i % 12 * 8, 60);
        p[4] = pair(70 + i % 12 * 8, 170);
        *tag = (*tag & ~LINK) | ((u32)(uintptr_t)p & LINK);
        gGraphics_pPacketWorkCursor += 20;
    }
}

/* model_service.c's stamp_bank, for these packets. */
static void stamp(u32 from, u32 to, int bank, int fade, int solid)
{
    while (from < to) {
        u32 *p = (u32 *)(uintptr_t)from;
        const unsigned words = p[0] >> 24;
        unsigned at = p[1] >> 24 == 0xe2 ? 2 : 1;
        const unsigned op = p[at] >> 24, corners = op & 8 ? 4 : 3;
        unsigned c, i = at + 1;
        for (c = 0; (op & 0xe4) == 0x24 && c < corners; c++) {
            if ((op & 0x10) && c) i++;
            i++;
            if (c == 0 && solid) p[i] = (p[i] & 0xffffu) | GpuModel_SolidClut(p[i] >> 16) << 16;
            if (c == 1) p[i] |= (u32)SOFT_GPU_BANK_TPAGE(bank) << 16;
            if (c == 2) p[i] = (p[i] & 0xffffu) | (fade ? SOFT_GPU_FADE | (u32)fade : 0u) << 16;
            i++;
        }
        from += 4 * (words + 1);
    }
}

/* As the service leaves them (model_service.c, flatten): chained to one another, not through the table's empty entries. */
static u32 flat;
static void flatten(void)
{
    u32 *last = &flat;
    int i;
    flat = END;
    if (!bank_now) { /* the game's own table stays one: the list goes through every entry */
        flat = (u32)(uintptr_t)&TAGS[ENTRIES - 1] & LINK;
        return;
    }
    for (i = ENTRIES - 1; i >= 0; i--) {
        const u32 stop = i ? (u32)(uintptr_t)&TAGS[i - 1] & LINK : END;
        u32 link = TAGS[i] & LINK;
        while (link != stop) {
            *last = (*last & ~LINK) | link;
            last = (u32 *)(uintptr_t)(0x80000000u | link);
            link = *last & LINK;
        }
    }
    *last |= LINK;
}

#define LIST_WORDS 200000
/* The packets as DrawOTag collects them. */
static size_t collect(u32 *out)
{
    size_t n = 0;
    u32 link = flat & LINK;
    while (link != END) {
        const u32 *p = (const u32 *)(uintptr_t)(0x80000000u | link);
        unsigned words;
        if ((0x80000000u | link) - (u32)(uintptr_t)RAM >= RAM_SIZE) {
            EXPECT(!"the list's links lead to its packets");
            return n;
        }
        words = p[0] >> 24;
        if (n + words > LIST_WORDS) {
            EXPECT(!"the list ends");
            return n;
        }
        memcpy(out + n, p + 1, words * 4);
        n += words;
        link = p[0] & LINK;
    }
    return n;
}

/* --- the GPU ---------------------------------------------------------------- */
/* As the service begins a drawing: the models lie in the arena. */
static int begin(int model, int bank, int fade, int solid, int verify)
{
    const int how = GpuModel_Begin(model, bank, fade, solid, verify, (u32)(uintptr_t)ARENA, RAM + RAM_SIZE - ARENA);
    if (how && model >= GPU_MODEL_SLOT(0)) GpuModel_Table((u32)(uintptr_t)own_table, OWN);
    return how;
}
static u32 state_words[6] = {0xe1000000u, 0xe2000000u, 0xe3000000u, 0xe4000000u | 319u | 239u << 10, 0xe5000000u, 0xe6000000u};
static void none_gp0(const uint32_t *w, size_t n) { (void)w; (void)n; }
static void none_load(int x, int y, int w, int h, const uint16_t *p) { (void)x; (void)y; (void)w; (void)h; (void)p; }
static void none_move(int a, int b, int c, int d, int w, int h) { (void)a; (void)b; (void)c; (void)d; (void)w; (void)h; }
static void none_fill(int x, int y, int w, int h, uint32_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static void none_resync(int s, const uint32_t w[6]) { (void)s; (void)w; }
static void none_patch(int x, int y, int w, int h, const uint16_t *p) { (void)x; (void)y; (void)w; (void)h; (void)p; }
static const SoftGpuRecorder recorder = {none_gp0, none_load, none_move, none_fill, none_resync, NULL, NULL, none_patch};

static void clear_screen(void)
{
    SoftGpu_Gp0(state_words, 6);
    SoftGpu_Fill(0, 0, 320, 240, 0x402010);
}

static u16 vram_of[1024 * 512];
/* VRAM and the state a list leaves. */
static void draw_list(const u32 *list, size_t words, u16 *vram, u32 state[6])
{
    clear_screen();
    EXPECT(SoftGpu_Gp0(list, words) == words);
    SoftGpu_StateWords(state);
    memcpy(vram, SoftGpu_Vram(), sizeof(vram_of));
}

static void fill_bank(void)
{
    u16 *bank = SoftGpu_Bank(BANK);
    int x, y, i;
    for (i = 0; i < 1024 * 512; i++) bank[i] = any(6) ? (u16)any(0x10000) : 0;
    for (i = 0; i < 2; i++)
        for (y = 0xF0; y < 0x100; y++)
            for (x = 0; x < 0x100; x++) {
                const u16 c = bank[y * 1024 + (i ? 0x200 : 0) + x];
                bank[(y + 0x100) * 1024 + 0x200 + i * 0x100 + x] = c ? c | 0x8000u : 0;
            }
    SoftGpu_BankWritten(BANK);
}

/* VRAM's lower half and the palettes' rows, where the models' textures are. */
static u16 texels[1024 * 272];
static void fill_vram(void)
{
    int i;
    for (i = 0; i < 1024 * 272; i++) texels[i] = any(6) ? (u16)any(0x10000) : 0;
    SoftGpu_Load(0, 240, 1024, 272, texels);
}

static u8 packets_as_ever[PACKETS_SIZE];
static u32 tags_as_ever[ENTRIES], results_as_ever[UNITS * VECTORS * 4]; /* the table, and what the pre-pass left */
static unsigned tables_same;
static u32 list_as_ever[LIST_WORDS], list_now[LIST_WORDS];
static u16 vram_as_ever[1024 * 512];
static unsigned posed_models, markers, polygons;

static u32 sort_as_ever(int fade, int solid, int with_extras, int linked)
{
    memset(PACKETS, 0x5a, PACKETS_SIZE);
    memset(projected, 0, (size_t)UNITS * VECTORS * 8);
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    draw_model();
    if (with_extras) draw_extras();
    if (bank_now) stamp((u32)(uintptr_t)PACKETS, gGraphics_pPacketWorkCursor, bank_now, fade, solid);
    if (linked) flatten();
    return gGraphics_pPacketWorkCursor;
}

static void bounds_of(const u32 *from, const u32 *to, int out[4])
{
    out[0] = out[1] = 0x7fff;
    out[2] = out[3] = -0x7fff;
    while (from < to) {
        const unsigned words = from[0] >> 24;
        unsigned at = from[1] >> 24 == 0xe2 ? 2 : 1, op = from[at] >> 24, corners = op & 8 ? 4 : 3, i = at + 1, c;
        for (c = 0; c < corners; c++, i += 2) {
            int x, y;
            if ((op & 0x10) && c) i++;
            x = (s16)from[i];
            y = (s16)(from[i] >> 16);
            out[0] = x < out[0] ? x : out[0];
            out[1] = y < out[1] ? y : out[1];
            out[2] = x > out[2] ? x : out[2];
            out[3] = y > out[3] ? y : out[3];
        }
        from += words + 1;
    }
}

/* One drawing of the model as ever, and one as a pose. `model` is the service's place. */
static void check_drawing(int model, int color, int blend, int fade, int hold)
{
    const int solid = blend != 0 && bank_now, bits = blend ? blend - 1 : 0;
    u32 ever, state_ever[6], state_now[6];
    size_t words, now;
    int bounds[4], begun, bytes, i, both, nearest = ENTRIES;
    static u8 markers_kept[PACKETS_SIZE];
    tint((u32)color, blend);
    light_mode();

    ever = sort_as_ever(fade, solid, 0, 0);
    bounds_of((const u32 *)PACKETS, (const u32 *)(uintptr_t)ever, bounds);
    for (i = ENTRIES - 1; i >= 0; i--)
        if ((TAGS[i] & LINK) != (i ? (u32)(uintptr_t)&TAGS[i - 1] & LINK : END)) nearest = i;
    /* The effects lie among its polygons, some in the same entries. */
    extra_count = any(3) ? any(12) : 0;
    for (i = 0; i < extra_count; i++) {
        extras[i].entry = nearest == ENTRIES ? any(ENTRIES) : any(3) ? nearest + any(500) : any(ENTRIES);
        extras[i].entry = extras[i].entry < ENTRIES ? extras[i].entry : ENTRIES - 1;
        extras[i].color = (u32)any(0x1000000);
    }
    ever = sort_as_ever(fade, solid, 1, 1);
    memcpy(packets_as_ever, PACKETS, PACKETS_SIZE);
    memcpy(tags_as_ever, TAGS, sizeof(tags_as_ever));
    memcpy(results_as_ever, projected, sizeof(results_as_ever));
    words = collect(list_as_ever);
    /* A texture window the game left set is the polygons' until one of them takes it away. */
    state_words[1] = 0xe2000000u | (any(2) ? 0u : (u32)any(4) | (u32)any(4) << 5 | (u32)any(4) << 10 | (u32)any(4) << 15);
    draw_list(list_as_ever, words, vram_as_ever, state_ever);
    /* Whether one blending equation does for all of its polygons that blend. */
    for (i = 0, both = 0; i < (int)words;) {
        const u32 op = list_as_ever[i] >> 24, corners = op & 8 ? 4 : 3;
        if (op == 0xe2) i++;
        else if (op == 0x20) i += 4;
        else {
            if (op & 2) both |= (list_as_ever[i + 4 + (op >> 4 & 1)] >> 21 & 3) == 2 ? 2 : 1;
            i += (int)(1 + corners * 2 + (op & 0x10 ? corners - 1 : 0));
        }
    }

    memset(PACKETS, 0x5a, PACKETS_SIZE);
    if (!bank_now) memset(projected, 0, (size_t)UNITS * VECTORS * 8);
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    begun = begin(model, bank_now, fade, solid, any(3));
    draw_model();
    bytes = begun ? GpuModel_End() : -1;
    if (!bank_now && bytes > 0) GpuModel_LinkLater(); /* the rest is still to come */
    draw_extras();
    if (bytes > 0) {
        if (bank_now) {
            GpuModel_Link((u32)(uintptr_t)TAGS, ENTRIES, END);
            stamp((u32)(uintptr_t)PACKETS + (u32)bytes, gGraphics_pPacketWorkCursor, bank_now, fade, solid);
        }
        posed_models++;
        if (blend) EXPECT(both == 0 || both == (bits == 2 ? 2 : 1));
        EXPECT(GpuModel_Bound(GPU_MODEL_LEFT) == bounds[0] && GpuModel_Bound(GPU_MODEL_TOP) == bounds[1]);
        EXPECT(GpuModel_Bound(GPU_MODEL_RIGHT) == bounds[2] && GpuModel_Bound(GPU_MODEL_BOTTOM) == bounds[3]);
        EXPECT(GpuModel_Bound(GPU_MODEL_NEAREST) == nearest);
    } else if (bytes < 0 && bank_now) {
        stamp((u32)(uintptr_t)PACKETS, gGraphics_pPacketWorkCursor, bank_now, fade, solid);
    }
    EXPECT(gGraphics_pPacketWorkCursor == ever);
    flatten();

    /* In a state, the drivers' packets, linked as they linked them. */
    memcpy(markers_kept, PACKETS, PACKETS_SIZE);
    GpuModel_InPackets(1);
    for (i = 0; PACKETS + i < (u8 *)(uintptr_t)ever && PACKETS[i] == packets_as_ever[i]; i++) {}
    if (PACKETS + i != (u8 *)(uintptr_t)ever && failures < 20)
        fprintf(stderr, "gpu_model_test: byte %d of %u of the packets: %08x, the drivers' %08x (%d of the model)\n", i,
                (unsigned)(ever - (u32)(uintptr_t)PACKETS), *(u32 *)(PACKETS + (i & ~3)), *(u32 *)(packets_as_ever + (i & ~3)), bytes);
    EXPECT(PACKETS + i == (u8 *)(uintptr_t)ever);
    if (!bank_now) { /* all of the game's memory: its table, and what the pre-pass leaves in the model's */
        EXPECT(!memcmp(TAGS, tags_as_ever, sizeof(tags_as_ever)));
        EXPECT(!memcmp(projected, results_as_ever, sizeof(results_as_ever)));
        tables_same += bytes > 0;
    }
    now = collect(list_now);
    EXPECT(now == words && !memcmp(list_now, list_as_ever, words * 4));
    GpuModel_InPackets(0);
    if (!bank_now) GpuModel_LinkNow(); /* as the list is about to be drawn */
    now = collect(list_now);

    for (i = 0; i < (int)now;) {
        const u32 w = list_now[i];
        if (GpuModel_DataWords(w)) {
            markers++;
            polygons += list_now[i + 3];
            i += 1 + GPU_MODEL_MARK_WORDS;
        } else if (w >> 24 == 0x20) {
            i += 4;
        } else {
            EXPECT(bytes <= 0);
            break;
        }
    }
    SoftGpu_SetDeferred(hold, any(2));
    draw_list(list_now, now, vram_of, state_now);
    SoftGpu_SetDeferred(0, 0);
    EXPECT(!memcmp(vram_of, vram_as_ever, sizeof(vram_of)));
    EXPECT(!memcmp(state_now, state_ever, sizeof(state_now)));
}

/* With positions (pc/compat/pgxp.h) the polygons that face us only exactly go to the picture alone (PgxpEdge): the
 * drivers' and the pose's are the same, in the same places among the others, and the game sees none. */
typedef struct Drawn {
    int edge, corners; /* edge 1; -1: the drivers' alone, not for the picture */
    u16 uv;
    float at[4][2];
} Drawn;
static Drawn by_drivers[UNITS * BLOCKS * RECORDS * 3], by_pose[UNITS * BLOCKS * RECORDS * 3];
static unsigned edges_seen, turned_away, bent;

static void drawn_of(Drawn *d, const u32 *words, u32 packet, const PgxpEdge *edge)
{
    unsigned at = words[0] >> 24 == 0xe2, op = words[at] >> 24, k, hidden = 0;
    memset(d, 0, sizeof(*d));
    d->edge = edge != NULL;
    d->corners = op & 8 ? 4 : 3;
    d->uv = (u16)words[at + 2];
    for (k = 0, at++; k < (unsigned)d->corners; k++, at += op & 16 ? 3 : 2) {
        float w;
        if (edge) memcpy(d->at[k], edge->xyw[k], 8);
        else EXPECT(Pgxp_FindAt((packet & LINK) + 4 + at * 4, words[at], &d->at[k][0], &d->at[k][1], &w) == 1);
        hidden += !edge && w < 0;
    }
    EXPECT(!hidden || hidden == (unsigned)d->corners);
    if (hidden) d->edge = -1;
}

static void pose_drawn(Drawn *d, const GpuModelPose *p, u16 which, int edge)
{
    const GpuModelPolygon *polygon = &p->mesh->polygons[which & 0x3fff];
    int k, small = 1;
    memset(d, 0, sizeof(*d));
    d->edge = edge;
    d->corners = polygon->kind & GPU_MODEL_QUAD ? 4 : 3;
    d->uv = polygon->uv[0];
    for (k = 0; k < d->corners; k++) {
        int32_t at[2];
        GpuModel_Exactly(p, polygon->vertex[k], at);
        d->at[k][0] = (float)at[0] / 256.0f;
        d->at[k][1] = (float)at[1] / 256.0f;
    }
    if (!edge && (polygon->kind & GPU_MODEL_CULL) && Pgxp_Area(d->at[0], d->at[1], d->at[2]) <= 0 &&
        !(d->corners == 4 && Pgxp_Area(d->at[3], d->at[1], d->at[2]) < 0)) { /* a bent quad is drawn for either half */
        EXPECT(!(which & 0xc000)); /* none of its triangles */
        d->edge = -1;
    } else if (!edge && d->corners == 4 && Pgxp_Area(d->at[0], d->at[1], d->at[2]) <= 0) {
        /* The half that faces us is not lost, but for what the console finds too large. */
        for (k = 1; k < 4; k++) small &= d->at[k][0] - d->at[0][0] < 250 && d->at[0][0] - d->at[k][0] < 250 &&
                                         d->at[k][1] - d->at[0][1] < 250 && d->at[0][1] - d->at[k][1] < 250;
        EXPECT(!small || Pgxp_Area(d->at[3], d->at[1], d->at[2]) == 0 || (which & 0x8000));
        bent++;
    }
}

static void check_edges(int model)
{
    static const PgxpEdge none;
    const PgxpEdge *list = &none;
    static u8 ever[PACKETS_SIZE];
    u32 data[GPU_MODEL_MARK_WORDS] = {0, 0, 1}, link, registers[2][64], size;
    int n = 0, m = 0, i, k = 0, edge = 0;
    size_t edges, e = 0;
    const GpuModelPose *p;
    gModel_bCurrentDrawMode = 4;
    tint(0x808080, 0);
    size = sort_as_ever(0, 0, 0, 0) - (u32)(uintptr_t)PACKETS;
    for (i = 0; i < 64; i++) registers[0][i] = i < 32 ? Memories_GteReadData((unsigned)i) : Memories_GteReadControl((unsigned)i - 32);
    memcpy(ever, PACKETS, size);
    Pgxp_Active = Pgxp_Positions = 1;
    Pgxp_NextFrame();
    EXPECT(sort_as_ever(0, 0, 0, 0) - (u32)(uintptr_t)PACKETS == size && !memcmp(ever, PACKETS, size));
    for (i = 0; i < 64; i++) registers[1][i] = i < 32 ? Memories_GteReadData((unsigned)i) : Memories_GteReadControl((unsigned)i - 32);
    EXPECT(!memcmp(registers[0], registers[1], sizeof(registers[0])));
    if (Pgxp_EdgesBegin()) {
        for (link = (u32)(uintptr_t)&TAGS[ENTRIES - 1] & LINK; link != END; link = *(u32 *)(uintptr_t)(0x80000000u | link) & LINK)
            Pgxp_EdgesNode(link, (size_t)k++);
        Pgxp_EdgesNode(END, (size_t)k);
    }
    edges = Pgxp_EdgesEnd(&list);
    for (k = 0, link = (u32)(uintptr_t)&TAGS[ENTRIES - 1] & LINK;; k++) {
        const u32 *packet = (const u32 *)(uintptr_t)(0x80000000u | link);
        for (; e < edges && list[e].before == (u32)k; e++) drawn_of(&by_drivers[n++], list[e].packet + 1, 0, &list[e]);
        if (link == END) break;
        if (packet[0] >> 24) drawn_of(&by_drivers[n++], packet + 1, link, NULL);
        link = packet[0] & LINK;
    }
    EXPECT(e == edges);
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    EXPECT(begin(model, bank_now, 0, 0, 0) == 2);
    draw_model();
    if (GpuModel_End() > 0) {
        GpuModel_Link((u32)(uintptr_t)TAGS, ENTRIES, END);
        for (i = ENTRIES - 1; (TAGS[i] & LINK) == ((u32)(uintptr_t)&TAGS[i - 1] & LINK); i--) {}
        data[0] = ((u32 *)(uintptr_t)(0x80000000u | (TAGS[i] & LINK)))[2];
        p = GpuModel_Pose(data);
        EXPECT(p && p->exact);
        for (i = 0; p && i <= p->count; i++) {
            for (; edge < p->edge_count && p->edges[edge].before == i; edge++) pose_drawn(&by_pose[m++], p, p->edges[edge].polygon, 1);
            if (i < p->count) pose_drawn(&by_pose[m++], p, p->order[i], 0);
        }
        EXPECT(m == n && !memcmp(by_pose, by_drivers, (size_t)n * sizeof(Drawn)));
        EXPECT(!Pgxp_Edges()); /* the drivers left the model to the GPU: none of theirs */
        edges_seen += (unsigned)edges;
        for (i = 0; i < n; i++) turned_away += by_drivers[i].edge < 0;
    }
    Pgxp_DropEdges(0);
    Pgxp_Active = Pgxp_Positions = 0;
}

/* What an edge looks like. The drivers for polygons with two sides leave none out: what they make of the same records,
 * under the same tint, is what the edges' words must be, of both passes where there are two. */
static unsigned edges_matched, second_passes;
static struct Drew { u32 from, to; int driver, joined; } drew[UNITS * BLOCKS];
static int drew_count;

static void drew_block(u32 from, int driver, int joined)
{
    const struct Drew it = {from, gGraphics_pPacketWorkCursor, driver, joined};
    drew[drew_count++] = it;
}

static int area_of(const u32 *a, const u32 *b, const u32 *c)
{
    const int ax = (s16)*a, ay = (s16)(*a >> 16), bx = (s16)*b, by = (s16)(*b >> 16), cx = (s16)*c, cy = (s16)(*c >> 16);
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

static void check_words(void)
{
    static const int blends[] = {0, 1, 2, 3, 4, 5};
    static PgxpEdge edges[2048];
    unsigned count, i, n = 0, at;
    int b;
    tint((u32)any(0x1000000), blends[any(6)]);
    gModel_bCurrentDrawMode = any(4) ? 4 : 0;
    Pgxp_Active = Pgxp_Positions = 1;
    Pgxp_NextFrame();
    sort_as_ever(0, 0, 0, 0);
    count = Pgxp_Edges();
    EXPECT(count <= 2048);
    for (i = 0; i < count && i < 2048; i++) edges[i] = *Pgxp_EdgeAt(i);
    Pgxp_DropEdges(0);
    Pgxp_NextFrame();
    two_sided = 1;
    drew_count = 0;
    memset(PACKETS, 0x5a, PACKETS_SIZE);
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    draw_model();
    two_sided = 0;
    EXPECT(!Pgxp_Edges());
    for (b = 0; b < drew_count; b++) {
        u32 packet = drew[b].from, last = 0;
        while (packet < drew[b].to) {
            const u32 *p = (const u32 *)(uintptr_t)packet, *xy[4];
            const unsigned words = p[0] >> 24, first = p[1] >> 24 == 0xe2 ? 2 : 1, op = p[first] >> 24, corners = op & 8 ? 4 : 3;
            float exact[4][3];
            int known = 1, whole, faces;
            unsigned k;
            for (k = 0, at = first + 1; k < corners; k++, at += op & 16 ? 3 : 2) {
                xy[k] = &p[at];
                known &= Pgxp_FindAt((packet & LINK) + at * 4, p[at], &exact[k][0], &exact[k][1], &exact[k][2]) == 1;
            }
            whole = area_of(xy[0], xy[1], xy[2]) > 0 || (drew[b].joined && corners == 4 && area_of(xy[3], xy[1], xy[2]) <= 0);
            faces = known && (Pgxp_Area(exact[0], exact[1], exact[2]) > 0 ||
                              (drew[b].joined && corners == 4 && Pgxp_Area(exact[3], exact[1], exact[2]) < 0));
            if (cull_of(drew[b].driver) && !whole && faces) {
                const int same = n < count && edges[n].packet[0] >> 24 == words && !memcmp(edges[n].packet + 1, p + 1, words * 4);
                EXPECT(same && !memcmp(edges[n].xyw, exact, corners * sizeof(exact[0])));
                if (last && !memcmp(xy[0], (const u32 *)(uintptr_t)last + first + 1, 4) && op & 2 && gModel_dwSecondPassClutBits &&
                    p[first + 2] >> 16 == gModel_dwSecondPassClutBits >> 16) second_passes++;
                edges_matched += (unsigned)same;
                n++;
            }
            last = packet;
            packet += (words + 1) * 4;
        }
    }
    EXPECT(n == count);
    Pgxp_Active = Pgxp_Positions = 0;
}

static GpuModelStats stats_since(void)
{
    GpuModelStats s;
    GpuModel_Stats(&s);
    return s;
}

/* --- the game's own monsters: VRAM's textures (GPU_MODEL_SLOT) ------------- */
/* A drawing that the drivers have after all from the middle of unit `unit` on, with exact places: the polygons made up for have theirs, and
 * the edges are those the drivers keep, word for word. How many of each. */
static void check_given_up(int unit, unsigned *placed, unsigned *kept)
{
    static struct Place { int found; float at[3]; } places[2][PACKETS_SIZE / 4];
    static PgxpEdge edges[2][2048];
    unsigned count[2], i;
    u32 ever[2];
    int way;
    GpuModel_Forget(1);
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    EXPECT(begin(1, BANK, 0, 0, 0) == 1);
    draw_model();
    GpuModel_End();
    unknown_at = unit;
    Pgxp_Active = Pgxp_Positions = 1;
    for (way = 0; way < 2; way++) {
        Pgxp_NextFrame();
        Pgxp_NextFrame();
        Pgxp_DropEdges(0);
        if (way) EXPECT(begin(1, BANK, 0, 0, 0) == 2);
        ever[way] = sort_as_ever(0, 0, 0, 0);
        if (way) {
            EXPECT(GpuModel_End() == -1);
            EXPECT(stats_since().undone == 1); /* it was a pose up to there */
        }
        memset(places[way], 0, sizeof(places[way]));
        for (i = 1; i < PACKETS_SIZE / 4; i++) {
            struct Place *p = &places[way][i];
            p->found = Pgxp_FindAt(((u32)(uintptr_t)PACKETS & LINK) + i * 4, ((const u32 *)PACKETS)[i], &p->at[0], &p->at[1], &p->at[2]);
            if (p->found == 1) placed[0] += (unsigned)way;
        }
        count[way] = Pgxp_Edges();
        EXPECT(count[way] <= 2048);
        for (i = 0; i < count[way] && i < 2048; i++) edges[way][i] = *Pgxp_EdgeAt(i);
    }
    EXPECT(ever[0] == ever[1] && !memcmp(places[0], places[1], sizeof(places[0])));
    EXPECT(count[0] == count[1]);
    for (i = 0; i < count[0] && i < count[1]; i++) {
        const unsigned words = edges[0][i].packet[0] >> 24;
        EXPECT(edges[0][i].before == edges[1][i].before && !memcmp(edges[0][i].packet, edges[1][i].packet, (words + 1) * 4));
        EXPECT(!memcmp(edges[0][i].xyw, edges[1][i].xyw, ((edges[0][i].packet[words > 6 && edges[0][i].packet[1] >> 24 == 0xe2 ? 2 : 1] >> 27 & 1) + 3) * sizeof(edges[0][i].xyw[0])));
    }
    kept[0] += count[1];
    Pgxp_DropEdges(0);
    Pgxp_Active = Pgxp_Positions = 0;
    unknown_at = -1;
}

static uint16_t pack_words[1024 * 512];
static unsigned pack_changes;
/* The pack's answer for a polygon by its first texel: its image is what the shadow has, another reading's image, or none. */
static uint16_t shadow[4096 * 512];
static unsigned prepared[3];
static int pack_prepare(int page_x, int page_y, int depth, int clut_x, int clut_y, int u, int v)
{
    const int answer = (page_x + page_y + depth + clut_x / 16 + clut_y + u + v) % 3;
    prepared[answer]++;
    return answer;
}
static const uint16_t *pack_map(void) { return pack_words; }
static unsigned pack_generation(void) { return pack_changes; }
static int pack_asked, pack_few;
static int pack_fits(const GpuModelPose *pose) { (void)pose; pack_asked++; return pack_few; }

/* The model's list as a pose, into `out`. */
static size_t posed_list(int model, u32 *out)
{
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    EXPECT(begin(model, 0, 0, 0, GPU_MODEL_WAS_WRITTEN) == 2);
    draw_model();
    EXPECT(GpuModel_End() > 0);
    GpuModel_LinkLater();
    GpuModel_LinkNow();
    flatten();
    return collect(out);
}

static void pose_near(void)
{
    int u;
    make_pose(0);
    for (u = 0; u < UNITS; u++) units[u].matrix[7] = (u32)between(700, 2600);
}

/* A model whose mesh is there and that is posed: some subtract by themselves, which is the drivers' to do. */
static void take_model(int model)
{
    int bytes;
    tint(0x808080, 0);
    do {
        make_model(0);
        pose_near();
        GpuModel_Forget(model);
        clear_table();
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        EXPECT(begin(model, 0, 0, 0, 0) == 1);
        draw_model();
        GpuModel_End();
        clear_table();
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        bytes = begin(model, 0, 0, 0, 0) == 2;
        draw_model();
        bytes = bytes ? GpuModel_End() : 0;
    } while (bytes <= 0);
}

static int meshes_there(void)
{
    int i, n = 0;
    for (i = 0; i < GPU_MODEL_MESHES; i++) n += GpuModel_Generation(i) != 0;
    return n;
}

/* The model sorted as a pose from `at` on, its markers in the table; the bytes of it. */
static int pose_at(int model, u32 at)
{
    int bytes;
    clear_table();
    gGraphics_pPacketWorkCursor = at;
    EXPECT(begin(model, bank_now, 0, 0, 0) == 2);
    draw_model();
    bytes = GpuModel_End();
    EXPECT(bytes > 0);
    if (bank_now) GpuModel_Link((u32)(uintptr_t)TAGS, ENTRIES, END);
    else GpuModel_LinkLater();
    return bytes;
}

/* A state while a frame's list lies where an older one's packets were, 16 bytes further on: the new one's first marker begins
 * on the last word of the old one's, whose other four are as they were. And with a packet of the game's own there. The list in
 * the state is what the drivers leave, and after it all is as it was. */
static void check_overlaid(int model)
{
    static u8 before[PACKETS_SIZE];
    static u32 table[ENTRIES];
    int way, i;
    for (way = 0; way < 2; way++) {
        size_t words, now;
        u32 old, *live;
        if (bank_now) {
            GpuModel_Forget(model);
            clear_table();
            gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
            tint(0x808080, 0);
            begin(model, bank_now, 0, 0, 0);
            draw_model();
            GpuModel_End();
        } else {
            take_model(model);
        }
        /* What the drivers leave there. */
        extra_count = 0;
        clear_table();
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS + 16;
        draw_model();
        if (bank_now) stamp((u32)(uintptr_t)PACKETS + 16, gGraphics_pPacketWorkCursor, bank_now, 0, 0);
        flatten();
        words = collect(list_as_ever);
        /* The old one, drawn. */
        pose_at(model, (u32)(uintptr_t)PACKETS);
        GpuModel_LinkNow();
        for (i = ENTRIES - 1; (TAGS[i] & LINK) == ((u32)(uintptr_t)&TAGS[i - 1] & LINK); i--) {}
        old = 0x80000000u | (TAGS[i] & LINK);
        EXPECT(((u32 *)(uintptr_t)old)[1] == (GPU_MODEL_MARK | GPU_MODEL_MARK_WORDS));
        GpuModel_Frame();
        GpuModel_FrameOver();
        if (way) { /* the game's packet: a flat triangle */
            clear_table();
            live = (u32 *)(uintptr_t)(old + 16);
            live[0] = 4u << 24 | (TAGS[70] & LINK);
            live[1] = 0x20ff8040u;
            live[2] = pair(60, 40);
            live[3] = pair(140, 60);
            live[4] = pair(70, 170);
            TAGS[70] = (u32)(uintptr_t)live & LINK;
            memcpy(list_as_ever, live + 1, 16);
            words = 4;
        } else {
            pose_at(model, (u32)(uintptr_t)PACKETS + 16);
        }
        flatten();
        memcpy(before, PACKETS, PACKETS_SIZE);
        memcpy(table, TAGS, sizeof(table));
        GpuModel_InPackets(1);
        now = collect(list_now);
        EXPECT(now == words && !memcmp(list_now, list_as_ever, words * 4));
        GpuModel_InPackets(0);
        EXPECT(!memcmp(PACKETS, before, PACKETS_SIZE) && !memcmp(TAGS, table, sizeof(table)));
        GpuModel_Frame();
        GpuModel_FrameOver();
        GpuModel_Replayed();
    }
}

/* A frame that is never drawn, in which a state was saved, and another state in the next: its markers are of no list. */
static void check_undrawn(int model)
{
    static u8 before[PACKETS_SIZE], during[PACKETS_SIZE];
    static u32 table[ENTRIES];
    size_t words;
    int i, changed = 0;
    take_model(model);
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    EXPECT(begin(model, 0, 0, 0, 0) == 2);
    draw_model();
    EXPECT(GpuModel_End() > 0);
    GpuModel_LinkLater();
    GpuModel_InPackets(1);
    GpuModel_InPackets(0);
    GpuModel_FrameOver();
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS + 0x80000;
    extra_count = 6;
    for (i = 0; i < extra_count; i++) extras[i].entry = 200 + i * 100, extras[i].color = (u32)i * 0x1234;
    draw_extras();
    flatten();
    words = collect(list_as_ever);
    memcpy(before, PACKETS, PACKETS_SIZE);
    memcpy(table, TAGS, sizeof(table));
    GpuModel_InPackets(1);
    memcpy(during, PACKETS, PACKETS_SIZE);
    EXPECT(!memcmp(TAGS, table, sizeof(table)));
    EXPECT(collect(list_now) == words && !memcmp(list_now, list_as_ever, words * 4));
    GpuModel_InPackets(0);
    EXPECT(!memcmp(PACKETS, before, PACKETS_SIZE) && !memcmp(TAGS, table, sizeof(table)));
    for (i = 0; i < (int)PACKETS_SIZE; i++) changed += during[i] != before[i];
    EXPECT(!changed);
    extra_count = 0;
    GpuModel_Frame();
    GpuModel_Replayed();
}

/* A model that is gone: its mesh goes once its last pose was listed, drawn and is held no more, not before. */
static void check_gone(int model)
{
    size_t words;
    int there;
    u32 state[6];
    GpuModel_Forget(model);
    for (there = 0; there < 3; there++) GpuModel_Frame(), GpuModel_Replayed();
    there = meshes_there();
    take_model(model);
    sort_as_ever(0, 0, 0, 1);
    draw_list(list_as_ever, collect(list_as_ever), vram_as_ever, state);
    words = posed_list(model, list_now);
    GpuModel_Forget(model);
    GpuModel_Replayed(); /* the picture, in the middle of the frame */
    EXPECT(meshes_there() > there && GpuModel_Pose(list_now + 1));
    GpuModel_Frame(); /* its list is copied out, and not yet drawn */
    GpuModel_FrameOver();
    GpuModel_Replayed();
    EXPECT(GpuModel_Pose(list_now + 1) != NULL);
    SoftGpu_SetDeferred(1, 0);
    clear_screen();
    SoftGpu_Gp0(list_now, words);
    EXPECT(SoftGpu_HoldsModels(~0u));
    GpuModel_Frame();
    GpuModel_Replayed();
    EXPECT(GpuModel_Pose(list_now + 1) != NULL); /* held: it is still to be rastered */
    EXPECT(!memcmp(SoftGpu_Vram(), vram_as_ever, sizeof(vram_of)));
    GpuModel_Replayed();
    EXPECT(meshes_there() == there && !GpuModel_Pose(list_now + 1));
    SoftGpu_SetDeferred(0, 0);
}

/* Two models of a mod in a frame, 3 and then 4, into one table; `far_first`: 3 is the farther. The words of the list, 0: not both posed. */
static size_t two_list(u32 *out, int far_first)
{
    int i, u;
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    for (i = 0; i < 2; i++) {
        for (u = 0; u < UNITS; u++) units[u].matrix[7] = (i == 0) != far_first ? 900 : 2400;
        u = begin(3 + i, BANK, 0, 0, 0) == 2;
        draw_model();
        if ((u ? GpuModel_End() : (GpuModel_End(), 0)) <= 0) return 0;
        GpuModel_Link((u32)(uintptr_t)TAGS, ENTRIES, END);
    }
    flatten();
    return collect(out);
}

/* The markers come far to near, not as they were posed: with the first posed nearer, the first held is of the later pose. The
 * first model goes while its marker is held, and is still rastered. */
static void check_two_held(void)
{
    int far_first, tries = 0;
    for (far_first = 0; far_first < 2; far_first++) {
        size_t n;
        tint(0x808080, 0);
        do {
            make_model(0);
            make_pose(0);
            GpuModel_Forget(3);
            GpuModel_Forget(4);
            two_list(list_now, far_first);
            two_list(list_now, far_first);
            n = two_list(list_now, far_first);
        } while (!n && ++tries < 400);
        EXPECT(n && GpuModel_Pose(list_now + 1));
        SoftGpu_SetDeferred(0, 0);
        clear_screen();
        SoftGpu_Gp0(list_now, n);
        memcpy(vram_as_ever, SoftGpu_Vram(), sizeof(vram_as_ever));
        SoftGpu_SetDeferred(1, 0);
        clear_screen();
        GpuModel_Frame();
        GpuModel_FrameOver();
        GpuModel_Replayed();
        SoftGpu_Gp0(list_now, n); /* drawn as the next list comes, and held */
        GpuModel_Forget(3);
        GpuModel_Frame();
        GpuModel_FrameOver();
        GpuModel_Replayed();
        EXPECT(!memcmp(SoftGpu_Vram(), vram_as_ever, sizeof(vram_as_ever)));
        SoftGpu_SetDeferred(0, 0);
    }
}

/* A normal that two blocks of a part count from different places: only where lights are kept by its number is it no model. */
static void check_two_bases(void)
{
    static const int modes[2] = {BANK, 0};
    int way, i;
    make_model(0);
    memset(units[0].records[0], 0, 0x28);
    put16(units[0].records[0] + 6, 0x10);
    put16(units[0].records[0] + 0x14 + 6, 0x10);
    put16(units[0].records[0] + 12, 1); /* the first's: normal 1 from the first on; the second's: 0 from the second on */
    for (way = 0; way < 2; way++) {
        const int model = way ? GPU_MODEL_SLOT(1) : 7;
        GpuModel_Forget(model);
        EXPECT(begin(model, modes[way], 0, 0, 0) == 1);
        EXPECT(GpuModel_Unit(4, 0x24808080u, 0x2c808080u, 0x34808080u, 0x3c808080u, 0, 0, 0, (u32)(uintptr_t)TAGS, 0, 0));
        for (i = 0; i < 2; i++)
            EXPECT(GpuModel_Block(0, 1, 0x14, (u32)(uintptr_t)PACKETS, (u32)(uintptr_t)units[0].records[0] + (u32)i * 0x14,
                                  (u32)(uintptr_t)units[0].vertices, (u32)(uintptr_t)units[0].normals[i], 0) == -1);
        EXPECT(GpuModel_End() == -1);
        EXPECT(begin(model, modes[way], 0, 0, 0) == (way ? 0 : 2));
        GpuModel_End();
    }
}

/* BattleModels_Deep (src/pc/cards/battle_models.c): the model is sorted by all the depths there are, and what is past the end of
 * the game's table is put in front of its last entry. */
static void deep_begin(void)
{
    int i;
    memcpy(TAGS, OWN_TAGS, OWN * 4);
    for (i = OWN; i < ENTRIES; i++) TAGS[i] = LINK;
    sort_into = TAGS;
}
static void deep_end(void)
{
    u32 chain = TAGS[OWN - 1] & LINK;
    int i;
    for (i = OWN; i < ENTRIES; i++) {
        u32 at = TAGS[i] & LINK, *packet;
        if (at == LINK) continue;
        while (((packet = (u32 *)(uintptr_t)(0x80000000u | at))[0] & LINK) != LINK) at = *packet & LINK;
        *packet = (*packet & ~LINK) | chain;
        chain = TAGS[i] & LINK;
    }
    TAGS[OWN - 1] = (TAGS[OWN - 1] & ~LINK) | chain;
    memcpy(OWN_TAGS, TAGS, OWN * 4);
    sort_into = OWN_TAGS;
}

/* Two models of the game's own in one table, with what others sort there before, between and after them, some in the same
 * entries, and one flat triangle that the slot itself sorts after its model (the shadow). The state has all of the game's memory
 * as the drivers leave it, and the list draws the same, as markers or, too parted, as polygons. */
static unsigned shared_lists, shared_markers, shared_parted;
static void check_shared(int round)
{
    int shadow;
    static u32 pose_of[2][UNITS][13], tags[OWN], results[UNITS * VECTORS * 4], view_of[2][14];
    static struct { int entry; u32 color; } others[3][300];
    const int deep = round % 3 == 1, crowd = round % 5 == 4 ? 300 : any(5), save_first = any(2);
    int way, m, i, u, counts[3], marks = 0, posed = 0;
    u32 ever = 0, state_ever[6], state_now[6];
    size_t words = 0, now, k;
    GpuModelStats before;
    sort_into = own_table = TAGS;
    take_model(GPU_MODEL_SLOT(0));
    GpuModel_Forget(GPU_MODEL_SLOT(1));
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    begin(GPU_MODEL_SLOT(1), 0, 0, 0, 0);
    draw_model();
    GpuModel_End();
    for (m = 0; m < 2; m++) {
        pose_near();
        for (u = 0; u < UNITS; u++) {
            if (deep) units[u].matrix[7] = (u32)between(2500, 6500);
            else if (round & 1) units[u].matrix[7] = (u32)between(1200, 1500); /* among one another */
            memcpy(pose_of[m][u], units[u].matrix, sizeof(pose_of[m][u]));
        }
        memcpy(view_of[m], view, sizeof(view));
    }
    for (m = 0; m < 3; m++) {
        counts[m] = crowd == 300 ? 299 : crowd ? any(crowd) : 0;
        for (i = 0; i < counts[m]; i++) {
            others[m][i].entry = any(4) ? between(900, 1800) : any(6) ? between(1, OWN - 1) : OWN - 1;
            others[m][i].color = (u32)any(0x1000000);
        }
    }
    shadow = !deep || any(2);
    stats_since();
    sort_into = own_table = OWN_TAGS;
    for (way = 0; way < 2; way++) {
        memset(PACKETS, 0x5a, PACKETS_SIZE);
        memset(projected, 0, (size_t)UNITS * VECTORS * 8);
        for (i = 1; i < OWN; i++) OWN_TAGS[i] = (u32)(uintptr_t)&OWN_TAGS[i - 1] & LINK;
        OWN_TAGS[0] = END;
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        for (m = 0; m < 3; m++) {
            int bytes = 0;
            extra_count = counts[m];
            memcpy(extras, others[m], sizeof(others[m])); 
            draw_extras();
            if (m == 2) break;
            for (u = 0; u < UNITS; u++) memcpy(units[u].matrix, pose_of[m][u], sizeof(pose_of[m][u]));
            memcpy(view, view_of[m], sizeof(view));
            if (way) EXPECT(begin(GPU_MODEL_SLOT(m), 0, 0, 0, GPU_MODEL_WAS_WRITTEN) == 2);
            if (deep) deep_begin();
            draw_model();
            extra_count = shadow; /* the slot's own, in the table's last entry: an arena without shadows has none there */
            extras[0].entry = OWN - 1;
            extras[0].color = 0x102030;
            if (deep) own_table = TAGS;
            draw_extras();
            own_table = OWN_TAGS;
            if (deep) deep_end();
            if (way) bytes = GpuModel_End();
            if (bytes > 0) GpuModel_LinkLater(), posed++;
        }
        flat = (u32)(uintptr_t)&OWN_TAGS[OWN - 1] & LINK;
        if (!way) {
            ever = gGraphics_pPacketWorkCursor;
            memcpy(packets_as_ever, PACKETS, PACKETS_SIZE);
            memcpy(tags, OWN_TAGS, sizeof(tags));
            memcpy(results, projected, sizeof(results));
            words = collect(list_as_ever);
            draw_list(list_as_ever, words, vram_as_ever, state_ever);
        }
    }
    EXPECT(gGraphics_pPacketWorkCursor == ever);
    for (i = save_first ? 0 : 1; i < 2; i++) { /* a state before the list is drawn, or two */
        GpuModel_InPackets(1);
        EXPECT(!memcmp(PACKETS, packets_as_ever, PACKETS_SIZE));
        EXPECT(!memcmp(OWN_TAGS, tags, sizeof(tags)));
        EXPECT(!memcmp(projected, results, sizeof(results)));
        GpuModel_InPackets(0);
    }
    GpuModel_LinkNow();
    now = collect(list_now);
    for (k = 0; k < now;) {
        const u32 w = list_now[k];
        marks += GpuModel_DataWords(w) != 0;
        k += GpuModel_DataWords(w) ? 1 + GPU_MODEL_MARK_WORDS : w >> 24 == 0xe2 ? 1 : w >> 24 == 0x20 ? 4 :
             1 + (w >> 27 & 1 ? 4u : 3u) * 2 + (w >> 28 & 1 ? (w >> 27 & 1 ? 3u : 2u) : 0);
    }
    before = stats_since();
    EXPECT(!before.lost && posed == 2);
    EXPECT(marks >= posed && marks == (int)before.most);
    shared_lists++;
    shared_markers += (unsigned)marks;
    SoftGpu_SetDeferred(any(2), any(2));
    draw_list(list_now, now, vram_of, state_now);
    SoftGpu_SetDeferred(0, 0);
    EXPECT(!memcmp(vram_of, vram_as_ever, sizeof(vram_of)) && !memcmp(state_now, state_ever, sizeof(state_now)));
    GpuModel_Frame();
    GpuModel_FrameOver();
    GpuModel_Replayed();
    EXPECT((before.parted != 0) == (marks > GpuModel_Pieces));
    if (before.parted) { /* the drivers have them for a while */
        shared_parted++;
        for (i = 1; !begin(GPU_MODEL_SLOT(0), 0, 0, 0, 0); i++) {
            GpuModel_Frame();
            GpuModel_FrameOver();
            GpuModel_Replayed();
        }
        GpuModel_End();
        EXPECT(i == 60);
    }
    sort_into = own_table = TAGS;
    extra_count = 0;
}

/* The same two in one table with positions: the polygons that face us only exactly (PgxpEdge, GpuModelEdge) lie among all the
 * others where the drivers' do. */
static unsigned shared_edges, edges_misplaced, edges_alone, words_found;
static void check_shared_edges(int round)
{
    static u32 pose_of[2][UNITS][13];
    static struct { int entry; u32 color; } others[3][300];
    static struct { u32 word; int found; float at[3]; } words[UNITS * BLOCKS * RECORDS * 28]; /* what a word of a packet finds by itself */
    int word_count = 0;
    static const PgxpEdge none;
    const PgxpEdge *list = &none;
    const int crowd = 1 + round % 4 * 12;
    int way, m, i, u, n[2] = {0, 0}, both = 1;
    size_t edges = 0, e = 0;
    u32 link;
    int alone_end, first, end, edge, last;
    sort_into = own_table = TAGS;
    take_model(GPU_MODEL_SLOT(0));
    GpuModel_Forget(GPU_MODEL_SLOT(1));
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    begin(GPU_MODEL_SLOT(1), 0, 0, 0, 0);
    draw_model();
    GpuModel_End();
    for (m = 0; m < 2; m++) {
        far_away = 1;
        make_pose(0);
        far_away = 0;
        for (u = 0; u < UNITS; u++) {
            units[u].matrix[7] = (u32)between(1200, 1700);
            memcpy(pose_of[m][u], units[u].matrix, sizeof(pose_of[m][u]));
        }
    }
    for (m = 0; m < 3; m++)
        for (i = 0; i < crowd; i++) others[m][i].entry = between(1100, 1800), others[m][i].color = (u32)any(0x10000) | 1;
    sort_into = own_table = OWN_TAGS;
    Pgxp_Active = Pgxp_Positions = 1;
    for (way = 0; way < 2; way++) {
        Drawn *to = way ? by_pose : by_drivers;
        int k = 0;
        Pgxp_DropEdges(0);
        Pgxp_NextFrame();
        Pgxp_NextFrame(); /* the last frame's are found, too: none of the other way's */
        for (i = 1; i < OWN; i++) OWN_TAGS[i] = (u32)(uintptr_t)&OWN_TAGS[i - 1] & LINK;
        OWN_TAGS[0] = END;
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        for (m = 0; m < 3; m++) {
            for (i = 0; i < crowd; i++) { /* and edges of the drivers', of what is polygons still: a tint's second drawing */
                const int entry = others[m][(i + 1) % crowd].entry + i / 3 % 3; /* where one of the others is, or not */
                const u32 words[4] = {0x20000000u | others[m][i].color, (u32)i, (u32)m, 0};
                float xyw[4][3] = {{(float)i, (float)m, 1}, {(float)entry, 1, 1}, {2, 3, 1}, {0, 0, 0}};
                extra_count = 1;
                memcpy(extras, &others[m][i], sizeof(others[m][i]));
                draw_extras();
                if (i % 3 == 0) Pgxp_Edge(OWN_TAGS[entry] & LINK, words, 4, xyw, 3);
            }
            if (m == 2) break;
            for (u = 0; u < UNITS; u++) memcpy(units[u].matrix, pose_of[m][u], sizeof(pose_of[m][u]));
            if (way) EXPECT(begin(GPU_MODEL_SLOT(m), 0, 0, 0, 0) == 2);
            draw_model();
            if (!way) continue;
            if (GpuModel_End() > 0) GpuModel_LinkLater();
            else both = 0;
        }
        if (way) GpuModel_LinkNow();
        edges = e = 0;
        if (Pgxp_EdgesBegin()) {
            for (link = (u32)(uintptr_t)&OWN_TAGS[OWN - 1] & LINK, k = 0; link != END; link = *(u32 *)(uintptr_t)(0x80000000u | link) & LINK)
                Pgxp_EdgesNode(link, (size_t)k++);
            Pgxp_EdgesNode(END, (size_t)k);
            edges = Pgxp_EdgesEnd(&list);
        }
        for (k = 0, link = (u32)(uintptr_t)&OWN_TAGS[OWN - 1] & LINK;; k++) {
            const u32 *packet = (const u32 *)(uintptr_t)(0x80000000u | link);
            for (; e < edges && list[e].before == (u32)k; e++) drawn_of(&to[n[way]++], list[e].packet + 1, 0, &list[e]);
            if (link == END) break;
            link = packet[0] & LINK;
            if (!(packet[0] >> 24)) continue;
            if (packet[1] >> 24 == 0x20) {
                memset(&to[n[way]], 0, sizeof(*to));
                to[n[way]].edge = 2;
                to[n[way]++].at[0][0] = (float)(packet[1] & 0xffffff);
            } else if (way) { /* as gl_models.inc, model_draw */
                const GpuModelPose *p = GpuModel_EdgesAlone(packet + 2, &i, &alone_end);
                if (p) {
                    EXPECT(!GpuModel_Pose(packet + 2));
                    edges_alone++;
                    for (; i < alone_end; i++) pose_drawn(&to[n[way]++], p, p->edges[i].polygon, 1);
                    continue;
                }
                p = GpuModel_Pose(packet + 2);
                first = (int)packet[3], end = first + (int)packet[4];
                edge = p ? GpuModel_FirstEdge(p, (u32)first) : 0;
                last = p ? end == p->count ? p->edge_count : GpuModel_FirstEdge(p, (u32)end) : 0;
                EXPECT(p != NULL);
                for (i = first; p && i <= end; i++) {
                    for (; edge < last && p->edges[edge].before <= i; edge++)
                        if (!p->edges[edge].alone) pose_drawn(&to[n[way]++], p, p->edges[edge].polygon, 1);
                    if (i < end) pose_drawn(&to[n[way]++], p, p->order[i], 0);
                }
            } else {
                drawn_of(&to[n[way]++], packet + 1, (u32)(uintptr_t)packet, NULL);
                for (i = 1; i <= (int)(packet[0] >> 24); i++, word_count++) {
                    float *at = words[word_count].at;
                    words[word_count].word = packet[i];
                    memset(at, 0, sizeof(words[0].at));
                    words[word_count].found = Pgxp_Find(packet[i], &at[0], &at[1], &at[2]);
                }
            }
        }
        for (i = 0; way && both && i < word_count; i++) {
            float at[3] = {0, 0, 0};
            const int found = Pgxp_Find(words[i].word, &at[0], &at[1], &at[2]);
            if (found != words[i].found || memcmp(at, words[i].at, sizeof(at)))
                printf("gpu_model_test: word %08x: %d at %f %f %f, the drivers' %d at %f %f %f\n", words[i].word, found, at[0], at[1], at[2],
                       words[i].found, words[i].at[0], words[i].at[1], words[i].at[2]);
            EXPECT(found == words[i].found && !memcmp(at, words[i].at, sizeof(at)));
            words_found += (unsigned)found;
        }
    }
    if (both) {
        int k = 0;
        EXPECT(n[0] == n[1]);
        for (i = 0; i < n[0]; i++) { /* the polygons in their order; an edge on the wrong side of something is counted */
            shared_edges += by_drivers[i].edge == 1;
            edges_misplaced += by_drivers[i].edge == 1 && memcmp(&by_drivers[i], &by_pose[i], sizeof(Drawn)) != 0;
        }
        for (i = 0; i < n[0]; i++) {
            if (by_drivers[i].edge == 1) continue;
            while (k < n[1] && by_pose[k].edge == 1) k++;
            EXPECT(k < n[1] && !memcmp(&by_drivers[i], &by_pose[k++], sizeof(Drawn)));
        }
    }
    Pgxp_DropEdges(0);
    Pgxp_Active = Pgxp_Positions = 0;
    GpuModel_Frame();
    GpuModel_FrameOver();
    GpuModel_Replayed();
    sort_into = own_table = TAGS;
    extra_count = 0;
}

static void check_vram_models(void)
{
    static u32 lists[2][2][LIST_WORDS]; /* the drivers' and the markers', of two poses */
    static u16 first[1024 * 512], news[1024 * 272];
    size_t words[2][2];
    GpuModelStats s;
    unsigned drawn = 0, kept_poses = 0, held = 0, kept_through = 0, changed = 0;
    int round, frame, way, i, x, y, model;
    stats_since();
    posed_models = markers = polygons = 0;
    bank_now = 0;
    few_looks = 1;
    for (round = 0; round < 40; round++) {
        const int wild = round % 4 == 3;
        model = GPU_MODEL_SLOT(round & 1);
        no_low_pages = round % 5 != 4;
        kept_light = round % 3 == 1;
        make_model(wild);
        make_pose(wild);
        GpuModel_Forget(model);
        fill_vram();
        tint(0x808080, 0);
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        if (kept_light) keep_lights();
        light_mode();
        sort_as_ever(0, 0, 0, 0);
        memcpy(packets_as_ever, PACKETS, PACKETS_SIZE);
        memset(PACKETS, 0x5a, PACKETS_SIZE);
        clear_table();
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        EXPECT(begin(model, 0, 0, 0, GPU_MODEL_WAS_WRITTEN) == 1);
        draw_model();
        EXPECT(GpuModel_End() == -1);
        EXPECT(!memcmp(PACKETS, packets_as_ever, PACKETS_SIZE));
        for (frame = 0; frame < 12; frame++) {
            if (wild) make_pose(1); /* what is too far or too near for the game's table is undone, and the third time is given up */
            else pose_near();
            if (kept_light && frame % 3 == 2) keep_lights(); /* lit anew, from where it stands now */
            x = (int)posed_models;
            check_drawing(model, any(3) ? 0x808080 : any(0x1000000), any(5) ? any(5) : 0, 0, frame & 1);
            kept_poses += kept_light ? posed_models - (unsigned)x : 0;
            drawn++;
            GpuModel_Frame();
            GpuModel_Replayed();
        }
    }
    s = stats_since();
    printf("gpu_model_test: VRAM's textures: %u of %u drawings as poses, %u markers, %u polygons; %u undone, %u refused; %u with kept lights\n",
           posed_models, drawn, markers, polygons, s.undone, s.refused, kept_poses);
    EXPECT(kept_poses > 40 && tables_same == posed_models);
    EXPECT(s.taken >= 40 && !s.refused);
    EXPECT(posed_models > 200 && markers > posed_models && polygons > 10000);

    /* Held, and its texels and palettes written over before the next is drawn from them: each has those it came with, and
     * so has the polygon by polygon list. The small writes are kept in the log, the first is not rastered for them. */
    no_low_pages = 1;
    model = GPU_MODEL_SLOT(0);
    for (round = 0; round < 24; round++) {
        kept_light = round & 1;
        light_mode();
        take_model(model);
        for (i = 0; i < 2; i++) {
            pose_near();
            if (kept_light) keep_lights(); /* the first is held as it was lit, whatever is kept by then */
            sort_as_ever(0, 0, 0, 1);
            words[0][i] = collect(lists[0][i]);
            words[1][i] = posed_list(model, lists[1][i]);
            EXPECT(lists[1][i][0] == (GPU_MODEL_MARK | GPU_MODEL_MARK_WORDS));
        }
        for (i = 0; i < 1024 * 272; i++) news[i] = any(6) ? (u16)any(0x10000) : 0;
        x = any(4) * 64;
        y = 240 + (round % 3 ? 16 + any(200) : 0); /* a palette's rows, or texels */
        fill_vram();
        for (way = 0; way < 3; way++) { /* polygons; markers rastered as they come; held */
            SoftGpu_Load(0, 240, 1024, 272, texels);
            SoftGpu_SetDeferred(way == 2, round & 1);
            clear_screen();
            SoftGpu_Gp0(lists[way > 0][0], words[way > 0][0]);
            if (way == 2) held += (unsigned)SoftGpu_HoldsModels(~0u);
            SoftGpu_Load(x, y, 64, round % 3 ? 40 : 16, news);
            if (way == 2) kept_through += (unsigned)SoftGpu_HoldsModels(~0u);
            if (!way) {
                memcpy(first, SoftGpu_Vram(), sizeof(first));
                SoftGpu_Load(0, 240, 1024, 272, texels);
                SoftGpu_Load(x, y, 64, round % 3 ? 40 : 16, news);
                clear_screen();
                SoftGpu_Gp0(lists[0][0], words[0][0]);
                changed += memcmp(first, SoftGpu_Vram(), sizeof(first)) != 0; /* the write matters */
                SoftGpu_Load(0, 0, 1024, 512, first);
            }
            SoftGpu_Gp0(lists[way > 0][1], words[way > 0][1]);
            memcpy(way ? vram_of : vram_as_ever, SoftGpu_Vram(), sizeof(vram_of));
            if (way) EXPECT(!memcmp(vram_of, vram_as_ever, sizeof(vram_of)));
            SoftGpu_SetDeferred(0, 0);
        }
        GpuModel_Frame();
        GpuModel_Replayed();
    }
    printf("gpu_model_test: VRAM written under a held model: %u held, %u through the write, %u that it would have changed, of 24\n",
           held, kept_through, changed);
    EXPECT(held == 24 && kept_through == 24 && changed > 16);

    kept_light = 0;
    light_mode();
    /* A texture pack's image on one of its texels: a marker all the same, and what is held of it takes the pack's colours where
     * its polygons do, as they were when it came. */
    {
        const GpuModelReads *r;
        const GpuModelPose *p;
        u32 state[6];
        size_t at;
        GpuModel_SetPackMap(pack_map, pack_generation);
        words[1][0] = posed_list(model, lists[1][0]);
        p = GpuModel_Pose(lists[1][0] + 1);
        EXPECT(p != NULL);
        r = &p->mesh->reads[0];
        at = (size_t)((r->page >> 4 & 1) * 256 + r->uv[3]) * 1024 + (size_t)(r->page & 15) * 64 + (r->uv[2] >> (2 - (r->page >> 7 & 3)));
        EXPECT(!GpuModel_Painted(p));
        pack_words[100] = 7; /* the picture's own place */
        pack_changes++;
        EXPECT(!GpuModel_Painted(p) && begin(model, 0, 0, 0, 0) == 2);
        GpuModel_End();
        pack_words[at] = 1;
        EXPECT(!GpuModel_Painted(p)); /* the map's generation says when it changed */
        pack_changes++;
        EXPECT(GpuModel_Painted(p) && !begin(model, 0, 0, 0, 0) && begin(1, BANK, 0, 0, 0)); /* the picture has no program for it */
        GpuModel_End();
        GpuModel_SetPacked(1);
        EXPECT(begin(model, 0, 0, 0, 0) == 2);
        GpuModel_End();
        EXPECT(p == GpuModel_Pose(lists[1][0] + 1));
        /* How many images it has is asked once for a map; too many, then or later, and the drivers have it whole. */
        pack_asked = 0, pack_few = 1;
        GpuModel_SetPackFits(pack_fits);
        pack_changes++;
        EXPECT(begin(model, 0, 0, 0, 0) == 2);
        GpuModel_End();
        EXPECT(begin(model, 0, 0, 0, 0) == 2 && pack_asked == 1);
        GpuModel_End();
        GpuModel_PackRefused(GpuModel_Pose(lists[1][0] + 1));
        EXPECT(!begin(model, 0, 0, 0, 0) && !begin(model, 0, 0, 0, 0) && pack_asked == 1);
        pack_few = 0;
        pack_changes++;
        EXPECT(!begin(model, 0, 0, 0, 0) && !begin(model, 0, 0, 0, 0) && pack_asked == 2);
        pack_few = 1;
        pack_changes++;
        EXPECT(begin(model, 0, 0, 0, 0) == 2 && pack_asked == 3);
        GpuModel_End();
        GpuModel_SetPackFits(NULL);
        p = GpuModel_Pose(lists[1][0] + 1);
        for (i = 0; i < (int)(sizeof(shadow) / sizeof(shadow[0])); i++) shadow[i] = (uint16_t)((i * 40503u >> 3) | 1); /* and no number of the other tests' */
        TextureDump_Shadow = shadow;
        TextureDump_Prepare = pack_prepare;
        sort_as_ever(0, 0, 0, 1);
        words[0][0] = collect(lists[0][0]);
        draw_list(lists[0][0], words[0][0], vram_as_ever, state);
        SoftGpu_SetDeferred(1, 0);
        clear_screen();
        prepared[1] = prepared[2] = 0;
        SoftGpu_Gp0(lists[1][0], words[1][0]);
        EXPECT(SoftGpu_HoldsModels(~0u) && prepared[1] > 10 && prepared[2] > 10); /* asked for each, in the marker's place */
        TextureDump_Prepare = NULL; /* by the time it is drawn there is no pack, and other colours in its place */
        for (i = 0; i < (int)(sizeof(shadow) / sizeof(shadow[0])); i++) shadow[i] ^= 0x1234;
        EXPECT(!memcmp(SoftGpu_Vram(), vram_as_ever, sizeof(vram_of)));
        SoftGpu_SetDeferred(0, 0);
        TextureDump_Shadow = NULL;
        pack_words[at] = 0;
        pack_changes++;
        EXPECT(begin(model, 0, 0, 0, 0) == 2);
        GpuModel_End();
        GpuModel_SetPackMap(NULL, NULL);
    }

    GpuModel_Pieces = 60;
    for (round = 0; round < 60; round++) check_shared(round);
    GpuModel_Pieces = 160;
    printf("gpu_model_test: two models of the game's own in its table: %u lists, %u markers, %u lists too parted\n",
           shared_lists, shared_markers, shared_parted);
    EXPECT(shared_lists == 60 && shared_markers > 3 * shared_lists && shared_parted > 1);
    for (round = 0; round < 400; round++) check_shared_edges(round);
    printf("gpu_model_test: %u edges of two models among others' polygons, %u markers of edges alone, %u not in their place\n", shared_edges,
           edges_alone, edges_misplaced);
    EXPECT(shared_edges > 500 && edges_alone > 20 && !edges_misplaced && words_found > 1000);
    GpuModel_Forget(GPU_MODEL_SLOT(1));

    /* A texture of 16 bits, which may be a capture's: polygons. */
    take_model(model);
    units[0].records[0][(drivers[units[0].driver[0]].shape & 4) + 7] |= 1; /* the page word's depth: 2, or 3 */
    GpuModel_Forget(model);
    clear_table();
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    EXPECT(begin(model, 0, 0, 0, 0) == 1);
    draw_model();
    GpuModel_End();
    EXPECT(!begin(model, 0, 0, 0, 0));

    /* Farther than the game's table reaches (this one's is longer): the drivers', whatever they write there. A mod's
     * model, whose table has all the depths, is posed as far away. */
    for (way = 0; way < 2; way++) {
        take_model(model);
        for (i = 0; i < UNITS; i++) units[i].matrix[7] = (u32)between(5200, 9000);
        clear_table();
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        bank_now = way ? BANK : 0;
        if (way) {
            GpuModel_Forget(3);
            begin(3, BANK, 0, 0, 0);
            draw_model();
            GpuModel_End();
            clear_table();
            gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        }
        EXPECT(begin(way ? 3 : model, bank_now, 0, 0, 0) == 2);
        draw_model();
        x = GpuModel_End();
        EXPECT(way ? x > 0 : x == -1);
    }
    bank_now = 0;

    /* A list that is never drawn, or whose state was put back: its markers go into no other. */
    take_model(model);
    for (i = 0; i < 2; i++) {
        clear_table();
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        EXPECT(begin(model, 0, 0, 0, 0) == 2);
        draw_model();
        EXPECT(GpuModel_End() > 0);
        GpuModel_LinkLater();
        if (i) GpuModel_StateLoaded();
        else GpuModel_FrameOver();
        clear_table();
        GpuModel_LinkNow();
        flatten();
        EXPECT(!collect(list_now));
    }
    EXPECT(begin(model, 0, 0, 0, 0) == 1); /* and its mesh is of another model */
    GpuModel_End();
    check_overlaid(model);
    check_undrawn(model);
    check_gone(model);
    check_two_bases();
    /* More of them than a mesh keeps: polygons. */
    few_looks = 0;
    for (i = 0, x = 0; i < 12; i++) { /* the larger of them have */
        make_model(0);
        GpuModel_Forget(model);
        EXPECT(begin(model, 0, 0, 0, 0) == 1);
        draw_model();
        GpuModel_End();
        x += !begin(model, 0, 0, 0, 0);
    }
    EXPECT(x > 2);
    bank_now = BANK;
    for (i = 0; i < 6; i++) { /* a mod's model too; of its own tries, as some subtract */
        do {
            make_model(0);
            pose_near();
            GpuModel_Forget(9);
            clear_table();
            gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
            begin(9, BANK, 0, 0, 0);
            draw_model();
            GpuModel_End();
            clear_table();
            gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
            x = begin(9, BANK, 0, 0, 0) == 2;
            draw_model();
            x = x ? GpuModel_End() : 0;
        } while (x <= 0);
        check_overlaid(9);
    }
    for (i = 0; i < 4; i++) check_two_held();
    no_low_pages = 0;
}

int main(void)
{
    static const int blends[] = {0, 0, 0, 1, 2, 3, 4};
    GpuModelStats s;
    int round, frame, i;
    if (mmap(RAM, RAM_SIZE, PROT_READ | PROT_WRITE, MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) != RAM) {
        fprintf(stderr, "gpu_model_test: no memory where the console has its own: skipped\n");
        return 77;
    }
    units = (Unit *)ARENA;
    projected = (u32 *)(ARENA + sizeof(Unit) * UNITS);
    lit = projected + UNITS * VECTORS * 2;
    cache = lit + UNITS * VECTORS * 2;
    EXPECT((u8 *)(cache + VECTORS) < RAM + RAM_SIZE);
    SoftGpu_Reset();
    SoftGpu_Bank(BANK);
    fill_bank();

    /* With no picture that draws markers, or one that keeps no copy of VRAM, nothing is taken. */
    make_model(0);
    make_pose(0);
    EXPECT(!begin(0, BANK, 0, 0, 0));
    GpuModel_SetPicture(1);
    EXPECT(!begin(0, BANK, 0, 0, 0));
    SoftGpu_SetScale(2);
    SoftGpu_SetRecorder(&recorder);
    EXPECT(!begin(0, BANK, 0, 0, 0));
    SoftGpu_CopyTaken(&recorder);
    EXPECT(!begin(0, BANK + 1, 0, 0, 0)); /* a bank that was never made */
    TextureDump_Enabled = 1;
    EXPECT(!begin(0, BANK, 0, 0, 0));
    TextureDump_Enabled = 0;
    {
        const SoftGpuFadeRegion burning = {0, 0, 10, 10, 9, 0, 0, 0, 0, 0, 0};
        SoftGpu_SetFadeRegions(&burning, 1);
        EXPECT(!begin(0, BANK, 0, 0, 0));
        SoftGpu_SetFadeRegions(NULL, 0);
    }

    for (round = 0; round < 60; round++) {
        const int wild = round % 3 == 2, model = round % 24;
        make_model(wild);
        make_pose(wild);
        GpuModel_Forget(model);
        if (round % 7 == 0) fill_bank();
        tint(0x808080, 0);
        gModel_bCurrentDrawMode = 4;
        /* The drawing it is taken from is as ever. */
        sort_as_ever(0, 0, 0, 0);
        memcpy(packets_as_ever, PACKETS, PACKETS_SIZE);
        memset(PACKETS, 0x5a, PACKETS_SIZE);
        clear_table();
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        EXPECT(begin(model, BANK, 0, 0, 0) == 1);
        draw_model();
        EXPECT(GpuModel_End() == -1);
        stamp((u32)(uintptr_t)PACKETS, gGraphics_pPacketWorkCursor, BANK, 0, 0);
        EXPECT(!memcmp(PACKETS, packets_as_ever, PACKETS_SIZE));
        for (frame = 0; frame < 12; frame++) {
            const int blend = blends[any(7)];
            make_pose(wild);
            check_drawing(model, any(3) ? 0x808080 : any(0x1000000), blend, any(3) ? 0 : any(256), frame & 1);
            GpuModel_Frame();
            GpuModel_Replayed();
            if (!wild) {
                const uint32_t was = seed; /* what follows is made as without this */
                far_away = frame & 1; /* small on the screen: many of them are flat in whole pixels */
                make_pose(0);
                far_away = 0;
                check_edges(model);
                check_words();
                seed = was;
                GpuModel_Frame();
                GpuModel_Replayed();
            }
        }
    }
    printf("gpu_model_test: %u polygons nearly edge-on, %u that only whole pixels turn to us\n", edges_seen, turned_away);
    printf("gpu_model_test: %u quads with their first half turned from us, %u edges word for word, %u of them twice\n", bent, edges_matched, second_passes);
    EXPECT(edges_seen > 1000 && turned_away > 300 && bent > 100);
    EXPECT(edges_matched > 2000 && second_passes > 100);
    s = stats_since();
    EXPECT(s.taken == 60 && !s.refused);
    printf("gpu_model_test: %u of 720 drawings as poses, %u markers, %u polygons; %u undone\n", posed_models, markers, polygons, s.undone);
    EXPECT(posed_models > 250 && markers > posed_models && polygons > 15000);

    /* What its mesh was taken from is written over: as ever while it is so. */
    make_model(0);
    GpuModel_Forget(1);
    make_pose(0);
    tint(0x808080, 0);
    begin(1, BANK, 0, 0, 0);
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    clear_table();
    draw_model();
    GpuModel_End();
    EXPECT(begin(1, BANK, 0, 0, 1) == 2);
    GpuModel_End();
    for (i = 0; i < 2; i++) {
        s16 *moved = i ? units[0].normals[any(1)] : (s16 *)units[0].records[0];
        moved[0] ^= 0x40;
        if (!i) EXPECT(!begin(1, BANK, 0, 0, GPU_MODEL_WRITTEN));
        moved[0] ^= 0x40;
        EXPECT(begin(1, BANK, 0, 0, 1) == 2);
        GpuModel_End();
    }

    /* It stays so, and nothing writes there any more: taken anew, from what is there. */
    ((s16 *)units[0].records[0])[0] ^= 0x40;
    EXPECT(begin(1, BANK, 0, 0, GPU_MODEL_WAS_WRITTEN) == 1);
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    clear_table();
    draw_model();
    GpuModel_End();
    EXPECT(begin(1, BANK, 0, 0, GPU_MODEL_WRITTEN) == 2);
    GpuModel_End();

    /* A normal's number past the arena, in a model the drivers might never light it for: not taken. */
    GpuModel_Forget(2);
    EXPECT(GpuModel_Begin(2, BANK, 0, 0, 0, (u32)(uintptr_t)ARENA, sizeof(Unit) / 2) == 1);
    draw_model();
    EXPECT(GpuModel_End() == -1 && !begin(2, BANK, 0, 0, 0));

    /* A driver that is no model's in the middle of one: what was left out is put back, and the drivers go on. */
    stats_since();
    for (i = 0; i < UNITS; i += 2) {
        u32 ever, bytes;
        GpuModel_Forget(1);
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        clear_table();
        outline_at = -1;
        EXPECT(begin(1, BANK, 0, 0, 0) == 1);
        draw_model();
        GpuModel_End();
        extra_count = 0;
        outline_at = i;
        ever = sort_as_ever(0, 0, 0, 0);
        memcpy(packets_as_ever, PACKETS, PACKETS_SIZE);
        memcpy(list_as_ever, TAGS, ENTRIES * 4);
        memset(PACKETS, 0x5a, PACKETS_SIZE);
        clear_table();
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        memset(projected, 0, (size_t)UNITS * VECTORS * 8);
        EXPECT(begin(1, BANK, 0, 0, 0) == 2);
        draw_model();
        bytes = (u32)GpuModel_End();
        EXPECT(bytes == (u32)-1 && gGraphics_pPacketWorkCursor == ever);
        stamp((u32)(uintptr_t)PACKETS, ever, BANK, 0, 0);
        EXPECT(!memcmp(PACKETS, packets_as_ever, PACKETS_SIZE));
        EXPECT(!memcmp(TAGS, list_as_ever, ENTRIES * 4));
    }
    EXPECT(stats_since().undone == (UNITS + 1) / 2);
    for (i = 0; i < 2; i++) { /* the third time it is given up */
        EXPECT(begin(1, BANK, 0, 0, 0) == 2);
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        clear_table();
        draw_model();
        GpuModel_End();
    }
    EXPECT(!begin(1, BANK, 0, 0, 0));
    outline_at = -1;
    GpuModel_Forget(1);
    begin(1, BANK, 0, 0, 0);
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    clear_table();
    draw_model();
    GpuModel_End();

    /* A state while a frame is made whose packets lie where the last one's did, as in the mods' packet area: they are as
     * they were, during and after, but for the last one's markers, which are nothing's meanwhile. */
    {
        static u8 before[PACKETS_SIZE], during[PACKETS_SIZE];
        int bytes, changed = 0;
        clear_table();
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        make_pose(0);
        EXPECT(begin(1, BANK, 0, 0, 0) == 2);
        draw_model();
        bytes = GpuModel_End();
        EXPECT(bytes > 400);
        GpuModel_Link((u32)(uintptr_t)TAGS, ENTRIES, END);
        GpuModel_Frame();
        EXPECT((TAGS[ENTRIES - 1] & LINK) && ((u32 *)PACKETS)[1] != (GPU_MODEL_MARK | GPU_MODEL_MARK_WORDS)); /* it lies farther on */
        for (i = 0; i < 20; i++) PACKETS[i] = (u8)(0x31 + i);
        memcpy(before, PACKETS, PACKETS_SIZE);
        GpuModel_InPackets(1);
        memcpy(during, PACKETS, PACKETS_SIZE);
        GpuModel_InPackets(0);
        EXPECT(!memcmp(PACKETS, before, PACKETS_SIZE));
        for (i = 0; i < (int)PACKETS_SIZE; i++) changed += during[i] != before[i];
        EXPECT(changed > 0 && changed <= 4 * (1 + GPU_MODEL_MARK_WORDS));
    }

    /* More models in one frame than there is room for poses: the rest are polygons, and none is lost. */
    for (int redrawn = 0; redrawn < 2; redrawn++) {
        int first = 0;
        GpuModel_Replayed();
        for (i = 0; i < 700; i++) {
            if (!begin(1, BANK, 0, 0, 0)) break;
            clear_table();
            gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
            draw_model();
            EXPECT(GpuModel_End() > 0);
            GpuModel_Link((u32)(uintptr_t)TAGS, ENTRIES, END);
            flatten();
            if (!i) first = (int)collect(list_now);
        }
        EXPECT(i > 400 && i < 513 && first == 1 + GPU_MODEL_MARK_WORDS && GpuModel_Pose(list_now + 1));
        if (redrawn) { /* the picture, in the middle of the frame: the list is still to be drawn */
            GpuModel_Replayed();
            EXPECT(!begin(1, BANK, 0, 0, 0));
        }
        GpuModel_Frame();
        if (!redrawn) EXPECT(!begin(1, BANK, 0, 0, 0)); /* drawn, but not yet by the picture */
        GpuModel_Replayed();
        EXPECT(begin(1, BANK, 0, 0, 0) == 2);
        GpuModel_End();
    }

    /* Lights kept from before, and a tint that draws each polygon twice: the drivers'. */
    gModel_bCurrentDrawMode = 0;
    begin(1, BANK, 0, 0, 0);
    tint(0x808080, 0);
    draw_model();
    EXPECT(GpuModel_End() == -1);
    gModel_bCurrentDrawMode = 4;
    tint(0x808080, 5);
    begin(1, BANK, 0, 1, 0);
    draw_model();
    EXPECT(GpuModel_End() == -1);
    tint(0x808080, 0);

    /* Held, and its bank written over before the next is drawn from it: each has the texels it came with. */
    {
        static u32 lists[2][LIST_WORDS];
        size_t words[2];
        for (i = 0; i < 2; i++) {
            make_pose(0);
            sort_as_ever(0, 0, 0, 0);
            clear_table();
            gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
            EXPECT(begin(1, BANK, 0, 0, 0) == 2);
            draw_model();
            EXPECT(GpuModel_End() > 0);
            GpuModel_Link((u32)(uintptr_t)TAGS, ENTRIES, END);
            flatten();
            words[i] = collect(lists[i]);
        }
        for (i = 0; i < 2; i++) {
            const uint32_t kept = seed;
            fill_bank();
            SoftGpu_SetDeferred(i, 0);
            clear_screen();
            SoftGpu_Gp0(lists[0], words[0]);
            fill_bank();
            SoftGpu_Gp0(lists[1], words[1]);
            memcpy(i ? vram_of : vram_as_ever, SoftGpu_Vram(), sizeof(vram_of));
            if (!i) seed = kept; /* the same texels again */
        }
        EXPECT(!memcmp(vram_of, vram_as_ever, sizeof(vram_of)));
        SoftGpu_SetDeferred(0, 0);
    }

    /* Held, and its place taken by another: rastered first, from what it was. */
    {
        u32 state[6];
        size_t words;
        sort_as_ever(0, 0, 0, 1);
        words = collect(list_as_ever);
        draw_list(list_as_ever, words, vram_as_ever, state);
        clear_table();
        gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
        EXPECT(begin(1, BANK, 0, 0, 0) == 2);
        draw_model();
        EXPECT(GpuModel_End() > 0);
        GpuModel_Link((u32)(uintptr_t)TAGS, ENTRIES, END);
        flatten();
        words = collect(list_now);
        SoftGpu_SetDeferred(1, 0);
        clear_screen();
        SoftGpu_Gp0(list_now, words);
        EXPECT(SoftGpu_HoldsModels(~0u));
        for (i = 0; i < 1400; i++) { /* models go, and poses are made, until its own are written over */
            GpuModel_Frame();
            if (i < 1100) GpuModel_Replayed();
            make_model(0);
            GpuModel_Forget(i % 24);
            begin(i % 24, BANK, 0, 0, 0);
            clear_table();
            gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
            draw_model();
            GpuModel_End();
            begin(i % 24, BANK, 0, 0, 0);
            draw_model();
            GpuModel_End();
        }
        EXPECT(!SoftGpu_HoldsModels(~0u));
        EXPECT(!memcmp(SoftGpu_Vram(), vram_as_ever, sizeof(vram_of)));
        EXPECT(SoftGpu_Gp0(list_now, words) == words); /* its marker once more: of nothing */
        EXPECT(!memcmp(SoftGpu_Vram(), vram_as_ever, sizeof(vram_of)));
        EXPECT(GpuModel_Behind());
        GpuModel_Replayed();
        EXPECT(!GpuModel_Behind());
        SoftGpu_SetDeferred(0, 0);
    }
    check_vram_models();
    /* What the drivers have after all, half way. */
    {
        unsigned placed = 0, kept = 0;
        int bytes;
        bank_now = BANK;
        tint(0x808080, 0);
        light_mode();
        for (i = 0; i < 42; i++) {
            /* A model that can be a pose: some subtract by themselves, which is the drivers' to do. */
            for (bytes = i % UNITS; bytes <= 0;) {
                make_model(0);
                make_pose(0);
                GpuModel_Forget(1);
                clear_table();
                gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
                EXPECT(begin(1, BANK, 0, 0, 0) == 1);
                draw_model();
                GpuModel_End();
                clear_table();
                gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
                bytes = begin(1, BANK, 0, 0, 0) == 2;
                draw_model();
                bytes = bytes ? GpuModel_End() : 0;
            }
            stats_since();
            far_away = i & 1; /* small on the screen: many of them are nearly edge-on */
            make_pose(0);
            check_given_up(i % UNITS, &placed, &kept);
        }
        far_away = 0;
        printf("gpu_model_test: given up midway: %u corners at their places, %u edges\n", placed, kept);
        EXPECT(placed > 3000 && kept > 60);
    }
    if (!failures) printf("gpu_model_test: ok\n");
    return failures != 0;
}
