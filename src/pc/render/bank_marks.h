#ifndef PC_RENDER_BANK_MARKS_H
#define PC_RENDER_BANK_MARKS_H
/* The words of a texture bank (soft_gpu.h) that primitives sample, for
 * gl_picture.c, which compares a bank with its copy to know what to upload:
 * a megabyte a bank, of which a monster's textures are a sixteenth or so.
 * A bit is 64 words of a row, a texture page's width at 4 bits a texel. */
#include "soft_gpu.h"
#include <stdint.h>
#include <string.h>

#define BANK_MARK_WORDS 64
typedef struct BankMarks {
    int any;
    uint16_t rows[SOFT_GPU_HEIGHT]; /* bit c: words 64 c to 64 c + 63 */
} BankMarks;

/* What of the bank a primitive reads, as the fragment shader reads it
 * (texel_word): its page, palette and depth; the first and last u, v of its
 * texels, which the shader clamps to and then wraps at 256; its texture
 * window (mask x, y, offset x, y, in eights of texels). */
typedef struct BankSample {
    int page_x, page_y, clut_x, clut_y, depth;
    int first_u, first_v, last_u, last_v;
    int window[4];
    int palette_only; /* HD text: its indices come from an atlas, any of 256 */
    int whole_page;   /* a filter reads neighbours: any texel of the page */
} BankSample;

/* The texels lo to hi of one axis after the wrap and the window. The
 * window's result has the offset's bits and at most those the mask leaves,
 * so it lies between the two. */
static inline void BankMarks_Span(int *lo, int *hi, int whole, int mask, int offset)
{
    if (whole || *hi - *lo > 255 || (*lo & 255) > (*hi & 255)) {
        *lo = 0;
        *hi = 255;
    }
    *lo &= 255;
    *hi &= 255;
    if (mask) {
        *lo = (offset & mask) * 8;
        *hi = (255 & ~(mask * 8)) | *lo;
    }
}

/* The bits of words x to x + n - 1 of a row (n at most 256), which go on
 * from its start past its end. */
static inline uint16_t BankMarks_Bits(int x, int n)
{
    uint16_t bits = 0;
    int c;
    for (c = x / BANK_MARK_WORDS; c <= (x + n - 1) / BANK_MARK_WORDS; c++) bits |= (uint16_t)(1u << (c & 15));
    return bits;
}

static inline void BankMarks_Add(BankMarks *marks, const BankSample *s)
{
    marks->any = 1;
    if (!s->palette_only) {
        int u0 = s->first_u, u1 = s->last_u, v0 = s->first_v, v1 = s->last_v, v;
        int per = s->depth == 0 ? 4 : s->depth == 1 ? 2 : 1;
        uint16_t bits;
        BankMarks_Span(&u0, &u1, s->whole_page, s->window[0], s->window[2]);
        BankMarks_Span(&v0, &v1, s->whole_page, s->window[1], s->window[3]);
        bits = BankMarks_Bits(s->page_x + u0 / per, u1 / per - u0 / per + 1);
        for (v = v0; v <= v1; v++) marks->rows[(s->page_y + v) & (SOFT_GPU_HEIGHT - 1)] |= bits;
    }
    if (s->palette_only || s->depth < 2) {
        marks->rows[s->clut_y & (SOFT_GPU_HEIGHT - 1)] |=
            BankMarks_Bits(s->clut_x, s->palette_only || s->depth == 1 ? 256 : 16);
    }
}

/* The marked words of the copy made the bank's. 1 when any differed, with the
 * box around those that did (x, y, w, h), all of which the copy took from the
 * bank. `compared` counts the bytes looked at. */
static inline int BankMarks_Sync(const BankMarks *marks, uint16_t *copy, const uint16_t *pixels, int box[4],
                                 size_t *compared)
{
    int x0 = SOFT_GPU_WIDTH, x1 = 0, y0 = SOFT_GPU_HEIGHT, y1 = 0, y, c, to;
    for (y = 0; y < SOFT_GPU_HEIGHT; y++) {
        unsigned bits = marks->rows[y];
        for (c = 0; bits >> c; c = to) {
            size_t at, bytes;
            to = c + 1;
            if (!(bits >> c & 1)) continue;
            while (bits >> to & 1) to++;
            at = (size_t)y * SOFT_GPU_WIDTH + (size_t)c * BANK_MARK_WORDS;
            bytes = (size_t)(to - c) * BANK_MARK_WORDS * sizeof(uint16_t);
            *compared += bytes;
            if (!memcmp(copy + at, pixels + at, bytes)) continue;
            if (c * BANK_MARK_WORDS < x0) x0 = c * BANK_MARK_WORDS;
            if (to * BANK_MARK_WORDS > x1) x1 = to * BANK_MARK_WORDS;
            if (y < y0) y0 = y;
            y1 = y + 1;
        }
    }
    if (y1 <= y0) return 0;
    box[0] = x0;
    box[1] = y0;
    box[2] = x1 - x0;
    box[3] = y1 - y0;
    for (y = y0; y < y1; y++) {
        size_t at = (size_t)y * SOFT_GPU_WIDTH + (size_t)x0;
        memcpy(copy + at, pixels + at, (size_t)(x1 - x0) * sizeof(uint16_t));
    }
    return 1;
}
#endif
