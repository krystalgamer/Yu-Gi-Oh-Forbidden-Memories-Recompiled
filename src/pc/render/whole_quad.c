/* The big card's quads, whole in the picture (whole_quad.h): what DivideFT4
 * cut in this frame and the last, and where it lies in the list copied out. */
#include "whole_quad.h"
#include <string.h>

#define PACKET_WORDS (1 + WHOLE_QUAD_WORDS)
#define QUADS 32       /* a card has six or so, and a screen a card or two */
#define PIECES 2048    /* and each 64 pieces */

typedef struct {
    uint32_t link;     /* the last piece's, which the list comes to first */
    unsigned pieces;
    unsigned at;       /* its packets in `copy` */
    uint32_t quad[WHOLE_QUAD_WORDS];
    float corner[4][3];
} Quad;

/* This frame's and the last's: a list can be drawn after the next one's first quads were made. */
typedef struct {
    Quad quad[QUADS];
    unsigned count, used;
    uint32_t copy[PIECES * PACKET_WORDS];
} Frame;

int WholeQuad_Active;
static Frame frames[2];
static unsigned now;
static WholeQuadPlace places[2 * QUADS];
static unsigned place_count;
static unsigned stat_quads, stat_pieces, stat_lost;

int WholeQuad_Add(const uint32_t *first, const uint32_t *end, unsigned pieces, const uint32_t quad[WHOLE_QUAD_WORDS],
                  const float corner[4][3])
{
    Frame *f = &frames[now];
    Quad *q;
    unsigned i;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (!pieces || end != first + pieces * PACKET_WORDS) return 0;
    if (f->count == QUADS || f->used + pieces > PIECES) return 0;
    for (i = 0; i < 4; i++) {
        const uint32_t word = quad[1 + i * 2];
        const int x = (int16_t)(word & 0xffffu), y = (int16_t)(word >> 16);
        if (!i || x < x0) x0 = x;
        if (!i || x > x1) x1 = x;
        if (!i || y < y0) y0 = y;
        if (!i || y > y1) y1 = y;
    }
    if (x1 - x0 > 1023 || y1 - y0 > 511) return 0; /* as one polygon it would not be drawn at all */
    q = &f->quad[f->count++];
    q->link = (uint32_t)(uintptr_t)(end - PACKET_WORDS) & 0x00ffffffu;
    q->pieces = pieces;
    q->at = f->used;
    memcpy(q->quad, quad, sizeof(q->quad));
    memcpy(q->corner, corner, sizeof(q->corner));
    memcpy(f->copy + q->at * PACKET_WORDS, first, pieces * PACKET_WORDS * sizeof(*first));
    f->used += pieces;
    return 1;
}

/* The newest with that link: packet buffers are used again. */
static const Quad *quad_at(uint32_t link, const Frame **of)
{
    unsigned age, i;
    for (age = 0; age < 2; age++) {
        const Frame *f = &frames[(now + age) & 1];
        for (i = f->count; i-- > 0;) {
            if (f->quad[i].link == link) {
                *of = f;
                return &f->quad[i];
            }
        }
    }
    return NULL;
}

void WholeQuad_Begin(void)
{
    place_count = 0;
}

size_t WholeQuad_Node(uint32_t link, const uint32_t *packet, uint32_t *words, size_t room, size_t at)
{
    const Frame *f;
    const Quad *q;
    const uint32_t *first, *copy;
    WholeQuadPlace *place;
    size_t data;
    if (!frames[0].count && !frames[1].count) return 0;
    if (!(q = quad_at(link & 0x00ffffffu, &f))) return 0;
    data = (size_t)(1 + q->pieces) * WHOLE_QUAD_WORDS;
    if (data > 0xffffu || 1 + data > room || place_count == sizeof(places) / sizeof(places[0])) return 0;
    /* They lie in the list as they were put there, one leading to the one before it, only if all their words and tags are
     * what they were; the first's tag leads out of them, wherever it may. */
    first = packet - (q->pieces - 1) * PACKET_WORDS;
    copy = f->copy + q->at * PACKET_WORDS;
    if (first[0] >> 24 != WHOLE_QUAD_WORDS ||
        memcmp(first + 1, copy + 1, (q->pieces * PACKET_WORDS - 1) * sizeof(*first)) != 0) {
        stat_lost++;
        return 0;
    }
    words[0] = WHOLE_QUAD_MARK | (uint32_t)data;
    memcpy(words + 1, q->quad, sizeof(q->quad));
    place = &places[place_count++];
    place->at = at;
    place->end = at + 1 + data;
    place->corner = q->corner;
    stat_quads++;
    stat_pieces += q->pieces;
    return 1 + WHOLE_QUAD_WORDS;
}

const WholeQuadPlace *WholeQuad_At(unsigned index)
{
    return index < place_count ? &places[index] : NULL;
}

void WholeQuad_NextFrame(void)
{
    now ^= 1;
    frames[now].count = frames[now].used = 0;
}

void WholeQuad_Stats(unsigned *quads, unsigned *pieces, unsigned *lost)
{
    *quads = stat_quads;
    *pieces = stat_pieces;
    *lost = stat_lost;
    stat_quads = stat_pieces = stat_lost = 0;
}
