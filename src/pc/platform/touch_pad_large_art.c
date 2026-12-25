/* The Game style's buttons drawn large (touch_pad_art.h): the designs of the
 * disc's 16 x 16 pictures as shapes, in their colors, for a picture drawn
 * above the console's resolution. Places are in the disc picture's pixels
 * ("texels"), so each shape is where the pixels are. */
#include "touch_pad_large_art.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The pictures' own colors. */
enum {
    BROWN = 0x633910, GREEN = 0x005A29, LEAF = 0x316B31, RED = 0x840000, BLUE = 0x3942A5, PLUM = 0x84184A,
    PLUM_DARK = 0x521842, NAVY = 0x182952, BLACK = 0x080808, GREY = 0x636363, GREY_DARK = 0x4A4A4A, WHITE = 0xBDBDBD,
    LETTER = 0xEFEFEF
};

enum { SAMPLES = 4 };

static struct {
    uint32_t *pixels;
    int width, height;
    float scale; /* pixels a texel */
} to;

/* `color` over `share` (0 to 1) of a pixel; straight alpha. */
static void put(int x, int y, uint32_t color, float share)
{
    uint32_t *at = &to.pixels[y * to.width + x], out;
    float under, all;
    int shift;
    if (share <= 0.0f) return;
    if (share >= 1.0f) {
        *at = 0xFF000000u | color;
        return;
    }
    under = (*at >> 24) / 255.0f * (1.0f - share);
    all = share + under;
    out = (uint32_t)(all * 255.0f + 0.5f) << 24;
    for (shift = 0; shift < 24; shift += 8)
        out |= (uint32_t)(((color >> shift & 255) * share + (*at >> shift & 255) * under) / all + 0.5f) << shift;
    *at = out;
}

/* The pixels that x0, y0 to x1, y1 (texels) touch. */
typedef struct { int left, top, right, bottom; } Pixels;

static Pixels pixels_of(float x0, float y0, float x1, float y1)
{
    Pixels at = {(int)floorf(x0 * to.scale), (int)floorf(y0 * to.scale), (int)ceilf(x1 * to.scale),
                 (int)ceilf(y1 * to.scale)};
    if (at.left < 0) at.left = 0;
    if (at.top < 0) at.top = 0;
    if (at.right > to.width) at.right = to.width;
    if (at.bottom > to.height) at.bottom = to.height;
    return at;
}

static int in_polygon(const float *xy, int n, float x, float y)
{
    int i, j, in = 0;
    for (i = 0, j = n - 1; i < n; j = i++) {
        const float *a = xy + 2 * i, *b = xy + 2 * j;
        if ((a[1] > y) != (b[1] > y) && x < (b[0] - a[0]) * (y - a[1]) / (b[1] - a[1]) + a[0]) in = !in;
    }
    return in;
}

/* A polygon's n points, in order. Its edges are sampled SAMPLES each way a
 * pixel; a pixel whose corners are all in or all out is taken whole (every
 * part of these shapes is wider than a pixel). */
static void polygon(const float *xy, int n, uint32_t color)
{
    float x0 = xy[0], y0 = xy[1], x1 = xy[0], y1 = xy[1];
    Pixels at;
    int i, x, y, s;
    for (i = 1; i < n; i++) {
        x0 = fminf(x0, xy[2 * i]);
        x1 = fmaxf(x1, xy[2 * i]);
        y0 = fminf(y0, xy[2 * i + 1]);
        y1 = fmaxf(y1, xy[2 * i + 1]);
    }
    at = pixels_of(x0, y0, x1, y1);
    for (y = at.top; y < at.bottom; y++) {
        for (x = at.left; x < at.right; x++) {
            int hits = 0;
            for (s = 0; s < 4; s++)
                hits += in_polygon(xy, n, (x + (s & 1 ? 0.999f : 0.001f)) / to.scale,
                                   (y + (s & 2 ? 0.999f : 0.001f)) / to.scale);
            if (hits == 0 || hits == 4) {
                put(x, y, color, hits ? 1.0f : 0.0f);
                continue;
            }
            for (s = 0, hits = 0; s < SAMPLES * SAMPLES; s++)
                hits += in_polygon(xy, n, (x + (s % SAMPLES + 0.5f) / SAMPLES) / to.scale,
                                   (y + (s / SAMPLES + 0.5f) / SAMPLES) / to.scale);
            put(x, y, color, (float)hits / (SAMPLES * SAMPLES));
        }
    }
}

static void box(float x0, float y0, float x1, float y1, uint32_t color)
{
    const float xy[8] = {x0, y0, x1, y0, x1, y1, x0, y1};
    polygon(xy, 4, color);
}

enum { LINE_POINTS = 12 };
typedef struct { int n; float xy[2 * LINE_POINTS]; } Line;

/* How far x, y is from a line through points (no two in a row the same); with `square` its two ends go
 * on half its width, square, and its turns are round all the same. */
static float off_line(const Line *points, float x, float y, float half, int square)
{
    float nearest = 1000.0f;
    int i;
    for (i = 0; i + 1 < points->n; i++) {
        const float *a = points->xy + 2 * i, *b = a + 2;
        float dx = b[0] - a[0], dy = b[1] - a[1], length = sqrtf(dx * dx + dy * dy);
        float along = ((x - a[0]) * dx + (y - a[1]) * dy) / length, off = fabsf((x - a[0]) * dy - (y - a[1]) * dx) / length;
        float past = along < 0.0f ? -along : along > length ? along - length : 0.0f;
        int end = square && past > 0.0f && (along < 0.0f ? i == 0 : i == points->n - 2);
        float away = end ? fmaxf(off, past) : past > 0.0f ? sqrtf(off * off + past * past) : off;
        if (away < nearest) nearest = away;
        if (nearest <= half - 1.0f / to.scale) break; /* well inside */
    }
    return nearest;
}

/* A line `width` wide, moved by dx, dy. */
static void line(const Line *points, float dx, float dy, float width, int square, uint32_t color)
{
    float x0 = points->xy[0], y0 = points->xy[1], x1 = x0, y1 = y0, half = width / 2;
    Pixels at;
    int i, x, y;
    for (i = 1; i < points->n; i++) {
        x0 = fminf(x0, points->xy[2 * i]);
        x1 = fmaxf(x1, points->xy[2 * i]);
        y0 = fminf(y0, points->xy[2 * i + 1]);
        y1 = fmaxf(y1, points->xy[2 * i + 1]);
    }
    at = pixels_of(x0 + dx - half - 0.2f, y0 + dy - half - 0.2f, x1 + dx + half + 0.2f, y1 + dy + half + 0.2f);
    for (y = at.top; y < at.bottom; y++) {
        for (x = at.left; x < at.right; x++) {
            float away = off_line(points, (x + 0.5f) / to.scale - dx, (y + 0.5f) / to.scale - dy, half, square);
            float share = (half - away) * to.scale + 0.5f;
            put(x, y, color, share < 0.0f ? 0.0f : share > 1.0f ? 1.0f : share);
        }
    }
}

/* The boxed arrow, pointing up, turned a quarter round `turns` times. */
static void arrow(int turns)
{
    static const float edge[] = {7.3f, 2, 8.7f, 2, 13, 6.3f, 13, 8, 10, 8, 10, 13, 6, 13, 6, 8, 3, 8, 3, 6.3f};
    static const float inner[] = {8, 2.7f, 12.3f, 7, 9, 7, 9, 12, 7, 12, 7, 7, 3.7f, 7};
    const float *from[2] = {edge, inner};
    const int points[2] = {10, 7};
    float xy[20];
    int i, k, turn;
    box(1, 1, 15, 15, BROWN);
    box(2, 2, 14, 14, GREEN);
    for (k = 0; k < 2; k++) {
        memcpy(xy, from[k], (size_t)points[k] * 2 * sizeof(float));
        for (turn = 0; turn < turns; turn++) {
            for (i = 0; i < points[k]; i++) {
                float x = xy[2 * i];
                xy[2 * i] = 16 - xy[2 * i + 1];
                xy[2 * i + 1] = x;
            }
        }
        polygon(xy, points[k], k ? RED : LEAF);
    }
}

/* The grey dome the four signs are on: a black rim, a bevel lit from the
 * upper left and a flat face. */
static void dome(void)
{
    int x, y;
    for (y = 0; y < to.height; y++) {
        for (x = 0; x < to.width; x++) {
            float dx = (x + 0.5f) / to.scale - 8, dy = (y + 0.5f) / to.scale - 8, d = sqrtf(dx * dx + dy * dy);
            float out = (8 - d) * to.scale + 0.5f, in = (7 - d) * to.scale + 0.5f, light, bevel, grey;
            if (out <= 0) continue;
            put(x, y, BLACK, out > 1 ? 1 : out);
            if (in <= 0) continue;
            light = d > 0 ? -(dx + dy) / (d * 1.4142f) : 0; /* 1 towards the light, -1 away */
            bevel = (d - 5.2f) / 1.3f;
            bevel = bevel < 0 ? 0 : bevel > 1 ? 1 : bevel * bevel * (3 - 2 * bevel);
            grey = 0x63 + bevel * (light > 0.55f ? (light - 0.55f) * 170 : (light - 0.55f) * 28);
            put(x, y, (uint32_t)grey * 0x010101u, in > 1 ? 1 : in);
        }
    }
}

static const Line cross[2] = {{2, {4.6f, 4.6f, 11.4f, 11.4f}}, {2, {11.4f, 4.6f, 4.6f, 11.4f}}};
static const Line triangle = {4, {8, 3.7f, 12.3f, 11.5f, 3.7f, 11.5f, 8, 3.7f}};
static const Line square = {5, {4.6f, 4.9f, 11.4f, 4.9f, 11.4f, 11.5f, 4.6f, 11.5f, 4.6f, 4.9f}};

/* A ring round the middle, its sides `inner` and `outer` from it. */
static void ring(float inner, float outer, uint32_t color)
{
    int x, y;
    for (y = 0; y < to.height; y++) {
        for (x = 0; x < to.width; x++) {
            float dx = (x + 0.5f) / to.scale - 8, dy = (y + 0.5f) / to.scale - 8, d = sqrtf(dx * dx + dy * dy);
            float share = fminf(outer - d, d - inner) * to.scale + 0.5f;
            put(x, y, color, share < 0.0f ? 0.0f : share > 1.0f ? 1.0f : share);
        }
    }
}

/* The tabs: L's roof points up over the words, R's down under them. */
static const Line letter_l = {3, {2.5f, 1.6f, 2.5f, 6.5f, 5.4f, 6.5f}};
static const Line letter_r[2] = {
    {7, {2.5f, 6.5f, 2.5f, 1.5f, 4.5f, 1.5f, 5.4f, 2.2f, 5.4f, 3.4f, 4.5f, 4.1f, 2.5f, 4.1f}},
    {2, {4.1f, 4.1f, 5.4f, 6.5f}}};
static const Line digit_1[2] = {{3, {9.0f, 2.6f, 10.4f, 1.5f, 10.4f, 6.5f}}, {2, {9.1f, 6.5f, 11.7f, 6.5f}}};
static const Line digit_2 = {9, {8.6f, 2.7f, 8.9f, 1.9f, 9.7f, 1.5f, 10.5f, 1.5f, 11.3f, 2.0f, 11.4f, 3.0f, 10.9f, 3.9f,
                                 8.7f, 6.4f, 12.1f, 6.4f}};

static void words(int right, int two, float dy)
{
    const Line *lines[4];
    int n = 0, i;
    if (right) {
        lines[n++] = &letter_r[0];
        lines[n++] = &letter_r[1];
    } else {
        lines[n++] = &letter_l;
    }
    if (two) {
        lines[n++] = &digit_2;
    } else {
        lines[n++] = &digit_1[0];
        lines[n++] = &digit_1[1];
    }
    for (i = 0; i < n; i++) { /* the brown round the letters and their shadow */
        line(lines[i], 0, dy, 3.0f, 0, BROWN);
        line(lines[i], 1, dy, 3.0f, 0, BROWN);
    }
    for (i = 0; i < n; i++) line(lines[i], 0.9f, dy, 1.3f, 0, GREEN);
    for (i = 0; i < n; i++) line(lines[i], 0, dy, 1.3f, 0, RED);
}

static void tab(int right, int two)
{
    static const uint32_t greys[6] = {WHITE, 0x8C8C8C, GREY, GREY_DARK, 0x292929, 0x181818};
    static const uint32_t colors[6] = {BLACK, NAVY, BLUE, PLUM_DARK, PLUM, LEAF};
    /* Where each stripe starts, from the roof's point: white or black has two rows, at L's point and R's eaves. */
    static const float floors[2][7] = {{1, 3, 4, 5, 6, 7, 8}, {1, 2, 3, 4, 5, 6, 8}};
    const float roof[] = {6.5f, 0, 8.5f, 0, 15, 6.5f, 15, 9, 0, 9, 0, 6.5f};
    float xy[12];
    int i, k;
#define FROM_TOP(v) (right ? 16 - (v) : (v))
    words(right, two, right ? 0.0f : 8.0f);
    for (i = 0; i < 6; i++) {
        xy[2 * i] = roof[2 * i];
        xy[2 * i + 1] = FROM_TOP(roof[2 * i + 1]);
    }
    polygon(xy, 6, BROWN);
    for (k = 0; k < 6; k++) {
        float a = floors[right][k], b = floors[right][k + 1], wide = a - 1 < 6.5f ? a - 1 : 6.5f, wider = b - 1 < 6.5f ? b - 1 : 6.5f;
        /* The widest one's corners stay inside the brown. */
        const float stripe[8] = {7.5f - wide, FROM_TOP(a), 7.5f + wide, FROM_TOP(a), 7.5f + wider, FROM_TOP(b),
                                 7.5f - wider, FROM_TOP(b)};
        polygon(stripe, 4, (two ? colors : greys)[right ? 5 - k : k]);
    }
    if (two) box(0, FROM_TOP(right ? 1 : 0), 15, FROM_TOP(right ? 0 : 1), BROWN);
#undef FROM_TOP
}

static const Line start_word[] = {
    {9, {5.0f, 9.6f, 2.7f, 9.6f, 1.9f, 10.3f, 1.9f, 11.1f, 2.6f, 11.8f, 4.0f, 12.2f, 4.7f, 13.0f, 4.0f, 14.4f,
         1.3f, 14.4f}},
    {2, {7.1f, 9.6f, 11.0f, 9.6f}}, {2, {9.1f, 9.6f, 9.1f, 14.4f}},
    {6, {12.9f, 14.4f, 12.9f, 10.9f, 14.0f, 9.6f, 15.8f, 9.6f, 16.9f, 10.9f, 16.9f, 14.4f}},
    {2, {12.9f, 12.4f, 16.9f, 12.4f}},
    {7, {19.7f, 14.4f, 19.7f, 9.6f, 22.6f, 9.6f, 23.5f, 10.3f, 23.5f, 11.4f, 22.6f, 12.1f, 19.7f, 12.1f}},
    {2, {22.2f, 12.1f, 23.5f, 14.4f}},
    {2, {26.0f, 9.6f, 30.0f, 9.6f}}, {2, {28.0f, 9.6f, 28.0f, 14.4f}}};

static void start(void)
{
    static const Line play = {4, {12.0f, 1.0f, 20.0f, 4.2f, 12.0f, 7.5f, 12.0f, 1.0f}};
    static const Line lit = {2, {12.5f, 6.4f, 18.2f, 4.2f}};
    const float inside[6] = {12.0f, 1.2f, 19.4f, 4.2f, 12.0f, 7.2f};
    size_t i, n = sizeof(start_word) / sizeof(start_word[0]);
    line(&play, 0, 0, 2.0f, 0, BLACK);
    polygon(inside, 3, GREY_DARK);
    line(&lit, 0, 0, 0.8f, 0, WHITE);
    for (i = 0; i < n; i++) line(&start_word[i], 0, 0, 3.2f, 1, BLACK);
    for (i = 0; i < n; i++) line(&start_word[i], 0, 0, 1.4f, 1, WHITE);
}

/* SELECT, MENU and EDIT, letter by letter, each 8 x 12 as the text font's. */
static const struct { char letter; int lines; Line line[3]; } alphabet[] = {
    {'S', 1, {{12, {6.2f, 3.0f, 5.4f, 2.1f, 2.8f, 2.1f, 1.9f, 3.0f, 1.9f, 4.2f, 2.9f, 5.2f, 5.2f, 5.9f, 6.2f, 6.9f, 6.2f,
                    7.9f, 5.2f, 8.9f, 2.6f, 8.9f, 1.8f, 8.0f}}}},
    {'E', 2, {{4, {6.2f, 2.0f, 1.9f, 2.0f, 1.9f, 9.0f, 6.2f, 9.0f}}, {2, {1.9f, 5.5f, 5.8f, 5.5f}}}},
    {'L', 1, {{3, {1.9f, 2.0f, 1.9f, 9.0f, 6.2f, 9.0f}}}},
    {'C', 1, {{8, {6.1f, 3.2f, 5.0f, 2.1f, 3.0f, 2.1f, 1.8f, 3.4f, 1.8f, 7.6f, 3.0f, 8.9f, 5.0f, 8.9f, 6.1f, 7.8f}}}},
    {'T', 2, {{2, {1.8f, 2.0f, 6.2f, 2.0f}}, {2, {4.0f, 2.0f, 4.0f, 9.0f}}}},
    {'M', 1, {{5, {1.5f, 9.0f, 1.5f, 2.0f, 4.0f, 7.0f, 6.5f, 2.0f, 6.5f, 9.0f}}}},
    {'N', 1, {{4, {1.8f, 9.0f, 1.8f, 2.0f, 6.2f, 9.0f, 6.2f, 2.0f}}}},
    {'U', 1, {{6, {1.8f, 2.0f, 1.8f, 7.9f, 2.9f, 8.9f, 5.1f, 8.9f, 6.2f, 7.9f, 6.2f, 2.0f}}}},
    {'D', 1, {{7, {1.9f, 2.0f, 1.9f, 9.0f, 4.6f, 9.0f, 6.2f, 7.4f, 6.2f, 3.6f, 4.6f, 2.0f, 1.9f, 2.0f}}}},
    {'I', 1, {{2, {4.0f, 2.0f, 4.0f, 9.0f}}}}};

static int begin(DiscArt *out, int width, int height, int scale)
{
    memset(out, 0, sizeof(*out));
    if (scale < 1 || scale > 64) return 0;
    out->pixels = calloc((size_t)(width * scale) * (size_t)(height * scale), sizeof(*out->pixels));
    if (!out->pixels) return 0;
    out->width = to.width = width * scale;
    out->height = to.height = height * scale;
    to.pixels = out->pixels;
    to.scale = (float)scale;
    return 1;
}

int TouchPadArt_LargeButton(DiscArt *out, TouchButton button, int scale)
{
    if (!begin(out, button == TOUCH_START ? 32 : 16, 16, scale)) return 0;
    if (button == TOUCH_CROSS || button == TOUCH_CIRCLE || button == TOUCH_TRIANGLE || button == TOUCH_SQUARE) dome();
    switch (button) {
    case TOUCH_UP: arrow(0); break;
    case TOUCH_LEFT: /* Right's, as the disc's is: drawn turned round */
    case TOUCH_RIGHT: arrow(1); break;
    case TOUCH_DOWN: arrow(2); break;
    case TOUCH_CROSS:
        line(&cross[0], 0, 0, 1.15f, 0, BLUE);
        line(&cross[1], 0, 0, 1.15f, 0, BLUE);
        break;
    case TOUCH_CIRCLE: ring(4, 5, RED); break;
    case TOUCH_TRIANGLE: line(&triangle, 0, 0, 1.1f, 0, GREEN); break;
    case TOUCH_SQUARE:
        line(&square, 0.8f, -0.4f, 1.1f, 1, PLUM_DARK);
        line(&square, 0, 0, 1.1f, 1, PLUM);
        break;
    case TOUCH_L1: tab(0, 0); break;
    case TOUCH_L2: tab(0, 1); break;
    case TOUCH_R1: tab(1, 0); break;
    case TOUCH_R2: tab(1, 1); break;
    case TOUCH_START: start(); break;
    default: DiscArt_Free(out); return 0;
    }
    return 1;
}

int TouchPadArt_LargeLetter(DiscArt *out, char letter, int scale)
{
    size_t i;
    int k;
    memset(out, 0, sizeof(*out));
    for (i = 0; i < sizeof(alphabet) / sizeof(alphabet[0]); i++) {
        if (alphabet[i].letter != letter) continue;
        if (!begin(out, 8, 12, scale)) return 0;
        for (k = 0; k < alphabet[i].lines; k++) line(&alphabet[i].line[k], 0, 0, 3.6f, 0, BLACK);
        for (k = 0; k < alphabet[i].lines; k++) line(&alphabet[i].line[k], 0, 0, 1.6f, 0, LETTER);
        return 1;
    }
    return 0;
}
