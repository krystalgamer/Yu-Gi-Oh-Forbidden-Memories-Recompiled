#ifndef MEMORIES_PC_PGXP_H
#define MEMORIES_PC_PGXP_H
/* PGXP, precise geometry (Video > Precise geometry, `pgxp`: 1 textures, 2
 * positions too; notes/pc-build.md). The GTE's perspective transform rounds a vertex to a whole console pixel and keeps
 * no depth with it, which makes polygons wobble as they move and their
 * textures bend. rtp() (gte.c) keeps where each vertex it projects really
 * falls on the screen and its depth beside its SXY entry
 * (Memories_GtePrecise).
 *
 * The game's model drawing (the HMD polygon drivers,
 * src/pc/overrides/model_polygon_drivers.c: the duel field and every
 * monster) is ours, so it hands those values on where it writes each vertex
 * word into a packet, keyed by that word's address (Pgxp_StoreAt). DrawOTag
 * (libgpu.c) collects every word of the frame with its address, and the
 * words that are a vertex written so carry the precise values on to the
 * OpenGL picture (soft_gpu.h, gl_picture.c), which draws polygons with them.
 *
 * Drawing we do not follow is looked up by value instead: rtp() also
 * records each vertex keyed by its screen word (x | y << 16), and a frame
 * word equal to one is taken as that vertex (Pgxp_Find). A word two
 * vertices of a frame round to with different precise values is left as it
 * is. Nothing the game or the software GPU sees changes.
 *
 * With positions, a polygon stands at its corners' exact places only if the
 * game's own code put each of them there: by the address it stored them at,
 * never by a word that is equal (Pgxp_Stored). And a polygon nearly edge-on,
 * which the game leaves out because its corners' whole pixels turn it from us
 * or make it flat, goes to the picture beside the game's own (PgxpEdge). */
#include <stddef.h>
#include <stdint.h>

/* Set by DrawOTag, from the setting: rtp() records while it is nonzero. */
extern int Pgxp_Active;
#ifndef MEMORIES_MOD /* the port's own: not lent to code mods (build_config.py, NOT_LENT_TO_MODS) */
/* ...and vertices are drawn where they really are. */
extern int Pgxp_Positions;

/* Where a vertex falls on the screen in 1/256 of a console pixel: its place in
 * the view to the side (or down) and ahead, both in 1/16, the GTE's H and its
 * offset. In whole numbers, for the models' vertex shader does the same sum
 * (gl_models.inc, exactly()): a model is the same whoever draws it. `side` is
 * under 0x8000 units and `ahead` over H / 2, as in every vertex the GTE takes. */
static inline int32_t Pgxp_Exactly(int32_t side, int32_t ahead, uint32_t h, int32_t offset)
{
    uint32_t n = side < 0 ? 0u - (uint32_t)side : (uint32_t)side, d = (uint32_t)ahead;
    while (h > 2047u) {
        h >>= 1;
        d >>= 1;
    }
    n *= h;
    n = (n / d << 8) + (n % d << 8) / d;
    return (side < 0 ? -(int32_t)n : (int32_t)n) + (offset >> 8);
}

/* Where a vertex really falls, from the view position before the GTE's shift and the division in full: the rows' sums (4096 to a
 * unit), what a unit of the first two is, H and the offsets, and the SZ3 and the word the GTE made. 0 when it does not round to
 * that word (clamped off the screen, say). */
static inline int Pgxp_Place(int64_t side, int64_t down, int64_t ahead, uint32_t unit, uint32_t h, int32_t ofx, int32_t ofy,
                             uint32_t sz, int32_t wx, int32_t wy, double to[3])
{
    double depth, sx, sy, cx, cy, off, slack;
    if (h >= sz * 2 || ahead <= 0) return 0;
    depth = (double)ahead / 4096.0;
    sx = (double)ofx / 65536.0 + (double)h * ((double)side / unit) / depth;
    sy = (double)ofy / 65536.0 + (double)h * ((double)down / unit) / depth;
    /* The GTE truncates IR1 and IR2 before it divides, which moves the
     * word by up to H / SZ3 pixels, and SZ3 itself, which moves it by up
     * to its distance from the centre / SZ3: close to the camera a few
     * pixels in all, so the window widens by as much. */
    cx = sx - (double)ofx / 65536.0;
    cy = sy - (double)ofy / 65536.0;
    off = (cx < 0 ? -cx : cx) > (cy < 0 ? -cy : cy) ? (cx < 0 ? -cx : cx) : (cy < 0 ? -cy : cy);
    slack = ((double)h + off) / (double)sz;
    if (!(sx > wx - 1 - slack && sx < wx + 2 + slack && sy > wy - 1 - slack && sy < wy + 2 + slack)) return 0;
    if (Pgxp_Positions && unit == 4096 && ahead >> 28 == 0 && side >> 27 == side >> 63 && down >> 27 == down >> 63) {
        sx = Pgxp_Exactly((int32_t)(side >> 8), (int32_t)(ahead >> 8), h, ofx) / 256.0;
        sy = Pgxp_Exactly((int32_t)(down >> 8), (int32_t)(ahead >> 8), h, ofy) / 256.0;
    }
    to[0] = sx;
    to[1] = sy;
    to[2] = depth;
    return 1;
}

/* Twice the area of a, b, c: over 0 when it faces us, as NCLIP has it. The
 * places are in 1/256 of a pixel, so this is exact. */
static inline double Pgxp_Area(const float *a, const float *b, const float *c)
{
    return ((double)b[0] - a[0]) * ((double)c[1] - a[1]) - ((double)b[1] - a[1]) * ((double)c[0] - a[0]);
}
#endif

/* A frame word that is a projected vertex: where it is in the frame, and
 * its precise screen position and depth. */
typedef struct PgxpVertex {
    uint32_t index; /* the word's place in the frame; PGXP_VERTEX_KEPT too for the big card's own vertex
                     * (Pgxp_CardBegin), whose whole texel footprint is drawn */
    float x, y, w;  /* w under 0: the depth is -w, and a polygon with only such corners is not drawn */
} PgxpVertex;
#define PGXP_VERTEX_KEPT 0x80000000u
#define PGXP_VERTEX_WORD(vertex) ((vertex).index & ~PGXP_VERTEX_KEPT)

void Pgxp_Project(uint32_t word, double x, double y, double w);
/* Returns 0 when the word is no vertex projected this frame or the last,
 * or is two of them. */
int Pgxp_Find(uint32_t word, float *x, float *y, float *w);
/* `word` was written at `address` (physical, as packets link) as a vertex
 * whose precise x, y and depth are `xyw`; NULL when it has none, which
 * drops what was kept for the address. */
void Pgxp_StoreAt(uint32_t address, uint32_t word, const float *xyw);
/* 1 when `word` at `address` was stored this frame or the last with precise
 * values, 2 when it was also kept by the card's scope (below: its position
 * stays exact at any `pgxp` level), -1 when stored without (it stays at
 * whole pixels: not to be looked up by value either), 0 when not stored. */
int Pgxp_FindAt(uint32_t address, uint32_t word, float *x, float *y, float *w);
/* An SXY entry stored somewhere, with its precise values or NULL. The next
 * addPrim tags the primitive's words that hold them (Pgxp_AddPrim, from the game
 * units' addPrim: pgxp_game.h): those equal to them. For a mod that sorts its own
 * polygons; its places are taken at its word, with positions too. */
void Pgxp_Stored(uint32_t word, const float *xyw);
#ifndef MEMORIES_MOD
/* The same of the game's own code (gte_stsxy), which says where. The positions of
 * these are used only if the primitive has all its corners where they were
 * stored, in it or in what it is a copy of. */
void Pgxp_StoredTo(uint32_t address, uint32_t word, const float *xyw);
/* The game copied the vertex word stored at `from` to `to`. */
void Pgxp_Copied(const void *to, const void *from);
/* The precise values of the vertex word at `from`, where the game stored it a
 * moment ago; 0 when it has none. */
int Pgxp_StoredAt(const void *from, float xyw[3]);
/* A state was loaded: what is kept is of another frame. So are the edges (Pgxp_DropEdges). */
void Pgxp_StateLoaded(void);
#endif
void Pgxp_AddPrim(const void *packet);
/* The same for a packet whose vertex words were copied from the stored ones
 * moved by (dx, dy) (LIBGS GsSortPoly adds its buffer offset). */
void Pgxp_AddPrimMoved(const void *packet, int dx, int dy);
/* The projections so far were collected: those of the next frame follow. */
void Pgxp_NextFrame(void);

#ifndef MEMORIES_MOD
/* A polygon the game left out of its table as not facing us, though at the
 * exact places of its corners it does: thin as a pixel, but with its neighbours
 * at their exact places there would be a gap where it is. It is the picture's
 * alone, drawn before what headed its table entry when the game came to it. */
typedef struct PgxpEdge {
    uint32_t before;     /* what headed the entry, a link; from DrawOTag on, the place in the frame's words */
    uint32_t packet[15]; /* as a packet: the count of words in the top byte, the words */
    float xyw[4][3];
} PgxpEdge;
#define PGXP_EDGE_LAST 0xffffffffu /* before what the model's own table is linked to (Pgxp_EdgesFlat) */
void Pgxp_Edge(uint32_t before, const uint32_t *words, unsigned count, float xyw[4][3], unsigned corners);
/* The model service sorts a model into a table of its own, and moves it. Its
 * edges are those from `from` (Pgxp_Edges before it) on. */
unsigned Pgxp_Edges(void);
PgxpEdge *Pgxp_EdgeAt(unsigned index);
void Pgxp_DropEdges(unsigned from);
/* The packets at links `at` to `at` + `size` are `by` further on now. */
void Pgxp_MoveEdges(unsigned from, uint32_t at, uint32_t size, uint32_t by);
/* The table (`count` tags, entry 0 leads to `end`) is about to be made one
 * chain; and then that chain was put before `next`. */
void Pgxp_EdgesFlat(unsigned from, const uint32_t *tags, unsigned count, uint32_t end);
void Pgxp_EdgesLast(unsigned from, uint32_t next);
/* DrawOTag: the edges in the order of the list, each with its place in it.
 * Begin, then Node for each of the list's links (Memories_GpuNode), then End. */
int Pgxp_EdgesBegin(void);
/* Between a begin and the next: whether an edge lies before the link; and those from `from` on that do lie before `now`, which
 * has come there under them (GpuModel_LinkNow). */
int Pgxp_EdgeBefore(uint32_t link);
void Pgxp_EdgesOnto(unsigned from, uint32_t link, uint32_t now);
void Pgxp_EdgesNode(uint32_t link, size_t words);
size_t Pgxp_EdgesEnd(const PgxpEdge **list);
#endif

/* The big card (func_80028B08 and its frame plate) drawn scaled keeps the
 * exact places of its pieces, whatever the `pgxp` setting is: between
 * Pgxp_CardBegin and Pgxp_CardEnd projections are tracked as with PGXP on, and
 * the vertex words stored meanwhile are marked "kept" (Pgxp_FindAt returns 2
 * for them), which DrawOTag (libgpu.c) then hands on at their exact position
 * rather than snapped to the console's whole pixel. Nothing outside the scope
 * is tracked, so the cost is the card's few quads. Pgxp_CardAllowed is set
 * by DrawOTag: the `card_precise` setting, with the OpenGL picture at 2x or
 * more; Begin does nothing while it is 0. */
extern int Pgxp_CardAllowed;
void Pgxp_CardBegin(void);
void Pgxp_CardEnd(void);
/* Whether a card piece was kept this frame or the last, so DrawOTag has
 * words to look for. */
int Pgxp_CardSeen(void);
/* Whether a stored word's halves could be a projected vertex's screen x, y at
 * all: the GTE clamps a projection to -1024..1023, and LIBGS adds at most a
 * screen's offset to it, so a genuine vertex never reaches +-2048; color,
 * texture and OT command words routinely do. DrawOTag (libgpu.c) skips
 * Pgxp_FindAt/Pgxp_Find for a word this rejects, sparing both lookups.
 * `static inline`: pure and free of any dependency on this file's own state,
 * so tests/pc/libgpu_test.c checks it directly without linking pgxp.c. */
static inline int Pgxp_MaybeVertexWord(uint32_t word)
{
    int16_t px = (int16_t)(word & 0xffffu), py = (int16_t)(word >> 16);
    return px >= -2048 && px < 2048 && py >= -2048 && py < 2048;
}

/* Declared here rather than in gte.h and packets.h, which mods include: a
 * mod's object is part of what a save state is checked against. */
#include "pc/render/packets.h"
/* The precise screen position and depth of SXY0-2 (`slot` 0-2) when an
 * RTPS/RTPT put that entry there with PGXP on; 0 when not (gte.c). */
int Memories_GtePrecise(unsigned slot, float *x, float *y, float *w);
#ifndef MEMORIES_MOD
/* Keeps the GTE as it is (1), and puts it back (0): for sums the game does not make. */
void Memories_GteHold(int on);
#endif
/* Memories_GpuCollect, and each word's physical address into `addresses`
 * (packets.c). */
MemoriesGpuResult Memories_GpuCollectAt(MemoriesMemory *memory, uint32_t head, uint32_t *words, uint32_t *addresses,
                                        size_t capacity, size_t hop_limit, size_t *count);
#ifndef MEMORIES_MOD
/* When not NULL, called for every link of a list as it is collected, with the words so far. */
extern void (*Memories_GpuNode)(uint32_t link, size_t words);
/* When not NULL, asked for each link after that: words of its own before the packet's (WholeQuad_Node), into `words`, `at` of
 * which there are already. */
extern size_t (*Memories_GpuWhole)(uint32_t link, const uint32_t *packet, uint32_t *words, size_t room, size_t at);
#endif
#endif
