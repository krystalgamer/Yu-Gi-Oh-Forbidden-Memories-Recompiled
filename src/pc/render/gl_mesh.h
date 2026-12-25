#ifndef MEMORIES_PC_GL_MESH_H
#define MEMORIES_PC_GL_MESH_H
/* Meshes in the ordering table. The port draws a card (or anything else of
 * its own) as float triangles with a full-colour texture, not as the console's
 * primitives, and they have to land at an ordering-table depth between the
 * game's own packets (the board under them, the HUD over them). So a mesh
 * is a GP0 packet in the table like any other: a marker word and its data,
 * which the collector copies into the frame's words in order (GsSortMesh,
 * libgs.c), the software GPU skips (soft_gpu.c, SoftGpu_MeshWords), and the
 * OpenGL replay draws where it finds it (gl_picture.c, gl_mesh.inc). At 1x
 * nothing is drawn: a mesh needs the OpenGL picture.
 *
 * The marker word is command 0 (a NOP to the console), 0xD1, and the number
 * of words that follow. Those are: the image's handle, the vertex count (a
 * triangle list), flags, and per vertex six words: x and y in the drawing
 * area's coordinates before the offset (floats, as a game packet's would
 * be), the depth in game units (float, > 0: perspective-correct), u and v in
 * 0..1 (floats), and the colour that tints the texel (0xAABBGGRR, 255 each
 * leaves it as it is). */
#include <stddef.h>
#include <stdint.h>

#define GL_MESH_MARK 0x00D10000u
#define GL_MESH_HEADER_WORDS 3
#define GL_MESH_VERTEX_WORDS 6
/* A packet holds 255 words at most: the marker's data. */
#define GL_MESH_MAX_VERTICES ((255 - 1 - GL_MESH_HEADER_WORDS) / GL_MESH_VERTEX_WORDS)

/* Mesh flags: add the colour to what is under it instead of covering it; sample the image as pixel art (each
 * texel stays a crisp block at a magnified size and is blended only across a pixel of its edge). */
#define GL_MESH_ADD 1u
#define GL_MESH_SHARP 2u
/* The tint is the console's: 0x80 leaves a texel as it is and up to 0xFF doubles it (a lit polygon's colour). */
#define GL_MESH_PS1 4u
/* The image is bent about its own middle (u, v = 0.5, 0.5), per pixel in the shader, so it is stretched without being cut in pieces: every
 * pixel is turned about the middle by `twist` radians at the middle, falling smoothly to nothing at `radius` (in the image's 0..1 units) from
 * it. For a mesh that is one quad with the middle of the image at the middle of the vortex. The two numbers ride in the flags
 * (GlMesh_SwirlFlags): bits 8-23 the twist in 1/2048 radian (signed), bits 24-31 the radius in 1/255. */
#define GL_MESH_SWIRL 8u
/* The image burns away to sand, per pixel in the shader: a fine grid of grains catches fire from the bottom up, glows and goes. `progress` 0..1 is
 * how far it has burnt, `seed` 0..1 a number for this one (GlMesh_DissolveFlags: bits 8-23 the progress in 1/2048, bits 24-31 the seed in 1/255). */
#define GL_MESH_DISSOLVE 16u
static inline unsigned GlMesh_DissolveFlags(float progress, float seed)
{
    int p = (int)(progress * 2048.0f), s = (int)(seed * 255.0f + 0.5f);
    if (p < 0) p = 0;
    if (p > 2048) p = 2048;
    if (s < 0) s = 0;
    if (s > 255) s = 255;
    return GL_MESH_DISSOLVE | ((unsigned)p & 0xFFFFu) << 8 | (unsigned)s << 24;
}
static inline unsigned GlMesh_SwirlFlags(float twist, float radius)
{
    int t = (int)(twist * 2048.0f), r = (int)(radius * 255.0f + 0.5f);
    if (t < -32768) t = -32768;
    if (t > 32767) t = 32767;
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    return GL_MESH_SWIRL | ((unsigned)t & 0xFFFFu) << 8 | (unsigned)r << 24;
}

/* Words that follow a marker word `word` (0 if it is not one). */
static inline size_t GlMesh_DataWords(uint32_t word)
{
    return (word >> 16) == (GL_MESH_MARK >> 16) ? (size_t)(word & 0xffffu) : 0;
}

typedef struct {
    float x, y, depth, u, v;
    uint32_t color; /* 0xAABBGGRR */
} GlMeshVertex;

/* Full-colour images a mesh is textured from. The handle is what a packet
 * carries; the pixels are copied (straight alpha, 0xAARRGGBB, row 0 the top)
 * and go to the GPU when a replay first needs them, with their mipmaps.
 * Handles are 1 and up; 0 means none. */
unsigned GlMesh_ImageNew(void);
int GlMesh_ImageSet(unsigned image, const uint32_t *argb, int width, int height);
void GlMesh_ImageFree(unsigned image);

/* The image's data (NULL if it holds none) for the replay; `generation` changes
 * whenever its pixels do. */
const uint8_t *GlMesh_ImagePixels(unsigned image, int *width, int *height, unsigned *generation);
/* One past the highest handle handed out: how far the replay looks for freed images whose textures are to go. */
unsigned GlMesh_ImageCount(void);
#endif
