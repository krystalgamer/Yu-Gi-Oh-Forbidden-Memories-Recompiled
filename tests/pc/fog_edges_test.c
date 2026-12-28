/* The polygons the game's fog drivers leave out (src/game/sorted_entry_render.c,
 * the duel's field and the map) as the picture gets them (PgxpEdge,
 * Model_FogLeftOut). The game's own driver says what one should be: the same
 * polygon with two corners changed over faces us where it did not, and has the
 * same distance, so its packet is in the table entry the edge must be in, and
 * has the edge's words but for their order.
 *
 * Packets link by 24-bit addresses, so all lies where the console has it, and
 * the program is a 32-bit one (CMakeLists.txt). */
#include "types.h"
#include "psyq/libgte.h"
#include "psyq/libgpu.h"
#include "psyq/libgs.h"
#include "psyq/libhmd.h"
#include "pc/compat/gte.h"
#include "pc/compat/pgxp.h"
#include "game/sorted_entry_render.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static int failures;
#define EXPECT(condition)                                                        \
    do {                                                                         \
        if (!(condition)) {                                                      \
            if (failures++ < 20) fprintf(stderr, "fog_edges_test:%d: %s\n", __LINE__, #condition); \
        }                                                                        \
    } while (0)

u32 gGraphics_pPacketWorkCursor;
u32 gModel_dwPolyFt3Template, gModel_dwPolyFt4Template, gModel_dwPolyGt3Template, gModel_dwPolyGt4Template;
u32 gModel_dwPolyFt3SemiTemplate, gModel_dwPolyFt4SemiTemplate, gModel_dwPolyGt3SemiTemplate, gModel_dwPolyGt4SemiTemplate;
u32 gModel_dwTpageBlendRateBits, gModel_dwSecondPassClutBits, gModel_dwLitColorCacheBase;
s8 gModel_bCurrentDrawMode, gModel_bBlendRateActive;
u32 gModel_dwLineF3Template, gModel_dwLineF4Template, gModel_dwDrawModeTemplate;
int GpuModel_Active(void) { return 0; }
int Fields_UnmirrorCentre(void) { return 0; }
void Fields_UnmirrorQuadUV(unsigned short uv[4], const int z[4]) { (void)uv; (void)z; }
int BattleModels_SortingMonster(void) { return 0; }

u32 *Model_DrawFogTexturedTriangles(GsARGUNIT_NORMAL *arg);
u32 *Model_DrawFogTexturedQuads(GsARGUNIT_NORMAL *arg);

#define RAM ((u8 *)0x80200000u)
#define TAGS ((u32 *)RAM)
#define ENTRIES 0x1000
#define PACKETS (RAM + 0x8000)
#define RECORD ((u16 *)(RAM + 0xA000))
#define VERTICES ((SVECTOR *)(RAM + 0xB000))
#define NORMALS ((SVECTOR *)(RAM + 0xB100))
#define LINK 0xffffffu
#define SCRATCHPAD ((void *)SCRATCHPAD_ADDR(0x1F800000u))

static uint32_t seed = 1;
static int between(int a, int b)
{
    seed = seed * 1664525u + 1013904223u;
    return a + (int)((seed >> 8) % (unsigned)(b - a + 1));
}

/* The driver over the one record there is, with an empty table. Its packet's entry, or -1. */
static int draw(int quad)
{
    u32 table[5] = {12, (u32)(uintptr_t)TAGS, 0, 0, 0}, primitive[2] = {1u << 16, 0};
    GsARGUNIT_NORMAL arg;
    int i, at = -1;
    for (i = 1; i < ENTRIES; i++) TAGS[i] = (u32)(uintptr_t)&TAGS[i - 1] & LINK;
    TAGS[0] = LINK;
    memset(&arg, 0, sizeof(arg));
    arg.primp = (void *)primitive;
    arg.tagp = (GsOT *)table;
    arg.out_packetp = (void *)PACKETS;
    arg.primtop = (void *)RECORD;
    arg.vertop = VERTICES;
    arg.nortop = NORMALS;
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)PACKETS;
    if (quad) Model_DrawFogTexturedQuads(&arg);
    else Model_DrawFogTexturedTriangles(&arg);
    for (i = 0; i < ENTRIES; i++)
        if ((TAGS[i] & LINK) == ((u32)(uintptr_t)PACKETS & LINK)) at = i;
    return at;
}

static void swap(u16 *a, u16 *b) { u16 c = *a; *a = *b; *b = c; }

int main(void)
{
    int round, i, k, edges = 0, compared = 0, deep = 0;
    if (mmap(RAM, 0x10000, PROT_READ | PROT_WRITE, MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) != RAM ||
        mmap(SCRATCHPAD, 0x1000, PROT_READ | PROT_WRITE, MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) != SCRATCHPAD) {
        fprintf(stderr, "fog_edges_test: no memory where the console has its own: skipped\n");
        return 77;
    }
    Model_SetFogDrawFlags(0);
    Pgxp_Active = Pgxp_Positions = 1;
    for (round = 0; round < 60000; round++) {
        const int quad = round & 1, corners = quad ? 4 : 3, words = corners * 3;
        u32 registers[2][64], before[15];
        u8 kept[2][0x1000];
        PgxpEdge edge;
        int entry;
        Memories_GteReset();
        for (i = 0; i < 8; i++) Memories_GteWriteControl((unsigned)i, i == 7 ? (u32)between(900, 9000) : i > 4 ? (u32)between(-300, 300) : 0);
        for (i = 0; i < 5; i++) {
            Memories_GteWriteControl((unsigned)i, (u16)between(-3000, 3000) | (u32)(i < 4 ? between(-3000, 3000) : 0) << 16);
            Memories_GteWriteControl(8u + (unsigned)i, (u16)between(-4096, 4096) | (u32)between(-4096, 4096) << 16);
            Memories_GteWriteControl(16u + (unsigned)i, (u16)between(0, 4096) | (u32)between(0, 4096) << 16);
        }
        for (i = 0; i < 3; i++) Memories_GteWriteControl(21u + (unsigned)i, (u32)between(0, 0x800));
        Memories_GteWriteControl(24, 160u << 16);
        Memories_GteWriteControl(25, 120u << 16);
        Memories_GteWriteControl(26, 320);
        Memories_GteWriteControl(27, (u32)between(-3000, 3000));
        Memories_GteWriteControl(28, 0x1400000);
        for (i = 0; i < 4; i++) {
            VERTICES[i].vx = (s16)between(-60, 60);
            VERTICES[i].vy = (s16)between(-60, 60);
            VERTICES[i].vz = (s16)between(-60, 60);
            NORMALS[i].vx = (s16)between(-4096, 4096);
            NORMALS[i].vy = (s16)between(-4096, 4096);
            NORMALS[i].vz = (s16)between(-4096, 4096);
        }
        /* uv0 clut uv1 page uv2 (a quad: normal uv3; a triangle: none), then a normal and a corner by turns */
        memset(RECORD, 0, 64);
        for (i = 0; i < corners; i++) RECORD[i * 2] = (u16)between(0, 0xffff);
        RECORD[1] = (u16)between(0, 0x7fff);
        RECORD[3] = (u16)between(0, 0x1ff);
        for (i = 0; i < corners; i++) {
            RECORD[quad && !i ? 5 : 6 + i * 2] = (u16)i;
            RECORD[7 + i * 2] = (u16)i;
        }
        Pgxp_NextFrame();
        Pgxp_DropEdges(0);
        Pgxp_Positions = 0;
        draw(quad);
        draw(quad); /* twice: the GTE keeps the last corners in its queues */
        for (i = 0; i < 64; i++) registers[0][i] = i < 32 ? Memories_GteReadData((unsigned)i) : Memories_GteReadControl((unsigned)i - 32);
        memcpy(kept[0], SCRATCHPAD, 0x1000);
        Pgxp_Positions = 1;
        entry = draw(quad);
        for (i = 0; i < 64; i++) registers[1][i] = i < 32 ? Memories_GteReadData((unsigned)i) : Memories_GteReadControl((unsigned)i - 32);
        memcpy(kept[1], SCRATCHPAD, 0x1000);
        if (entry >= 0) {
            EXPECT(!Pgxp_Edges());
            continue;
        }
        if (!Pgxp_Edges()) continue;
        EXPECT(Pgxp_Edges() == 1);
        EXPECT(!memcmp(registers[0], registers[1], sizeof(registers[0])) && !memcmp(kept[0], kept[1], sizeof(kept[0])));
        edge = *Pgxp_EdgeAt(0);
        Pgxp_DropEdges(0);
        edges++;
        EXPECT(edge.packet[0] >> 24 == (u32)words);
        EXPECT(Pgxp_Area(edge.xyw[0], edge.xyw[1], edge.xyw[2]) > 0);
        /* Its second and third corner changed over: with all that is theirs, but for the palette and the page. */
        swap(&RECORD[2], &RECORD[4]);
        swap(&RECORD[8], &RECORD[10]);
        swap(&RECORD[9], &RECORD[11]);
        entry = draw(quad);
        if (entry <= 0) continue; /* flat in whole pixels either way */
        compared++;
        deep += entry > 100;
        EXPECT(edge.before == (TAGS[entry] ? (u32)(uintptr_t)&TAGS[entry - 1] & LINK : 0));
        memcpy(before, PACKETS + 4, (size_t)words * 4);
        for (k = 0; k < corners; k++) {
            const int other = k == 1 ? 2 : k == 2 ? 1 : k;
            EXPECT((edge.packet[1 + k * 3] ^ before[other * 3]) << (k ? 8 : 0) == 0);
            EXPECT(edge.packet[2 + k * 3] == before[1 + other * 3]);
            EXPECT((u16)edge.packet[3 + k * 3] == (u16)before[2 + other * 3]);
        }
        EXPECT(edge.packet[3] >> 16 == before[2] >> 16 && edge.packet[6] >> 16 == before[5] >> 16);
    }
    printf("fog_edges_test: %d polygons left out that face us, %d of them against the driver's own, %d deep\n", edges, compared, deep);
    EXPECT(edges > 500 && compared > 300 && deep > 200);
    if (failures) fprintf(stderr, "fog_edges_test: %d failures\n", failures);
    return failures != 0;
}
