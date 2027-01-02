#ifndef MEMORIES_PC_GPU_MODEL_H
#define MEMORIES_PC_GPU_MODEL_H
/* Models the GPU draws (notes/gpu-models.md): Video > 3D models on the GPU.
 *
 * The model service (src/pc/models/model_service.c) draws a model by having the
 * game's own drivers sort its polygons into an ordering table. While the OpenGL
 * picture draws at 2x and up they need not make those polygons: the model's
 * mesh is taken in host memory the first time they do
 * (src/pc/overrides/model_polygon_drivers.c), and from then on a frame has its
 * *pose* (the matrices the GTE had for each part, the view, the lights, the
 * tint) and, in the table, a *marker*: a packet of the port's own that names the
 * pose and a stretch of its polygons.
 *
 * - The OpenGL picture (gl_picture.c, gl_models.inc) draws the stretch where the
 *   marker lies, with a vertex shader that does the GTE's sums.
 * - The software GPU holds the marker as one primitive and, only if something
 *   reads VRAM, makes its polygons (GpuModel_Expand): the drivers' words.
 *
 * Nothing else of the game sees a difference. Which polygons are drawn, in which
 * order and how many bytes they take is worked out here as the drivers go
 * through the model, so the packet cursor moves on as ever and what the service
 * measures is what it was. The polygons' own place in the packet buffer is kept
 * free: a marker lies where the first polygon of its stretch would, so a save
 * state gets the polygons themselves there (GpuModel_InPackets).
 *
 * That a marker in the ordering table is what the replay draws in place is the
 * idea of pull request #636's meshes (gl_mesh.h, by Syzzle07). */
#include <stddef.h>
#include <stdint.h>

/* --- the model service's side. Plain numbers only, addresses included: the
 * service is the guest's code on arm64 and this unit is not. ------------- */

/* Before the drivers go through the model in the service's place `model`, whose
 * textures are in `bank`. 0: they draw as ever. 1: as ever, and its mesh is taken
 * from them. 2: they make no polygons. In both the last GpuModel_End follows.
 * `solid`: its palettes are the bank's solid ones (it blends). `verify`: what the
 * mesh was taken from may have been written since. If it was: 0 while it still is
 * being written (GPU_MODEL_WRITTEN), else the mesh is taken anew. Its records and
 * vectors lie in `arena`, `size` bytes: one that points out of it is not taken. */
enum { GPU_MODEL_AS_TAKEN, GPU_MODEL_WRITTEN, GPU_MODEL_WAS_WRITTEN };
/* The game's own model in its slot 0, 1 (monsters) or 2 (the map's ground, the arena, the duel's board;
 * src/pc/cards/battle_models.c), as `model`: past the service's places. Its `bank` is 0: its textures and palettes are VRAM's,
 * nothing stamps its packets, and it is sorted into a table of the game's own, which others use too (GpuModel_Table). */
#define GPU_MODEL_SLOT(slot) (0x1000 + (slot))
#define GPU_MODEL_SLOTS 3
int GpuModel_Begin(int model, int bank, int fade, int solid, int verify, uint32_t arena, uint32_t size);
/* After them. The bytes its polygons would have taken from the address the packet
 * cursor had (0: none is drawn), or -1: they were sorted as ever. */
int GpuModel_End(void);
/* What they cover and the nearest of their table entries, after an End above 0. */
enum { GPU_MODEL_LEFT, GPU_MODEL_TOP, GPU_MODEL_RIGHT, GPU_MODEL_BOTTOM, GPU_MODEL_NEAREST };
int GpuModel_Bound(int which);
/* Its markers into the table of `count` tags at address `tags` whose last entry
 * leads to `end`, among what else is in it by now: that was sorted after the
 * polygons, so in an entry of both it comes first. */
void GpuModel_Link(uint32_t tags, unsigned count, uint32_t end);
/* A model of the game's own: after Begin said 2 or 1, the table that it goes into in the end, and how many entries that has. The
 * drivers may be sorting into a longer copy of it (BattleModels_Deep); what is past its end goes in front of its last entry then. */
void GpuModel_Table(uint32_t own, int entries);
/* After End, and after that copy went back: the pose waits, with nothing of it in the table, until the list is about to be
 * drawn (LinkNow, in DrawOTag). Each entry's polygons then go right before what headed the entry when they came, so whatever
 * was sorted before and after lies where it would, other poses that wait too. */
void GpuModel_LinkLater(void);
void GpuModel_LinkNow(void);
extern int GpuModel_Pieces; /* a list with more markers of them than this has the drivers take over for a while; a test sets it */
/* The game begins another frame: the last one's list was drawn, or it never will be, and its tables and packets are
 * another's from here on. */
void GpuModel_FrameOver(void);
/* The model in that place is another, or none. What was sorted of it before is
 * still drawn. */
void GpuModel_Forget(int model);
/* A state was loaded: the game's slots hold other models, and its tables are another frame's. */
void GpuModel_StateLoaded(void);
/* MEMORIES_GPU_MODELS_CHECK=packets: the drivers sort their polygons as ever
 * (End says -1) and the pose is made beside them; once they are stamped with
 * their bank this compares them, word for word, with what the pose gives. */
void GpuModel_Compare(void);
int GpuModel_ComparesPackets(void); /* whether that is asked for */

/* A palette word's own place in a bank, or that of its solid copy: rows 0xF0 to
 * 0xFF from x 0 and 0x200 have theirs 0x100 rows down, from x 0x200 and 0x300
 * (model_service.c, solid_palettes). */
static inline uint32_t GpuModel_SolidClut(uint32_t clut)
{
    uint32_t x = (clut & 0x3Fu) * 16, y = clut >> 6 & 0x1FFu;
    if (y < 0xF0 || y >= 0x100 || !(x < 0x100 || (x >= 0x200 && x < 0x300))) return clut;
    x = 0x200 + (x >= 0x200 ? 0x100u : 0u) + (x & 0xFF);
    return (y + 0x100) << 6 | x >> 4;
}

#ifndef MEMORIES_MOD
/* --- the drivers' side --------------------------------------------------- */
int GpuModel_Active(void); /* between Begin and End */
/* A unit is about to be sorted, the GTE set for it. 0: it is drawn as ever. */
int GpuModel_Unit(int mode, uint32_t ft3, uint32_t ft4, uint32_t gt3, uint32_t gt4, uint32_t page_bits,
                  uint32_t second_clut, int blend_active, uint32_t tags, unsigned shift, uint32_t cache);
enum {
    GPU_MODEL_QUAD = 1, GPU_MODEL_GOURAUD = 2, GPU_MODEL_CULL = 4, GPU_MODEL_WINDOW = 8,
    GPU_MODEL_TRANSLUCENT = 16, GPU_MODEL_SHARED = 32, GPU_MODEL_FOG = 64
};
/* A block of polygons, the packet cursor at `at`: the bytes its polygons would
 * take there, or -1, the driver makes them. Addresses are what the driver reads:
 * the first record, and the arrays its corners' numbers count in. */
int GpuModel_Block(unsigned kind, unsigned count, unsigned stride, uint32_t at, uint32_t polygon, uint32_t vertices,
                   uint32_t normals, uint32_t colors);
/* The same for the game's two fog drivers (sorted_entry_render.c), triangles or quads, Gouraud and culled: lit in the colour
 * `rgb`, then faded to the GTE's far colour by each corner's depth cue (NCDS). `beside`: what lies beside the third and the
 * fourth corner's texels in the scratchpad, which the driver copies. */
int GpuModel_FogBlock(int quad, unsigned count, uint32_t at, uint32_t polygon, uint32_t vertices, uint32_t normals, uint32_t rgb,
                      uint32_t beside);
/* The shared-vertex pre-pass's two runs. 1: their results are not wanted. Those of
 * the game's own model are: they lie in its memory, which is as it was. */
int GpuModel_Shared(unsigned vertices, uint32_t vertex_source, uint32_t vertex_result, unsigned normals,
                    uint32_t normal_source, uint32_t normal_result);
/* A driver this unit knows nothing of (the outlines). */
void GpuModel_Unknown(void);

/* --- the renderers' side -------------------------------------------------- */
/* The marker: command 0, a NOP to the console, 0xD2 and the words that follow
 * (as gl_mesh.h's 0xD1): the pose's number, the first of its polygons in the
 * order they are drawn, and how many. */
#define GPU_MODEL_MARK 0x00D20000u
#define GPU_MODEL_MARK_WORDS 3
static inline size_t GpuModel_DataWords(uint32_t word)
{
    return (word >> 16) == (GPU_MODEL_MARK >> 16) ? (size_t)(word & 0xffffu) : 0;
}

#define GPU_MODEL_PARTS 64
#define GPU_MODEL_MESHES 48
#define GPU_MODEL_POLYGONS 0x3fff /* a mesh's most: the order keeps two bits */

typedef struct GpuModelVector {
    int16_t x, y, z;
    uint16_t part;
} GpuModelVector;
typedef struct GpuModelPolygon {
    uint16_t vertex[4], normal[4], uv[4];
    uint16_t clut, page; /* the page as it is drawn with no tint that blends */
    uint16_t pad;        /* what the drivers leave beside a quad's fourth texel */
    uint16_t third;      /* and beside the third, where a bank's packet has its fade */
    uint8_t kind;        /* GPU_MODEL_* */
    uint8_t semi;        /* a translucent block's */
    uint32_t window;     /* the E2 word, 0 none */
} GpuModelPolygon;
typedef struct GpuModelBlock {
    uint32_t kind, count, stride, polygon, vertices, normals, colors;
    uint32_t sum;    /* of its records */
    int first, part;
} GpuModelBlock;
/* Texels some of a mesh's polygons read: a page (and depth), a palette, a window, and the least and greatest u and v. */
#define GPU_MODEL_READS 64
typedef struct GpuModelReads {
    uint16_t page, clut;
    uint32_t window;
    uint8_t uv[4];
} GpuModelReads;
typedef struct GpuModelMesh {
    int model;           /* the service's place + 1; 0: free, or no longer a place's */
    unsigned generation; /* 0: an empty slot */
    uint32_t last_pose;  /* the last pose made of it */
    int refused;         /* it could not be taken: drawn as ever */
    int parts, vertex_count, normal_count, polygon_count, block_count;
    int subtractive;     /* a polygon of its own that subtracts */
    unsigned mixes;      /* the blend modes in the pages of polygons that do not blend, a bit each: a tint's is ORed on */
    int undone;          /* drawings that were not what it was taken from */
    int windows;         /* a polygon with a texture window */
    int solid;           /* a blending tint makes every texel of it blend */
    int vram;            /* its textures are VRAM's: it knows what it reads there */
    int fog;             /* its polygons are the fog drivers', all of them */
    int read_count;
    GpuModelReads reads[GPU_MODEL_READS];
    unsigned painted_at; /* GpuModel_Painted's last answer: the pack's map generation + 1, and what it was */
    int painted;
    unsigned fits_at;    /* and GpuModel_SetPackFits's */
    int fits;
    int part_vertex[GPU_MODEL_PARTS + 1], part_normal[GPU_MODEL_PARTS + 1];
    GpuModelVector *vertices, *normals;
    uint32_t *vertex_from, *normal_from; /* where each was read */
    uint32_t *normal_kept; /* where the light kept for each is: its place in the slot's cache, or of a shared one, an address */
    uint32_t *kept;      /* each normal's light as the last pose that kept them had it, and a number of that set (0: none yet) */
    unsigned kept_stamp;
    GpuModelPolygon *polygons;
    GpuModelBlock *blocks;
} GpuModelMesh;

/* GPU_MODEL_*'s matrices for a part, as the GTE's control registers hold them:
 * rotation 5 words, translation 3, light 5. */
#define GPU_MODEL_PART_WORDS 13
typedef struct GpuModelStretch {
    int first, count;
    uint32_t at; /* its marker's address, and its first polygon's */
    int entry;   /* the table entry the marker is in */
    int edge;    /* the first of the pose's edges that goes with it; the game's own only */
} GpuModelStretch;
typedef struct GpuModelPose {
    uint32_t number;     /* 0: an empty place */
    unsigned frame;      /* the count of GpuModel_Frame and GpuModel_FrameOver when it was made */
    const GpuModelMesh *mesh;
    unsigned generation; /* the mesh's: another, and the pose is of nothing */
    uint32_t h, zsf, dqa, dqb, ofx, ofy, color[5], back[3], far_color[3];
    uint32_t beside;     /* a fog block's: the halves beside the third and the fourth texels */
    uint32_t part[GPU_MODEL_PARTS][GPU_MODEL_PART_WORDS];
    uint32_t rgb;        /* the tint */
    int semi, active;    /* the tint blends; and it says how (page_bits) */
    uint16_t page_bits;
    unsigned shift;
    int bank, fade, solid;
    uint32_t at;         /* the packet cursor's address before it */
    int own;             /* a model of the game's own, sorted into the game's table */
    int bytes, bounds[5];
    int count;           /* its polygons in the order they are drawn: the polygon's */
    uint16_t *order;     /* number | 0x4000 its first triangle has pixels | 0x8000 its second */
    int order_room;
    GpuModelStretch *stretches;
    int stretch_count, stretch_room;
    int exact;           /* its corners stand where they really are (pgxp.h, Pgxp_Positions): then it has edges */
    struct GpuModelEdge {
        uint16_t polygon; /* as in `order` */
        int before;       /* drawn before that one of the order */
        int entry;
        int alone;        /* it has a marker of its own (GpuModel_EdgesAlone), between other things */
    } *edges;            /* polygons the game leaves out that face us at their exact places (PgxpEdge), the picture's alone */
    int edge_count, edge_room;
    int kept;            /* mode 0: lit once, as the battle's monsters are when they are loaded */
    uint32_t *lights;    /* then each normal's word as it was when this was made, */
    int lights_room;
    unsigned lights_stamp; /* and the set's number: the same one, the same words */
} GpuModelPose;

/* One vertex as RTPS leaves it. `error`: the GTE's error flag; `error_last`: as
 * the vertex of RTPS or the last of RTPT, whose depth cue can overflow too. */
typedef struct GpuModelPoint {
    int16_t x, y;
    uint16_t z;
    int16_t cue;     /* how much of the far colour, of 0x1000 (IR0) */
    uint8_t error, error_last, entered; /* `entered`: what is looked up by its screen word may find it (pgxp.h) */
} GpuModelPoint;

/* Whether the picture can draw markers (gl_picture.c, at each replay). */
void GpuModel_SetPicture(int able);
/* A pose of a made-up mesh, for the picture to try itself on once (gl_models.inc,
 * models_try), with what the CPU makes of it: parts, quads and triangles of
 * every kind of corner, a window, near and far. Its first polygon is one flat
 * triangle over 0, 0 to 32, 32. NULL: no memory. */
const GpuModelPose *GpuModel_Sample(const GpuModelPoint **points, const uint32_t **lights);
/* The marker's data words `data`: its pose, or NULL when it is gone since, with
 * the stretch checked against it. */
const GpuModelPose *GpuModel_Pose(const uint32_t data[GPU_MODEL_MARK_WORDS]);
/* Its mesh's place, 0 to GPU_MODEL_MESHES - 1; and the number of the mesh that is in a place, 0 none. */
int GpuModel_Slot(const GpuModelPose *pose);
unsigned GpuModel_Generation(int slot);
/* The polygons of a marker, in the order the table gives them: GP0 words in
 * *out, their count returned. Each caller that can be in the middle of one when
 * another begins has a room of its own; none is allocated here. */
enum { GPU_MODEL_ROOM_NOW, GPU_MODEL_ROOM_SETTLE, GPU_MODEL_ROOM_PICTURE, GPU_MODEL_ROOM_STATE, GPU_MODEL_ROOMS };
size_t GpuModel_Expand(const uint32_t data[GPU_MODEL_MARK_WORDS], int room, const uint32_t **out);
/* The colour of a polygon's corner `k`, from its pose's points and lights as Made gives them. */
uint32_t GpuModel_Light(const GpuModelPose *pose, const GpuModelPolygon *p, int k, const GpuModelPoint *points, const uint32_t *lights);
/* After an Expand in the room: each vertex's point and each normal's colour (and what a fog block's is made of: GpuModel_Light). */
void GpuModel_Made(int room, const GpuModelPoint **points, const uint32_t **lights);
/* The first of the pose's edges that goes with the marker whose stretch begins at
 * `first` of the order, or with a later one: those before it are farther than what
 * parts the two stretches. */
int GpuModel_FirstEdge(const GpuModelPose *pose, uint32_t first);
/* A marker of no polygons: the pose whose edges from number *from to *to - 1 lie there, with something else's polygons on both
 * sides of them. NULL for any other. They are the picture's alone, and to GpuModel_Pose it is of nothing. */
const GpuModelPose *GpuModel_EdgesAlone(const uint32_t data[GPU_MODEL_MARK_WORDS], int *from, int *to);
/* Where a vertex of the pose exactly is, as its shader has it (Pgxp_Exactly). */
void GpuModel_Exactly(const GpuModelPose *pose, int vertex, int32_t at[2]);
/* Whether a texture pack's image lies on a texel that a pose with VRAM's textures reads: each of its polygons then asks for its
 * own (GpuModel_FirstTexel). The map (an entry's number a word of VRAM, NULL for no pack) and its generation are the pack's
 * (texture_pack.h), set by the picture. */
int GpuModel_Painted(const GpuModelPose *pose);
/* Where one of its polygons reads its first texel, as it is drawn: the image a pack has for it goes by that
 * (TextureDump_Prepare and TexturePack_EntryFor take the seven in this order). */
typedef struct GpuModelTexel {
    int page_x, page_y, depth, clut_x, clut_y, u, v;
} GpuModelTexel;
GpuModelTexel GpuModel_FirstTexel(const GpuModelPose *pose, const GpuModelPolygon *p);
/* Whether the picture can draw such a model, 1; else its polygons are the drivers', as without the GPU. */
void GpuModel_SetPacked(int can);
/* Whether such a model's images are not too many for it, asked once for a mesh and a map, before it is posed under them (NULL: they
 * never are). And PackRefused: they came to be, or there was no memory: the drivers have it from the next pose on, until the map is another. */
void GpuModel_SetPackFits(int (*fits)(const GpuModelPose *pose));
void GpuModel_PackRefused(const GpuModelPose *pose);
void GpuModel_SetPackMap(const uint16_t *(*map)(void), unsigned (*generation)(void));
/* The palette, page word and texture window the marker's polygons leave set: 1
 * when one of them had a window (which leaves none). */
int GpuModel_Leaves(const uint32_t data[GPU_MODEL_MARK_WORDS], uint32_t *clut, uint32_t *page);
/* A polygon's page word in a pose, its bank's bits aside, and whether it blends. */
uint32_t GpuModel_Page(const GpuModelPose *pose, const GpuModelPolygon *p);
int GpuModel_Blends(const GpuModelPose *pose, const GpuModelPolygon *p);
/* The GTE's division table, its entry `i` (0 to 256) as the sum has it. */
uint32_t GpuModel_Reciprocal(int i);

/* The frame's list was copied out to be drawn (libgpu.c, DrawOTag). */
void GpuModel_Frame(void);
/* Before a state is written (1): the packets the markers stand for, in the
 * packet buffers, word for word the drivers'; after (0), the markers again. */
void GpuModel_InPackets(int polygons);
/* The replay has drawn what was recorded (a mesh of a model that is gone goes too, once its last pose was among that
 * and is not held), and whether so many poses were made since that it should do so before the first is written over. */
void GpuModel_Replayed(void);
int GpuModel_Behind(void);

/* For MEMORIES_TRACE=frames (libgpu.c), since the last call. */
typedef struct GpuModelStats {
    unsigned poses, markers, taken, refused, expanded, undone;
    unsigned grounds; /* those of the poses that are slot 2's: the map, the arena, the board */
    unsigned parted, most, lost; /* lists whose own models lay in too many pieces; the most in one; entries that had lost their place */
    unsigned compared, wrong; /* MEMORIES_GPU_MODELS_CHECK=packets */
    unsigned us;              /* what the poses cost */
} GpuModelStats;
void GpuModel_Stats(GpuModelStats *out);
/* MEMORIES_GPU_MODELS_CHECK=shader (gl_models.inc). */
int GpuModel_CheckShader(void);
#endif
#endif
