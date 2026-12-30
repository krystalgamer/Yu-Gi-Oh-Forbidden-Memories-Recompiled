/* What the game's fog drivers draw (src/game/sorted_entry_render.c: the campaign map, the duel's board), as a pose of slot 2's
 * model (src/pc/render/gpu_model.c), against the drivers themselves: the packets and the table as a state has them, the list as
 * the software GPU draws it, the polygons that are the picture's alone, and what is found by its screen word.
 *
 * Packets link by 24-bit addresses, so all lies where the console has it, and the program is a 32-bit one (CMakeLists.txt). */
#include "types.h"
#include "psyq/libgte.h"
#include "psyq/libgpu.h"
#include "psyq/libgs.h"
#include "psyq/libhmd.h"
#include "pc/compat/gte.h"
#include "pc/compat/pgxp.h"
#include "pc/render/gpu_model.h"
#include "pc/render/soft_gpu.h"
#include "pc/render/texture_dump.h"
#include "game/sorted_entry_render.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static int failures;
#define EXPECT(condition)                                                        \
    do {                                                                         \
        if (!(condition)) {                                                      \
            if (failures++ < 20) fprintf(stderr, "gpu_fog_test:%d: %s\n", __LINE__, #condition); \
        }                                                                        \
    } while (0)

u32 gGraphics_pPacketWorkCursor;
u32 gModel_dwPolyFt3Template, gModel_dwPolyFt4Template, gModel_dwPolyGt3Template, gModel_dwPolyGt4Template;
u32 gModel_dwPolyFt3SemiTemplate, gModel_dwPolyFt4SemiTemplate, gModel_dwPolyGt3SemiTemplate, gModel_dwPolyGt4SemiTemplate;
u32 gModel_dwTpageBlendRateBits, gModel_dwSecondPassClutBits, gModel_dwLitColorCacheBase;
s8 gModel_bCurrentDrawMode, gModel_bBlendRateActive;
u32 gModel_dwLineF3Template, gModel_dwLineF4Template, gModel_dwDrawModeTemplate;
int Fields_UnmirrorCentre(void) { return 0; }
void Fields_UnmirrorQuadUV(unsigned short uv[4], const int z[4]) { (void)uv; (void)z; }
int BattleModels_SortingMonster(void) { return 0; }
int TextureDump_Enabled;
int (*TextureDump_Prepare)(int page_x, int page_y, int depth, int clut_x, int clut_y, int u, int v);
uint32_t *TextureDump_Tags;
uint8_t TextureDump_Clean[TEXTURE_CLEAN_COLUMNS * SOFT_GPU_HEIGHT];
uint16_t *TextureDump_Shadow;
unsigned TextureDump_TouchCount(void) { return 0; }
void TextureDump_Init(void) {}
void Model_GpuUnit(const u32 *ot, u32 shift);

#define RAM ((u8 *)0x80200000u)
#define RAM_SIZE 0x100000u
#define TAGS ((u32 *)RAM)
#define PACKETS (RAM + 0x8000)
#define PACKETS_SIZE 0x40000u
#define DATA (RAM + 0x60000)
#define LINK 0xffffffu
#define SCRATCHPAD ((void *)SCRATCHPAD_ADDR(0x1F800000u))
#define UNITS 3
#define RECORDS 40 /* triangles, and as many quads, of a unit */
#define VECTORS 200 /* so many normals that a mesh's lights are over the first room a list gets (grow, gpu_model.c) */
#define OTHERS 60
static int entries = 1024;
static u32 *tags = TAGS; /* the table at hand */

static uint32_t seed = 1;
static u32 any(u32 below)
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) % below;
}
static int between(int a, int b) { return a + (int)any((u32)(b - a + 1)); }

static struct Unit {
    u32 matrix[13];
    u16 *records[2];
    SVECTOR *vertices, *normals;
} units[UNITS];
static u32 view[8];    /* far colour, OFX, OFY, H, DQA, DQB */
static u32 color[5], back[3];
static struct { int entry; u32 word; } others[2][OTHERS]; /* sorted before the model and after it */

static void make_model(void)
{
    int u, i, k, quad;
    u8 *at = DATA;
    for (u = 0; u < UNITS; u++) {
        units[u].vertices = (SVECTOR *)at;
        units[u].normals = (SVECTOR *)(at + VECTORS * 8);
        at += VECTORS * 16;
        for (i = 0; i < VECTORS; i++) {
            SVECTOR *v = &units[u].vertices[i], *n = &units[u].normals[i];
            v->vx = (s16)between(-300, 300), v->vy = (s16)between(-300, 300), v->vz = (s16)between(-300, 300), v->pad = 0;
            n->vx = (s16)between(-2900, 2900), n->vy = (s16)between(-2900, 2900), n->vz = (s16)between(-2900, 2900), n->pad = 0;
        }
        for (quad = 0; quad < 2; quad++) {
            u16 *r = units[u].records[quad] = (u16 *)at;
            for (i = 0; i < RECORDS; i++, r += quad ? 14 : 12) {
                for (k = 0; k < (quad ? 14 : 12); k++) r[k] = (u16)any(0x10000);
                r[1] = (u16)((0xf0 + any(2)) << 6 | any(5)); /* 40 pages with palettes: 64 are the most */
                r[3] = (u16)(any(2) | 0x10 | any(2) << 7);
                for (k = 0; k < (quad ? 4 : 3); k++) {
                    r[quad && !k ? 5 : 6 + k * 2] = (u16)any(VECTORS);
                    r[7 + k * 2] = (u16)any(VECTORS);
                }
            }
            at = (u8 *)r;
        }
    }
    EXPECT(at < RAM + RAM_SIZE);
}

/* `near`: 1 corners behind us and too close; 2 all of it small and in the first entries of the table. */
static void make_view(int near)
{
    const int most = near == 2 ? 180 : 3000;
    int u, i;
    for (u = 0; u < UNITS; u++) {
        for (i = 0; i < 5; i++) units[u].matrix[i] = (u16)between(-most, most) | (u32)(i < 4 ? between(-most, most) : 0) << 16;
        for (i = 0; i < 2; i++) units[u].matrix[5 + i] = (u32)between(near == 2 ? -20 : -300, near == 2 ? 20 : 300);
        units[u].matrix[7] = (u32)(near == 2 ? between(60, 100) : near ? between(-200, 600) : between(700, entries == 64 ? 6000 : 4000));
        for (i = 0; i < 5; i++) units[u].matrix[8 + i] = (u16)between(-4096, 4096) | (u32)between(-4096, 4096) << 16;
    }
    for (i = 0; i < 5; i++) color[i] = (u16)between(0, 4096) | (u32)between(0, 4096) << 16;
    for (i = 0; i < 3; i++) back[i] = (u32)between(-1000, 1500), view[i] = any(2) ? 0 : (u32)between(0, 0xff0);
    view[3] = 160u << 16;
    view[4] = 120u << 16;
    view[5] = (u32)(near == 2 ? between(20, 50) : between(200, 600));
    view[6] = (u32)(any(3) ? -between(0, 6000) : -between(20000, 32767)); /* the last: a cue that overflows, near */
    view[7] = (u32)between(0x400000, 0x1800000);
    gModel_dwFogBaseColor = any(2) ? 0x808080u : any(0x1000000);
    for (i = 0; i < 0x400; i++) ((u8 *)SCRATCHPAD)[i] = (u8)any(256);
    for (u = 0; u < 2; u++)
        for (i = 0; i < OTHERS; i++) others[u][i].entry = between(any(4) != 0, entries == 64 ? 63 : 70), others[u][i].word = any(0x1000000);
}

static void draw_others(int which, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        u32 *p = (u32 *)(uintptr_t)gGraphics_pPacketWorkCursor, *tag = &tags[others[which][i].entry];
        const u32 words[4] = {0x20000000u | others[which][i].word, (u32)i, (u32)which, 0};
        float at[4][3] = {{(float)i, (float)which, 1}, {3, 4, 1}, {5, 6, 1}, {0, 0, 0}};
        if (i % 3 == 0) Pgxp_Edge(*tag & LINK, words, 4, at, 3); /* as another model's driver leaves one */
        p[0] = 4u << 24 | (*tag & LINK);
        p[1] = 0x20000000u | others[which][i].word;
        p[2] = 0x00200010u + (u32)i, p[3] = 0x00300090u, p[4] = 0x00700030u;
        *tag = (*tag & ~LINK) | ((u32)(uintptr_t)p & LINK);
        gGraphics_pPacketWorkCursor += 20;
    }
}

static int changed_driver; /* the last block is given as another's, as the game does when it takes a model's drivers away */
static void draw_model(void)
{
    u32 table[5] = {0, (u32)(uintptr_t)tags, 0, 0, 0};
    int u, i, quad;
    while (1 << table[0] < entries) table[0]++;
    for (i = 0; i < 3; i++) Memories_GteWriteControl(21u + (unsigned)i, view[i]), Memories_GteWriteControl(13u + (unsigned)i, back[i]);
    for (i = 3; i < 8; i++) Memories_GteWriteControl(21u + (unsigned)i, view[i]);
    for (i = 0; i < 5; i++) Memories_GteWriteControl(16u + (unsigned)i, color[i]);
    for (u = 0; u < UNITS; u++) {
        for (i = 0; i < 13; i++) Memories_GteWriteControl((unsigned)i, units[u].matrix[i]);
        Model_GpuUnit(table, 14 - table[0]);
        for (quad = 0; quad < 2; quad++) {
            u32 primitive[2] = {RECORDS << 16, 0};
            GsARGUNIT_NORMAL arg;
            memset(&arg, 0, sizeof(arg));
            if (changed_driver && u == UNITS - 1 && quad) primitive[0] = (RECORDS - 1) << 16;
            arg.primp = (void *)primitive;
            arg.tagp = (GsOT *)table;
            arg.out_packetp = (void *)(uintptr_t)gGraphics_pPacketWorkCursor;
            arg.primtop = (void *)units[u].records[quad];
            arg.vertop = units[u].vertices;
            arg.nortop = units[u].normals;
            EXPECT((quad ? Model_DrawFogTexturedQuads : Model_DrawFogTexturedTriangles)(&arg) == primitive + 2);
        }
    }
}

static void clear_table(void)
{
    int i;
    for (i = entries; i < 1024; i++) tags[i] = LINK; /* no entries of it: what a driver sorts there is lost */
    for (i = 1; i < entries; i++) tags[i] = (u32)(uintptr_t)&tags[i - 1] & LINK;
    tags[0] = LINK;
    memset(PACKETS, 0x5a, PACKETS_SIZE);
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
}

#define BEYOND ((u32 *)(DATA - 32))
/* GsSortOt: what entry 0 leads to in the end is another table, here of one polygon. */
static void join_tables(void)
{
    u32 *beyond = BEYOND, at = (u32)(uintptr_t)&tags[entries - 1];
    beyond[0] = 4u << 24 | LINK;
    beyond[1] = 0x20405060u, beyond[2] = 0x00100010u, beyond[3] = 0x00100050u, beyond[4] = 0x00500010u;
    while ((*(u32 *)(uintptr_t)at & LINK) != LINK) at = 0x80000000u | (*(u32 *)(uintptr_t)at & LINK);
    *(u32 *)(uintptr_t)at = (*(u32 *)(uintptr_t)at & ~LINK) | ((u32)(uintptr_t)beyond & LINK);
}

/* What the picture draws, in its order: polygons by the words of their first corner and their exact places, edges among them. */
typedef struct Drawn {
    u32 what, first_uv;
    float at[4][2];
} Drawn;
#define DRAWN 4000
static Drawn as_ever[DRAWN], now[DRAWN];
static u32 words_ever[DRAWN * 12];
static size_t list_words;
static struct { u32 word; int found; float at[3]; } looked[DRAWN * 12];
static int looked_count;

static void from_words(Drawn *d, const u32 *words, u32 packet, const PgxpEdge *edge)
{
    const int corners = words[0] >> 24 == 0x3c ? 4 : 3, step = words[0] >> 24 >= 0x34 ? 3 : 1;
    int k;
    memset(d, 0, sizeof(*d));
    d->what = (words[0] >> 24) | (edge ? 0x100u : 0u);
    if (step == 1) {
        d->first_uv = words[0];
        return;
    }
    d->first_uv = words[2] & 0xffffu;
    for (k = 0; k < corners; k++) {
        float w;
        if (edge) memcpy(d->at[k], edge->xyw[k], 8);
        else if (Pgxp_FindAt((packet & LINK) + 8 + (u32)k * 12, words[1 + k * 3], &d->at[k][0], &d->at[k][1], &w) != 1) d->at[k][0] = -9999;
    }
}

static unsigned turned;
static void from_pose(Drawn *d, const GpuModelPose *p, u16 which, int edge)
{
    const GpuModelPolygon *polygon = &p->mesh->polygons[which & 0x3fff];
    int k;
    memset(d, 0, sizeof(*d));
    d->what = (polygon->kind & GPU_MODEL_QUAD ? 0x3cu : 0x34u) | (edge ? 0x100u : 0u);
    d->first_uv = polygon->uv[0];
    for (k = 0; k < (polygon->kind & GPU_MODEL_QUAD ? 4 : 3); k++) {
        int32_t at[2];
        GpuModel_Exactly(p, polygon->vertex[k], at);
        d->at[k][0] = (float)at[0] / 256.0f;
        d->at[k][1] = (float)at[1] / 256.0f;
    }
    /* A triangle that turned to us in whole pixels alone is drawn all the same. */
    if (!edge && p->exact && Pgxp_Area(d->at[0], d->at[1], d->at[2]) < 0 && d->at[0][0] - d->at[1][0] < 200 && d->at[1][0] - d->at[0][0] < 200 &&
        d->at[0][0] - d->at[2][0] < 200 && d->at[2][0] - d->at[0][0] < 200) {
        EXPECT(which & 0x4000);
        turned++;
    }
}

static int walk(Drawn *to, u32 *words, size_t *count)
{
    const PgxpEdge *list = NULL;
    size_t edges = 0, e = 0;
    u32 link = (u32)(uintptr_t)&tags[entries - 1] & LINK;
    int n = 0, k = 0, i;
    *count = 0;
    if (Pgxp_EdgesBegin()) {
        /* An edge alone in entry 0 lies before the list's end when the drivers leave it, and in its place when the pose has it:
         * here in its place too, before the table that comes after. */
        for (; link != LINK; link = *(u32 *)(uintptr_t)(0x80000000u | link) & LINK) {
            if (link == ((u32)(uintptr_t)BEYOND & LINK)) Pgxp_EdgesNode(LINK, (size_t)k);
            Pgxp_EdgesNode(link, (size_t)k++);
        }
        edges = Pgxp_EdgesEnd(&list);
    }
    for (k = 0, link = (u32)(uintptr_t)&tags[entries - 1] & LINK;; k++) {
        const u32 *packet = (const u32 *)(uintptr_t)(0x80000000u | link);
        for (; e < edges && list[e].before == (u32)k; e++) from_words(&to[n++], list[e].packet + 1, 0, &list[e]);
        if (link == LINK || n > DRAWN - 500) break;
        link = packet[0] & LINK;
        memcpy(words + *count, packet + 1, (packet[0] >> 24) * 4);
        *count += packet[0] >> 24;
        if (!(packet[0] >> 24)) continue;
        if (packet[1] >> 24) {
            from_words(&to[n++], packet + 1, (u32)(uintptr_t)packet, NULL);
        } else {
            int from, end;
            const GpuModelPose *p = GpuModel_EdgesAlone(packet + 2, &from, &end);
            if (p) {
                for (; from < end; from++) from_pose(&to[n++], p, p->edges[from].polygon, 1);
                continue;
            }
            EXPECT((p = GpuModel_Pose(packet + 2)) != NULL);
            if (!p) continue;
            from = GpuModel_FirstEdge(p, packet[3]);
            end = (int)(packet[3] + packet[4]);
            {
                const int last = end == p->count ? p->edge_count : GpuModel_FirstEdge(p, (u32)end);
                for (i = (int)packet[3]; i <= end; i++) {
                    for (; from < last && p->edges[from].before <= i; from++)
                        if (!p->edges[from].alone) from_pose(&to[n++], p, p->edges[from].polygon, 1);
                    if (i < end) from_pose(&to[n++], p, p->order[i], 0);
                }
            }
        }
    }
    return n;
}

static void look_up(int first)
{
    int i;
    if (first)
        for (looked_count = 0; looked_count < (int)list_words; looked_count++) looked[looked_count].word = words_ever[looked_count];
    for (i = 0; i < looked_count; i++) {
        float at[3] = {0, 0, 0};
        const int found = Pgxp_Find(looked[i].word, &at[0], &at[1], &at[2]);
        if (first) looked[i].found = found, memcpy(looked[i].at, at, sizeof(at));
        else EXPECT(found == looked[i].found && !memcmp(at, looked[i].at, sizeof(at)));
    }
}

/* --- the GPU ---------------------------------------------------------------- */
static void none_gp0(const uint32_t *w, size_t n) { (void)w; (void)n; }
static void none_load(int x, int y, int w, int h, const uint16_t *p) { (void)x; (void)y; (void)w; (void)h; (void)p; }
static void none_move(int a, int b, int c, int d, int w, int h) { (void)a; (void)b; (void)c; (void)d; (void)w; (void)h; }
static void none_fill(int x, int y, int w, int h, uint32_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static void none_resync(int s, const uint32_t w[6]) { (void)s; (void)w; }
static void none_patch(int x, int y, int w, int h, const uint16_t *p) { (void)x; (void)y; (void)w; (void)h; (void)p; }
static const SoftGpuRecorder recorder = {none_gp0, none_load, none_move, none_fill, none_resync, NULL, NULL, none_patch};
static u16 vram_ever[1024 * 512];
static void draw_list(const u32 *words, size_t count, u16 *vram)
{
    static const u32 setup[6] = {0xe1000000u, 0xe2000000u, 0xe3000000u, 0xe4000000u | 319u | 239u << 10, 0xe5000000u, 0xe6000000u};
    SoftGpu_Gp0(setup, 6);
    SoftGpu_Fill(0, 0, 320, 240, 0x402010);
    EXPECT(SoftGpu_Gp0(words, count) == count);
    memcpy(vram, SoftGpu_Vram(), sizeof(vram_ever));
}

static u8 packets_ever[PACKETS_SIZE], packets_before[PACKETS_SIZE];
static u32 tags_ever[1024], tags_before[1024], words_now[DRAWN * 12];
static u16 vram_now[1024 * 512];
static int as_first;
static unsigned exactly_given_up, past_end, first_ones, posed, polygons, edges_seen, given_up, markers;

static int begin_slot(int slot)
{
    const int how = GpuModel_Begin(GPU_MODEL_SLOT(slot), 0, 0, 0, GPU_MODEL_WAS_WRITTEN, (u32)(uintptr_t)RAM, RAM_SIZE);
    if (how) GpuModel_Table((u32)(uintptr_t)tags, entries);
    return how;
}
static int begin_ground(void) { return begin_slot(2); }

static void frame(int near, int precise, int crowd)
{
    int n[2], i, begun, bytes;
    size_t count;
    u32 cursor;
    make_view(near);
    Pgxp_Active = Pgxp_Positions = precise;
    /* the drivers */
    GpuModel_FrameOver();
    Pgxp_NextFrame(), Pgxp_NextFrame(), Pgxp_DropEdges(0);
    clear_table();
    draw_others(0, crowd);
    draw_model();
    draw_others(1, crowd);
    cursor = gGraphics_pPacketWorkCursor;
    memcpy(packets_ever, PACKETS, PACKETS_SIZE);
    memcpy(tags_ever, TAGS, (size_t)entries * 4);
    join_tables();
    n[0] = walk(as_ever, words_ever, &list_words);
    look_up(1);
    draw_list(words_ever, list_words, vram_ever);
    /* and the pose */
    Pgxp_NextFrame(), Pgxp_NextFrame(), Pgxp_DropEdges(0);
    clear_table();
    draw_others(0, crowd);
    begun = begin_ground();
    EXPECT(begun == 2);
    draw_model();
    bytes = GpuModel_End();
    as_first = (TAGS[0] & LINK) == LINK;
    if (bytes > 0) GpuModel_LinkLater();
    as_first = as_first && (TAGS[0] & LINK) != LINK; /* it has its place in entry 0 already */
    draw_others(1, crowd);
    EXPECT(gGraphics_pPacketWorkCursor == cursor);
    if (bytes <= 0) { /* it was the drivers' in the end: all of it as ever */
        given_up += bytes < 0; /* 0: nothing of it is seen */
        EXPECT(!memcmp(PACKETS, packets_ever, PACKETS_SIZE) && !memcmp(TAGS, tags_ever, (size_t)entries * 4));
        for (i = entries; i < 1024 && TAGS[i] == LINK; i++) continue;
        past_end += i < 1024; /* the farthest lay past the table's end: the ground has no longer copy of it, as a mod's battle has */
    } else {
        memcpy(packets_before, PACKETS, PACKETS_SIZE);
        memcpy(tags_before, TAGS, (size_t)entries * 4);
        GpuModel_InPackets(1);
        EXPECT(!memcmp(PACKETS, packets_ever, PACKETS_SIZE));
        EXPECT(!memcmp(TAGS, tags_ever, (size_t)entries * 4));
        GpuModel_InPackets(0);
        EXPECT(!memcmp(PACKETS, packets_before, PACKETS_SIZE) && !memcmp(TAGS, tags_before, (size_t)entries * 4));
        posed++;
        first_ones += as_first && begun && (*(u32 *)(uintptr_t)(0x80000000u | (TAGS[0] & LINK)) >> 24) == 0;
    }
    join_tables();
    GpuModel_LinkNow();
    look_up(0);
    n[1] = walk(now, words_now, &count);
    if (precise && !bytes) n[0] = n[1] = 0; /* no polygon of it was sent: it is not drawn, nor are its edges */
    exactly_given_up += precise && bytes < 0;
    EXPECT(n[0] == n[1]);
    for (i = 0; i < n[0] && i < n[1]; i++) {
        EXPECT(as_ever[i].what == now[i].what && as_ever[i].first_uv == now[i].first_uv);
        if (precise) EXPECT(!memcmp(&as_ever[i], &now[i], sizeof(now[i])));
        edges_seen += precise && bytes > 0 && (as_ever[i].what == 0x134 || as_ever[i].what == 0x13c);
        polygons += bytes > 0 && (as_ever[i].what & 0x130) == 0x30;
    }
    draw_list(words_now, count, vram_now);
    EXPECT(!memcmp(vram_now, vram_ever, sizeof(vram_ever)));
    GpuModel_Frame();
    GpuModel_FrameOver();
    GpuModel_Replayed();
}

/* Two tables with a pose each that wait at once, as in a battle: the ground's, which leads to the other's, and in that a model of slot
 * 0's. Which waits first is `turn`'s. Where the tables have their polygons is the drivers' too, in a state and in the list. */
#define OTHER_TAGS ((u32 *)(RAM + 0x4000))
static int both_drawn(int turn, int posing)
{
    static const int slots[2] = {2, 0};
    int k, poses = 0;
    tags = OTHER_TAGS, clear_table();
    tags = TAGS, clear_table();
    for (k = 0; k < 2; k++) {
        const int second = k ^ turn;
        int how = 0;
        tags = second ? OTHER_TAGS : TAGS;
        draw_others(second, 30);
        if (posing) EXPECT((how = begin_slot(slots[second])) == 2);
        draw_model();
        if (how == 2 && GpuModel_End() > 0) {
            GpuModel_LinkLater();
            poses++;
        }
        draw_others(!second, 30);
    }
    return poses;
}

static void both_joined(void)
{
    u32 at = (u32)(uintptr_t)&TAGS[entries - 1];
    while ((*(u32 *)(uintptr_t)at & LINK) != LINK) at = 0x80000000u | (*(u32 *)(uintptr_t)at & LINK);
    *(u32 *)(uintptr_t)at = (*(u32 *)(uintptr_t)at & ~LINK) | ((u32)(uintptr_t)&OTHER_TAGS[entries - 1] & LINK);
    tags = OTHER_TAGS;
    join_tables();
    tags = TAGS;
}

static int two_tables(int turn, int precise)
{
    static u32 others_ever[1024];
    GpuModelStats s;
    size_t count;
    int n[2], i, poses;
    make_view(0);
    Pgxp_Active = Pgxp_Positions = precise;
    GpuModel_FrameOver();
    Pgxp_NextFrame(), Pgxp_NextFrame(), Pgxp_DropEdges(0);
    both_drawn(turn, 0);
    memcpy(packets_ever, PACKETS, PACKETS_SIZE);
    memcpy(tags_ever, TAGS, sizeof(tags_ever));
    memcpy(others_ever, OTHER_TAGS, sizeof(others_ever));
    both_joined();
    n[0] = walk(as_ever, words_ever, &list_words);
    draw_list(words_ever, list_words, vram_ever);
    Pgxp_NextFrame(), Pgxp_NextFrame(), Pgxp_DropEdges(0);
    poses = both_drawn(turn, 1);
    GpuModel_InPackets(1);
    EXPECT(!memcmp(PACKETS, packets_ever, PACKETS_SIZE) && !memcmp(TAGS, tags_ever, sizeof(tags_ever)) &&
           !memcmp(OTHER_TAGS, others_ever, sizeof(others_ever)));
    GpuModel_InPackets(0);
    both_joined();
    GpuModel_Stats(&s);
    GpuModel_LinkNow();
    n[1] = walk(now, words_now, &count);
    EXPECT(n[0] == n[1]);
    for (i = 0; i < n[0] && i < n[1]; i++)
        EXPECT(as_ever[i].what == now[i].what && as_ever[i].first_uv == now[i].first_uv && (!precise || !memcmp(&as_ever[i], &now[i], sizeof(now[i]))));
    draw_list(words_now, count, vram_now);
    EXPECT(!memcmp(vram_now, vram_ever, sizeof(vram_ever)));
    GpuModel_Stats(&s);
    EXPECT(!s.lost && (poses < 2 || (s.most > 0 && s.most < s.markers))); /* the most of one table, and there are two */
    GpuModel_Frame();
    GpuModel_FrameOver();
    GpuModel_Replayed();
    return poses == 2;
}

/* The lists that gpu_model.c keeps, with a mark of ours behind each (CMakeLists.txt has the linker send its realloc and free here):
 * it is there still unless something was written past the end. */
void *__real_realloc(void *from, size_t size);
void __real_free(void *from);
#define MARK 0x5ea1ed5ea1ed5ea1ull
#define LISTS 4096 /* 512 poses have some each */
static struct { u8 *at; size_t size; } lists[LISTS];
static int marks_whole(void)
{
    const unsigned long long mark = MARK;
    int i, whole = 1;
    for (i = 0; i < LISTS; i++) whole &= !lists[i].at || !memcmp(lists[i].at + lists[i].size, &mark, sizeof(mark));
    return whole;
}
static void unlisted(const void *from)
{
    int i;
    EXPECT(marks_whole());
    for (i = 0; i < LISTS; i++)
        if (from && lists[i].at == from) lists[i].at = NULL;
}
void *__wrap_realloc(void *from, size_t size)
{
    const unsigned long long mark = MARK;
    u8 *now_at;
    int i;
    unlisted(from);
    now_at = __real_realloc(from, size + sizeof(mark));
    if (!now_at) return NULL;
    memcpy(now_at + size, &mark, sizeof(mark));
    for (i = 0; i < LISTS && lists[i].at; i++) continue;
    EXPECT(i < LISTS);
    if (i < LISTS) lists[i].at = now_at, lists[i].size = size;
    return now_at;
}
void __wrap_free(void *from)
{
    unlisted(from);
    __real_free(from);
}

int main(void)
{
    static u16 texels[1024 * 272];
    GpuModelStats s, sum = {0};
    int round, i;
    if (mmap(RAM, RAM_SIZE, PROT_READ | PROT_WRITE, MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) != RAM ||
        mmap(SCRATCHPAD, 0x1000, PROT_READ | PROT_WRITE, MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) != SCRATCHPAD) {
        fprintf(stderr, "gpu_fog_test: no memory where the console has its own: skipped\n");
        return 77;
    }
    Memories_GteReset();
    SoftGpu_Reset();
    SoftGpu_SetScale(2);
    SoftGpu_SetRecorder(&recorder);
    SoftGpu_CopyTaken(&recorder);
    for (i = 0; i < 1024 * 272; i++) texels[i] = any(6) ? (u16)any(0x10000) : 0;
    SoftGpu_Load(0, 240, 1024, 272, texels);
    GpuModel_SetPicture(1);
    Model_SetFogDrawFlags(0);
    make_model();
    make_view(0);
    clear_table();
    EXPECT(GpuModel_Begin(GPU_MODEL_SLOT(2), 0, 0, 0, GPU_MODEL_WAS_WRITTEN, (u32)(uintptr_t)RAM, RAM_SIZE) == 1);
    draw_model();
    EXPECT(GpuModel_End() == -1);
    for (round = 0; round < 240; round++) {
        entries = round % 5 == 4 ? 64 : 1024; /* the farthest are past the short one's end, unless all is near */
        frame(round % 7 == 6 ? 2 : (entries == 64 && round % 10 == 4) || round % 4 == 3, round & 1, round % 3 * 20);
        GpuModel_Stats(&s);
        sum.taken += s.taken, sum.undone += s.undone, sum.refused += s.refused, sum.lost += s.lost, markers += s.markers;
    }
    /* What could not be a pose of one frame is one in the next: the mesh was taken the once. */
    EXPECT(sum.taken == 1 && !sum.refused && !sum.lost && sum.undone == given_up);
    printf("gpu_fog_test: %u frames as poses, %u polygons, %u markers, %u edges; %u the drivers' for a polygon that has no place; "
           "%u past the end, %u in the first entry, %u only whole pixels turn to us; %u taken, %u refused, %u lost\n", posed, polygons, markers, edges_seen, given_up, past_end, first_ones, turned, sum.taken, sum.refused, sum.lost);
    EXPECT(posed > 120 && polygons > 5000 && edges_seen > 60 && given_up > 10 && exactly_given_up > 10 && past_end > 4 && first_ones > 4 && turned > 10);
    /* Two tables at once. */
    entries = 1024;
    clear_table();
    EXPECT(begin_slot(0) == 1);
    draw_model();
    EXPECT(GpuModel_End() == -1);
    for (round = i = 0; round < 40; round++) i += two_tables(round & 1, round >> 1 & 1);
    EXPECT(i > 20);
    /* The mesh of a state's other time is not kept. */
    GpuModel_StateLoaded();
    clear_table();
    EXPECT(begin_ground() == 1);
    draw_model();
    EXPECT(GpuModel_End() == -1);
    /* A model that is given other drivers is taken anew the next time, though its records are what they were. */
    entries = 1024;
    make_view(0);
    clear_table();
    EXPECT(begin_ground() == 2);
    changed_driver = 1;
    draw_model();
    changed_driver = 0;
    EXPECT(GpuModel_End() == -1);
    EXPECT(begin_ground() == 1);
    draw_model();
    EXPECT(GpuModel_End() == -1);
    frame(0, 1, 5);
    /* And one whose records or vectors the game writes over: 16 times in all, and then the drivers have it until another is loaded. */
    for (i = 0; i < 40; i++) {
        if (i & 1) units[1].records[0][7] ^= 1;
        else units[2].normals[3].vx ^= 64;
        clear_table();
        if (begin_ground() != 1) break;
        draw_model();
        EXPECT(GpuModel_End() == -1);
    }
    EXPECT(i == 15); /* and the one above */
    EXPECT(begin_ground() == 0);
    GpuModel_Forget(GPU_MODEL_SLOT(2));
    clear_table();
    EXPECT(begin_ground() == 1);
    draw_model();
    GpuModel_End();
    /* No more than six wait for a list. */
    GpuModel_FrameOver();
    clear_table();
    for (i = 0; i < 9 && begin_ground() == 2; i++) {
        draw_model();
        EXPECT(GpuModel_End() > 0);
        GpuModel_LinkLater();
    }
    EXPECT(i == 6);
    GpuModel_LinkNow();
    GpuModel_FrameOver();
    frame(0, 1, 5);
    /* More pieces than there may be: the drivers have that table's models for a while, not the other's. */
    clear_table();
    EXPECT(begin_slot(0) == 1);
    draw_model();
    EXPECT(GpuModel_End() == -1);
    GpuModel_FrameOver();
    make_view(0);
    clear_table();
    GpuModel_Pieces = 0;
    draw_others(0, 5);
    EXPECT(begin_ground() == 2);
    draw_model();
    EXPECT(GpuModel_End() > 0);
    GpuModel_LinkLater();
    GpuModel_LinkNow();
    GpuModel_Pieces = 160;
    GpuModel_FrameOver();
    EXPECT(begin_ground() == 0);
    clear_table();
    EXPECT(begin_slot(0) == 2);
    draw_model();
    GpuModel_End();
    EXPECT(marks_whole());
    if (failures) fprintf(stderr, "gpu_fog_test: %d failures\n", failures);
    else puts("gpu_fog_test: ok");
    return failures != 0;
}
