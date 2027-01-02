/* Subtractive primitives (mode 2) in few draws without framebuffer fetch, included by gl_picture.c before fetch_join.
 *
 * Such a triangle is drawn twice, its opaque texels and then its semi-transparent ones with another blending equation, and the
 * table has them one by one between normal ones: an attack's smoke is a thousand draws and more, which costs a phone's
 * CPU 40 ms and more in a frame. But only the second half needs the other equation. The opaque texels blend as any normal
 * primitive's do, so they can go into a normal draw; and what does not lie over each other has no order. So a stretch of runs
 * is put in layers, the even ones normal and the odd ones subtracting, each drawn at once: a triangle goes into the first
 * layer of its kind that is not under anything drawn before it in its place. Places are the cells of a grid, all those that a triangle
 * touches: two that overlap share a cell, so they keep their order, in one layer (the table's) or in two. The picture is the same.
 *
 * Most such textures have no opaque texel at all, which their palette says: then there is no first half to draw. For that the words
 * of VRAM's texture are kept here, too, while there are such primitives (mirror).
 *
 * With anti-aliasing this is the way (subtract_way): framebuffer fetch has one color for all of a pixel's samples. */

#ifdef MEMORIES_TEST_HOOKS
static int join_fault; /* gl_join_fuzz.inc: a fault that the test has to find */
static int join_always; /* and its lists are put in layers however short they are */
#define JOIN_FAULT(n) (join_fault == (n))
#else
#define JOIN_FAULT(n) 0
#define join_always 0
#endif

/* --- the words of VRAM's texture ----------------------------------------------------------------------------------------------- */
#define MIRROR_REPLAYS 120 /* kept for so long after the last flush that wanted them: a copy of a megabyte in each replay */
static uint16_t *mirror;
static int mirror_good;        /* it has what the texture has */
static int mirror_wanted;      /* the replays it is still kept for */
static unsigned mirror_change; /* another with each change */

static void mirror_put(int x, int y, int w, int h, int row, const uint16_t *words)
{
    int i;
    if (!mirror_good || JOIN_FAULT(4)) return;
    for (i = 0; i < h; i++) memcpy(mirror + (size_t)(y + i) * SOFT_GPU_WIDTH + x, words + (size_t)i * (size_t)row, (size_t)w * 2);
    mirror_change++;
}

static void mirror_fill(int x, int y, int w, int h, uint16_t word)
{
    int i, k;
    if (!mirror_good) return;
    for (i = 0; i < h; i++)
        for (k = 0; k < w; k++) mirror[(y + i) * SOFT_GPU_WIDTH + x + k] = word;
    mirror_change++;
}

/* As through a scratch copy: the rows from the end when they move down. */
static void mirror_move(int sx, int sy, int dx, int dy, int w, int h)
{
    int i;
    if (!mirror_good) return;
    for (i = 0; i < h; i++) {
        const int row = dy > sy ? h - 1 - i : i;
        memmove(mirror + (dy + row) * SOFT_GPU_WIDTH + dx, mirror + (sy + row) * SOFT_GPU_WIDTH + sx, (size_t)w * 2);
    }
    mirror_change++;
}

/* All of it, as it goes up (upload_vram: the same words, the clock held). */
static void mirror_take(const uint16_t *words)
{
    mirror_good = 0;
    if (mirror_wanted <= 0) return;
    mirror_wanted--;
    if (!mirror) mirror = malloc(SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT * 2);
    if (!mirror) return;
    memcpy(mirror, words, SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT * 2);
    mirror_good = 1;
    mirror_change++;
}

/* The texture is what they are already: nothing went up. */
static void mirror_keep(const uint16_t *words)
{
    if (!mirror_good) {
        mirror_take(words);
    } else if (mirror_wanted > 0) {
        mirror_wanted--;
    } else {
        mirror_good = 0;
    }
}

/* Of the texels a palette can give, whether some are opaque (1) and some semi-transparent (2); both when it is not known. */
static int palette_has(const GlVertex *v)
{
    static struct {
        unsigned change;
        int x, y, count, has;
    } known[32];
    const int count = v->depth == 0 ? 16 : 256, at = (v->clut_x / 16 ^ v->clut_y ^ count) & 31;
    int i, has = 0;
    if (!mirror_good) return 3;
    if (JOIN_FAULT(3)) return 2;
    if (known[at].change == mirror_change && known[at].x == v->clut_x && known[at].y == v->clut_y && known[at].count == count) return known[at].has;
    for (i = 0; i < count && has != 3; i++) {
        const uint16_t word = mirror[(v->clut_y & (SOFT_GPU_HEIGHT - 1)) * SOFT_GPU_WIDTH + ((v->clut_x + i) & (SOFT_GPU_WIDTH - 1))];
        if (word) has |= word & 0x8000 ? 2 : 1;
    }
    known[at].change = mirror_change;
    known[at].x = v->clut_x;
    known[at].y = v->clut_y;
    known[at].count = count;
    known[at].has = has;
    return has;
}

/* --- a flush's runs ------------------------------------------------------------------------------------------------------------------ */
/* Subtractive runs that a flush needs for one target: with fewer they are drawn as they come. The layers cost the CPU more than those draws do: on
 * the A22 the campaign map, which has 64 to 94, took 17.0 ms a frame at 2x with layers and 15.6 without, and lost its 60. An attack's flushes have hundreds.
 * As FETCH_MIN_RUNS, and for a target, too: in widescreen each primitive is drawn into two. */
#define JOIN_MIN_RUNS 128
#define JOIN_CELL 4       /* words, a side of the grid's cells */
#define JOIN_ACROSS (SOFT_GPU_WIDTH / JOIN_CELL)
#define JOIN_DOWN (SOFT_GPU_HEIGHT / JOIN_CELL)
#define JOIN_OPAQUE (1 << 14) /* GlVertex.unused, for the program: only the opaque texels of it... */
#define JOIN_SEMI (2 << 14)   /* ...or the semi-transparent ones */

/* Whether every triangle of a run can be drawn by a plain program for VRAM's texels and for none (plain_whole's rule). */
static int run_plain(const Run *run, int depths)
{
    size_t t;
    if (run->model || run->scene || run->pack || run->depth < 0 || run->window[0] || run->window[1]) return 0;
    for (t = run->first; t + 2 < run->first + run->count; t += 3) {
        const GlVertex *v = &vertices[t];
        if (v->flags & 4) {
            if (v->bank || plain_triangle(v, depths) == DRAW_MAIN) return 0;
        } else if ((v->flags & (8 | 16 | 128)) || ((v->flags & 64) && !plain_smooth) || (v->unused & ~256)) {
            return 0;
        }
    }
    return 1;
}

typedef struct JoinItem {
    size_t vertex;
    int part, next; /* the one after it in its layer, + 1 */
} JoinItem;
static GlVertex *join_out;
static Run *join_runs_out;
static JoinItem *join_items;
static int *join_heads; /* per layer: its first item and its last, + 1 */
static size_t join_room, join_run_room, join_item_room, join_count, join_run_count, join_item_count;
static int join_top[JOIN_DOWN][JOIN_ACROSS]; /* the highest layer in each cell, + 1 */
static int join_clip[4]; /* the stretch's drawing area in cells, its last ones too: nothing is drawn outside */
static int join_layers;

/* The cells from one place of the picture to another, held to the grid: what lies past an end shares the last cell there. */
static int join_cell(float at, int most)
{
    const int cell = (int)floorf(at / (float)(scale * JOIN_CELL));
    return cell < 0 ? 0 : cell >= most ? most - 1 : cell;
}

/* The cells of the drawing area that a triangle touches in a row of them, a pixel wider on each side for the GPU's own rounding of corners. */
static void join_span(const GlVertex *v, int row, int *left, int *right)
{
    const float side = (float)(scale * JOIN_CELL), y0 = row ? (float)row * side - 1.0f : -1.0e9f, y1 = row < JOIN_DOWN - 1 ? (float)(row + 1) * side + 1.0f : 1.0e9f;
    float x0 = 1.0e9f, x1 = -1.0e9f;
    int i;
    for (i = 0; i < 3; i++) {
        const GlVertex *a = &v[i], *b = &v[(i + 1) % 3];
        const float high = fminf(a->y, b->y), low = fmaxf(a->y, b->y), from = fmaxf(high, y0), to = fminf(low, y1);
        float at[2] = {a->x, b->x};
        if (from > to) continue; /* it does not come into the row */
        if (low - high > 0.01f) {
            at[0] = a->x + (b->x - a->x) * ((from - a->y) / (b->y - a->y));
            at[1] = a->x + (b->x - a->x) * ((to - a->y) / (b->y - a->y));
        }
        x0 = fminf(x0, fminf(at[0], at[1]));
        x1 = fmaxf(x1, fmaxf(at[0], at[1]));
    }
    if (x0 > x1) {
        *left = 1;
        *right = 0;
        return;
    }
    *left = join_cell(x0 - 1.0f, JOIN_ACROSS);
    *right = join_cell(x1 + 1.0f, JOIN_ACROSS);
    if (*left < join_clip[0]) *left = join_clip[0];
    if (*right > join_clip[2]) *right = join_clip[2];
}

static void join_add(size_t vertex, int part)
{
    const GlVertex *v = &vertices[vertex];
    const int above = join_cell(fminf(v[0].y, fminf(v[1].y, v[2].y)) - 1.0f, JOIN_DOWN), top = above < join_clip[1] ? join_clip[1] : above;
    const int below = join_cell(fmaxf(v[0].y, fmaxf(v[1].y, v[2].y)) + 1.0f, JOIN_DOWN), bottom = below > join_clip[3] ? join_clip[3] : below;
    const int kind = part == JOIN_SEMI;
    static int left[JOIN_DOWN], right[JOIN_DOWN];
    JoinItem *item = &join_items[join_item_count++];
    int x, y, layer = kind;
    for (y = top; y <= bottom; y++) {
        join_span(v, y, &left[y], &right[y]);
        for (x = left[y]; x <= right[y]; x++) layer = join_top[y][x] - 1 > layer ? join_top[y][x] - 1 : layer;
    }
    if (JOIN_FAULT(1)) layer = kind;
    layer += (layer ^ kind) & 1;
    for (y = top; y <= bottom; y++)
        for (x = left[y]; x <= (JOIN_FAULT(2) ? left[y] : right[y]); x++) join_top[y][x] = layer + 1;
    while (join_layers <= layer) {
        join_heads[join_layers * 2] = join_heads[join_layers * 2 + 1] = 0;
        join_layers++;
    }
    item->vertex = vertex;
    item->part = part;
    item->next = 0;
    if (join_heads[layer * 2 + 1]) join_items[join_heads[layer * 2 + 1] - 1].next = (int)join_item_count;
    else join_heads[layer * 2] = (int)join_item_count;
    join_heads[layer * 2 + 1] = (int)join_item_count;
}

/* The stretch's layers, a run each, as `like` but for how it blends. */
static void join_emit(const Run *like)
{
    int layer, i, k;
    for (layer = 0; layer < join_layers; layer++) {
        Run *run = &join_runs_out[join_run_count];
        if (!join_heads[layer * 2]) continue;
        *run = *like;
        run->first = join_count;
        run->subtractive = 0;
        run->join = layer & 1 ? JOIN_SUBTRACT : JOIN_NORMAL;
        for (i = join_heads[layer * 2]; i; i = join_items[i - 1].next) {
            memcpy(join_out + join_count, vertices + join_items[i - 1].vertex, 3 * sizeof(*join_out));
            for (k = 0; k < 3; k++) join_out[join_count + (size_t)k].unused |= (uint16_t)join_items[i - 1].part;
            join_count += 3;
        }
        run->count = join_count - run->first;
        join_run_count++;
    }
}

/* The flush's runs with every stretch of plain ones that has subtractive ones in it put in layers. 0: as they were. */
static int join_runs(void)
{
    const int depths = Settings_Get(SET_PGXP) != 0;
    size_t i, j, k, t, subtractive[WIDE_TARGETS + 1] = {0}, most = 0;
    if (subtract_way() != WAY_JOIN || tex_xbr_now || !plain_wanted() || !plain_programs[(depths ? DRAW_JOIN_DEPTH : DRAW_JOIN) - DRAW_PLAIN]) return 0;
    for (i = 0; i < run_count; i++) {
        if (runs[i].subtractive && !runs[i].model && ++subtractive[runs[i].wide + 1] > most) most = subtractive[runs[i].wide + 1];
    }
    if (most < JOIN_MIN_RUNS && !(join_always && most)) return 0;
    mirror_wanted = MIRROR_REPLAYS;
    if (join_room < vertex_count * 2) {
        GlVertex *more = realloc(join_out, vertex_count * 2 * sizeof(*more));
        if (!more) return 0;
        join_out = more;
        join_room = vertex_count * 2;
    }
    if (join_item_room < vertex_count / 3 * 2 + 1) { /* a triangle is two at most, and each could be a layer; its first may be empty */
        const size_t room = vertex_count / 3 * 2 + 1;
        JoinItem *more = realloc(join_items, room * sizeof(*more));
        int *heads = realloc(join_heads, (room + 1) * 2 * sizeof(*heads));
        if (more) join_items = more;
        if (heads) join_heads = heads;
        if (!more || !heads) return 0;
        join_item_room = room;
    }
    if (join_run_room < run_count * 2 + vertex_count / 3 * 2 + 2) {
        const size_t room = run_count * 2 + vertex_count / 3 * 2 + 2;
        Run *more = realloc(join_runs_out, room * sizeof(*more));
        if (!more) return 0;
        join_runs_out = more;
        join_run_room = room;
    }
    join_count = join_run_count = 0;
    for (i = 0; i < run_count; i = j) {
        int subtracts = 0;
        for (j = i; j < run_count && (j == i || fetch_joinable(&runs[j - 1], &runs[j])) && run_plain(&runs[j], depths); j++) subtracts |= runs[j].subtractive;
        if (j == i) j = i + 1;
        if (!subtracts || !run_plain(&runs[i], depths)) { /* as they are */
            for (k = i; k < j; k++) {
                memcpy(join_out + join_count, vertices + runs[k].first, runs[k].count * sizeof(*join_out));
                join_runs_out[join_run_count] = runs[k];
                join_runs_out[join_run_count++].first = join_count;
                join_count += runs[k].count;
            }
            continue;
        }
        for (k = 0; k < 4; k++) {
            const int most = k & 1 ? JOIN_DOWN - 1 : JOIN_ACROSS - 1, cell = runs[i].clip[k] / JOIN_CELL;
            join_clip[k] = cell < 0 ? 0 : cell > most ? most : cell;
        }
        join_layers = 0;
        join_item_count = 0;
        memset(join_top, 0, sizeof(join_top));
        for (k = i; k < j; k++) {
            for (t = runs[k].first; t + 2 < runs[k].first + runs[k].count; t += 3) {
                int has;
                if (!runs[k].subtractive) {
                    join_add(t, 0);
                    continue;
                }
                has = vertices[t].flags & 4 ? palette_has(&vertices[t]) : 2;
                if (has & 1) join_add(t, JOIN_OPAQUE);
                if (has & 2) join_add(t, JOIN_SEMI);
                stats.join_opaque += has & 1;
                stats.join_triangles++;
            }
        }
        join_emit(&runs[i]);
    }
    {
        GlVertex *old_vertices = vertices;
        Run *old_runs = runs;
        size_t old_room = vertex_room, old_run_room = run_room;
        vertices = join_out;
        vertex_room = join_room;
        join_out = old_vertices;
        join_room = old_room;
        runs = join_runs_out;
        run_room = join_run_room;
        join_runs_out = old_runs;
        join_run_room = old_run_room;
    }
    vertex_count = join_count;
    run_count = join_run_count;
    return 1;
}

static int join_in_use; /* its program is, and the blending of the run last drawn: a JOIN_ */

static void join_draw(const Run *run)
{
    int tested = 0;
    if (!join_in_use) plain_use(kind_of[run->first / 3]);
    if (run->join != (join_in_use ? join_in_use : JOIN_NORMAL)) {
        gl_BlendEquation(run->join == JOIN_SUBTRACT ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD); /* what subtracts has alpha 1: the factors stay */
    }
    join_in_use = run->join;
    if (run->depth) tested = scene_test(run);
    glDrawArrays(GL_TRIANGLES, (GLint)run->first, (GLsizei)run->count);
    if (tested) scene_tested(run);
    stats.join_draws++;
    stats.plain += (unsigned)run->count / 3;
    if (run->join == JOIN_SUBTRACT) stats.plain_subtracted += (unsigned)run->count / 3;
}

/* Before anything else is drawn. */
static void join_done(void)
{
    if (!join_in_use) return;
    if (join_in_use == JOIN_SUBTRACT) gl_BlendEquation(GL_FUNC_ADD);
    join_in_use = 0;
    gl_UseProgram(program);
}
