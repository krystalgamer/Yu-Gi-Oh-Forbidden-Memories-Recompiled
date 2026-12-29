/* The model polygon drivers: native forms of the hand-written GTE assembly at
 * 0x800612C0-0x80066E60. They are HMD primitive drivers. GsSortUnit calls one
 * per primitive block with the driver scratch area; the driver walks the
 * block's polygons, projects and lights them on the GTE, links GPU packets
 * into the ordering table and returns the next primitive.
 *
 * The thirty-two routines are one algorithm under five switches, which is
 * how they are written here. Read from the assembly:
 *
 *   shape      triangle or quad; flat (one normal, NCCS) or Gouraud (a normal
 *              per vertex, NCCT, plus NCCS for a quad's fourth)
 *   cull       the 0x0020xxxx types drop back faces (NCLIP <= 0); the
 *              0x0030xxxx types are double-sided. Both drop a polygon whose
 *              projection raised the GTE error flag
 *   window     the 0x02xx types carry a texture-window command as the first
 *              word of each polygon; the packet is wrapped in it and a reset
 *   translucent the second bank (0x80063F90 on) forces semi-transparency and
 *              chooses the blend mode from gModel_bBlendRateActive and the first polygon
 *
 * Polygon records are halfwords: uv0, clut, uv1, tpage, uv2, then
 *   flat triangle     pad, normal, v0, v1, v2
 *   Gouraud triangle  pad, (normal, vertex) x 3
 *   flat quad         pad, uv3, normal, v0, v1, v2, v3
 *   Gouraud quad      n0, uv3, v0, (normal, vertex) x 3
 * Vertices and normals are 8-byte SVECTORs in the sections the scratch area
 * points at.
 *
 * Lighting mode gModel_bCurrentDrawMode: 0 takes colors from the cache at gModel_dwLitColorCacheBase
 * (one word per normal), 1 only fills that cache (nothing is drawn, nothing
 * is culled), anything else lights every polygon and, when a cache is set,
 * refreshes it.
 *
 * A translucent template (bit 25 of the color word) with gModel_dwSecondPassClutBits set draws
 * each polygon a second time, flat in the template color, with that CLUT and
 * blend mode 2.
 *
 * Shared-vertex models (0x0120xxxx / 0x0130xxxx, 0x80067354 on) are done in
 * two steps. The pre-pass at 0x80067220 projects a run of vertices once into
 * eight-byte results (screen xy; IR0 << 16 | SZ, or -1 when the projection
 * failed) and, unless the lighting mode is 0, lights a run of normals into
 * eight-byte color slots (the second word of a slot when a color cache is
 * set). The polygon drivers of that bank then only pick results up: a polygon
 * touching a failed vertex is dropped, culling is NCLIP on the stored screen
 * points (a quad is kept if either of its triangles faces the viewer), and
 * nothing is drawn in lighting mode 1.
 *
 * The last twelve (0x80069E44 on) draw the same records as outlines: a
 * draw-mode word and one closed polyline per triangle, two per quad. */
#include "types.h"
#include "pc/compat/gte.h"
#include "pc/compat/pgxp.h"
#include "pc/render/gpu_model.h"
#ifdef MEMORIES_PC
#include "pc/cards/battle_models.h"
#include "pc/cards/fields.h"
#endif
#include <stddef.h>
#include <stdint.h>

extern u32 gModel_dwPolyFt3Template, gModel_dwPolyFt4Template, gModel_dwPolyGt3Template, gModel_dwPolyGt4Template; /* templates: FT3, FT4, GT3, GT4 */
extern u32 gModel_dwPolyFt3SemiTemplate, gModel_dwPolyFt4SemiTemplate, gModel_dwPolyGt3SemiTemplate, gModel_dwPolyGt4SemiTemplate; /* second-pass templates of the translucent bank */
extern u32 gModel_dwTpageBlendRateBits, gModel_dwSecondPassClutBits, gModel_dwLitColorCacheBase;             /* tpage bits, second-pass CLUT, color cache */
extern s8 gModel_bCurrentDrawMode, gModel_bBlendRateActive;                          /* lighting mode, translucent blend override */
extern u32 gGraphics_pPacketWorkCursor;                                     /* LIBGS packet cursor */

enum { RTPS = 0x0180001, RTPT = 0x0280030, NCLIP = 0x1400006, AVSZ3 = 0x158002d, AVSZ4 = 0x168002e,
       NCCS = 0x108041b, NCCT = 0x118043f };

typedef struct Driver {
    int quad, gouraud, cull, window, translucent, shared;
} Driver;

/* Fields_UnmirrorQuadUV (fields.c) un-mirrors a mod field's centre-strip
 * picture; this just gathers one quad's raw UV halfwords and each corner's
 * model-space Z (an SVECTOR is x, y, z, padding) for it. Every retail field
 * and every non-quad polygon are untouched; the model data stays
 * byte-for-byte retail either way. */
static void unmirror_field_centre(u32 uv[4], const u8 *vertices, const unsigned vertex[4], int corners)
{
#ifdef MEMORIES_PC
    int i;
    unsigned short quad_uv[4];
    int z[4];
    if (corners != 4 || !Fields_UnmirrorCentre() || BattleModels_SortingMonster()) return;
    for (i = 0; i < 4; i++) {
        quad_uv[i] = (unsigned short)(uv[i] & 0xffff);
        z[i] = ((const int16_t *)(vertices + vertex[i] * 8))[2];
    }
    Fields_UnmirrorQuadUV(quad_uv, z);
    for (i = 0; i < 4; i++) uv[i] = (uv[i] & ~0xffffu) | quad_uv[i];
#else
    (void)uv; (void)vertices; (void)vertex; (void)corners;
#endif
}

static void load_vector(unsigned slot, const u8 *vectors, unsigned index)
{
    Memories_GteLoad(slot * 2, vectors + index * 8);
    Memories_GteLoad(slot * 2 + 1, vectors + index * 8 + 4);
}

/* PGXP (pgxp.h): each vertex's precise position and depth travel with its
 * screen word, from the GTE (or the pre-pass's result) to the packet word. */
typedef struct Exact {
    float xyw[3];
    int known;
} Exact;

static uint32_t packet_address(const u32 *word)
{
    return (uint32_t)(uintptr_t)word & 0x00ffffffu; /* physical, as packets link */
}

static void exact_from_gte(Exact *exact, unsigned slot)
{
    exact->known = Memories_GtePrecise(slot, &exact->xyw[0], &exact->xyw[1], &exact->xyw[2]);
}

/* Whether a polygon faces us at its corners' exact places: one that was left
 * out as not doing so (PgxpEdge), or was not. `second`: a quad does with either half. */
static int faces_us(const Exact *exact, int corners, int second)
{
    int i;
    for (i = 0; i < corners; i++) {
        if (!exact[i].known) return 0;
    }
    return Pgxp_Area(exact[0].xyw, exact[1].xyw, exact[2].xyw) > 0 ||
           (second && Pgxp_Area(exact[3].xyw, exact[1].xyw, exact[2].xyw) < 0);
}

static void keep_edge(const Exact *exact, int corners, u32 before, const u32 *words, unsigned count)
{
    float xyw[4][3];
    int i, k;
    for (i = 0; i < corners; i++) {
        for (k = 0; k < 3; k++) xyw[i][k] = exact[i].xyw[k];
    }
    Pgxp_Edge(before, words, count, xyw, (unsigned)corners);
}

/* A model the GPU draws (gpu_model.h): its mesh is taken from the records the
 * drivers go through, and after that they make no polygons of it. */
void Model_GpuUnit(const u32 *ot, u32 shift)
{
    if (GpuModel_Active()) {
        GpuModel_Unit(gModel_bCurrentDrawMode, gModel_dwPolyFt3Template, gModel_dwPolyFt4Template,
                      gModel_dwPolyGt3Template, gModel_dwPolyGt4Template, gModel_dwTpageBlendRateBits,
                      gModel_dwSecondPassClutBits, gModel_bBlendRateActive, ot[1], shift & 31,
                      gModel_dwLitColorCacheBase);
    }
}

/* What draw() works on: a polygon, and all it takes from its block. */
typedef struct Block {
    const Driver *kind;
    const u8 *vertices, *normals;
    const u32 *shared_colors, *cache;
    const u32 *entries;
    u32 color, second_color, second_clut, page_bits;
    unsigned shift;
    int mode;
} Block;

/* The polygon at `polygon`, which draw() leaves out as not facing us, for the
 * picture alone when it does face us (PgxpEdge). Nothing the game has is
 * written, nor is the GTE left another. */
static void left_out(const Block *b, const u8 *polygon, const unsigned *vertex, const unsigned *normal, const u32 *screen_of,
                     Exact *exact)
{
    const Driver *kind = b->kind;
    const int corners = kind->quad ? 4 : 3, lit = kind->gouraud ? corners : 1;
    const u32 *words = (const u32 *)(polygon + (kind->window ? 4 : 0));
    u32 uv[4], shade[4], screen[4], made[15], before;
    int i, at, failed = 0;
    if (!kind->shared) {
        for (i = 0; i < 3; i++) exact_from_gte(&exact[i], (unsigned)i);
    }
    if (!faces_us(exact, kind->shared ? corners : 3, kind->shared && kind->quad)) return;
    Memories_GteHold(1);
    for (i = 0; i < (kind->shared ? corners : 3); i++) screen[i] = kind->shared ? screen_of[i] : Memories_GteReadData(12 + i);
    if (kind->quad && !kind->shared) {
        load_vector(0, b->vertices, vertex[3]);
        Memories_GteCommand(RTPS);
        failed = (s32)Memories_GteReadControl(31) < 0;
        screen[3] = Memories_GteReadData(14);
        exact_from_gte(&exact[3], 2);
        failed |= !exact[3].known;
    }
    if (!failed) {
        Memories_GteCommand(kind->quad ? AVSZ4 : AVSZ3);
        before = b->entries[Memories_GteReadData(7) >> b->shift];
        for (i = 0; i < lit; i++) {
            if (kind->shared) {
                shade[i] = b->shared_colors[normal[i] * 2];
            } else if (b->mode == 0) {
                shade[i] = b->cache ? b->cache[normal[i]] : b->color;
            } else {
                load_vector(0, b->normals, normal[i]);
                Memories_GteCommand(NCCS);
                shade[i] = Memories_GteReadData(22);
            }
        }
        shade[0] = (shade[0] & 0x00ffffffu) | (b->color & 0xff000000u);
        for (i = 0; i < 4; i++) uv[i] = words[i];
        unmirror_field_centre(uv, b->vertices, vertex, corners);
        uv[1] = kind->translucent ? (words[1] & 0xff9fffffu) | b->page_bits : uv[1] | b->page_bits;
        for (at = 0; at < 2; at++) {
            unsigned count = 0;
            if (kind->window) made[count++] = *(const u32 *)polygon;
            for (i = 0; i < corners; i++) {
                if (i < lit) made[count++] = shade[i];
                made[count++] = screen[i];
                made[count++] = uv[i];
            }
            if (kind->window) made[count++] = 0xe2000000u;
            keep_edge(exact, corners, before, made, count);
            if (!(b->color & 0x02000000u) || !b->second_clut) break;
            uv[0] = (uv[0] & 0xffffu) | b->second_clut;
            uv[1] = (uv[1] & 0xff9fffffu) | 0x00400000u;
            for (i = 0; i < lit; i++) shade[i] = b->second_color;
        }
    }
    Memories_GteHold(0);
}

/* The same for the game's fog drivers (sorted_entry_render.c): `made` is the
 * POLY_GT3 or POLY_GT4 with the first three corners in it, `color` what lights
 * the fourth. */
void Model_FogLeftOut(const void *table, const u16 *record, const void *vertex_top, const void *normal_top, const void *prim, int corners,
                      const u32 *color)
{
    const u32 *entries = table, *made = prim;
    const u8 *vertices = vertex_top, *normals = normal_top;
    u32 words[15], uv[4];
    unsigned vertex[4];
    Exact exact[4] = {{{0}, 0}};
    int i, depth = 0;
    for (i = 0; i < 3; i++) exact[i].known = Pgxp_StoredAt(&made[2 + i * 3], exact[i].xyw);
    if (!faces_us(exact, 3, 0)) return;
    Memories_GteHold(1);
    for (i = 0; i < 9; i++) words[i] = made[1 + i];
    for (i = 0; i < corners; i++) vertex[i] = record[7 + i * 2];
    if (corners == 4) {
        load_vector(0, vertices, vertex[3]);
        Memories_GteCommand(RTPS);
        exact_from_gte(&exact[3], 2);
        words[10] = Memories_GteReadData(14);
        for (i = 0; i < 4; i++) depth += (s32)Memories_GteReadData(16 + (unsigned)i) >> 2;
        load_vector(0, normals, record[12]);
        Memories_GteWriteData(6, *color);
        Memories_GteCommand(0x0E80413); /* NCDS */
        words[9] = Memories_GteReadData(22);
        depth = depth / 4 >> 4;
    } else {
        for (i = 1; i < 4; i++) depth += (s32)Memories_GteReadData(16 + (unsigned)i) >> 2;
        depth = depth / 3 >> 4;
    }
    for (i = 0; i < corners; i++) uv[i] = record[i * 2];
    uv[0] |= (u32)record[1] << 16;
    uv[1] |= (u32)record[3] << 16;
    unmirror_field_centre(uv, vertices, vertex, corners);
    for (i = 0; i < corners; i++) words[2 + i * 3] = uv[i];
    words[0] = (words[0] & 0x00ffffffu) | (corners == 4 ? 0x3c000000u : 0x34000000u);
    if (corners == 3 || exact[3].known) keep_edge(exact, corners, entries[depth], words, (unsigned)corners * 3);
    Memories_GteHold(0);
}

int Model_FogBlock(int quad, int count, const void *at, const u16 *records, const void *vertices, const void *normals, u32 color,
                   const void *prim, u32 flags)
{
    const u32 *left = prim; /* a POLY_GT3 or POLY_GT4: beside the third and the fourth texels lies what nobody writes */
    if (count <= 0 || !GpuModel_Active()) return -1;
    if (flags) {
        GpuModel_Unknown();
        return -1;
    }
    return GpuModel_FogBlock(quad, (unsigned)count, (u32)(uintptr_t)at, (u32)(uintptr_t)records, (u32)(uintptr_t)vertices,
                             (u32)(uintptr_t)normals, color, left[9] >> 16 | (left[12] & 0xffff0000u));
}

static u32 *draw(u32 *scratch, const Driver *kind)
{
    static u32 *const templates[2][2] = {{&gModel_dwPolyFt3Template, &gModel_dwPolyGt3Template}, {&gModel_dwPolyFt4Template, &gModel_dwPolyGt4Template}};
    static u32 *const second_templates[2][2] = {{&gModel_dwPolyFt3SemiTemplate, &gModel_dwPolyGt3SemiTemplate}, {&gModel_dwPolyFt4SemiTemplate, &gModel_dwPolyGt4SemiTemplate}};
    const u32 *primitive = (const u32 *)(uintptr_t)scratch[0];
    const u32 *table = (const u32 *)(uintptr_t)scratch[1];
    const unsigned shift = scratch[2] & 31;
    u32 *packet = (u32 *)(uintptr_t)scratch[4];
    const u8 *polygon = (const u8 *)(uintptr_t)scratch[5] + primitive[1] * 4;
    const u8 *vertices = (const u8 *)(uintptr_t)scratch[6], *normals = (const u8 *)(uintptr_t)scratch[7];
    u32 *entries = (u32 *)(uintptr_t)table[1];
    unsigned count = primitive[0] >> 16;
    const int corners = kind->quad ? 4 : 3, lit = kind->gouraud ? corners : 1;
    const unsigned stride = (kind->quad ? (kind->gouraud ? 0x1c : 0x18) : (kind->gouraud ? 0x18 : 0x14)) +
                            (kind->window ? 4u : 0u);
    u32 color = *templates[kind->quad][kind->gouraud], second_color = color;
    u32 page_bits = gModel_dwTpageBlendRateBits, second_clut = gModel_dwSecondPassClutBits, *cache = (u32 *)(uintptr_t)gModel_dwLitColorCacheBase;
    const int mode = gModel_bCurrentDrawMode;
    const u32 *shared_colors = NULL;
    Block block;
    if (count && GpuModel_Active()) {
        int bytes = GpuModel_Block((kind->quad ? GPU_MODEL_QUAD : 0u) | (kind->gouraud ? GPU_MODEL_GOURAUD : 0u) |
                                       (kind->cull ? GPU_MODEL_CULL : 0u) | (kind->window ? GPU_MODEL_WINDOW : 0u) |
                                       (kind->translucent ? GPU_MODEL_TRANSLUCENT : 0u) |
                                       (kind->shared ? GPU_MODEL_SHARED : 0u),
                                   count, stride, scratch[4], (u32)(uintptr_t)polygon, scratch[6], scratch[7], scratch[9]);
        if (bytes >= 0) {
            gGraphics_pPacketWorkCursor = scratch[4] + (u32)bytes;
            return (u32 *)(uintptr_t)(scratch[0] + 8);
        }
    }
    if (count && kind->translucent) {
        const u32 *first = (const u32 *)(polygon + (kind->window ? 4 : 0));
        color |= 0x02000000u;
        second_color = color;
        if (gModel_bBlendRateActive != 0 || (first[1] & 0x00600000u) != 0) {
            if (gModel_bBlendRateActive == 0) {
                page_bits = first[1] & 0x00600000u;
            }
            second_clut = 0;
        } else if (second_clut != 0) {
            second_clut = (first[0] >> 16) << 16;
            second_color = *second_templates[kind->quad][kind->gouraud];
            page_bits = 0x00200000u;
        } else {
            page_bits = 0;
        }
    }
    Memories_GteWriteData(6, color);
    if (kind->shared) {
        shared_colors = (const u32 *)((uintptr_t)scratch[9] + (cache ? 4u : 0u));
        if (mode == 1) {
            count = 0;
        }
    }
    block = (Block){kind, vertices, normals, shared_colors, cache, entries, color, second_color, second_clut, page_bits, shift, mode};
    for (; count; count--, polygon += stride) {
        const u8 *record = polygon + (kind->window ? 4 : 0);
        const u16 *half = (const u16 *)record;
        const u32 *words = (const u32 *)record;
        unsigned vertex[4], normal[4], i, packet_words, at;
        u32 uv[4], shade[4], screen[4], *entry, *out;
        Exact exact[4] = {{{0}, 0}};
        if (kind->gouraud) {
            for (i = 0; i < (unsigned)corners; i++) {
                normal[i] = half[kind->quad && i == 0 ? 5 : 6 + i * 2];
                vertex[i] = half[7 + i * 2];
            }
        } else {
            normal[0] = half[kind->quad ? 7 : 6];
            for (i = 0; i < (unsigned)corners; i++) {
                vertex[i] = half[(kind->quad ? 8 : 7) + i];
            }
        }
        uv[0] = words[0];
        uv[1] = words[1];
        uv[2] = words[2];
        uv[3] = words[3];
        if (kind->shared) {
            int failed = 0, facing;
            for (i = 0; i < (unsigned)corners; i++) {
                const u32 *result = (const u32 *)(normals + vertex[i] * 8); /* scratch[7]: projected vertices */
                failed |= result[1] == 0xffffffffu;
                screen[i] = result[0];
                exact[i].known = Pgxp_Active && Pgxp_FindAt((uint32_t)(uintptr_t)result, result[0], &exact[i].xyw[0],
                                                            &exact[i].xyw[1], &exact[i].xyw[2]) > 0;
                Memories_GteWriteData((kind->quad ? 16 : 17) + i, result[1]);
            }
            if (failed) {
                continue;
            }
            if (kind->cull) {
                for (i = 0; i < 3; i++) {
                    Memories_GteWriteData(12 + i, screen[i]);
                }
                Memories_GteCommand(NCLIP);
                facing = (s32)Memories_GteReadData(24) > 0;
                if (!facing && kind->quad) {
                    Memories_GteWriteData(12, screen[3]);
                    Memories_GteCommand(NCLIP);
                    facing = (s32)Memories_GteReadData(24) <= 0;
                }
                if (!facing) {
                    if (Pgxp_Positions) left_out(&block, polygon, vertex, normal, screen, exact);
                    continue;
                }
            }
            for (i = 0; i < (unsigned)corners; i++) {
                shade[i] = shared_colors[normal[i] * 2];
            }
            shade[0] |= color & 0xff000000u;
            Memories_GteCommand(kind->quad ? AVSZ4 : AVSZ3);
            goto emit;
        }
        for (i = 0; i < 3; i++) {
            load_vector(i, vertices, vertex[i]);
        }
        Memories_GteCommand(RTPT);
        if (mode != 1) {
            if ((s32)Memories_GteReadControl(31) < 0) {
                continue;
            }
            if (kind->cull) {
                Memories_GteCommand(NCLIP);
                if ((s32)Memories_GteReadData(24) <= 0) {
                    if (Pgxp_Positions && mode != 1) left_out(&block, polygon, vertex, normal, screen, exact);
                    continue;
                }
            }
        }
        for (i = 0; i < 3; i++) {
            screen[i] = Memories_GteReadData(12 + i);
            exact_from_gte(&exact[i], i);
        }
        if (kind->quad) {
            load_vector(0, vertices, vertex[3]);
            Memories_GteCommand(RTPS);
            if (mode != 1 && (s32)Memories_GteReadControl(31) < 0) {
                continue;
            }
            screen[3] = Memories_GteReadData(14);
            exact_from_gte(&exact[3], 2);
        }
        Memories_GteCommand(kind->quad ? AVSZ4 : AVSZ3);
        if (mode != 0) {
            if (!kind->gouraud || kind->quad) {
                unsigned single = kind->gouraud ? 3 : 0;
                load_vector(0, normals, normal[single]);
                Memories_GteCommand(NCCS);
                shade[single] = Memories_GteReadData(22);
                if (cache) {
                    cache[normal[single]] = shade[single];
                }
            }
            if (kind->gouraud) {
                for (i = 0; i < 3; i++) {
                    load_vector(i, normals, normal[i]);
                }
                Memories_GteCommand(NCCT);
                for (i = 0; i < 3; i++) {
                    shade[i] = Memories_GteReadData(20 + i);
                    if (cache) {
                        cache[normal[i]] = shade[i];
                    }
                }
            }
            if (mode == 1) {
                continue;
            }
        } else {
            for (i = 0; i < (unsigned)lit; i++) {
                shade[i] = cache ? cache[normal[i]] : color;
            }
            shade[0] = (shade[0] & 0x00ffffffu) | (color & 0xff000000u);
        }
    emit:
        /* The other way round, one that only whole pixels turn to us is not for the picture (PgxpVertex, w under 0).
         * A bent quad is, when either half faces us: the game drew it. */
        if (Pgxp_Positions && kind->cull) {
            int known = 1;
            for (i = 0; i < (unsigned)corners; i++) known &= exact[i].known;
            if (known && !faces_us(exact, corners, kind->quad)) {
                for (i = 0; i < (unsigned)corners; i++) exact[i].xyw[2] = -exact[i].xyw[2];
            }
        }
        unmirror_field_centre(uv, vertices, vertex, corners);
        entry = entries + ((Memories_GteReadData(7) >> shift));
        uv[1] |= page_bits;
        if (kind->translucent) {
            uv[1] = (words[1] & 0xff9fffffu) | page_bits;
        }
        packet_words = (unsigned)corners * 2 + (unsigned)lit + (kind->window ? 2u : 0u);
        for (at = 0; at < 2; at++) {
            out = packet + 1;
            if (kind->window) {
                *out++ = *(const u32 *)polygon;
            }
            for (i = 0; i < (unsigned)corners; i++) {
                if (i < (unsigned)lit) {
                    *out++ = shade[i];
                }
                if (Pgxp_Active) {
                    Pgxp_StoreAt(packet_address(out), screen[i], exact[i].known ? exact[i].xyw : NULL);
                }
                *out++ = screen[i];
                *out++ = uv[i];
            }
            if (kind->window) {
                *out++ = 0xe2000000u;
            }
            packet[0] = (*entry & 0x00ffffffu) | ((u32)packet_words << 24);
            *entry = (u32)(uintptr_t)packet & 0x00ffffffu;
            packet += packet_words + 1;
            /* The translucent second pass: flat template color, its CLUT, blend mode 2. */
            if (at == 1 || !(color & 0x02000000u) || !second_clut) {
                break;
            }
            uv[0] = (uv[0] & 0xffffu) | second_clut;
            uv[1] = (uv[1] & 0xff9fffffu) | 0x00400000u;
            for (i = 0; i < (unsigned)lit; i++) {
                shade[i] = second_color;
            }
        }
    }
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)packet;
    return (u32 *)(uintptr_t)(scratch[0] + 8);
}

#define DRIVER_KIND(name, quad, gouraud, cull, window, translucent, shared) \
    u32 *name(u32 *scratch) \
    { \
        static const Driver kind = {quad, gouraud, cull, window, translucent, shared}; \
        return draw(scratch, &kind); \
    }
#define DRIVER(name, quad, gouraud, cull, window, translucent) \
    DRIVER_KIND(name, quad, gouraud, cull, window, translucent, 0)
#define SHARED(name, quad, cull, window, translucent) DRIVER_KIND(name, quad, 1, cull, window, translucent, 1)

/*     name   quad gouraud cull window translucent   address, HMD type */
DRIVER(Model_DrawFt3Primitives, 0, 0, 1, 0, 0) /* 0x800612C0, 0x00200009 */
DRIVER(Model_DrawGt3Primitives, 0, 1, 1, 0, 0) /* 0x8006151C, 0x0020000D */
DRIVER(Model_DrawFt4Primitives, 1, 0, 1, 0, 0) /* 0x800617E0, 0x00200011 */
DRIVER(Model_DrawGt4Primitives, 1, 1, 1, 0, 0) /* 0x80061A84, 0x00200015 */
DRIVER(Model_DrawFt3WindowRecordPrimitives, 0, 0, 1, 1, 0) /* 0x80061DDC, 0x00200209 */
DRIVER(Model_DrawGt3WindowRecordPrimitives, 0, 1, 1, 1, 0) /* 0x80062058, 0x0020020D */
DRIVER(Model_DrawFt4WindowRecordPrimitives, 1, 0, 1, 1, 0) /* 0x8006233C, 0x00200211 */
DRIVER(Model_DrawGt4WindowRecordPrimitives, 1, 1, 1, 1, 0) /* 0x80062600, 0x00200215 */
DRIVER(Model_DrawTwoSidedFt3Primitives, 0, 0, 0, 0, 0) /* 0x80062978, 0x00300009 */
DRIVER(Model_DrawTwoSidedGt3Primitives, 0, 1, 0, 0, 0) /* 0x80062BC0, 0x0030000D */
DRIVER(Model_DrawTwoSidedFt4Primitives, 1, 0, 0, 0, 0) /* 0x80062E70, 0x00300011 */
DRIVER(Model_DrawTwoSidedGt4Primitives, 1, 1, 0, 0, 0) /* 0x80063100, 0x00300015 */
DRIVER(Model_DrawTwoSidedFt3WindowRecordPrimitives, 0, 0, 0, 1, 0) /* 0x80063444, 0x00300209 */
DRIVER(Model_DrawTwoSidedGt3WindowRecordPrimitives, 0, 1, 0, 1, 0) /* 0x800636AC, 0x0030020D */
DRIVER(Model_DrawTwoSidedFt4WindowRecordPrimitives, 1, 0, 0, 1, 0) /* 0x8006397C, 0x00300211 */
DRIVER(Model_DrawTwoSidedGt4WindowRecordPrimitives, 1, 1, 0, 1, 0) /* 0x80063C2C, 0x00300215 */
DRIVER(Model_DrawSemiFt3Primitives, 0, 0, 1, 0, 1) /* 0x80063F90 */
DRIVER(Model_DrawSemiGt3Primitives, 0, 1, 1, 0, 1) /* 0x80064248 */
DRIVER(Model_DrawSemiFt4Primitives, 1, 0, 1, 0, 1) /* 0x80064568 */
DRIVER(Model_DrawSemiGt4Primitives, 1, 1, 1, 0, 1) /* 0x80064868 */
DRIVER(Model_DrawSemiFt3WindowRecordPrimitives, 0, 0, 1, 1, 1) /* 0x80064C1C */
DRIVER(Model_DrawSemiGt3WindowRecordPrimitives, 0, 1, 1, 1, 1) /* 0x80064EF4 */
DRIVER(Model_DrawSemiFt4WindowRecordPrimitives, 1, 0, 1, 1, 1) /* 0x80065234 */
DRIVER(Model_DrawSemiGt4WindowRecordPrimitives, 1, 1, 1, 1, 1) /* 0x80065554 */
DRIVER(Model_DrawTwoSidedSemiFt3Primitives, 0, 0, 0, 0, 1) /* 0x80065928 */
DRIVER(Model_DrawTwoSidedSemiGt3Primitives, 0, 1, 0, 0, 1) /* 0x80065BCC */
DRIVER(Model_DrawTwoSidedSemiFt4Primitives, 1, 0, 0, 0, 1) /* 0x80065ED8 */
DRIVER(Model_DrawTwoSidedSemiGt4Primitives, 1, 1, 0, 0, 1) /* 0x800661C4 */
DRIVER(Model_DrawTwoSidedSemiFt3WindowRecordPrimitives, 0, 0, 0, 1, 1) /* 0x80066564 */
DRIVER(Model_DrawTwoSidedSemiGt3WindowRecordPrimitives, 0, 1, 0, 1, 1) /* 0x80066828 */
DRIVER(Model_DrawTwoSidedSemiFt4WindowRecordPrimitives, 1, 0, 0, 1, 1) /* 0x80066B54 */
DRIVER(Model_DrawTwoSidedSemiGt4WindowRecordPrimitives, 1, 1, 0, 1, 1) /* 0x80066E60 */

/*     name   quad cull window translucent   address, HMD type */
SHARED(Model_DrawSharedGt3Primitives, 0, 1, 0, 0) /* 0x80067354, 0x0120000D */
SHARED(Model_DrawSharedGt4Primitives, 1, 1, 0, 0) /* 0x8006759C, 0x01200015 */
SHARED(Model_DrawSharedGt3WindowRecordPrimitives, 0, 1, 1, 0) /* 0x80067858, 0x0120020D */
SHARED(Model_DrawSharedGt4WindowRecordPrimitives, 1, 1, 1, 0) /* 0x80067ABC, 0x01200215 */
SHARED(Model_DrawSharedTwoSidedGt3Primitives, 0, 0, 0, 0) /* 0x80067D94, 0x0130000D */
SHARED(Model_DrawSharedTwoSidedGt4Primitives, 1, 0, 0, 0) /* 0x80067FD0, 0x01300015 */
SHARED(Model_DrawSharedTwoSidedGt3WindowRecordPrimitives, 0, 0, 1, 0) /* 0x8006825C, 0x0130020D */
SHARED(Model_DrawSharedTwoSidedGt4WindowRecordPrimitives, 1, 0, 1, 0) /* 0x800684B4, 0x01300215 */
SHARED(Model_DrawSharedSemiGt3Primitives, 0, 1, 0, 1) /* 0x8006875C */
SHARED(Model_DrawSharedSemiGt4Primitives, 1, 1, 0, 1) /* 0x80068A00 */
SHARED(Model_DrawSharedSemiGt3WindowRecordPrimitives, 0, 1, 1, 1) /* 0x80068D18 */
SHARED(Model_DrawSharedSemiGt4WindowRecordPrimitives, 1, 1, 1, 1) /* 0x80068FD8 */
SHARED(Model_DrawSharedTwoSidedSemiGt3Primitives, 0, 0, 0, 1) /* 0x8006930C */
SHARED(Model_DrawSharedTwoSidedSemiGt4Primitives, 1, 0, 0, 1) /* 0x800695A4 */
SHARED(Model_DrawSharedTwoSidedSemiGt3WindowRecordPrimitives, 0, 0, 1, 1) /* 0x8006988C */
SHARED(Model_DrawSharedTwoSidedSemiGt4WindowRecordPrimitives, 1, 0, 1, 1) /* 0x80069B40 */

/* The shared-vertex pre-pass (see the top of the file). Its primitive is
 * seven words: header, vertex count, source and result offsets, normal count,
 * source and result offsets (offsets in eight-byte units). */
u32 *Model_PrepareSharedPrimitiveCaches(u32 *scratch)
{
    const u32 *primitive = (const u32 *)(uintptr_t)scratch[0];
    const int mode = gModel_bCurrentDrawMode;
    unsigned count;
    if (GpuModel_Active() &&
        GpuModel_Shared(primitive[1], scratch[6] + primitive[2] * 8, scratch[7] + primitive[3] * 8, primitive[4],
                        scratch[8] + primitive[5] * 8, scratch[9] + primitive[6] * 8)) {
        return (u32 *)(uintptr_t)(scratch[0] + 0x1c);
    }
    Memories_GteWriteData(6, gModel_dwPolyGt3Template & 0x00ffffffu);
    if ((count = primitive[1]) != 0) {
        const u8 *source = (const u8 *)(uintptr_t)scratch[6] + primitive[2] * 8;
        u32 *result = (u32 *)((uintptr_t)scratch[7] + primitive[3] * 8);
        for (; count; count--, source += 8, result += 2) {
            Memories_GteLoad(0, source);
            Memories_GteLoad(1, source + 4);
            Memories_GteCommand(RTPS);
            result[1] = 0xffffffffu;
            if (mode == 1 || (s32)Memories_GteReadControl(31) >= 0) {
                result[0] = Memories_GteReadData(14);
                result[1] = (Memories_GteReadData(8) << 16) | Memories_GteReadData(19);
            }
            if (Pgxp_Active) {
                /* For the polygon drivers that pick the result up; keyed by
                 * the result's own address (it can lie outside guest RAM). */
                Exact exact;
                exact_from_gte(&exact, 2);
                Pgxp_StoreAt((uint32_t)(uintptr_t)result, result[0],
                             exact.known && result[1] != 0xffffffffu ? exact.xyw : NULL);
            }
        }
    }
    if (mode != 0 && (count = primitive[4]) != 0) {
        const u8 *source = (const u8 *)(uintptr_t)scratch[8] + primitive[5] * 8;
        u32 *result = (u32 *)((uintptr_t)scratch[9] + primitive[6] * 8 + (gModel_dwLitColorCacheBase ? 4u : 0u));
        for (; count; count--, source += 8, result += 2) {
            Memories_GteLoad(0, source);
            Memories_GteLoad(1, source + 4);
            Memories_GteCommand(NCCS);
            result[0] = Memories_GteReadData(22);
        }
    }
    return (u32 *)(uintptr_t)(scratch[0] + 0x1c);
}

/* Outlines. `layout` is the polygon record being outlined (its vertex
 * indices sit where the polygon drivers find them). */
extern u32 gModel_dwLineF3Template, gModel_dwLineF4Template, gModel_dwDrawModeTemplate; /* quad and triangle polyline words, draw-mode word */

static u32 *outline(u32 *scratch, int quad, int gouraud, int window, int shared)
{
    const u32 *primitive = (const u32 *)(uintptr_t)scratch[0];
    const u32 *table = (const u32 *)(uintptr_t)scratch[1];
    const unsigned shift = scratch[2] & 31;
    u32 *packet = (u32 *)(uintptr_t)scratch[4], *entries = (u32 *)(uintptr_t)table[1];
    const u8 *polygon = (const u8 *)(uintptr_t)scratch[5] + primitive[1] * 4;
    const u8 *vertices = (const u8 *)(uintptr_t)scratch[6];
    const u32 *projected = (const u32 *)(uintptr_t)scratch[7];
    const unsigned stride = (quad ? (gouraud ? 0x1c : 0x18) : (gouraud ? 0x18 : 0x14)) + (window ? 4u : 0u);
    const int corners = quad ? 4 : 3;
    const u32 line = quad ? gModel_dwLineF3Template : gModel_dwLineF4Template;
    unsigned count = (s32)gModel_bCurrentDrawMode == 1 ? 0 : primitive[0] >> 16;
    if (GpuModel_Active()) {
        GpuModel_Unknown();
    }
    for (; count; count--, polygon += stride) {
        const u16 *half = (const u16 *)(polygon + (window ? 4 : 0));
        u32 screen[4], *entry, *out = packet + 1;
        unsigned vertex[4], words;
        int i, failed = 0;
        for (i = 0; i < corners; i++) {
            vertex[i] = gouraud ? half[7 + i * 2] : half[(quad ? 8 : 7) + i];
        }
        if (shared) {
            for (i = 0; i < corners; i++) {
                failed |= projected[vertex[i] * 2 + 1] == 0xffffffffu;
                screen[i] = projected[vertex[i] * 2];
                Memories_GteWriteData((quad ? 16 : 17) + (unsigned)i, projected[vertex[i] * 2 + 1]);
            }
        } else {
            for (i = 0; i < 3; i++) {
                load_vector((unsigned)i, vertices, vertex[i]);
            }
            Memories_GteCommand(RTPT);
            failed = (s32)Memories_GteReadControl(31) < 0;
            for (i = 0; i < 3; i++) {
                screen[i] = Memories_GteReadData(12 + (unsigned)i);
            }
            if (quad && !failed) {
                load_vector(0, vertices, vertex[3]);
                Memories_GteCommand(RTPS);
                failed = (s32)Memories_GteReadControl(31) < 0;
                screen[3] = Memories_GteReadData(14);
            }
        }
        if (failed) {
            continue;
        }
        Memories_GteCommand(quad ? AVSZ4 : AVSZ3);
        *out++ = gModel_dwDrawModeTemplate;
        *out++ = line;
        *out++ = screen[0];
        *out++ = screen[1];
        if (quad) {
            *out++ = screen[3];
            *out++ = 0x55555555u;
            *out++ = line;
            *out++ = screen[3];
            *out++ = screen[2];
            *out++ = screen[0];
        } else {
            *out++ = screen[2];
            *out++ = screen[0];
        }
        *out++ = 0x55555555u;
        words = (unsigned)(out - packet) - 1;
        entry = entries + (Memories_GteReadData(7) >> shift);
        packet[0] = (*entry & 0x00ffffffu) | ((u32)words << 24);
        *entry = (u32)(uintptr_t)packet & 0x00ffffffu;
        packet = out;
    }
    gGraphics_pPacketWorkCursor = (u32)(uintptr_t)packet;
    return (u32 *)(uintptr_t)(scratch[0] + 8);
}

#define OUTLINE(name, quad, gouraud, window, shared) \
    u32 *name(u32 *scratch) { return outline(scratch, quad, gouraud, window, shared); }

OUTLINE(Model_DrawFt3Wireframes, 0, 0, 0, 0) /* 0x80069E44 */
OUTLINE(Model_DrawGt3Wireframes, 0, 1, 0, 0) /* 0x80069F94 */
OUTLINE(Model_DrawFt4Wireframes, 1, 0, 0, 0) /* 0x8006A0E8 */
OUTLINE(Model_DrawGt4Wireframes, 1, 1, 0, 0) /* 0x8006A268 */
OUTLINE(Model_DrawFt3WindowRecordWireframes, 0, 0, 1, 0) /* 0x8006A3F0 */
OUTLINE(Model_DrawGt3WindowRecordWireframes, 0, 1, 1, 0) /* 0x8006A540 */
OUTLINE(Model_DrawFt4WindowRecordWireframes, 1, 0, 1, 0) /* 0x8006A694 */
OUTLINE(Model_DrawGt4WindowRecordWireframes, 1, 1, 1, 0) /* 0x8006A814 */
OUTLINE(Model_DrawSharedGt3Wireframes, 0, 1, 0, 1) /* 0x8006A99C */
OUTLINE(Model_DrawSharedGt4Wireframes, 1, 1, 0, 1) /* 0x8006AAFC */
OUTLINE(Model_DrawSharedGt3WindowRecordWireframes, 0, 1, 1, 1) /* 0x8006AC88 */
OUTLINE(Model_DrawSharedGt4WindowRecordWireframes, 1, 1, 1, 1) /* 0x8006ADE8 */
