#ifndef MEMORIES_PC_WHOLE_QUAD_H
#define MEMORIES_PC_WHOLE_QUAD_H
/* The big card's quads, whole in the picture (notes/pc-build.md, "The big
 * card's quads whole").
 *
 * The console draws textures without perspective, so the game has each quad of
 * the big card cut in 64 (DivideFT4, libgte.c): some 385 polygons for a card.
 * The OpenGL picture has perspective and draws the one quad. The pieces are
 * made as ever, in the game's packets and its table: nothing of this is in the
 * game's memory. DivideFT4 says here what it cut. As DrawOTag copies the list
 * out, a marker comes before the pieces, with how many words follow, and the
 * quad itself; the pieces follow it.
 *
 * - The OpenGL picture (gl_picture.c) draws the quad and passes over the
 *   pieces.
 * - The software GPU (soft_gpu.c) holds it all as one primitive and, only if
 *   something reads VRAM, rasters the pieces.
 *
 * The marker is gl_mesh.h's idea (pull request #636, by Syzzle07), but it is
 * only ever in DrawOTag's copy. */
#include <stddef.h>
#include <stdint.h>

/* Command 0, a NOP to the console, 0xD4, and the number of words that follow. */
#define WHOLE_QUAD_MARK 0x00D40000u
#define WHOLE_QUAD_WORDS 9 /* a POLY_FT4's, the quad's and each piece's */
static inline size_t WholeQuad_DataWords(uint32_t word)
{
    return (word >> 16) == (WHOLE_QUAD_MARK >> 16) ? (size_t)(word & 0xffffu) : 0;
}

#ifndef MEMORIES_MOD
/* Whether quads are taken: the OpenGL picture draws at 2x and up (DrawOTag, for the frame that follows). */
extern int WholeQuad_Active;
/* The pieces from `first` to `end`, packets one after the other that were each put before the last in one table entry, are
 * the quad `quad` (a POLY_FT4's words) whose corners are at `corner`: x, y and depth. 0 when they are not to be drawn as
 * one: some were left out, or it is larger than the console draws a polygon. */
int WholeQuad_Add(const uint32_t *first, const uint32_t *end, unsigned pieces, const uint32_t quad[WHOLE_QUAD_WORDS],
                  const float corner[4][3]);
/* A list is about to be copied out; and, for each of its links (Memories_GpuWhole): the link at `link`, whose packet is `packet`. If a quad's pieces begin
 * there and are what they were, its marker and the quad into `words` (`room` of them), whose place in the frame is `at`;
 * how many words that is. */
void WholeQuad_Begin(void);
size_t WholeQuad_Node(uint32_t link, const uint32_t *packet, uint32_t *words, size_t room, size_t at);
/* The markers of the list just copied, in its order. NULL past the last. */
typedef struct WholeQuadPlace {
    size_t at, end;             /* the marker's word, and the first after its pieces */
    const float (*corner)[3];
} WholeQuadPlace;
const WholeQuadPlace *WholeQuad_At(unsigned index);
/* The list was drawn: what was added before the one before it is forgotten. */
void WholeQuad_NextFrame(void);
/* For MEMORIES_TRACE=frames, since the last call: quads drawn whole, their pieces, and quads whose pieces were not found. */
void WholeQuad_Stats(unsigned *quads, unsigned *pieces, unsigned *lost);
#endif
#endif
