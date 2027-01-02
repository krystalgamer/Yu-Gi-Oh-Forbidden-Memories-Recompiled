/* A test of gl_join.inc and of the late fills, in builds that are no release's (MEMORIES_TEST_HOOKS): random lists drawn as the replay
 * draws a frame's, each from the same VRAM, by two passes as they come and then by layers and with the fills late. The pictures have to be the same.
 * tools/pc/test_gl_join.py runs it. MEMORIES_GL_FUZZ=<first list>:<how many>[:<a JOIN_FAULT, that has to be found>]; the game ends after it.
 *
 * A list has what a frame can have: triangles, quads, rectangles and lines, flat and shaded, plain and textured with 4, 8 and 16 bits,
 * opaque and blended in the four modes, as small as a texel and larger than the area; windows, other areas and offsets; between them palettes loaded,
 * moves and fills, some of them again. The palettes are all semi-transparent, all opaque, mixed, or with one opaque entry. */
#include <unistd.h>
#define FUZZ_WORDS 1000000
#define FUZZ_POINTS 200000
#define FUZZ_LISTS 3
static void wide_resolve(GlWide *wt); /* gl_picture.c, further down */
static uint32_t fuzz_seed;
static uint16_t *fuzz_vram;
static uint32_t *fuzz_words;
static PgxpVertex *fuzz_points, *fuzz_own;
static size_t fuzz_count, fuzz_point_count, fuzz_ends[FUZZ_LISTS], fuzz_point_ends[FUZZ_LISTS];
static int fuzz_lists;

static uint32_t fuzz_next(void)
{
    fuzz_seed ^= fuzz_seed << 13;
    fuzz_seed ^= fuzz_seed >> 17;
    fuzz_seed ^= fuzz_seed << 5;
    return fuzz_seed;
}

static int fuzz_from(int a, int b) { return a + (int)(fuzz_next() % (uint32_t)(b - a + 1)); }
static int fuzz_one_in(int n) { return fuzz_next() % (uint32_t)n == 0; }
static void fuzz_word(uint32_t word) { fuzz_words[fuzz_count++] = word; }
static void fuzz_pair(int low, int high) { fuzz_word((uint32_t)(low & 0xffff) | (uint32_t)(high & 0xffff) << 16); }
static uint32_t fuzz_palette(void) { return (uint32_t)(fuzz_from(0, 7) * 2 | (480 + fuzz_from(0, 31)) << 6); }

/* A page of textures: most subtract, and few have 16 bits. */
static uint32_t fuzz_page(void)
{
    const int blend = fuzz_from(0, 99) < 60 ? 2 : fuzz_from(0, 3);
    return (uint32_t)(fuzz_from(10, 15) | fuzz_from(0, 1) << 4 | blend << 5 | (fuzz_one_in(20) ? 2 : fuzz_from(0, 1)) << 7);
}

static void fuzz_corner(int x, int y)
{
    if (Settings_Get(SET_PGXP) && !fuzz_one_in(5)) {
        PgxpVertex *v = &fuzz_points[fuzz_point_count++];
        v->index = (uint32_t)fuzz_count; /* of all the lists: fuzz_draw makes it its own list's */
        v->x = (float)x + (float)fuzz_from(-128, 128) / 129.0f;
        v->y = (float)y + (float)fuzz_from(-128, 128) / 129.0f;
        v->w = (float)fuzz_from(100, 4000);
    }
    fuzz_word((uint32_t)(x & 0x7ff) | (uint32_t)(y & 0x7ff) << 16);
}

static void fuzz_polygon(int cx, int cy, int size, uint32_t color)
{
    const int quad = fuzz_from(0, 1), textured = !fuzz_one_in(10), shaded = fuzz_one_in(3), semi = !fuzz_one_in(5), raw = fuzz_one_in(4);
    const uint32_t palette = fuzz_palette(), page = fuzz_page();
    const int square = fuzz_one_in(3), w = fuzz_from(1, size), h = fuzz_from(1, size);
    int i;
    if (!textured) fuzz_word(0xe1000000 | page);
    for (i = 0; i < 3 + quad; i++) {
        if (!i) fuzz_word((uint32_t)(0x20 | quad << 3 | textured << 2 | shaded << 4 | semi << 1 | raw) << 24 | color);
        else if (shaded) fuzz_word(fuzz_next() & 0xffffff);
        if (square) fuzz_corner(cx + (i & 1) * w, cy + (i >> 1) * h);
        else fuzz_corner(cx + fuzz_from(-size, size), cy + fuzz_from(-size, size));
        if (textured) fuzz_word(((uint32_t)((i & 1) * fuzz_from(1, 120)) | (uint32_t)((i >> 1) * fuzz_from(1, 120)) << 8) | (i == 0 ? palette << 16 : i == 1 ? page << 16 : 0));
    }
}

static void fuzz_line(int cx, int cy, int size, uint32_t color)
{
    const int shaded = fuzz_from(0, 1), semi = !fuzz_one_in(3);
    fuzz_word(0xe1000000 | fuzz_page());
    fuzz_word((uint32_t)(0x40 | shaded << 4 | semi << 1) << 24 | color);
    fuzz_corner(cx, cy);
    if (shaded) fuzz_word(fuzz_next() & 0xffffff);
    fuzz_corner(cx + fuzz_from(-size, size), cy + fuzz_from(-size, size));
}

static void fuzz_rectangle(int cx, int cy, int size, uint32_t color)
{
    const int kind = fuzz_from(0, 3), textured = !fuzz_one_in(8), semi = !fuzz_one_in(5), raw = fuzz_one_in(4);
    if (!fuzz_one_in(3)) fuzz_word(0xe1000000 | fuzz_page());
    fuzz_word((uint32_t)(0x60 | kind << 3 | textured << 2 | semi << 1 | raw) << 24 | color);
    fuzz_corner(cx, cy);
    if (textured) fuzz_word((fuzz_next() & 0xffff) | fuzz_palette() << 16);
    if (!kind) fuzz_pair(fuzz_from(0, size), fuzz_from(0, size));
}

/* A palette loaded, a move, or a fill, in the middle of a list. */
static void fuzz_transfer(void)
{
    int i;
    switch (fuzz_from(0, 2)) {
    case 0:
        fuzz_word(0xa0000000);
        fuzz_pair(fuzz_from(0, 7) * 32, 480 + fuzz_from(0, 31));
        fuzz_pair(16, 1);
        for (i = 0; i < 8; i++) fuzz_word(fuzz_next() | (fuzz_from(0, 1) ? 0x80008000u : 0));
        break;
    case 1:
        fuzz_word(0x80000000);
        fuzz_pair(fuzz_from(0, 900), fuzz_from(0, 500));
        fuzz_pair(fuzz_from(0, 900), fuzz_from(0, 500));
        fuzz_pair(fuzz_from(1, 100), fuzz_from(1, 40));
        break;
    default:
        fuzz_word(0x02000000 | (fuzz_next() & 0xffffff));
        fuzz_word(fuzz_next() & 0x01ff03ff);
        fuzz_pair(fuzz_from(1, 300), fuzz_from(1, 60));
    }
}

static void fuzz_area(int x, int y, int w, int h)
{
    fuzz_word(0xe3000000 | (uint32_t)x | (uint32_t)y << 10);
    fuzz_word(0xe4000000 | (uint32_t)(x + w - 1) | (uint32_t)(y + h - 1) << 10);
}

/* A fill or a move of the frame's so far, again: it may change nothing now, and then it is left out (vram_fill, known_moves). */
#define FUZZ_AGAIN 16
static size_t fuzz_again[FUZZ_AGAIN], fuzz_again_count;
static void fuzz_remember(size_t from)
{
    const uint32_t command = fuzz_words[from] >> 24;
    if (command != 0x02 && command != 0x80) return;
    fuzz_again[fuzz_again_count++ % FUZZ_AGAIN] = from;
}

static void fuzz_repeat(void)
{
    const size_t kept = fuzz_again_count < FUZZ_AGAIN ? fuzz_again_count : FUZZ_AGAIN;
    size_t from, words;
    if (!kept) return;
    from = fuzz_again[fuzz_next() % kept];
    for (words = fuzz_words[from] >> 24 == 0x02 ? 3 : 4; words; words--) fuzz_word(fuzz_words[from++]);
}

/* VRAM and up to three lists, a frame's, of a number. */
static void fuzz_make(unsigned number)
{
    int i, k;
    size_t began;
    fuzz_seed = number * 2654435761u + 12345u;
    if (!fuzz_seed) fuzz_seed = 1;
    for (i = 0; i < 8; i++) fuzz_next();
    for (i = 0; i < SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT; i++) fuzz_vram[i] = (uint16_t)fuzz_next();
    for (k = 480; k < SOFT_GPU_HEIGHT; k++) { /* a row of palettes, all of one sort */
        const int sort = fuzz_from(0, 4);
        for (i = 0; i < SOFT_GPU_WIDTH; i++) {
            uint16_t *word = &fuzz_vram[k * SOFT_GPU_WIDTH + i];
            if (sort == 0 || (sort == 2 && !(*word & 0x100)) || (sort == 3 && i % 16 != 9)) *word |= 0x8000;
            else if (sort == 1 || sort == 3) *word &= 0x7fff;
            else if (sort == 2) *word = 0;
        }
    }
    fuzz_count = fuzz_point_count = fuzz_again_count = 0;
    fuzz_lists = fuzz_from(1, FUZZ_LISTS);
    for (k = 0; k < fuzz_lists; k++) {
        const int sort = fuzz_from(0, 7), many = sort == 0 ? fuzz_from(8, 40) : sort == 1 ? fuzz_from(1000, 2500) : fuzz_from(40, 500);
        int x = 0, y = fuzz_from(0, 1) * 256, w = 320, h = 240;
        for (i = fuzz_from(0, 3); i > 0; i--) { /* a frame begins with fills, of its area or of anything */
            began = fuzz_count;
            fuzz_word(0x02000000 | (fuzz_next() & 0xffffff));
            if (fuzz_from(0, 1)) {
                fuzz_pair(x, y);
                fuzz_pair(w, h);
            } else {
                fuzz_word(fuzz_next() & 0x01ff03ff);
                fuzz_pair(fuzz_from(1, 1023), fuzz_from(1, 511));
            }
            fuzz_remember(began);
        }
        if (fuzz_one_in(4)) {
            x = fuzz_from(0, 600);
            w = fuzz_from(1, 420);
            h = fuzz_from(1, 255);
        }
        fuzz_area(x, y, w, h);
        fuzz_word(0xe5000000 | (uint32_t)(x + (fuzz_one_in(3) ? 0 : w / 2)) | (uint32_t)(y + (fuzz_one_in(3) ? 0 : h / 2)) << 11);
        for (i = 0; i < many; i++) {
            const int cx = fuzz_from(-w * 6 / 10, w * 6 / 10), cy = fuzz_from(-h * 6 / 10, h * 6 / 10), what = fuzz_from(0, 199);
            const int size = fuzz_one_in(30) ? 500 : sort == 2 ? 6 : sort == 3 ? 80 : fuzz_from(1, 36);
            const uint32_t color = fuzz_one_in(3) ? fuzz_next() & 0xffffff : 0x808080;
            if (what < 2) fuzz_word(0xe2000000 | (fuzz_next() & 0xfffff));
            else if (what < 6) fuzz_word(0xe2000000);
            else if (what < 8) {
                const int left = fuzz_from(0, w - 1), top = fuzz_from(0, h - 1);
                fuzz_area(x + left, y + top, fuzz_from(1, w - left), fuzz_from(1, h - top));
            } else if (what < 10) fuzz_area(x, y, w, h);
            else if (what < 12) {
                began = fuzz_count;
                fuzz_transfer();
                fuzz_remember(began);
            } else if (what < 15) fuzz_repeat();
            else if (what < 120) fuzz_polygon(cx, cy, size, color);
            else if (what < 132) fuzz_line(cx, cy, size, color);
            else fuzz_rectangle(cx, cy, size, color);
        }
        fuzz_ends[k] = fuzz_count;
        fuzz_point_ends[k] = fuzz_point_count;
    }
}

/* The lists drawn from the VRAM made: the picture's pixels, and the widescreen targets' behind them. */
static void fuzz_draw(int way, int late, uint8_t *out, size_t room)
{
    size_t at = 0, point = 0, put = (size_t)(SOFT_GPU_WIDTH * scale) * (size_t)(SOFT_GPU_HEIGHT * scale) * 4, i;
    int k, t;
    way_asked = way;
    fills_late = late;
    vram_steady = late || way == WAY_JOIN; /* the lists as they come have every fill and move made */
    wide_free();
    memset(out, 0, room);
    memset(&state, 0, sizeof(state));
    state.clip_x2 = 319;
    state.clip_y2 = 239;
    capture_rect[2] = capture_rect[3] = 0;
    capture_uniform();
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_SHORT, fuzz_vram);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    mirror_wanted = way == WAY_JOIN;
    mirror_take(fuzz_vram);
    blank_count = known_move_count = 0;
    picture_from_words(0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT);
    for (k = 0; k < fuzz_lists; k++) {
        batch_precise_count = fuzz_point_ends[k] - point;
        for (i = 0; i < batch_precise_count; i++) {
            fuzz_own[i] = fuzz_points[point + i];
            fuzz_own[i].index -= (uint32_t)at;
        }
        batch_words = fuzz_words + at;
        batch_precise = fuzz_own;
        batch_precise_next = 0;
        batch_edge_count = 0;
        scene_batch(1);
        gp0(fuzz_words + at, fuzz_ends[k] - at);
        scene_batch(0);
        batch_words = NULL;
        batch_precise_count = 0;
        at = fuzz_ends[k];
        point = fuzz_point_ends[k];
    }
    flush_runs();
    picture_unresolved = 1;
    picture_resolve_all();
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, picture_fbo);
    glReadPixels(0, 0, SOFT_GPU_WIDTH * scale, SOFT_GPU_HEIGHT * scale, GL_RGBA, GL_UNSIGNED_BYTE, out);
    for (t = 0; t < WIDE_TARGETS; t++) {
        const size_t size = (size_t)wide[t].width * (size_t)wide[t].height * 4;
        if (!wide[t].fbo || put + size > room) continue;
        wide[t].unresolved = 1;
        wide_resolve(&wide[t]);
        gl_BindFramebuffer(GL_READ_FRAMEBUFFER, wide[t].fbo);
        glReadPixels(0, 0, wide[t].width, wide[t].height, GL_RGBA, GL_UNSIGNED_BYTE, out + put);
        put += size;
    }
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
}

/* Whether two pictures are the same, but for a level here and there: an untextured primitive is the plain program's in a layer and the picture's own by itself. */
static int fuzz_same(const uint8_t *a, const uint8_t *b, size_t room, unsigned number, const char *what)
{
    size_t i, first = 0;
    int most = 0, apart = 0;
    if (!memcmp(a, b, room)) return 1;
    for (i = 0; i < room; i++) {
        const int by = (i & 3) == 3 ? 0 : abs(a[i] - b[i]);
        if (by > 1 && !apart++) first = i / 4;
        most = by > most ? by : most;
    }
    if (apart) {
        fprintf(stderr, "memories-pc: fuzz: list %u: %s differs in %d values, by %d at most, first at pixel %d,%d\n", number, what, apart, most,
                (int)(first % (size_t)(SOFT_GPU_WIDTH * scale)), (int)(first / (size_t)(SOFT_GPU_WIDTH * scale)));
    }
    return !apart;
}

/* Once, some replays after the start, in place of the game. */
static void join_fuzz(void)
{
    static int replays;
    const char *asked = getenv("MEMORIES_GL_FUZZ");
    unsigned number = 0, many = 0, i, layers = 0, late = 0, both = 0;
    const int depths = Settings_Get(SET_PGXP) != 0;
    uint8_t *two, *other;
    size_t room;
    if (!asked || scale < 2 || ++replays < 100) return;
    sscanf(asked, "%u:%u:%d", &number, &many, &join_fault);
    room = (size_t)(SOFT_GPU_WIDTH * scale) * (size_t)(SOFT_GPU_HEIGHT * scale) * 8;
    two = malloc(room);
    other = malloc(room);
    fuzz_vram = malloc(SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT * 2);
    fuzz_words = malloc(FUZZ_WORDS * sizeof(*fuzz_words));
    fuzz_points = malloc(FUZZ_POINTS * sizeof(*fuzz_points));
    fuzz_own = malloc(FUZZ_POINTS * sizeof(*fuzz_own));
    if (!two || !other || !fuzz_vram || !fuzz_words || !fuzz_points || !fuzz_own) return;
    positions = Settings_Get(SET_PGXP) >= 2;
    join_always = 1;
    way_asked = WAY_JOIN;
    plain(0);
    if (depths) plain(1);
    plain_subtractive_tried[depths] = 0; /* it may have been made for another way */
    plain_subtractive(depths);
    memset(&stats, 0, sizeof(stats));
    while (glGetError() != GL_NO_ERROR) continue;
    for (i = number; i < number + many; i++) {
        fuzz_make(i);
        fuzz_draw(WAY_TWO, 0, two, room);
        fuzz_draw(WAY_JOIN, 0, other, room);
        layers += !fuzz_same(two, other, room, i, "the picture by layers");
        fuzz_draw(WAY_TWO, 1, other, room);
        late += !fuzz_same(two, other, room, i, "that with late fills");
        if (i % 4) continue;
        fuzz_draw(WAY_JOIN, 1, other, room);
        both += !fuzz_same(two, other, room, i, "that with both");
    }
    fprintf(stderr, "memories-pc: fuzz: %u lists at %dx, %d samples%s: %u differ by layers, %u with late fills, %u with both; %u subtractive triangles in layers, "
            "%u with opaque texels, in %u draws; OpenGL error 0x%x\n", many, scale, samples, es ? ", OpenGL ES" : "", layers, late, both,
            stats.join_triangles, stats.join_opaque, stats.join_draws, (unsigned)glGetError());
    fflush(NULL);
    _exit(0);
}
