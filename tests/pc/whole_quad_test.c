/* The big card's quads whole in the picture (src/pc/render/whole_quad.c): made up quads cut by the port's DivideFT4, with and
 * without it. The game's memory, the work area and the GTE are the same word for word; the list copied out has the same words
 * but for the marker and the quad before the pieces; and VRAM is the same, whatever is written into the texture afterwards. A
 * packet put between two pieces, which then are no longer one quad, is drawn where it lies.
 *
 * Packets link by 24-bit addresses, so all lies where the console has it, and the program is a 32-bit one (CMakeLists.txt). */
#include "types.h"
#include "psyq/libgte.h"
#include "psyq/libgpu.h"
#include "psyq/libgs.h"
#include "pc/compat/gte.h"
#include "pc/compat/pgxp.h"
#include "pc/render/packets.h"
#include "pc/render/soft_gpu.h"
#include "pc/render/texture_dump.h"
#include "pc/render/whole_quad.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static int failures;
#define EXPECT(condition)                                                        \
    do {                                                                         \
        if (!(condition)) {                                                      \
            if (failures++ < 20) fprintf(stderr, "whole_quad_test:%d: %s (round %d)\n", __LINE__, #condition, round_now); \
        }                                                                        \
    } while (0)
static int round_now;

int TextureDump_Enabled;
int (*TextureDump_Prepare)(int page_x, int page_y, int depth, int clut_x, int clut_y, int u, int v);
uint32_t *TextureDump_Tags;
uint8_t TextureDump_Clean[TEXTURE_CLEAN_COLUMNS * SOFT_GPU_HEIGHT];
uint16_t *TextureDump_Shadow;
unsigned TextureDump_TouchCount(void) { return 0; }
void TextureDump_Init(void) {}
static uint16_t shadow[TEXTURE_SHADOW_WIDTH * SOFT_GPU_HEIGHT];
/* A texture pack: its image under the left texels of a page, or all of them. */
static int painted_to;
static int prepare(int page_x, int page_y, int depth, int clut_x, int clut_y, int u, int v)
{
    (void)page_x, (void)page_y, (void)depth, (void)clut_x, (void)clut_y, (void)v;
    return u < painted_to;
}

#define RAM ((u8 *)0x80000000u)
#define RAM_SIZE 0x200000u
#define TAGS ((u32 *)(RAM + 0x1000))
#define ENTRIES 8
#define PACKETS (RAM + 0x10000)
#define WORK ((DIVPOLYGON4 *)(RAM + 0x4000))
#define LINK 0xffffffu
#define WORDS 65536

static uint32_t seed = 7;
static u32 any(u32 below)
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) % below;
}
static int between(int a, int b) { return a + (int)any((u32)(b - a + 1)); }

#define QUADS 5
#define BANK 13
static struct Cut {
    SVECTOR v[4];
    u32 uv[4], rgbc;
    s16 turn[3];
    int entry, divisions, x, y, scale;
} cut[QUADS];
static int cuts;

/* The list of a frame: a full screen's area, plain packets and the quads among them. */
static u8 *list(void)
{
    u32 *packet = (u32 *)PACKETS;
    int i, k;
    for (i = 0; i < ENTRIES; i++) TAGS[i] = i ? (u32)(uintptr_t)&TAGS[i - 1] & LINK : LINK;
    for (k = 0; k <= cuts; k++) {
        const int entry = k < cuts ? cut[k].entry : 0;
        packet[0] = 0x03000000u | (TAGS[entry] & LINK); /* a tile, before and after each of them */
        packet[1] = 0x60000000u | (u32)k * 0x203040u;
        packet[2] = (u32)(20 + k * 30) | (u32)(30 + k * 20) << 16;
        packet[3] = 60u | 50u << 16;
        TAGS[entry] = (u32)(uintptr_t)packet & LINK;
        packet += 4;
        if (k == cuts) break;
        {
            struct Cut *c = &cut[k];
            CVECTOR color;
            MATRIX m;
            float a[3], s[3], n[3];
            memcpy(&color, &c->rgbc, sizeof(color));
            for (i = 0; i < 3; i++) a[i] = (float)c->turn[i] * 6.2831853f / 4096.0f, s[i] = sinf(a[i]), n[i] = cosf(a[i]);
            m.m[0][0] = (short)(c->scale * n[1] * n[2]);
            m.m[0][1] = (short)(-c->scale * n[1] * s[2]);
            m.m[0][2] = (short)(4096 * s[1]);
            m.m[1][0] = (short)(c->scale * (n[0] * s[2] + s[0] * s[1] * n[2]));
            m.m[1][1] = (short)(c->scale * (n[0] * n[2] - s[0] * s[1] * s[2]));
            m.m[1][2] = (short)(-4096 * s[0] * n[1]);
            m.m[2][0] = (short)(c->scale * (s[0] * s[2] - n[0] * s[1] * n[2]));
            m.m[2][1] = (short)(c->scale * (s[0] * n[2] + n[0] * s[1] * s[2]));
            m.m[2][2] = (short)(4096 * n[0] * n[1]);
            m.t[0] = m.t[1] = 0;
            m.t[2] = 512;
            SetRotMatrix(&m);
            SetTransMatrix(&m);
            SetGeomOffset(c->x, c->y);
            SetGeomScreen(512);
            WORK->ndiv = (u32)c->divisions;
            WORK->pih = 320;
            WORK->piv = 272;
            packet = (u32 *)DivideFT4(&c->v[0], &c->v[1], &c->v[2], &c->v[3], &c->uv[0], &c->uv[1], &c->uv[2], &c->uv[3], &color,
                                      (POLY_FT4 *)packet, &TAGS[entry], WORK);
        }
    }
    return (u8 *)packet;
}

static uint32_t words[2][WORDS], addresses[2][WORDS];
static size_t collect(int whole, int way)
{
    size_t count = 0;
    WholeQuad_Begin();
    Memories_GpuWhole = whole ? WholeQuad_Node : NULL;
    EXPECT(Memories_GpuCollectAt((MemoriesMemory *)RAM, (u32)(uintptr_t)&TAGS[ENTRIES - 1] & LINK, words[way], addresses[way], WORDS, 100000,
                                 &count) == MEMORIES_GPU_OK);
    Memories_GpuWhole = NULL;
    return count;
}

/* The second list without its markers and quads is the first. How many it had. */
static int stripped(size_t plain, size_t count)
{
    unsigned n = 0;
    size_t from = 0, to = 0;
    const WholeQuadPlace *place = WholeQuad_At(0);
    while (from < count) {
        if (place && place->at == from) {
            size_t data = WholeQuad_DataWords(words[1][from]);
            EXPECT(data && from + 1 + data == place->end && !addresses[1][from] && !addresses[1][from + WHOLE_QUAD_WORDS]);
            EXPECT(Memories_GpuCommandWords(words[1][from]) == 1 + data);
            /* The console's words for a corner are near where it is, the nearer to us the less (pgxp.h, Pgxp_Place), and the
             * depth is one ahead of us. */
            for (unsigned k = 0; k < 4; k++) {
                const uint32_t word = words[1][from + 2 + 2 * k];
                const float near_by = 2.0f + 700.0f / place->corner[k][2];
                EXPECT(fabsf(place->corner[k][0] - (float)(s16)word) <= near_by &&
                       fabsf(place->corner[k][1] - (float)(s16)(word >> 16)) <= near_by);
                EXPECT(place->corner[k][2] > 256.0f && place->corner[k][2] < 1024.0f);
                if (!Pgxp_Positions) EXPECT(place->corner[k][0] == (float)(s16)word && place->corner[k][1] == (float)(s16)(word >> 16));
            }
            from += 1 + WHOLE_QUAD_WORDS;
            place = WholeQuad_At(++n);
            continue;
        }
        EXPECT(to < plain && words[0][to] == words[1][from] && addresses[0][to] == addresses[1][from]);
        if (failures) return (int)n;
        to++, from++;
    }
    EXPECT(to == plain && !place);
    return (int)n;
}

static uint16_t noise[SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT], after[2][SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT];
static unsigned long long held_by[2];
/* The list drawn and held, then something written in the texture, then read. */
static void drawn(int way, size_t count, const int write[4])
{
    static const uint32_t area[] = {0xe3000000u, 0xe4000000u | 319u | 239u << 10, 0xe5000000u, 0xe1000000u};
    SoftGpuDeferredStats before, now;
    SoftGpu_SetDeferred(0, 0);
    SoftGpu_Load(0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, noise);
    SoftGpu_SetDeferred(1, 0);
    SoftGpu_Gp0(area, 4);
    SoftGpu_DeferredStats(&before);
    SoftGpu_Gp0(words[way], count);
    SoftGpu_DeferredStats(&now);
    held_by[way] = now.held - before.held;
    if (write[2]) SoftGpu_Load(write[0], write[1], write[2], write[3], noise + 5000);
    SoftGpu_Gp0(words[way] + count - 4, 4); /* the tile at the list's end, after all of them */
    memcpy(after[way], SoftGpu_Vram(), sizeof(noise));
}

/* A move, a fill or a tile of somebody else's between two pieces of the quad at `place`: not one word of a piece is another,
 * only where one leads. The quad is its pieces again, with the packet in its place, and VRAM is what it is without all this. */
static void between_pieces(const WholeQuadPlace *place, size_t whole, const u8 *end, const int write[4])
{
    const size_t pieces = (place->end - place->at - 1) / WHOLE_QUAD_WORDS - 1;
    const uint32_t at = addresses[1][place->at + 1 + WHOLE_QUAD_WORDS * (1 + any((u32)pieces - 1))] - 4;
    u32 *piece = (u32 *)(RAM + (at & 0x1fffff)), *packet = (u32 *)(((uintptr_t)end + 15) & ~(uintptr_t)15);
    const u32 tag = *piece;
    const unsigned quads = 1 + (WholeQuad_At(1) != NULL) + (WholeQuad_At(2) != NULL) + (WholeQuad_At(3) != NULL) + (WholeQuad_At(4) != NULL);
    size_t plain, count;
    EXPECT(tag >> 24 == WHOLE_QUAD_WORDS && pieces >= 4);
    switch (any(3)) {
    case 0: /* into the texture that the pieces after it read */
        packet[0] = 4u << 24;
        packet[1] = 0x80000000u;
        packet[2] = (u32)between(0, 300) | (u32)between(0, 200) << 16;
        packet[3] = (u32)between(384, 700) | (u32)between(0, 400) << 16;
        packet[4] = (u32)between(16, 200) | (u32)between(16, 100) << 16;
        break;
    case 1:
        packet[0] = 3u << 24;
        packet[1] = 0x02000000u | any(0x1000000);
        packet[2] = (u32)between(24, 44) * 16 | (u32)between(0, 400) << 16;
        packet[3] = (u32)between(1, 12) * 16 | (u32)between(16, 100) << 16;
        break;
    default: /* over the pieces before it */
        packet[0] = 3u << 24;
        packet[1] = 0x60000000u | any(0x1000000);
        packet[2] = (u32)between(0, 200) | (u32)between(0, 150) << 16;
        packet[3] = (u32)between(20, 120) | (u32)between(20, 90) << 16;
    }
    packet[0] |= tag & LINK;
    *piece = (tag & ~LINK) | ((u32)(uintptr_t)packet & LINK);
    plain = collect(0, 0);
    count = collect(1, 1);
    EXPECT(count == whole - 1 - WHOLE_QUAD_WORDS + (packet[0] >> 24));
    EXPECT(stripped(plain, count) == (int)quads - 1);
    if (!failures) {
        drawn(0, plain, write);
        drawn(1, count, write);
        EXPECT(!memcmp(after[0], after[1], sizeof(noise)));
    }
    *piece = tag;
    EXPECT(collect(1, 1) == whole);
}

static void make(int one_turned)
{
    int k, i;
    cuts = between(1, QUADS);
    for (k = 0; k < cuts; k++) {
        struct Cut *c = &cut[k];
        const int w = between(1, 16) * 8, h = between(1, 16) * 8, x = between(-70, 0), y = between(-90, 0), u = between(0, 127), v = between(0, 127);
        const int flip = (int)any(2), full = (int)any(2), depth = between(0, 2);
        const int u1 = u + w - !full, v1 = v + h - !full;
        memset(c, 0, sizeof(*c));
        for (i = 0; i < 4; i++) {
            c->v[i].vx = (short)(i & 1 ? x + w : x);
            c->v[i].vy = (short)(i & 2 ? y + h : y);
            c->uv[i] = (u32)((i & 1) ^ flip ? u1 : u) | (u32)(i & 2 ? v1 : v) << 8;
        }
        c->uv[0] |= (u32)(between(0, 200) << 6 | between(24, 40)) << 16;            /* a palette outside the screen */
        c->uv[1] |= (u32)(between(6, 11) | depth << 7 | between(0, 3) << 5 | (int)any(2) << 4 |
                            (any(4) ? 0 : (int)SOFT_GPU_BANK_TPAGE(BANK))) << 16; /* a mod's card frame is in a bank */
        c->rgbc = 0x2c000000u | any(2) << 25 | any(2) << 24 | (any(0xffffff));
        c->turn[2] = one_turned ? 0 : (s16)between(-300, 300);
        c->turn[0] = one_turned ? 0 : (s16)between(-300, 300);
        c->turn[1] = one_turned ? 0 : (s16)between(-900, 900);
        c->entry = between(0, ENTRIES - 1);
        c->divisions = between(1, 3);
        c->x = between(40, 280);
        c->y = between(40, 200);
        c->scale = any(4) ? 4096 : between(2000, 14000); /* large, and pieces lie past the clip window */
    }
}

int main(void)
{
    static u8 ram[2][RAM_SIZE];
    static u8 gte[2][4096];
    unsigned gte_size, i;
    int taken = 0, cut_all = 0, held_less = 0, shaded = 0;
    if (mmap(RAM, RAM_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)RAM) {
        fprintf(stderr, "whole_quad_test: the console's addresses are taken here\n");
        return 77;
    }
    for (i = 0; i < SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT; i++) noise[i] = (uint16_t)any(65536);
    for (i = 0; i < TEXTURE_SHADOW_WIDTH * SOFT_GPU_HEIGHT; i++) shadow[i] = (uint16_t)(0x8000 | any(32768));
    SoftGpu_Reset();
    if (!SoftGpu_Bank(BANK)) return 1;
    for (i = 0; i < SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT; i++) SoftGpu_Bank(BANK)[i] = (uint16_t)any(65536);
    for (round_now = 0; round_now < 600 && !failures; round_now++) {
        size_t count[2];
        u8 *end[2];
        int write[4] = {0, 0, 0, 0}, way, found;
        make(round_now % 5 == 0);
        Pgxp_Positions = (int)any(2);
        TextureDump_Prepare = round_now % 4 == 3 ? prepare : NULL;
        TextureDump_Shadow = TextureDump_Prepare ? shadow : NULL;
        painted_to = any(3) ? 256 : between(0, 200);
        if (any(2)) {
            write[0] = between(384, 700), write[1] = between(0, 400), write[2] = between(1, 60), write[3] = between(1, 80);
        }
        for (way = 0; way < 2; way++) {
            void *state;
            memset(RAM, 0, RAM_SIZE);
            InitGeom();
            Pgxp_Active = 1;
            WholeQuad_Active = way;
            end[way] = list();
            EXPECT(Pgxp_Active == 1);
            memcpy(ram[way], RAM, RAM_SIZE);
            state = Gte_StateData(&gte_size);
            EXPECT(gte_size <= sizeof(gte[0]));
            memcpy(gte[way], state, gte_size);
            count[way] = collect(way, way);
        }
        EXPECT(end[0] == end[1] && !memcmp(ram[0], ram[1], RAM_SIZE) && !memcmp(gte[0], gte[1], gte_size));
        found = stripped(count[0], count[1]);
        taken += found;
        cut_all += cuts;
        if (failures) break;
        for (way = 0; way < 2; way++) drawn(way, count[way], write);
        EXPECT(!memcmp(after[0], after[1], sizeof(noise)));
        held_less += held_by[1] < held_by[0];
        shaded += TextureDump_Prepare && held_by[1] < held_by[0];
        EXPECT(!found || memcmp(after[0], noise, sizeof(noise)));

        /* The same list once more after a frame, as a list drawn late; then with a word of a piece changed, and it is pieces. */
        WholeQuad_NextFrame();
        EXPECT(collect(1, 1) == count[1]);
        if (found) {
            const WholeQuadPlace *place = WholeQuad_At(0);
            const uint32_t at = addresses[1][place->end - 1 - any((u32)(place->end - place->at - 1 - WHOLE_QUAD_WORDS))];
            u32 *word = (u32 *)(RAM + (at & 0x1fffff));
            *word ^= 0x10;
            EXPECT(collect(1, 1) == count[1] - 1 - WHOLE_QUAD_WORDS);
            *word ^= 0x10;
            EXPECT(collect(1, 1) == count[1]);
            between_pieces(WholeQuad_At(any((u32)found)), count[1], end[1], write);
        }
        WholeQuad_NextFrame();
        EXPECT(collect(1, 1) == count[0]);
        WholeQuad_NextFrame();
    }
    printf("whole_quad: %d of %d quads whole, fewer held in %d rounds, %d of them with a pack; %d failures\n", taken, cut_all, held_less, shaded,
           failures);
    if (taken < 600 || taken == cut_all || held_less < 300 || shaded < 50) {
        fprintf(stderr, "whole_quad_test: not what was to be tried\n");
        return 1;
    }
    return failures != 0;
}
