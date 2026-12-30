/* model_check.h. An offset in the data is in words of four bytes from its start; `at` below always is one.
 *
 * What the game writes to or follows is marked, and may not overlap: STRUCT are the words it reads as offsets, types and rows,
 * POLYGON the polygons (whose page and palette words it moves to the slot's), WRITTEN what it works in.
 *
 * It refuses what would have the game read or write past the model, or never come back. What is only odd passes, with a word for
 * the log (odd). */
#include "model_check.h"
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { STRUCT = 1, POLYGON = 2, WRITTEN = 4, HEAD = 8, ROW = 16, EMPTY = 32 };
#define UNITS_MOST 60
#define PARTS_MOST 58
#define ROWS 10
#define SECTIONS_MOST 16
#define NONE 0xFFFFu
#define END 0xFFFFFFFFu
#define COORDINATE 20                     /* words of a GsCOORDUNIT; its parent is the last */
#define SEQUENCE 7                        /* words of a GsSEQ */
#define KEY 5                             /* words of the longest keyframe, and of what is copied of one */
#define STATES_FIRST 65536
#define STATES_LAST 0x400000
#define CORNERS_MOST 0x100000             /* shared ones to work out in a frame, all together */
#define RECORD_BYTES (96 * 2048)
#define STEPS_MOST 4096                   /* rows followed without a frame shown */

typedef struct {
    uint32_t *w;
    size_t n;       /* words of data */
    size_t room;    /* words of memory */
    unsigned char *marks;
    char *why;
    size_t why_size;
    uint32_t units, used, header, coordinates, coordinate_count, mapped;
    uint32_t image_header, commands, keys, types, type_count;
    const uint32_t *sequences;
    int parts, normals, pages;
    size_t packets, shared;
    int bigger, oddities;
    unsigned char *needs; /* for a sections' header, how many of them a primitive reads as it is drawn */
    unsigned char sized[PARTS_MOST]; /* a part that has a size in some row */
    uint16_t first[ROWS][PARTS_MOST];
    unsigned lasts[ROWS][PARTS_MOST], longest[ROWS];
    uint64_t *states;
    size_t state_count, state_room;
    uint64_t *later; /* states to be gone on from yet */
    size_t later_count, later_room;
} Check;

static int no(Check *c, const char *format, ...)
{
    va_list arguments;
    if (c->why_size) {
        va_start(arguments, format);
        vsnprintf(c->why, c->why_size, format, arguments);
        va_end(arguments);
    }
    return 0;
}
/* Nothing to refuse it for: the first such thing is what is said of a model that passes. */
static void odd(Check *c, const char *format, ...)
{
    va_list arguments;
    if (c->oddities++ || !c->why_size) return;
    va_start(arguments, format);
    vsnprintf(c->why, c->why_size, format, arguments);
    va_end(arguments);
}

/* `count` words at `at` taken as `kind`: inside the data (or, WRITTEN, the memory), and nothing's that it may not touch. */
static int take(Check *c, size_t at, size_t count, int kind, const char *what)
{
    const size_t end = kind == WRITTEN ? c->room : c->n;
    const int against = kind == WRITTEN ? STRUCT | POLYGON : STRUCT | POLYGON | WRITTEN;
    if (at > end || count > end - at) return no(c, "%s: outside the model data", what);
    for (size_t i = at; i < at + count; i++) {
        if (c->marks[i] & against) return no(c, "%s: over something else of the model", what);
        c->marks[i] |= (unsigned char)kind;
    }
    return 1;
}
static int readable(const Check *c, size_t at, size_t count) { return at <= c->n && count <= c->n - at; }

/* Section `k` (from 1) of the header at `head`: an offset, or END where there is none. */
static uint32_t section(const Check *c, uint32_t head, uint32_t k)
{
    const uint32_t value = k >= 1 && k <= c->w[head] ? c->w[head + k] : 0;
    return value & 0x80000000u && (value & 0x7FFFFFFFu) < c->n ? value & 0x7FFFFFFFu : END;
}

static int headers(Check *c)
{
    size_t at = c->w[2];
    uint32_t count;
    if (!take(c, 0, 4 + (size_t)c->units, STRUCT, "its header") || !take(c, at, 1, STRUCT, "the sections' headers")) return 0;
    count = c->w[at++];
    for (uint32_t i = 0; i < count; i++) {
        uint32_t sections;
        if (!take(c, at, 1, STRUCT, "a sections' header")) return 0;
        sections = c->w[at];
        if (sections > SECTIONS_MOST) return no(c, "a primitive has %u sections (%d at most)", sections, SECTIONS_MOST);
        c->marks[at] |= HEAD;
        if (!take(c, at + 1, sections, STRUCT, "a sections' header")) return 0;
        at += 1 + (size_t)sections;
    }
    return 1;
}

/* --- polygons ------------------------------------------------------------- */

/* The page words that polygons of a bigger model may have: as BattleModels_Page. A record's may have any, but not a texture bank
 * of their own: a page that is not the model's only looks wrong. */
static int page_given(Check *c, unsigned page)
{
    static const unsigned char places[][2] = {{14, 1}, {15, 1}, {10, 0}, {11, 0}, {12, 0}, {13, 0}, {14, 0}, {15, 0}};
    const unsigned row = page >> 4 & 1, depth = page >> 7 & 3, columns = depth == 0 ? 1 : depth == 1 ? 2 : 4;
    if (page & 0x7C00) return 0;
    if (!c->bigger) {
        if ((page & 15) < 10 || (page & 15) > 13 || !row) odd(c, "polygons on texture page %u of row %u, which is not the model's", page & 15, row);
        return 1;
    }
    for (unsigned column = page & 15, left = columns; left; left--, column++) {
        int given = column >= 10 && column <= 13 && row == 1;
        for (int i = 0; i < c->pages && !given; i++) given = places[i][0] == column && places[i][1] == row;
        if (!given) return 0;
    }
    return 1;
}

static void needs(Check *c, uint32_t head, unsigned sections)
{
    if (c->needs[head] < sections) c->needs[head] = (unsigned char)sections;
}

/* A run of polygons (`drawn`: by a driver; the others the game moves to the slot's pages and passes over): `size` is the primitive's second word, how many there are in its high half. */
static int polygons(Check *c, uint32_t head, uint32_t type, uint32_t size, uint32_t offset, int drawn)
{
    const int shared = type >> 24 == 1, quad = (type & 0xFF) >= 0x11, smooth = (type & 4) != 0, window = (type & 0x200) != 0;
    const unsigned stride = (quad ? smooth ? 7 : 6 : smooth ? 6 : 5) + (window ? 1u : 0u), corners = quad ? 4 : 3;
    const uint32_t count = size >> 16 & 0x7FFF, from = section(c, head, 1), vertices = section(c, head, shared ? 3 : 2);
    const uint32_t normals = section(c, head, shared ? 5 : 3);
    if (!count) return 1;
    if (from == END || (drawn && (vertices == END || normals == END))) return no(c, "polygons without their sections");
    needs(c, head, !drawn ? 1 : shared ? 5 : 3);
    if (offset > c->n || !take(c, (size_t)from + offset, (size_t)count * stride, POLYGON, "polygons")) return 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t *record = c->w + from + offset + (size_t)i * stride + (window ? 1 : 0);
        const uint16_t *half = (const uint16_t *)(const void *)record;
        if (drawn && window && record[-1] >> 24 != 0xE2) return no(c, "a polygon's texture window is not one");
        if (drawn && !page_given(c, half[3])) return no(c, "a polygon is on texture page %u of row %u, which the model does not have", half[3] & 15u, half[3] >> 4 & 1u);
        for (unsigned k = 0; k < corners; k++) {
            const unsigned vertex = smooth ? half[7 + k * 2] : half[(quad ? 8 : 7) + k];
            const unsigned normal = !smooth ? half[quad ? 7 : 6] : half[quad && !k ? 5 : 6 + k * 2];
            if (drawn && (!readable(c, vertices + (size_t)vertex * 2, 2) || !readable(c, normals + (size_t)normal * 2, 2)))
                return no(c, "a polygon has corner %u or normal %u, past the end of the model data", vertex, normal);
            if (!shared && (int)normal > c->normals) c->normals = (int)normal;
        }
    }
    if (drawn) c->packets += (size_t)count * 4 * (1 + corners * 2 + (smooth ? corners : 1) + (window ? 2 : 0));
    return !c->bigger || c->packets <= MODEL_PACKETS_MOST ||
           no(c, "it has too many polygons: they may take %d bytes of a frame, 13,000 shaded triangles", MODEL_PACKETS_MOST);
}

/* The corners and normals worked out once for the polygons that share them. */
static int shared_corners(Check *c, uint32_t head, const uint32_t *primitive)
{
    static const unsigned char from[2] = {2, 4}, to[2] = {3, 5};
    for (int k = 0; k < 2; k++) {
        const uint32_t count = primitive[1 + 3 * k], source = primitive[2 + 3 * k], result = primitive[3 + 3 * k];
        const uint32_t source_at = section(c, head, from[k]), result_at = section(c, head, to[k]);
        if (!count) continue;
        needs(c, head, 5);
        if ((c->shared += count) > CORNERS_MOST) return no(c, "it has too many shared corners");
        if (source_at == END || result_at == END) return no(c, "shared corners without their sections");
        if (count > c->n || source > c->n || result > c->n || !readable(c, source_at + (size_t)source * 2, (size_t)count * 2))
            return no(c, "shared corners past the end of the model data");
        if (!take(c, result_at + (size_t)result * 2, (size_t)count * 2, WRITTEN, "the work area of shared corners")) return 0;
    }
    return 1;
}

/* --- pictures it carries -------------------------------------------------- */

static int picture(Check *c, uint32_t at, int palette, const uint32_t *record)
{
    const uint16_t *rect = (const uint16_t *)(const void *)record;
    const unsigned y = rect[1], w = rect[2], h = rect[3], x = palette && (int16_t)rect[0] < 640 ? 640 : rect[0]; /* the slot's own */
    const size_t words = ((size_t)(w ? w : 1) * h + 1) / 2; /* of a palette the first color of each row is written, whatever its width */
    if (!h || (!w && !palette)) return 1; /* nothing to put there */
    if (x < 640 || x + w > 896 || (palette ? y % 8 + h > 8 : y < 256 || y + h > 512))
        return no(c, "a %s it carries is outside its place in video memory", palette ? "palette" : "picture");
    if (at == END || record[2] > c->n || !readable(c, at + (size_t)record[2], words)) return no(c, "a picture it carries is past the end of the model data");
    return !palette || take(c, at + (size_t)record[2], words, WRITTEN, "a palette it carries");
}

static int pictures(Check *c, uint32_t head, uint32_t type, const uint32_t *size)
{
    const uint32_t count = *size >> 16 & 0x7FFF, each = type == 0x02000001 ? 6 : 3;
    if (type > 0x02000001 || (*size & 0xFFFF) != 1 + count * each) return no(c, "a picture unit of a kind the game does not know");
    needs(c, head, each == 6 ? 2 : 1);
    for (uint32_t i = 0; i < count; i++) {
        if (!picture(c, section(c, head, 1), 0, size + 1 + i * each)) return 0;
        if (each == 6 && !picture(c, section(c, head, 2), 1, size + 4 + i * each)) return 0;
    }
    return 1;
}

/* --- the parts ------------------------------------------------------------ */

static int coordinates(Check *c, uint32_t at)
{
    uint32_t count, roots = 0;
    if (c->coordinates) return no(c, "it has its parts' places twice");
    if (at == END || !readable(c, at, 1)) return no(c, "its parts' places are not there");
    count = c->w[at];
    if (count < 1 || count > UNITS_MOST || count + 2 < c->used) return no(c, "it has %u units and places for %u", c->used, count);
    if (!take(c, at, 1 + (size_t)count * COORDINATE, STRUCT, "its parts' places")) return 0;
    c->coordinates = at, c->coordinate_count = count;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t k = i, steps = 0;
        if (c->w[at + 1 + i * COORDINATE]) odd(c, "a part's place is said to be worked out already");
        for (;; steps++) {
            const uint32_t parent = c->w[at + 1 + k * COORDINATE + COORDINATE - 1];
            if (!parent) break;
            if (steps > count || parent <= at || (parent - at - 1) % COORDINATE || (parent - at - 1) / COORDINATE >= count)
                return no(c, "part %u hangs on something that is no part, or on itself", i);
            k = (parent - at - 1) / COORDINATE;
        }
        roots += !steps;
    }
    return roots || no(c, "none of its parts is the root");
}

static int animation(Check *c, uint32_t head, uint32_t at, uint32_t size)
{
    const uint32_t parts = size >> 16 & 0x7FFF;
    uint32_t types;
    if (c->parts) return no(c, "it has two animations");
    if (c->w[head] != 5 || c->w[head + 1] != 5 || section(c, head, 2) == END || section(c, head, 3) == END || section(c, head, 4) == END ||
        section(c, head, 5) == END) return no(c, "its animation is without its sections");
    if (!parts || parts > PARTS_MOST || (size & 0xFFFF) != 1 + parts * SEQUENCE) return no(c, "it has %u animated parts (1 to %d)", parts, PARTS_MOST);
    types = section(c, head, 2);
    c->type_count = c->w[types] & 0x7FFFFFFFu;
    if (c->type_count < 1 || c->type_count > 127 || !take(c, types, 1 + (size_t)c->type_count, STRUCT, "its animation's kinds")) return no(c, "its animation's kinds are wrong");
    for (uint32_t i = 0; i < c->type_count; i++)
        if (c->w[types + 1 + i] != 0x03002019 && c->w[types + 1 + i] != 0x03002119) return no(c, "an animation of a kind the game does not know");
    c->types = types, c->commands = section(c, head, 3), c->keys = section(c, head, 4), c->parts = (int)parts;
    c->sequences = c->w + at + 1;
    return 1;
}
/* What it says of the parts, once their places are known. */
static int animated_parts(Check *c, uint32_t head)
{
    if (section(c, head, 5) != c->coordinates) return no(c, "its animation moves something else than its parts");
    for (int i = 0; i < c->parts; i++) {
        const uint32_t *sequence = c->sequences + (size_t)i * SEQUENCE, place = sequence[0] - 0x04000001u;
        if ((sequence[1] & 0xFFFF) != SEQUENCE || place % COORDINATE || place / COORDINATE >= c->coordinate_count)
            return no(c, "animated part %d is none of its parts", i);
    }
    return 1;
}

/* --- units ---------------------------------------------------------------- */

/* Whether a driver draws them (Model_GetPrimitiveHandler, Model_GetSharedPrimitiveHandler); what has none is passed over. */
static int has_driver(uint32_t kind, uint32_t family, uint32_t low)
{
    if (kind) return family <= 0x30 && !(family & 15) && low & 4;
    return (family <= 0x30 && !(family & 15)) || (family == 2 && (low == 0xD || low == 0x15));
}

static int primitive(Check *c, uint32_t unit, uint32_t head, uint32_t at, int first, uint32_t *animated)
{
    const uint32_t size = c->w[at + 1], kind = c->w[at] >> 24;
    uint32_t type = c->w[at];
    const uint32_t low = type & 0xFFFF, family = type >> 16 & 0x7F;
    if (!type) return no(c, "a primitive of no kind");
    if (type == 0x03800000) {
        if (unit || !first) return no(c, "its animation is not at the start of its first unit");
        *animated = head;
        return animation(c, head, at + 1, size);
    }
    if (kind == 2) return pictures(c, head, type, &c->w[at + 1]);
    if (type & 0x800000 && (kind < 2 || kind == 5 || kind == 6)) { /* GsMapCoordUnit, which takes the section off the header */
        if (!coordinates(c, section(c, head, c->w[head]))) return 0;
        c->mapped = head;
        type &= ~0x800000u;
    }
    if (kind == 1 && !low && !family)
        return (size & 0xFFFF) == 7 ? shared_corners(c, head, &c->w[at + 1]) : no(c, "shared corners of another length");
    if (kind < 2 && (low == 0x9 || low == 0xD || low == 0x11 || low == 0x15 || low == 0x209 || low == 0x20D || low == 0x211 || low == 0x215)) {
        const int drawn = has_driver(kind, family, low);
        if (drawn ? (size & 0xFFFF) != 2 : (size & 0xFFFF) < 2) return no(c, "polygons 0x%08X of another length", type);
        if (!drawn) odd(c, "polygons 0x%08X, which the game does not draw", type);
        return polygons(c, head, type, size, c->w[at + 2], drawn);
    }
    if (type) odd(c, "a primitive 0x%08X, which the game passes over", type);
    return 1;
}

static int units(Check *c)
{
    uint32_t animated = 0;
    for (uint32_t unit = 0; unit < c->units; unit++) {
        uint32_t block = c->w[4 + unit]; /* 0 for none; the mark of an end is one only in a block */
        if (block == END) return no(c, "unit %u is nowhere", unit);
        for (int first = 1; block && block != END; first = 0) {
            uint32_t head, count, at;
            if (first && block < c->n && c->marks[block] & EMPTY) break; /* one with nothing in it does for several units */
            if (!take(c, block, 3, STRUCT, "a block of primitives")) return 0;
            head = c->w[block + 1], count = c->w[block + 2];
            if (head >= c->n || !(c->marks[head] & HEAD)) return no(c, "a block of primitives without a header");
            if (!(count & 0x80000000u) || (count &= 0x7FFFFFFFu) > 0x7FFF || (!count && !first)) return no(c, "a block of %u primitives", count);
            if (!count && c->w[block] == END) c->marks[block] |= EMPTY;
            at = block + 3;
            if (unit >= c->used) count = 0; /* past those that the game takes: it only finds its blocks */
            for (uint32_t i = 0; i < count; i++) {
                uint32_t words;
                if (!take(c, at, 2, STRUCT, "a primitive")) return 0;
                words = c->w[at + 1] & 0xFFFF;
                if (!(c->w[at + 1] & 0x80000000u) || !words) return no(c, "a primitive that is not one");
                if (!take(c, at + 2, words - 1, STRUCT, "a primitive")) return 0;
                if (!primitive(c, unit, head, at, !i, &animated)) return 0;
                if (!unit && !i && c->w[at] >> 24 == 2) c->image_header = head;
                at += 1 + words;
            }
            block = c->w[block];
            if (!block) return no(c, "a block of primitives leads nowhere");
        }
    }
    if (!c->coordinates) return no(c, "it has no places of its parts");
    if (!c->parts) return no(c, "it has no animation");
    /* The last section of the header that the places came with is gone for all who use it as they are drawn. */
    if (c->mapped == animated) return no(c, "its animation shares a header with its parts' places");
    if (c->needs[c->mapped] >= c->w[c->mapped]) return no(c, "a primitive needs the section that its parts' places are taken from");
    return animated_parts(c, animated);
}

/* --- rows of animation ----------------------------------------------------- */

/* Command `index`, its word; NULL past the data, or over something else. */
static uint32_t *command(Check *c, uint32_t index)
{
    const size_t at = (size_t)c->commands + index;
    if (index > 0xFFFE || at >= c->n || (!(c->marks[at] & ROW) && c->marks[at] & (STRUCT | POLYGON | WRITTEN))) return NULL;
    c->marks[at] |= STRUCT | ROW;
    return c->w + at;
}
#define ROW_OF(word) ((word) >> 16 & 0x7F)
#define ROWS_WRONG no(c, "its animation's rows are wrong (part %d)", part)

/* As Model_BuildSlotAnimationTables. */
static int rows_built(Check *c)
{
    for (int part = 0; part < c->parts; part++) {
        uint32_t at = c->sequences[part * SEQUENCE + 6] & 0xFFFF, steps = 0, row = 1; /* GsSEQ.start */
        for (int i = 0; i < ROWS; i++) c->first[i][part] = NONE;
        c->first[1][part] = (uint16_t)at;
        for (;; steps++) {
            const uint32_t *word = command(c, at);
            if (!word || steps > 0x10000) return ROWS_WRONG;
            if (!(*word & 0x80000000u)) {
                c->lasts[row][part] += *word >> 16 & 0xFF;
                at++;
                continue;
            }
            row = ROW_OF(*word);
            if (!row) break;
            if (row >= ROWS) return ROWS_WRONG;
            if (c->first[row][part] != NONE) at++;
            else c->first[row][part] = (uint16_t)*word, at = *word & 0xFFFF;
        }
    }
    for (int row = 1; row < ROWS; row++)
        for (int part = 0; part < c->parts; part++) {
            if (c->lasts[row][part] > 0xFFF) return no(c, "row %d of its animation is too long", row);
            if (c->lasts[row][part] > c->longest[row]) c->longest[row] = c->lasts[row][part];
        }
    return 1;
}

/* As Model_LinkSlotAnimationRows. */
static int rows_linked(Check *c)
{
    for (int part = 0; part < c->parts; part++) for (int row = 1; row < ROWS; row++) {
        uint32_t at = c->first[row][part], *before, *word, steps = 0;
        if (at == NONE) continue;
        if (!at || !(before = command(c, at - 1))) return ROWS_WRONG;
        for (;; at++, steps++) {
            uint32_t target, to;
            if (!(word = command(c, at)) || steps > 0x10000) return ROWS_WRONG;
            if (!(*word & 0x80000000u)) continue;
            if (!(target = ROW_OF(*word))) break;
            if (target >= ROWS) return ROWS_WRONG;
            *word = (*word & 0xC07FFFFFu) | target << 23;
            if ((to = c->first[target][part]) == NONE || target < 2) continue;
            for (;; to++) {
                uint32_t *other = command(c, to);
                if (!other || ++steps > 0x10000) return ROWS_WRONG;
                if (!(*other & 0x80000000u)) continue;
                if (ROW_OF(*other) == target) *other = (*other & 0xFF80FFFFu) | 0x10000;
                if (ROW_OF(*other) != 1) continue;
                *other = (*other & 0xFFFF0000u) | c->first[1][part];
                *word = (*word & 0xFFFF0000u) | (to & 0xFFFF);
                break;
            }
        }
        *before = (*before & 0xFFFF0000u) | ((at - 1) & 0xFFFF);
        *word = (*word & 0xFFFF0000u) | c->first[row][part];
    }
    return 1;
}

/* As scan_command (model_animation_unit.c): the next key from `index` on, NONE at an end, END for what is wrong. */
static uint32_t next_key(Check *c, uint32_t index, uint32_t *row)
{
    for (int steps = 0; steps < STEPS_MOST; steps++) {
        const uint32_t *word = command(c, index & 0xFFFF);
        uint32_t only, action;
        if (!word) return END;
        if (!(*word & 0x80000000u)) return index & 0xFFFF;
        only = ROW_OF(*word), action = *word >> 23 & 0x7F;
        if (!(*word & 0x40000000u)) {
            if (!only || *row == only) {
                if (only || action) *row = action;
                index = *word;
                continue;
            }
        } else if (action == 1 && (!only || *row == only)) {
            return NONE;
        }
        index++;
    }
    return END;
}

/* A turn of kind `kind` has a size too: its keys are of five words, else of three. */
static int sized(const Check *c, uint32_t kind) { return kind < c->type_count && c->w[c->types + 1 + kind] & 0x100; }
/* The values of the keys at both ends of a turn can be read, as the kind of its end says how many. */
static int turn_there(Check *c, int part, uint32_t from, uint32_t to)
{
    const uint32_t kind = to >> 24 & 0x7F;
    const size_t words = sized(c, kind) ? KEY : 3;
    if (kind >= c->type_count) return 0;
    if (words == KEY) c->sized[part] = 1;
    return readable(c, c->keys + (size_t)(from & 0xFFFF), words) && readable(c, c->keys + (size_t)(to & 0xFFFF), words);
}
/* Whether the parts' place `part` in the kinds' list is one with a size too: five words are kept of it, not three. The game reads
 * the list by the part's number, not by its kind. */
static int longer(const Check *c, int part)
{
    return part < 64 && (uint32_t)part < (c->type_count & 0xFFFF) && c->w[c->types + 1 + part] & 0x100;
}

/* 1 when it was, 0 when it is new, -1 without room to know. */
static int seen(Check *c, int part, uint32_t from, uint32_t to, uint32_t row)
{
    const uint64_t state = ((uint64_t)part << 48 | (uint64_t)from << 32 | to << 8 | row) + 1; /* parts may share keys, not what is found on the way */
    size_t i;
    if (c->state_count > c->state_room / 2) {
        const size_t room = c->state_room * 4;
        uint64_t *more = room <= STATES_LAST ? calloc(room, sizeof(*more)) : NULL;
        if (!more) return -1;
        for (size_t k = 0; k < c->state_room; k++) {
            if (!c->states[k]) continue;
            for (i = (size_t)((c->states[k] * 0x9E3779B97F4A7C15u) >> 40) % room; more[i]; i = (i + 1) % room) {}
            more[i] = c->states[k];
        }
        free(c->states);
        c->states = more, c->state_room = room;
    }
    i = (size_t)((state * 0x9E3779B97F4A7C15u) >> 40) % c->state_room;
    for (; c->states[i]; i = (i + 1) % c->state_room) if (c->states[i] == state) return 1;
    c->states[i] = state;
    c->state_count++;
    return 0;
}

static int later(Check *c, uint32_t from, uint32_t to, uint32_t row)
{
    if (c->later_count == c->later_room) {
        const size_t room = c->later_room ? c->later_room * 2 : 1024;
        uint64_t *more = realloc(c->later, room * sizeof(*more));
        if (!more) return 0;
        c->later = more, c->later_room = room;
    }
    c->later[c->later_count++] = (uint64_t)from << 32 | to << 8 | row;
    return 1;
}

/* A part between keys `from` and `to`, in `row`, and all it comes to from there. Forwards: the game knows how to play a row
 * backwards, and nothing asks it to (Model_SetSlotPlaybackDirection is only ever given 0 or 1). */
static int plays_on(Check *c, int part, uint32_t from, uint32_t to, uint32_t row)
{
    int known;
    while (!(known = seen(c, part, from, to, row))) {
        const uint32_t *a = command(c, from), *b = command(c, to);
        /* A row begun that the part has nothing in finds it where it is, and from here on it goes by that row's jumps
         * (Model_SeekSlotAnimation, Model_SeekSlotPartAnimation). Rows 1 and 2 are begun without a look at how long they are. */
        for (uint32_t other = 1; other < ROWS; other++)
            if (other != row && (other < 3 || c->longest[other]) && !c->lasts[other][part] && !later(c, from, to, other)) return no(c, "no memory left to look at it");
        if (!a || !b) return ROWS_WRONG;
        if (from != to && !turn_there(c, part, *a, *b)) return ROWS_WRONG;
        for (int steps = 0;; steps++) {
            const uint32_t *word = command(c, to);
            if (!word || steps > STEPS_MOST) return ROWS_WRONG; /* never a frame shown: the game would not come back */
            if (*word & 0x80000000u && (to = next_key(c, to + 1, &row)) == END) return ROWS_WRONG;
            if (to == NONE) return 1;
            from = to;
            if ((to = next_key(c, to + 1, &row)) == END) return ROWS_WRONG;
            if (to == NONE) return 1;
            if (from == to || (*command(c, to) >> 16 & 0xFF)) break; /* a frame between these two */
            if (!turn_there(c, part, *command(c, from), *command(c, to))) return ROWS_WRONG;
        }
    }
    return known > 0 || no(c, "its animation has too many turns");
}

static int plays(Check *c, int part, uint32_t from, uint32_t to, uint32_t row)
{
    if (!plays_on(c, part, from, to, row)) return 0;
    while (c->later_count) {
        const uint64_t state = c->later[--c->later_count];
        if (!plays_on(c, part, (uint32_t)(state >> 32), (uint32_t)(state >> 8) & 0xFFFF, (uint32_t)state & 0xFF)) return 0;
    }
    return 1;
}

/* Every place a row can be begun at (Model_SeekSlotPartAnimation), and what follows. */
static int rows_play(Check *c)
{
    for (int part = 0; part < c->parts; part++) for (uint32_t row = 1; row < ROWS; row++) {
        const uint32_t first = c->first[row][part];
        uint32_t count;
        if (first == NONE) continue;
        if (!command(c, first)) return ROWS_WRONG;
        if (row == 1 && !plays(c, part, first, first, 1)) return 0; /* as it is loaded */
        count = *command(c, first - 1) & 0xFFFF;
        if (!c->lasts[row][part]) continue;
        for (uint32_t entry = 0, at = first; entry < count; entry++, at++) {
            const uint32_t *next;
            if (!plays(c, part, at - 1, at, row)) return 0; /* a row has a word before it (rows_linked) */
            if (!(next = command(c, at + 1))) return ROWS_WRONG;
            if (*next & 0x80000000u) break;
        }
    }
    /* The key a row begins with is written over: by what the turn before it came to, whichever row that is of, or as it is put
     * back (Model_ControlSlotAnimation), which goes by the part's number. */
    for (int part = 0; part < c->parts; part++) for (uint32_t row = 1; row < ROWS; row++) {
        const uint32_t first = c->first[row][part];
        if (first != NONE && !take(c, c->keys + (size_t)(*command(c, first) & 0xFFFF), c->sized[part] || longer(c, part) ? KEY : 3, WRITTEN, "the first key of a row"))
            return 0;
    }
    return 1;
}

/* What keeps a fight from coming to its end (Model_UpdateAnimatedBattle), as far as it shows here. */
static void rows_missing(Check *c)
{
    static const char *const what[] = {[3] = "attack", [4] = "defense's attack", [6] = "falls"};
    for (int row = 3; row <= 6; row++) {
        if (what[row] && !c->longest[row]) odd(c, "its row %d (%s) is empty: a 3D battle waits for it", row, what[row]);
    }
}

/* What the game keeps beside it: the keys a row's start covers, then a color for each normal (Model_AdvanceSlotLoad, 4). */
static int work_area(Check *c)
{
    size_t at = c->image_header ? section(c, c->image_header, 1) : END, first_row = 0, most;
    if (at == END) at = c->image_header ? c->room : ((size_t)(c->w[0] ? c->w[0] : 0xC000) + 3) / 4;
    most = 0;
    for (int row = 1; row < ROWS; row++) {
        size_t words = 0;
        for (int part = 0; part < c->parts; part++) {
            if (c->first[row][part] != NONE) words += longer(c, part) ? 5 : 3;
        }
        if (row == 1) first_row = words;
        if (words > most) most = words;
    }
    if (first_row + (size_t)c->normals + 1 > most) most = first_row + (size_t)c->normals + 1;
    return take(c, at, most, WRITTEN, "its work area");
}

int ModelCheck_Data(const unsigned char *data, size_t bytes, size_t room, int pages, char *why, size_t why_size)
{
    Check c = {0};
    int sound = 0;
    c.why = why, c.why_size = why_size, c.pages = pages, c.normals = -1;
    c.n = bytes / 4, c.room = room / 4, c.bigger = bytes > RECORD_BYTES || pages > 0;
    if (why_size) why[0] = '\0';
    if (c.n < 64 || c.room < c.n) return no(&c, "too short for a model");
    c.w = malloc(c.n * 4);
    c.marks = calloc(c.room, 1);
    c.needs = calloc(c.n, 1);
    c.states = calloc(c.state_room = STATES_FIRST, sizeof(*c.states));
    if (!c.w || !c.marks || !c.needs || !c.states) {
        no(&c, "no memory left to look at it");
    } else {
        memcpy(c.w, data, c.n * 4);
        c.units = c.w[3], c.used = c.units & 0xFF; /* a byte of it */
        if (c.used > UNITS_MOST) c.used = UNITS_MOST;
        if (c.w[0] > bytes && c.bigger) no(&c, "it says it has %u bytes of model data, more than there are", c.w[0]);
        else if (c.w[1] & 1) no(&c, "its flags say that it was worked on already");
        else if (c.used < 3 || c.units > c.n || (c.bigger && c.units > UNITS_MOST)) no(&c, "it has %u units (3 to %d)", c.units, UNITS_MOST);
        else sound = headers(&c) && units(&c) && rows_built(&c) && rows_linked(&c) && rows_play(&c) && work_area(&c);
        if (sound) {
            if (c.w[0] > bytes) odd(&c, "it says it has %u bytes of model data, more than there are", c.w[0]);
            if (c.units != c.used) odd(&c, "it has %u units, of which the game takes %u", c.units, c.used);
            rows_missing(&c);
            if (c.oddities > 1 && c.why_size) snprintf(c.why + strlen(c.why), c.why_size - strlen(c.why), " (and %d more)", c.oddities - 1);
        }
    }
    free(c.w);
    free(c.marks);
    free(c.needs);
    free(c.states);
    free(c.later);
    return sound;
}

/* --- what it covers at rest ----------------------------------------------- */

typedef struct Rest {
    float at[UNITS_MOST][3][4]; /* each part's space to the root's */
    struct { uint32_t source, result, count; int part; } shared[256]; /* corners worked out once, in whose space */
    int shared_count;
} Rest;

/* A place as an animation's key has it: turned as RotMatrixYXZ does, then its columns by the sizes. */
static void key_place(const int16_t *key, int with_size, float m[3][4])
{
    const float unit = 6.28318531f / 4096;
    const float sx = sinf(key[3] * unit), cx = cosf(key[3] * unit), sy = sinf(key[4] * unit), cy = cosf(key[4] * unit), sz = sinf(key[5] * unit), cz = cosf(key[5] * unit);
    m[0][0] = cy * cz + sz * sy * sx, m[0][1] = cz * sy * sx - cy * sz, m[0][2] = cx * sy;
    m[1][0] = sz * cx, m[1][1] = cz * cx, m[1][2] = -sx;
    m[2][0] = sz * cy * sx - sy * cz, m[2][1] = cz * cy * sx + sy * sz, m[2][2] = cx * cy;
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3 && with_size; k++) m[i][k] *= (float)key[6 + k] / 4096;
        m[i][3] = key[i];
    }
}

static int places_at_rest(Check *c, Rest *r)
{
    float own[UNITS_MOST][3][4];
    for (uint32_t i = 0; i < c->coordinate_count; i++) {
        const uint32_t *w = c->w + c->coordinates + 1 + i * COORDINATE;
        const int16_t *turn = (const int16_t *)(const void *)(w + 1);
        for (int k = 0; k < 3; k++) {
            for (int j = 0; j < 3; j++) own[i][k][j] = (float)turn[k * 3 + j] / 4096;
            own[i][k][3] = (float)(int32_t)w[6 + k];
        }
    }
    for (int part = 0; part < c->parts; part++) {
        const uint32_t first = c->first[1][part], place = (c->sequences[part * SEQUENCE] - 0x04000001u) / COORDINATE;
        const uint32_t *word = first == NONE ? NULL : command(c, first);
        uint32_t kind;
        if (!word || *word & 0x80000000u || place >= c->coordinate_count) continue; /* it stays as it was made */
        kind = *word >> 24 & 0x7F;
        if (!readable(c, c->keys + (size_t)(*word & 0xFFFF), sized(c, kind) ? KEY : 3)) return 0;
        key_place((const int16_t *)(const void *)(c->w + c->keys + (*word & 0xFFFF)), sized(c, kind), own[place]);
    }
    for (uint32_t i = 0; i < c->coordinate_count; i++) {
        uint32_t k = i;
        int begun = 0;
        for (;;) { /* up to the root, whose own place is where the game puts the model */
            const uint32_t parent = c->w[c->coordinates + 1 + k * COORDINATE + COORDINATE - 1];
            float was[3][4];
            if (!parent) break;
            memcpy(was, r->at[i], sizeof(was));
            for (int row = 0; row < 3; row++) for (int j = 0; j < 4; j++) {
                r->at[i][row][j] = begun ? (j == 3 ? own[k][row][3] : 0) : own[k][row][j];
                for (int n = 0; n < 3 && begun; n++) r->at[i][row][j] += own[k][row][n] * was[n][j];
            }
            begun = 1;
            k = (parent - c->coordinates - 1) / COORDINATE;
        }
        if (!begun) for (int row = 0; row < 3; row++) for (int j = 0; j < 4; j++) r->at[i][row][j] = row == j;
    }
    return 1;
}

static int corner_at_rest(const Check *c, const Rest *r, int part, uint32_t at, int shared, float out[3])
{
    const int16_t *v;
    if (shared) {
        int i = r->shared_count;
        while (--i >= 0 && !(at >= r->shared[i].result && at < r->shared[i].result + r->shared[i].count * 2)) continue;
        if (i < 0) return 0;
        at = r->shared[i].source + (at - r->shared[i].result), part = r->shared[i].part;
    }
    v = (const int16_t *)(const void *)(c->w + at);
    for (int k = 0; k < 3; k++) out[k] = r->at[part][k][0] * v[0] + r->at[part][k][1] * v[1] + r->at[part][k][2] * v[2] + r->at[part][k][3];
    return 1;
}

static int surface(const float a[3], const float b[3], const float c[3])
{
    const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const float x = u[1] * v[2] - u[2] * v[1], y = u[2] * v[0] - u[0] * v[2], z = u[0] * v[1] - u[1] * v[0];
    return x * x + y * y + z * z >= 4; /* a triangle of one unit */
}

/* Primitive `at` of part `part` (-1 none), as `primitive` had it. */
static void cover(const Check *c, Rest *r, uint32_t head, uint32_t at, int part, float low[3], float high[3])
{
    const uint32_t type = c->w[at] & ~0x800000u, size = c->w[at + 1], low_type = type & 0xFFFF, family = type >> 16 & 0x7F;
    const int shared = type >> 24 == 1, quad = (type & 0xFF) >= 0x11, smooth = (type & 4) != 0, window = (type & 0x200) != 0, corners = quad ? 4 : 3;
    const uint32_t stride = (uint32_t)((quad ? smooth ? 7 : 6 : smooth ? 6 : 5) + window);
    if (type >> 24 > 1 || (part < 0 && (!shared || (!low_type && !family)))) return;
    if (shared && !low_type && !family) {
        if (c->w[at + 2] && r->shared_count < (int)(sizeof(r->shared) / sizeof(r->shared[0]))) {
            r->shared[r->shared_count].count = c->w[at + 2];
            r->shared[r->shared_count].source = section(c, head, 2) + c->w[at + 3] * 2;
            r->shared[r->shared_count].result = section(c, head, 3) + c->w[at + 4] * 2;
            r->shared[r->shared_count++].part = part;
        }
        return;
    }
    if (!has_driver(type >> 24, family, low_type) || !(low_type == 0x9 || low_type == 0xD || low_type == 0x11 || low_type == 0x15 || low_type == 0x209 ||
                                                      low_type == 0x20D || low_type == 0x211 || low_type == 0x215)) return;
    for (uint32_t i = 0; i < (size >> 16 & 0x7FFF); i++) {
        const uint16_t *half = (const uint16_t *)(const void *)(c->w + section(c, head, 1) + c->w[at + 2] + i * stride + window);
        float to[4][3];
        int k, there = 1;
        for (k = 0; k < corners && there; k++)
            there = corner_at_rest(c, r, part, section(c, head, shared ? 3 : 2) + (uint32_t)(smooth ? half[7 + k * 2] : half[(quad ? 8 : 7) + k]) * 2, shared, to[k]);
        if (!there || !(surface(to[0], to[1], to[2]) || (quad && surface(to[1], to[2], to[3])))) continue;
        for (k = 0; k < corners; k++) for (int j = 0; j < 3; j++) {
            if (to[k][j] < low[j]) low[j] = to[k][j];
            if (to[k][j] > high[j]) high[j] = to[k][j];
        }
    }
}

int ModelCheck_Rest(const unsigned char *data, size_t bytes, ModelRest *out)
{
    Check c = {0};
    Rest *r = calloc(1, sizeof(*r));
    char why[200] = "";
    float low[3] = {1e9f, 1e9f, 1e9f}, high[3] = {-1e9f, -1e9f, -1e9f}, middle[3] = {0, 0, 0};
    int parts = 0, sound = 0;
    memset(out, 0, sizeof(*out));
    c.why = why, c.why_size = sizeof(why), c.normals = -1, c.n = bytes / 4, c.room = c.n + 0x10000;
    c.w = malloc(c.n * 4 + 4);
    c.marks = calloc(c.room, 1);
    c.needs = calloc(c.n + 1, 1);
    if (r && c.w && c.marks && c.needs && c.n >= 64) {
        memcpy(c.w, data, c.n * 4);
        c.units = c.w[3], c.used = c.units & 0xFF;
        if (c.used > UNITS_MOST) c.used = UNITS_MOST;
        sound = !(c.w[1] & 1) && c.used >= 3 && c.units <= c.n && headers(&c) && units(&c) && rows_built(&c) && c.coordinate_count <= UNITS_MOST && places_at_rest(&c, r);
    }
    for (uint32_t unit = 1; sound && unit < c.used; unit++) { /* the first is the animation's (Model_InitSlot) */
        const int part = unit + 1 < c.used && unit <= c.coordinate_count ? (int)unit - 1 : -1; /* the last is no part: it has the polygons of shared corners */
        if (!c.w[4 + unit]) continue;
        for (int k = 0; k < 3 && part >= 0; k++) middle[k] += r->at[part][k][3];
        parts += part >= 0;
        for (uint32_t block = c.w[4 + unit]; block != END; block = c.w[block]) {
            uint32_t at = block + 3;
            for (uint32_t i = c.w[block + 2] & 0x7FFF; i; i--, at += 1 + (c.w[at + 1] & 0xFFFF)) cover(&c, r, c.w[block + 1], at, part, low, high);
        }
    }
    sound = sound && parts && high[1] > low[1] && high[1] - low[1] < 1e6f && high[0] - low[0] < 1e6f && high[2] - low[2] < 1e6f;
    for (int k = 0; k < 3 && sound; k++) {
        out->low[k] = (int32_t)floorf(low[k] + 0.5f);
        out->high[k] = (int32_t)floorf(high[k] + 0.5f);
        out->middle[k] = (int32_t)floorf(middle[k] / (float)parts + 0.5f);
    }
    free(c.w);
    free(c.marks);
    free(c.needs);
    free(r);
    return sound;
}

#define SECTOR 2048
#define BANK_SECTOR (224 - 96)      /* of the stages after the model data */
#define NOTES 32                    /* of a bank, all the disc's have as many */
#define SOUND_LAST 0x1101           /* the last of the game's sounds, which a note takes the place of */

int ModelCheck_Record(const unsigned char *data, size_t bytes, size_t room, int pages, char *why, size_t why_size)
{
    const unsigned char *bank = data + bytes + BANK_SECTOR * SECTOR;
    uint32_t notes;
    if (!ModelCheck_Data(data, bytes, room, pages, why, why_size)) return 0;
    memcpy(&notes, bank, sizeof(notes));
    if (notes > NOTES) {
        snprintf(why, why_size, "its bank of sounds has %u notes (%d at most)", (unsigned)notes, NOTES);
        return 0;
    }
    for (uint32_t i = 0; i < notes; i++) {
        const unsigned key = bank[8 + 2 * i] | (unsigned)bank[9 + 2 * i] << 8;
        if (key > SOUND_LAST && key != 0xFFFF) {
            snprintf(why, why_size, "note %u of its bank is sound %u, which the game does not have", (unsigned)i, key);
            return 0;
        }
    }
    return 1;
}
