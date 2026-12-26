/* bank_marks.h against the fragment shader (gl_picture.c): random primitives
 * sample a bank that is written between flushes. The words each reads are
 * found by doing what the shader does (main, texture_xbr and texel_word,
 * written out again below), texel by texel; after every flush the texture,
 * kept as the marks say, must hold the bank's word at each of them. */
#include "pc/render/bank_marks.h"
#include <stdio.h>
#include <stdlib.h>

#define WORDS (SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT)
static uint16_t bank[WORDS], copy[WORDS], texture[WORDS];
static uint64_t seed = 0x9e3779b97f4a7c15ull;
static int stale;
static unsigned long long reads;

static int below(int n)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (int)((seed >> 20) % (unsigned)n);
}

/* --- the shader --- */
static int filter_reads, antialiased; /* TEXTURE_XBR and its reach */

static unsigned word_at(int x, int y)
{
    int at = (y & 511) * SOFT_GPU_WIDTH + (x & 1023);
    reads++;
    if (texture[at] != bank[at]) stale++;
    return bank[at];
}

static void texel_word(const BankSample *s, int u, int v)
{
    int y;
    unsigned w;
    u = ((u & ~(s->window[0] * 8)) | ((s->window[2] & s->window[0]) * 8)) & 255;
    v = ((v & ~(s->window[1] * 8)) | ((s->window[3] & s->window[1]) * 8)) & 255;
    y = s->page_y + v;
    if (s->depth == 0) {
        w = word_at(s->page_x + u / 4, y);
        word_at(s->clut_x + (int)((w >> ((u & 3) * 4)) & 15), s->clut_y);
    } else if (s->depth == 1) {
        w = word_at(s->page_x + u / 2, y);
        word_at(s->clut_x + (int)((w >> ((u & 1) * 8)) & 255), s->clut_y);
    } else {
        word_at(s->page_x + u, y);
    }
}

static int clamped(int a, int lo, int hi) { return a < lo ? lo : a > hi ? hi : a; }

static void shade(const BankSample *s)
{
    int u, v;
    if (s->palette_only) { /* any index the atlas holds */
        for (u = 0; u < 256; u++) word_at(s->clut_x + u, s->clut_y);
        return;
    }
    if (!filter_reads) { /* main: the texel clamped to the bounds */
        for (v = s->first_v; v <= s->last_v; v++) {
            for (u = s->first_u; u <= s->last_u; u++) texel_word(s, u & 255, v & 255);
        }
        return;
    }
    for (v = 0; v < 24; v++) { /* pixels, some past the bounds, and what texture_xbr fetches at each */
        int past = antialiased ? 40 : 1, dx, dy;
        int eu = s->first_u - (antialiased ? past : 0) + below(s->last_u - s->first_u + 1 + past * (antialiased + 1));
        int ev = s->first_v - (antialiased ? past : 0) + below(s->last_v - s->first_v + 1 + past * (antialiased + 1));
        for (dy = -2; dy <= 2; dy++) {
            for (dx = -2; dx <= 2; dx++) {
                texel_word(s, clamped(eu + dx, eu < s->first_u ? eu : s->first_u, eu > s->last_u ? eu : s->last_u),
                           clamped(ev + dy, ev < s->first_v ? ev : s->first_v, ev > s->last_v ? ev : s->last_v));
            }
        }
    }
}

/* --- primitives, as gl_picture.c can hand them over --- */
static BankSample primitive(void)
{
    BankSample s;
    int i;
    memset(&s, 0, sizeof(s));
    s.page_x = below(16) * 64;
    s.page_y = below(2) * 256;
    s.clut_x = below(64) * 16;
    s.clut_y = below(512);
    s.depth = below(3);
    s.first_u = below(256);
    s.first_v = below(256);
    s.last_u = s.first_u + below(below(8) ? 64 : 400);  /* a rectangle's go on past 255 */
    s.last_v = s.first_v + below(below(8) ? 64 : 400);
    if (!below(3)) {
        for (i = 0; i < 4; i++) s.window[i] = below(32);
        if (below(2)) s.window[below(2)] = 0;
    }
    s.palette_only = !below(8);
    s.whole_page = filter_reads;
    return s;
}

/* A primitive alone marks no more than the words it can read, to the 64: no
 * window (which is marked from its first texel to its last). */
static int tight(void)
{
    static uint8_t can[SOFT_GPU_HEIGHT][16];
    BankMarks marks;
    BankSample s = primitive();
    int u, v, c;
    memset(s.window, 0, sizeof(s.window));
    memset(&marks, 0, sizeof(marks));
    memset(can, 0, sizeof(can));
    BankMarks_Add(&marks, &s);
    if (!s.palette_only) {
        for (v = s.first_v; v <= s.last_v; v++) {
            for (u = s.first_u; u <= s.last_u; u++) {
                int per = s.depth == 0 ? 4 : s.depth == 1 ? 2 : 1;
                can[(s.page_y + (v & 255)) & 511][((s.page_x + (u & 255) / per) & 1023) / 64] = 1;
            }
        }
    }
    for (u = 0; u < (s.palette_only || s.depth == 1 ? 256 : s.depth == 0 ? 16 : 0); u++) {
        can[s.clut_y][((s.clut_x + u) & 1023) / 64] = 1;
    }
    /* Bounds that cross 256 are marked as the whole axis. */
    if (s.last_u - s.first_u > 255 || (s.first_u & 255) > (s.last_u & 255) || s.last_v - s.first_v > 255 ||
        (s.first_v & 255) > (s.last_v & 255)) return 1;
    for (v = 0; v < SOFT_GPU_HEIGHT; v++) {
        for (c = 0; c < 16; c++) {
            if ((marks.rows[v] >> c & 1) != can[v][c]) {
                fprintf(stderr, "bank_marks: row %d column %d: marked %d, can be read %d\n", v, c,
                        marks.rows[v] >> c & 1, can[v][c]);
                return 0;
            }
        }
    }
    return 1;
}

int main(void)
{
    static BankMarks marks;
    BankSample drawn[12];
    size_t compared = 0;
    int flush, i, n, uploads = 0;
    for (i = 0; i < WORDS; i++) texture[i] = copy[i] = bank[i] = (uint16_t)below(65536);
    for (i = 0; i < 20000; i++) {
        if (!tight()) return 1;
    }
    for (flush = 0; flush < 1500; flush++) {
        int box[4], y;
        filter_reads = flush % 4 == 3;
        antialiased = below(2);
        /* A mod's writes: a rectangle of a texture, a palette, single words. */
        for (n = below(4); n--;) {
            int w = below(3) ? 1 + below(256) : 1, h = below(3) ? 1 + below(200) : 1;
            int x = below(SOFT_GPU_WIDTH - w + 1), top = below(SOFT_GPU_HEIGHT - h + 1), at;
            for (y = top; y < top + h; y++) {
                for (at = x; at < x + w; at++) bank[y * SOFT_GPU_WIDTH + at] = (uint16_t)below(65536);
            }
        }
        memset(&marks, 0, sizeof(marks));
        n = 1 + below(12);
        for (i = 0; i < n; i++) {
            drawn[i] = primitive();
            BankMarks_Add(&marks, &drawn[i]);
        }
        if (BankMarks_Sync(&marks, copy, bank, box, &compared)) {
            uploads++;
            for (y = box[1]; y < box[1] + box[3]; y++) { /* glTexSubImage3D, from the copy */
                memcpy(texture + y * SOFT_GPU_WIDTH + box[0], copy + y * SOFT_GPU_WIDTH + box[0], (size_t)box[2] * 2);
            }
        }
        for (i = 0; i < n; i++) shade(&drawn[i]);
        if (stale) {
            fprintf(stderr, "bank_marks: flush %d: %d words read from the texture are not the bank's\n", flush, stale);
            return 1;
        }
        if (memcmp(copy, texture, sizeof(copy))) {
            fprintf(stderr, "bank_marks: flush %d: the copy is not what the texture holds\n", flush);
            return 1;
        }
    }
    if (!uploads || uploads == flush) {
        fprintf(stderr, "bank_marks: %d uploads in %d flushes\n", uploads, flush);
        return 1;
    }
    printf("bank_marks: %d flushes, %llu words read, %d uploads, %.1f%% of the bank compared a flush\n", flush, reads,
           uploads, 100.0 * (double)compared / flush / sizeof(bank));
    return 0;
}
