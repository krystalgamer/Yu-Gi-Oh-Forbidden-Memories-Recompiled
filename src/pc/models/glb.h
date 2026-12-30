#ifndef MEMORIES_PC_MODELS_GLB_H
#define MEMORIES_PC_MODELS_GLB_H
/* A mod's own model or scene, from a glTF 2.0 binary file (.glb) as Blender exports one, for the GPU to draw
 * (pc/render/gpu_scene.h, notes/gpu-scenes.md).
 *
 * The files come from strangers. Glb_Read is the only thing that looks into one: it checks every number before it is used and
 * every limit before memory is asked for, and what it gives has no offset or index that leads out of it.
 *
 * Taken: triangle meshes with the nodes' places baked in, positions, normals, texture coordinates, vertex colours, and of a
 * material its base colour and texture, alpha mode, double-sidedness and "unlit". Refused by name: what the file says it cannot
 * be read without (extensionsRequired: Draco and the like), sparse accessors, data outside the file, images that are not PNG.
 * The rest is left out, and named in `left_out`.
 *
 * Glb_ReadMoving takes its skeleton and its clips as well (GlbMotion), for a monster (skins.h). */
#include <stddef.h>
#include <stdint.h>

#define GLB_UNITS 100               /* of the game's field to a metre of the file */
/* The limits are against a broken or a hostile file, and above what a game's model has: what a machine can draw is for the one who
 * made it to judge. Every sum of them stays below 2^31, and a count of bytes below 2^32 in a 32-bit game. */
#define GLB_FILE_MOST (256u << 20)
#define GLB_TRIANGLES_MOST 4000000  /* the nodes applied: a mesh that ten nodes show counts ten times */
#define GLB_VERTICES_MOST 8000000
#define GLB_BONES_MOST 1024         /* joints, and objects that a clip moves */
#define GLB_CLIPS_MOST 256
#define GLB_KEYS_MOST (32u << 20)   /* numbers in all its clips */
#define GLB_PIECES_MOST 16384       /* primitives, likewise, those that are left out among them */
#define GLB_MATERIALS_MOST 256
#define GLB_IMAGES_MOST 64          /* that are used */
#define GLB_IMAGE_SIDE 2048         /* a larger one, up to twice that, is halved */
#define GLB_PIXELS_MOST (64u << 20) /* of all its images, 4 bytes each */

typedef struct GlbLook {
    int8_t normal[4]; /* of 127 */
    float uv[2];
    uint8_t color[4]; /* as the screen has it, not the file's linear light */
} GlbLook;
enum { GLB_OPAQUE, GLB_MASK, GLB_BLEND };
enum { GLB_REPEAT, GLB_MIRROR, GLB_CLAMP };
typedef struct GlbMaterial {
    float color[4]; /* likewise, and the alpha */
    float cutoff;   /* GLB_MASK: a pixel with less alpha is not there */
    int image;      /* -1 none */
    int alpha, two_sided, unlit;
    int wrap[2], nearest;
} GlbMaterial;
/* A stretch of the indices with one material: all of an opaque one's, or one primitive of a blending one's. The blending ones
 * come last. */
typedef struct GlbPart {
    int first, count, material;
    float centre[3];
} GlbPart;
typedef struct GlbImage {
    int w, h;
    uint8_t *rgba; /* rows from the top, as v grows */
} GlbImage;
/* What moves. A node's place is by its parent's, which comes before it (-1 none). */
typedef struct GlbTurn {
    float move[3], turn[4], size[3];
} GlbTurn;
typedef struct GlbNode {
    int parent;
    GlbTurn rest;   /* where the file has it... */
    int fixed;      /* ...or by this, which no clip moves */
    float matrix[3][4];
} GlbNode;
typedef struct GlbBone {
    int node;       /* -1: what nothing moves */
    float bind[3][4]; /* a corner's own place to the bone's */
} GlbBone;
enum { GLB_MOVE, GLB_TURN, GLB_SIZE };
enum { GLB_STEP, GLB_LINE, GLB_CURVE };
typedef struct GlbTrack {
    int node, what, how, count;
    size_t times, values; /* in `numbers`; a curve has three values a key: in, itself, out */
} GlbTrack;
#define GLB_NAME 64
typedef struct GlbClip {
    char name[GLB_NAME]; /* UTF-8 */
    float from, length; /* seconds */
    int first, count;   /* its tracks */
} GlbClip;
typedef struct GlbMotion {
    int node_count, bone_count, track_count, clip_count;
    GlbNode *nodes;
    GlbBone *bones;
    GlbTrack *tracks;
    GlbClip *clips;
    float *numbers;
    size_t number_count;
} GlbMotion;
typedef struct GlbHold { /* which bones have a corner, and how much of it: 255 in all */
    uint16_t bone[4];
    uint8_t share[4];
} GlbHold;
typedef struct GlbScene {
    int vertex_count, index_count, part_count, material_count, image_count;
    float (*places)[3]; /* in the game's units and turned its way: y down, the file's front towards the player. With `motion` they are
                         * the mesh's own, and its bones have them there */
    GlbLook *looks;
    uint32_t *indices;  /* a triangle's front goes round counterclockwise for who looks at it */
    GlbPart *parts;
    GlbMaterial *materials;
    GlbImage *images;
    float low[3], high[3];
    GlbMotion *motion;  /* Glb_ReadMoving's; NULL */
    GlbHold *holds;     /* a corner's bones, with it */
    size_t bytes;       /* the memory it takes */
    char left_out[320]; /* what of the file is not shown, "" nothing */
} GlbScene;

/* NULL, and in `why` what is wrong, when it cannot be shown. */
GlbScene *Glb_Read(const void *bytes, size_t size, char *why, size_t why_size);
GlbScene *Glb_ReadMoving(const void *bytes, size_t size, char *why, size_t why_size);
/* Of a file of `all` bytes, from its first 20: how many bytes its head takes, all but the corners, clips and images; 0: it is
 * none. And from those bytes how many triangles it shows, 0 and why when it cannot be; and in `memory`, if not NULL, about what
 * it will take (GlbScene.bytes, without its clips): for its images' sizes `look` reads `size` bytes at `at` of the file, or says 0. */
typedef int (*GlbLookIn)(void *file, size_t at, uint8_t *out, size_t size);
size_t Glb_Head(const void *bytes, size_t all);
int Glb_Count(const void *head, size_t size, size_t all, GlbLookIn look, void *file, size_t *memory, char *why, size_t why_size);
void Glb_Free(GlbScene *scene);

/* Where every node is in clip `clip` (-1: as the file has them) at `seconds` from its start, which goes no further than its end. */
void Glb_Pose(const GlbScene *scene, int clip, float seconds, GlbTurn *out);
/* `to` some of the way from `from`: 0 is `from`. */
void Glb_Between(const GlbScene *scene, const GlbTurn *from, GlbTurn *to, float share);
/* The bones' matrices, to the game's units. 0 without the memory for it. */
int Glb_Bones(const GlbScene *scene, const GlbTurn *nodes, float (*out)[3][4]);
/* What the corners reach with these bones. 0: nowhere sound. */
int Glb_Reach(const GlbScene *scene, const float (*bones)[3][4], float low[3], float high[3]);

#endif
