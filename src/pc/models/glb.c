/* glb.h. Three steps: the file's JSON into a flat list of tokens; what its nodes show, counted and held to the limits; and only
 * then the memory for the scene, filled from the file's binary part through accessors that were checked against it. */
#include "glb.h"
#include <math.h>
#include <png.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JSON_MOST (8u << 20)
#define TOKENS_MOST (1 << 20)
#define DEEP_MOST 64
#define LIST_MOST 65536    /* of any one kind of thing in the file */
/* The work of a whole file, in bytes gone through, a member of an object counting as MEMBER_COST. A small file can have one thing
 * that is long (an object of a hundred thousand members, a number of a million digits, an image) gone to once for each of
 * thousands of nodes, which held the game for minutes. One with 256 MB of images and 16,384 objects takes less than this. */
#define WORK_MOST ((int64_t)GLB_FILE_MOST + (192 << 20))
#define MEMBER_COST 4
#define PLACE_MOST 1e6f    /* a coordinate, in units */

enum { OBJECT, ARRAY, STRING, NUMBER, WORD };
typedef struct Token {
    int kind;
    int from, to; /* its text, without a string's quotes */
    int next;     /* the token after it and all that is in it; an object's members are a STRING and a value each */
    int count;    /* elements of an array */
} Token;

/* The file's lists that are gone to by number: the token of each. */
enum { ACCESSORS, VIEWS, MESHES, NODES, MATERIALS, TEXTURES, SAMPLERS, IMAGES, SKINS, LISTS };
static const char *const list_names[LISTS] = {"accessors", "bufferViews", "meshes", "nodes", "materials", "textures", "samplers", "images", "skins"};

/* What is left out, a bit each. */
enum {
    LEFT_ANIMATIONS = 1, LEFT_SKINS = 2, LEFT_MORPHS = 4, LEFT_LINES = 8, LEFT_MAPS = 16, LEFT_GLOW = 32, LEFT_LARGE = 64, LEFT_EMPTY = 128,
    LEFT_INSTANCES = 256, LEFT_STRIPS = 512, LEFT_HOLDS = 1024, LEFT_TRACKS = 2048
};
static const char *const left_names[] = {
    "its animations", "its skeleton (it stands as it was modelled)", "its shape keys", "its lines and points",
    "textures that are not the base colour (normal, metal, roughness, occlusion)", "light that its materials give off",
    "half the size of images over 2048", "a mesh with no positions", "copies made on the GPU (EXT_mesh_gpu_instancing)", "its triangle strips and fans (only plain triangles are taken)",
    "bones after the fourth that hold a corner", "clips that move no node's place, rotation or scale"};

/* A primitive where a node shows it. */
typedef struct Piece {
    float m[3][4];
    int primitive;   /* its token */
    int material;
    int vertices, indices;
    int flipped;     /* the node mirrors it */
    int order;       /* as the nodes had it: no two are equal, so that every system's qsort has them alike */
    int node, skin;  /* moving: its node (GlbMotion's), and the file's skin or -1 */
} Piece;

typedef struct Reader {
    const char *text;
    int length, at, deep;
    Token *tokens;
    int token_count, token_room;
    const uint8_t *data; /* the binary part */
    size_t data_size;
    int *list[LISTS], list_count[LISTS];
    Piece *pieces;
    int piece_count, piece_room;
    int visited;         /* primitives gone to so far, shown or not */
    int *image_of;       /* each image of the file's: its place in the scene, -1 not used yet */
    int *node_of;        /* moving: each node of the file's: its place in the motion, -1 not in the scene */
    int *bone_of;        /* and each of those that has objects of its own: its bone, -1 none yet */
    unsigned char *moved; /* and whether a clip moves it, or what it hangs from */
    int still;           /* the bone of all that nothing moves, -1 none yet */
    unsigned left;
    int64_t *work;       /* what is left of WORK_MOST, below 0 once it is spent */
    GlbScene *scene;
    char *why;
    size_t why_size;
} Reader;

static int no(Reader *r, const char *format, ...)
{
    va_list arguments;
    if (r->why_size && !r->why[0]) { /* the first thing is the one to know */
        va_start(arguments, format);
        vsnprintf(r->why, r->why_size, format, arguments);
        va_end(arguments);
    }
    return 0;
}

/* 0: the file's work is spent, and it is refused whatever else is found (Glb_Read). */
static int spend(const Reader *r, size_t bytes)
{
    if (*r->work >= 0) *r->work -= (int64_t)bytes;
    return *r->work >= 0;
}

static uint32_t word(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* --- the JSON ------------------------------------------------------------- */

static int blank(const Reader *r, int at)
{
    const char c = r->text[at];
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
static void skip(Reader *r) { while (r->at < r->length && blank(r, r->at)) r->at++; }
static int next_is(Reader *r, char c)
{
    skip(r);
    if (r->at >= r->length || r->text[r->at] != c) return 0;
    r->at++;
    return 1;
}

static int bad(Reader *r) { return no(r, "its JSON is broken at byte %d", r->at); }

static int parse(Reader *r)
{
    const int me = r->token_count;
    Token t = {WORD, 0, 0, 0, 0};
    char c;
    skip(r);
    if (r->at >= r->length) return bad(r);
    if (me == r->token_room) {
        const int room = r->token_room ? r->token_room * 2 : 4096;
        Token *more = room > TOKENS_MOST ? NULL : realloc(r->tokens, (size_t)room * sizeof(*more));
        if (!more) return no(r, "its JSON has too much in it");
        r->tokens = more;
        r->token_room = room;
    }
    r->token_count++;
    c = r->text[r->at];
    t.from = r->at;
    if (c == '{' || c == '[') {
        const char end = c == '{' ? '}' : ']';
        t.kind = c == '{' ? OBJECT : ARRAY;
        r->at++;
        if (++r->deep > DEEP_MOST) return no(r, "its JSON is nested too deep");
        if (!next_is(r, end)) {
            do {
                if (end == '}') {
                    skip(r);
                    if (r->at >= r->length || r->text[r->at] != '"' || !parse(r) || !next_is(r, ':')) return bad(r);
                }
                if (!parse(r)) return 0;
                t.count++;
            } while (next_is(r, ','));
            if (!next_is(r, end)) return bad(r);
        }
        r->deep--;
        t.to = r->at;
    } else if (c == '"') {
        t.kind = STRING;
        t.from = ++r->at;
        while (r->at < r->length && r->text[r->at] != '"') r->at += r->text[r->at] == '\\' ? 2 : 1;
        if (r->at >= r->length) return bad(r);
        t.to = r->at++;
    } else {
        while (r->at < r->length && !blank(r, r->at) && !strchr(",:]}[{\"", r->text[r->at])) r->at++;
        t.to = r->at;
        if (t.to == t.from) return bad(r); /* also a 0 byte, which strchr finds */
        t.kind = c == '-' || (c >= '0' && c <= '9') ? NUMBER : WORD;
    }
    t.next = r->token_count;
    r->tokens[me] = t;
    return 1;
}

static int is(const Reader *r, int token, const char *text)
{
    const Token *t = &r->tokens[token];
    const size_t length = strlen(text);
    return t->kind == STRING && (size_t)(t->to - t->from) == length && !memcmp(r->text + t->from, text, length);
}

/* A member of an object: its token, or -1 (also for `object` -1, for what is no object). */
static int member(const Reader *r, int object, const char *name)
{
    int at;
    if (object < 0 || r->tokens[object].kind != OBJECT) return -1;
    for (at = object + 1; at < r->tokens[object].next && spend(r, MEMBER_COST); at = r->tokens[at + 1].next) {
        if (is(r, at, name)) return at + 1;
    }
    return -1;
}
static int member_of(const Reader *r, int object, const char *name, int kind)
{
    const int at = member(r, object, name);
    return at >= 0 && r->tokens[at].kind == kind ? at : -1;
}
/* How many elements, 0 for what is no array. They are at array + 1 and each one's `next`. */
static int length_of(const Reader *r, int array) { return array >= 0 && r->tokens[array].kind == ARRAY ? r->tokens[array].count : 0; }

/* A number, by hand: strtod goes by the player's language. */
static double number(const Reader *r, int token, double otherwise)
{
    const Token *t;
    double value = 0, scale = 1;
    int at, power = 0, down = 0, digits = 0, minus = 0;
    if (token < 0 || r->tokens[token].kind != NUMBER) return otherwise;
    t = &r->tokens[token];
    at = t->from;
    if (!spend(r, (size_t)(t->to - at))) return NAN;
    if (r->text[at] == '-') at++;
    for (; at < t->to && ((r->text[at] >= '0' && r->text[at] <= '9') || (r->text[at] == '.' && !down)); at++) {
        if (r->text[at] == '.') {
            down = 1;
            continue;
        }
        value = value * 10 + (r->text[at] - '0');
        if (down) scale *= 10;
        if (++digits > 300) return NAN;
    }
    if (!digits) return NAN;
    if (at < t->to && (r->text[at] == 'e' || r->text[at] == 'E')) {
        at++;
        if (at < t->to && (r->text[at] == '-' || r->text[at] == '+')) minus = r->text[at++] == '-';
        if (at == t->to) return NAN;
        for (; at < t->to && r->text[at] >= '0' && r->text[at] <= '9'; at++) power = power < 1000 ? power * 10 + (r->text[at] - '0') : power;
    }
    if (at != t->to) return NAN;
    value = value / scale * pow(10, minus ? -power : power);
    return r->text[t->from] == '-' ? -value : value;
}

/* A whole number from 0 to `most`; without one `otherwise`, and -2 for one that is none of these. */
static int whole(const Reader *r, int token, int most, int otherwise)
{
    double value;
    if (token < 0) return otherwise;
    value = number(r, token, -1);
    return value >= 0 && value <= most && value == (int)value ? (int)value : -2;
}

/* `count` numbers of an array into `out`, which has what they are without it. 0: they are not that many finite ones. */
static int numbers(const Reader *r, int array, float *out, int count)
{
    int at, i;
    if (array < 0) return 1;
    if (length_of(r, array) != count) return 0;
    for (i = 0, at = array + 1; i < count; i++, at = r->tokens[at].next) {
        const double value = number(r, at, NAN);
        if (!(value > -1e12 && value < 1e12)) return 0;
        out[i] = (float)value;
    }
    return 1;
}

/* A thing's name for a message, quoted, with its number. */
static const char *named(const Reader *r, int which, int i, char *out, size_t size)
{
    static const char *const kinds[LISTS] = {"accessor", "buffer view", "mesh", "node", "material", "texture", "sampler", "image", "skeleton"};
    const int name = member_of(r, r->list[which][i], "name", STRING);
    char text[48];
    int k = 0;
    for (; name >= 0 && k < 47 && r->tokens[name].from + k < r->tokens[name].to; k++) {
        const char c = r->text[r->tokens[name].from + k];
        text[k] = c >= ' ' && c < 127 ? c : '?';
    }
    text[k] = 0;
    if (k) snprintf(out, size, "%s %d (%s)", kinds[which], i, text);
    else snprintf(out, size, "%s %d", kinds[which], i);
    return out;
}

/* --- accessors ------------------------------------------------------------ */

typedef struct Values {
    const uint8_t *at;
    size_t stride;
    int count, parts;     /* how many, and numbers in each */
    int component, scaled; /* GL's name of their type; whole numbers that stand for 0 to 1 or -1 to 1 */
} Values;

static int component_size(int component)
{
    switch (component) {
    case 5120: case 5121: return 1;
    case 5122: case 5123: return 2;
    case 5125: case 5126: return 4;
    default: return 0;
    }
}

/* A buffer view: where it lies in the binary part. */
static int view_at(Reader *r, int i, size_t *from, size_t *size, int *stride)
{
    const int token = i >= 0 && i < r->list_count[VIEWS] ? r->list[VIEWS][i] : -1;
    const int most = (int)GLB_FILE_MOST;
    int offset, length;
    if (token < 0) return no(r, "it asks for buffer view %d, which it does not have", i);
    if (member(r, member(r, token, "extensions"), "EXT_meshopt_compression") >= 0) return no(r, "it is compressed (EXT_meshopt_compression): export it without compression");
    offset = whole(r, member(r, token, "byteOffset"), most, 0);
    length = whole(r, member(r, token, "byteLength"), most, -2);
    *stride = whole(r, member(r, token, "byteStride"), 252, 0);
    if (whole(r, member(r, token, "buffer"), 0, -2) != 0) return no(r, "buffer view %d is not of the file's own binary part", i);
    if (offset < 0 || length < 0 || *stride < 0 || (size_t)offset > r->data_size || (size_t)length > r->data_size - (size_t)offset)
        return no(r, "buffer view %d lies outside the file", i);
    *from = (size_t)offset;
    *size = (size_t)length;
    return 1;
}

static int values_of(Reader *r, int i, const char *what, Values *out)
{
    static const char *const types[] = {"SCALAR", "VEC2", "VEC3", "VEC4"};
    const int token = i >= 0 && i < r->list_count[ACCESSORS] ? r->list[ACCESSORS][i] : -1;
    const int type = member(r, token, "type"), scaled = member(r, token, "normalized");
    size_t from, size, start, item;
    int view, offset, stride, k;
    if (token < 0) return no(r, "its %s are accessor %d, which it does not have", what, i);
    if (member(r, token, "sparse") >= 0) return no(r, "accessor %d (%s) is sparse, which is not supported", i, what);
    memset(out, 0, sizeof(*out));
    for (k = 0; k < 4 && type >= 0; k++) if (is(r, type, types[k])) out->parts = k + 1;
    if (type >= 0 && is(r, type, "MAT4")) out->parts = 16;
    out->component = whole(r, member(r, token, "componentType"), 5126, 0);
    out->count = whole(r, member(r, token, "count"), GLB_FILE_MOST, -2);
    out->scaled = scaled >= 0 && r->text[r->tokens[scaled].from] == 't';
    if (!out->parts || out->count < 1 || !component_size(out->component)) return no(r, "accessor %d (%s) is of no known kind", i, what);
    view = whole(r, member(r, token, "bufferView"), LIST_MOST, -2);
    offset = whole(r, member(r, token, "byteOffset"), (int)GLB_FILE_MOST, 0);
    if (view < 0) return no(r, "accessor %d (%s) has no data", i, what);
    if (!view_at(r, view, &from, &size, &stride)) return 0;
    item = (size_t)out->parts * (size_t)component_size(out->component);
    out->stride = stride ? (size_t)stride : item;
    start = offset < 0 ? size + 1 : (size_t)offset;
    /* None of these sums can go past 64 bits: counts and offsets are up to 2^28 and a stride below 2^8; it is
     * done in 64. */
    if (start > size || (uint64_t)(out->count - 1) * out->stride + item > size - start) return no(r, "accessor %d (%s) reads past its data", i, what);
    out->at = r->data + from + start;
    return 1;
}

static float value(const Values *v, int i, int part)
{
    const uint8_t *p = v->at + (size_t)i * v->stride + (size_t)part * (size_t)component_size(v->component);
    float f;
    uint32_t bits;
    switch (v->component) {
    case 5120: f = (float)(int8_t)p[0]; return v->scaled ? f < -127 ? -1 : f / 127 : f;
    case 5121: return v->scaled ? (float)p[0] / 255 : (float)p[0];
    case 5122: f = (float)(int16_t)(p[0] | p[1] << 8); return v->scaled ? f < -32767 ? -1 : f / 32767 : f;
    case 5123: f = (float)(p[0] | p[1] << 8); return v->scaled ? f / 65535 : f;
    case 5125: return (float)word(p);
    default:
        bits = word(p);
        memcpy(&f, &bits, sizeof(f));
        return f;
    }
}

static uint32_t index_at(const Values *v, int i)
{
    const uint8_t *p = v->at + (size_t)i * v->stride;
    return v->component == 5121 ? p[0] : v->component == 5123 ? (uint32_t)(p[0] | p[1] << 8) : word(p);
}

/* --- what is shown -------------------------------------------------------- */

typedef float Matrix[3][4];

static const Matrix to_game = {{GLB_UNITS, 0, 0, 0}, {0, -GLB_UNITS, 0, 0}, {0, 0, -GLB_UNITS, 0}}; /* a half turn: nothing is mirrored */

static void times(Matrix a, Matrix b, Matrix out)
{
    int i, k;
    for (i = 0; i < 3; i++) {
        for (k = 0; k < 4; k++) out[i][k] = a[i][0] * b[0][k] + a[i][1] * b[1][k] + a[i][2] * b[2][k] + (k == 3 ? a[i][3] : 0);
    }
}

static int rounded(float q[4]) /* a turn of length 1. 0: it is none */
{
    const float length = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    int i;
    if (!(length > 1e-6f) || !isfinite(length)) return 0;
    for (i = 0; i < 4; i++) q[i] /= length;
    return 1;
}

static void turn_matrix(const GlbTurn *turn, Matrix out)
{
    const float *t = turn->move, *q = turn->turn, *s = turn->size;
    int i, k;
    out[0][0] = 1 - 2 * (q[1] * q[1] + q[2] * q[2]);
    out[0][1] = 2 * (q[0] * q[1] - q[2] * q[3]);
    out[0][2] = 2 * (q[0] * q[2] + q[1] * q[3]);
    out[1][0] = 2 * (q[0] * q[1] + q[2] * q[3]);
    out[1][1] = 1 - 2 * (q[0] * q[0] + q[2] * q[2]);
    out[1][2] = 2 * (q[1] * q[2] - q[0] * q[3]);
    out[2][0] = 2 * (q[0] * q[2] - q[1] * q[3]);
    out[2][1] = 2 * (q[1] * q[2] + q[0] * q[3]);
    out[2][2] = 1 - 2 * (q[0] * q[0] + q[1] * q[1]);
    for (i = 0; i < 3; i++) {
        for (k = 0; k < 3; k++) out[i][k] *= s[k];
        out[i][3] = t[i];
    }
}

/* A node's place by its parent's; and as what a clip may change, or that it is a matrix, which none may. */
static int node_matrix(Reader *r, int token, Matrix out, GlbTurn *turn, int *fixed)
{
    float all[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const GlbTurn none = {{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}};
    const int matrix = member(r, token, "matrix");
    int i, k;
    *turn = none;
    *fixed = matrix >= 0;
    if (!numbers(r, matrix, all, 16) || !numbers(r, member(r, token, "translation"), turn->move, 3) ||
        !numbers(r, member(r, token, "rotation"), turn->turn, 4) || !numbers(r, member(r, token, "scale"), turn->size, 3)) return 0;
    if (matrix >= 0) {
        for (i = 0; i < 3; i++) for (k = 0; k < 4; k++) out[i][k] = all[k * 4 + i];
        return 1;
    }
    if (!rounded(turn->turn)) return 0;
    turn_matrix(turn, out);
    return 1;
}

static float turned(Matrix m) /* its determinant */
{
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

/* A mesh's primitives, as a node shows them. */
static int show(Reader *r, int mesh, Matrix m, int node, int skin)
{
    const int primitives = mesh >= 0 && mesh < r->list_count[MESHES] ? member(r, r->list[MESHES][mesh], "primitives") : -1;
    int i, at;
    if (mesh < 0 || mesh >= r->list_count[MESHES]) return no(r, "a node shows mesh %d, which it does not have", mesh);
    for (i = 0, at = primitives + 1; i < length_of(r, primitives); i++, at = r->tokens[at].next) {
        const int places = member(r, member(r, at, "attributes"), "POSITION"), indices = member(r, at, "indices");
        const int extensions = member(r, at, "extensions"), mode = whole(r, member(r, at, "mode"), 6, 4);
        Piece *p;
        Values v;
        char name[80];
        if (++r->visited > GLB_PIECES_MOST) return no(r, "it has more than %d objects: join some of them", GLB_PIECES_MOST);
        if (member(r, extensions, "KHR_draco_mesh_compression") >= 0)
            return no(r, "%s is compressed (KHR_draco_mesh_compression): export it without Compression", named(r, MESHES, mesh, name, sizeof(name)));
        if (mode != 4) {
            r->left |= mode == 5 || mode == 6 ? LEFT_STRIPS : LEFT_LINES;
            continue;
        }
        if (places < 0) {
            r->left |= LEFT_EMPTY;
            continue;
        }
        if (member(r, at, "targets") >= 0) r->left |= LEFT_MORPHS;
        if (r->piece_count == r->piece_room) {
            const int room = r->piece_room ? r->piece_room * 2 : 64;
            Piece *more = realloc(r->pieces, (size_t)room * sizeof(*more));
            if (!more) return no(r, "no memory left for it");
            r->pieces = more;
            r->piece_room = room;
        }
        p = &r->pieces[r->piece_count++];
        memcpy(p->m, m, sizeof(p->m));
        p->order = r->piece_count;
        p->primitive = at;
        p->flipped = turned(m) < 0;
        p->node = node;
        p->skin = skin;
        p->material = whole(r, member(r, at, "material"), LIST_MOST, r->list_count[MATERIALS]); /* without one: the plain one after all */
        if (p->material < 0 || p->material > r->list_count[MATERIALS] || (member(r, at, "material") >= 0 && p->material == r->list_count[MATERIALS]))
            return no(r, "%s has a material that the file does not", named(r, MESHES, mesh, name, sizeof(name)));
        if (!values_of(r, whole(r, places, LIST_MOST, -2), "positions", &v)) return 0;
        if (v.parts != 3) return no(r, "the positions of %s are not three numbers each", named(r, MESHES, mesh, name, sizeof(name)));
        p->vertices = v.count;
        if (indices >= 0) {
            if (!values_of(r, whole(r, indices, LIST_MOST, -2), "indices", &v)) return 0;
            if (v.parts != 1 || (v.component != 5121 && v.component != 5123 && v.component != 5125))
                return no(r, "the indices of %s are no whole numbers", named(r, MESHES, mesh, name, sizeof(name)));
        }
        p->indices = v.count - v.count % 3;
        /* Neither sum can pass 2^31: what is added is below 2^26 and what was there is within the limit. */
        r->scene->vertex_count += p->vertices;
        r->scene->index_count += p->indices;
        if (r->scene->index_count > GLB_TRIANGLES_MOST * 3)
            return no(r, "it has more than %d triangles (each object counts as often as it is shown)", GLB_TRIANGLES_MOST);
        if (r->scene->vertex_count > GLB_VERTICES_MOST) return no(r, "it has more than %d vertices", GLB_VERTICES_MOST);
    }
    return 1;
}

typedef struct Visit {
    int node, parent; /* the file's; and the motion's above it */
    Matrix m;
} Visit;

/* The nodes of its scene, from the top. Each is met once: the format gives a node one parent, and so nothing goes round. */
static int walk(Reader *r)
{
    const int scenes = member(r, 0, "scenes"), which = whole(r, member(r, 0, "scene"), LIST_MOST, 0), nodes = r->list_count[NODES];
    Visit *stack = malloc(((size_t)nodes + 1) * sizeof(*stack));
    unsigned char *met = calloc((size_t)nodes + 1, 1);
    int count = 0, i, at, children = -1, above = -1, ok = 0;
    GlbMotion *motion = r->scene->motion;
    if (motion) {
        motion->nodes = calloc((size_t)nodes + 1, sizeof(*motion->nodes));
        r->node_of = malloc(((size_t)nodes + 1) * sizeof(*r->node_of));
        for (i = 0; r->node_of && i < nodes; i++) r->node_of[i] = -1;
    }
    if (!stack || !met || (motion && (!motion->nodes || !r->node_of))) {
        no(r, "no memory left for it");
        goto done;
    }
    for (i = 0, at = scenes + 1; i < length_of(r, scenes); i++, at = r->tokens[at].next) if (i == which) children = member(r, at, "nodes");
    for (;;) {
        Visit now;
        const int top = !count && children >= 0;
        if (top) memcpy(now.m, to_game, sizeof(now.m));
        else if (count) {
            Matrix own;
            GlbTurn turn;
            int skin, mesh, fixed;
            const int token = r->list[NODES][stack[count - 1].node];
            now = stack[--count];
            if (!node_matrix(r, token, own, &turn, &fixed)) {
                char name[80];
                no(r, "%s has no sound place", named(r, NODES, now.node, name, sizeof(name)));
                goto done;
            }
            times(now.m, own, stack[count].m); /* its own place is free now */
            memcpy(now.m, stack[count].m, sizeof(now.m));
            mesh = member(r, token, "mesh");
            skin = member(r, token, "skin");
            if (motion) {
                GlbNode *n = &motion->nodes[motion->node_count];
                n->parent = now.parent;
                n->rest = turn;
                n->fixed = fixed;
                memcpy(n->matrix, own, sizeof(n->matrix));
                above = r->node_of[now.node] = motion->node_count++;
            } else if (skin >= 0) r->left |= LEFT_SKINS;
            if (member(r, member(r, token, "extensions"), "EXT_mesh_gpu_instancing") >= 0) r->left |= LEFT_INSTANCES;
            if (mesh >= 0 && !show(r, whole(r, mesh, LIST_MOST, -2), now.m, above, whole(r, skin, LIST_MOST, -1))) goto done;
            children = member(r, token, "children");
        } else break;
        for (i = 0, at = children + 1; i < length_of(r, children); i++, at = r->tokens[at].next) {
            const int node = whole(r, at, LIST_MOST, -2);
            if (node < 0 || node >= nodes) {
                no(r, "it asks for node %d, which it does not have", node);
                goto done;
            }
            if (met[node]++) {
                no(r, "node %d is in it twice", node);
                goto done;
            }
            stack[count].node = node; /* there is room: each node is here once */
            stack[count].parent = above;
            memcpy(stack[count++].m, now.m, sizeof(now.m));
        }
        children = -1;
    }
    ok = r->scene->index_count ? 1 : no(r, "there are no triangles in it");
done:
    free(stack);
    free(met);
    return ok;
}

/* --- materials and images ------------------------------------------------- */

static float to_screen(float linear) /* sRGB's curve, which the format's colours are without */
{
    linear = linear > 0 ? linear < 1 ? linear : 1 : 0; /* and no NaN */
    return linear <= 0.0031308f ? linear * 12.92f : 1.055f * powf(linear, 1 / 2.4f) - 0.055f;
}

static void halve(GlbImage *image)
{
    const int w = image->w > 1 ? image->w / 2 : 1, h = image->h > 1 ? image->h / 2 : 1;
    int x, y, k;
    for (y = 0; y < h; y++) {
        const uint8_t *above = image->rgba + (size_t)y * 2 * (size_t)image->w * 4;
        const uint8_t *below = image->h > 1 ? above + (size_t)image->w * 4 : above;
        for (x = 0; x < w; x++) {
            const int a = x * 8, b = image->w > 1 ? a + 4 : a;
            for (k = 0; k < 4; k++)
                image->rgba[((size_t)y * (size_t)w + (size_t)x) * 4 + (size_t)k] = (uint8_t)((above[a + k] + above[b + k] + below[a + k] + below[b + k] + 2) / 4);
        }
    }
    image->w = w;
    image->h = h;
}

/* Image `i` of the file into the scene: its place there, or -1. */
static int image_at(Reader *r, int i)
{
    const int token = i >= 0 && i < r->list_count[IMAGES] ? r->list[IMAGES][i] : -1;
    GlbScene *s = r->scene;
    GlbImage *image;
    png_image png;
    size_t from, size, pixels = 0;
    int stride, k;
    char name[80];
    if (token < 0) return no(r, "a texture asks for image %d, which it does not have", i) - 1;
    if (r->image_of[i] >= 0) return r->image_of[i];
    named(r, IMAGES, i, name, sizeof(name));
    if (member(r, token, "uri") >= 0) return no(r, "%s is in a file of its own: export as glTF Binary (.glb)", name) - 1;
    if (!view_at(r, whole(r, member(r, token, "bufferView"), LIST_MOST, -2), &from, &size, &stride) || !spend(r, size)) return -1;
    if (size > 2 && r->data[from] == 0xFF && r->data[from + 1] == 0xD8)
        return no(r, "%s is a JPEG, and only PNG is supported: save it as a PNG (Blender: Image > Save As) and export again", name) - 1;
    if (size > 12 && !memcmp(r->data + from, "RIFF", 4) && !memcmp(r->data + from + 8, "WEBP", 4))
        return no(r, "%s is a WebP, and only PNG is supported: export with Images: Automatic, from PNG files", name) - 1;
    if (s->image_count == GLB_IMAGES_MOST) return no(r, "it uses more than %d images", GLB_IMAGES_MOST) - 1;
    memset(&png, 0, sizeof(png));
    png.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&png, r->data + from, size)) return no(r, "%s is no PNG that can be read: %s", name, png.message) - 1;
    if (png.width > GLB_IMAGE_SIDE * 2 || png.height > GLB_IMAGE_SIDE * 2) {
        png_image_free(&png);
        return no(r, "%s is %u by %u pixels, and %d is the most", name, (unsigned)png.width, (unsigned)png.height, GLB_IMAGE_SIDE * 2) - 1;
    }
    for (k = 0; k < s->image_count; k++) pixels += (size_t)s->images[k].w * (size_t)s->images[k].h;
    for (size = 1; png.width / size > GLB_IMAGE_SIDE || png.height / size > GLB_IMAGE_SIDE; size *= 2) continue; /* what halving leaves of it */
    if (pixels + (size_t)(png.width / size + 1) * (png.height / size + 1) > GLB_PIXELS_MOST + 2 * GLB_IMAGE_SIDE + 1) { /* before it is read */
        png_image_free(&png);
        return no(r, "its images are more than %u MB together", GLB_PIXELS_MOST / 262144u) - 1;
    }
    image = &s->images[s->image_count];
    image->w = (int)png.width;
    image->h = (int)png.height;
    png.format = PNG_FORMAT_RGBA;
    if (!(image->rgba = malloc((size_t)image->w * (size_t)image->h * 4))) {
        png_image_free(&png);
        return no(r, "no memory left for %s", name) - 1;
    }
    s->image_count++; /* Glb_Free has it from here */
    if (!png_image_finish_read(&png, NULL, image->rgba, 0, NULL)) {
        png_image_free(&png);
        return no(r, "%s is no PNG that can be read: %s", name, png.message) - 1;
    }
    while (image->w > GLB_IMAGE_SIDE || image->h > GLB_IMAGE_SIDE) {
        uint8_t *less;
        halve(image);
        if ((less = realloc(image->rgba, (size_t)image->w * (size_t)image->h * 4)) != NULL) image->rgba = less;
        r->left |= LEFT_LARGE;
    }
    return r->image_of[i] = s->image_count - 1;
}

/* A texture's coordinates: which of the vertices' they are, and KHR_texture_transform. */
typedef struct Mapping {
    int set;
    float offset[2], scale[2], turn;
} Mapping;

static int mapping_of(Reader *r, int texture, Mapping *out)
{
    const int moved = member(r, member(r, texture, "extensions"), "KHR_texture_transform");
    memset(out, 0, sizeof(*out));
    out->scale[0] = out->scale[1] = 1;
    out->set = whole(r, member(r, texture, "texCoord"), 7, 0);
    if (moved >= 0) {
        out->set = whole(r, member(r, moved, "texCoord"), 7, out->set);
        out->turn = (float)number(r, member(r, moved, "rotation"), 0);
        if (!numbers(r, member(r, moved, "offset"), out->offset, 2) || !numbers(r, member(r, moved, "scale"), out->scale, 2)) return 0;
    }
    return out->set >= 0 && isfinite(out->turn);
}

static int material_at(Reader *r, int i)
{
    GlbMaterial *m = &r->scene->materials[i];
    const int token = i < r->list_count[MATERIALS] ? r->list[MATERIALS][i] : -1;
    const int rough = member(r, token, "pbrMetallicRoughness"), texture = member(r, rough, "baseColorTexture");
    const int alpha = member(r, token, "alphaMode"), two = member(r, token, "doubleSided");
    static const char *const maps[] = {"normalTexture", "occlusionTexture"};
    float glow[3] = {0, 0, 0};
    char name[80];
    int k;
    for (k = 0; k < 4; k++) m->color[k] = 1;
    m->image = -1;
    m->cutoff = 0.5f;
    if (token < 0) return 1; /* the plain one */
    named(r, MATERIALS, i, name, sizeof(name));
    if (!numbers(r, member(r, rough, "baseColorFactor"), m->color, 4) || !numbers(r, member(r, token, "emissiveFactor"), glow, 3))
        return no(r, "%s has no sound colour", name);
    for (k = 0; k < 3; k++) m->color[k] = to_screen(m->color[k]);
    m->color[3] = m->color[3] > 0 ? m->color[3] < 1 ? m->color[3] : 1 : 0;
    m->alpha = alpha < 0 || is(r, alpha, "OPAQUE") ? GLB_OPAQUE : is(r, alpha, "MASK") ? GLB_MASK : is(r, alpha, "BLEND") ? GLB_BLEND : -1;
    if (m->alpha < 0) return no(r, "%s has an alphaMode that is not known", name);
    m->cutoff = (float)number(r, member(r, token, "alphaCutoff"), 0.5);
    if (!isfinite(m->cutoff)) return no(r, "%s has no sound alphaCutoff", name);
    m->two_sided = two >= 0 && r->text[r->tokens[two].from] == 't';
    m->unlit = member(r, member(r, token, "extensions"), "KHR_materials_unlit") >= 0;
    for (k = 0; k < 2; k++) if (member(r, token, maps[k]) >= 0) r->left |= LEFT_MAPS;
    if (member(r, rough, "metallicRoughnessTexture") >= 0) r->left |= LEFT_MAPS;
    if (member(r, token, "emissiveTexture") >= 0 || glow[0] > 0 || glow[1] > 0 || glow[2] > 0) r->left |= LEFT_GLOW;
    if (texture >= 0) {
        const int number_of = whole(r, member(r, texture, "index"), LIST_MOST, -2);
        const int one = number_of >= 0 && number_of < r->list_count[TEXTURES] ? r->list[TEXTURES][number_of] : -1;
        const int source = whole(r, member(r, one, "source"), LIST_MOST, -2), sampler = whole(r, member(r, one, "sampler"), LIST_MOST, -1);
        static const char *const wraps[2] = {"wrapS", "wrapT"};
        Mapping mapping;
        if (one < 0) return no(r, "%s has a texture that the file does not", name);
        if (source < 0) return no(r, "%s has a texture with no PNG image (an extension's: WebP, Basis)", name);
        if (sampler < -1 || sampler >= r->list_count[SAMPLERS]) return no(r, "%s has a sampler that the file does not", name);
        if (!mapping_of(r, texture, &mapping)) return no(r, "the texture of %s has no sound place", name);
        if ((m->image = image_at(r, source)) < 0) return 0;
        if (sampler >= 0) {
            for (k = 0; k < 2; k++) {
                const int wrap = whole(r, member(r, r->list[SAMPLERS][sampler], wraps[k]), 65535, 10497);
                m->wrap[k] = wrap == 33071 ? GLB_CLAMP : wrap == 33648 ? GLB_MIRROR : GLB_REPEAT;
            }
            m->nearest = whole(r, member(r, r->list[SAMPLERS][sampler], "magFilter"), 65535, 9729) == 9728;
        }
    }
    return 1;
}

/* --- the scene ------------------------------------------------------------ */

static int8_t part_of_127(float value) { return (int8_t)(value > 1 ? 127 : value < -1 ? -127 : lrintf(value * 127)); }

static void put_normal(GlbLook *look, const float n[3])
{
    const float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    int k;
    if (!(length > 0) || !isfinite(length)) { /* none to be had: up */
        look->normal[1] = -127;
        return;
    }
    for (k = 0; k < 3; k++) look->normal[k] = part_of_127(n[k] / length);
}

/* The normals of a piece that has none: each vertex's the mean of its triangles', the large ones counting more. */
static int make_normals(Reader *r, int vertex, int vertices, int index, int indices)
{
    const GlbScene *s = r->scene;
    float (*sums)[3] = calloc((size_t)vertices, sizeof(*sums));
    int i, k;
    if (!sums) return no(r, "no memory left for it");
    for (i = index; i < index + indices; i += 3) {
        const float *a = s->places[s->indices[i]], *b = s->places[s->indices[i + 1]], *c = s->places[s->indices[i + 2]];
        const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        int corner;
        for (corner = 0; corner < 3; corner++) for (k = 0; k < 3; k++) sums[s->indices[i + corner] - (uint32_t)vertex][k] += n[k];
    }
    for (i = 0; i < vertices; i++) put_normal(&s->looks[vertex + i], sums[i]);
    free(sums);
    return 1;
}

/* One of a vertex's attributes that need not be there: 1 with it in `out`, 0 without, -1 broken. */
static int attribute(Reader *r, const Piece *p, const char *name, int least, int most, Values *out)
{
    const int at = member(r, member(r, p->primitive, "attributes"), name);
    if (at < 0) return 0;
    if (!values_of(r, whole(r, at, LIST_MOST, -2), name, out)) return -1;
    if (out->count != p->vertices || out->parts < least || out->parts > most) return no(r, "a mesh's %s do not go with its positions", name) - 1;
    return 1;
}

/* --- what moves ----------------------------------------------------------- */

/* Four digits of an escape, -1 for none. */
static int escaped(const char *from, const char *end)
{
    int code = 0, i;
    if (end - from < 6 || from[0] != '\\' || from[1] != 'u') return -1;
    for (i = 2; i < 6; i++) {
        const char c = from[i];
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) return -1;
        code = code * 16 + digit;
    }
    return code;
}

/* A string as a manifest's is after json.c: UTF-8, its escapes undone, so that the two can be compared. What does not fit is left
 * out by whole characters. */
static void copy_name(const Reader *r, int token, char *out, size_t size)
{
    const char *at = token >= 0 ? r->text + r->tokens[token].from : NULL, *end = token >= 0 ? r->text + r->tokens[token].to : NULL;
    size_t used = 0;
    while (at < end) {
        char one[4];
        size_t length = 1, k;
        int code = escaped(at, end);
        one[0] = *at;
        if (code >= 0) {
            const int low = code >= 0xD800 && code < 0xDC00 ? escaped(at + 6, end) : -1;
            at += 6;
            if (low >= 0xDC00 && low < 0xE000) {
                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                at += 6;
            }
            if (code < 0x80) {
                one[0] = (char)code;
            } else {
                length = code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
                for (k = length; k-- > 1; code >>= 6) one[k] = (char)(0x80 | (code & 0x3F));
                one[0] = (char)((0xF00 >> length & 0xFF) | code);
            }
        } else if (*at == '\\' && end - at > 1) {
            one[0] = at[1] == 'n' || at[1] == 't' || at[1] == 'r' || at[1] == 'b' || at[1] == 'f' ? ' ' : at[1];
            at += 2;
        } else {
            for (at++; at < end && length < 4 && ((unsigned char)*at & 0xC0) == 0x80 && (unsigned char)one[0] >= 0xC0; at++) one[length++] = *at;
        }
        if (length == 1 && (unsigned char)one[0] < ' ') one[0] = '?';
        if (used + length >= size) break;
        memcpy(out + used, one, length);
        used += length;
    }
    out[used] = 0;
}

/* An accessor's numbers, after those there are: where they begin. */
static int put_numbers(Reader *r, const Values *v, size_t *from)
{
    GlbMotion *m = r->scene->motion;
    const size_t count = (size_t)v->count * (size_t)v->parts;
    float *more;
    size_t i;
    if (count > GLB_KEYS_MOST - m->number_count) return no(r, "its clips have more than %u numbers", GLB_KEYS_MOST);
    if (!spend(r, count * 4)) return 0;
    if (!(more = realloc(m->numbers, (m->number_count + count) * sizeof(*more)))) return no(r, "no memory left for its clips");
    m->numbers = more;
    *from = m->number_count;
    for (i = 0; i < count; i++) {
        const float one = value(v, (int)(i / (size_t)v->parts), (int)(i % (size_t)v->parts));
        if (!(one > -1e9f && one < 1e9f)) return no(r, "a clip has a key that is nowhere");
        m->numbers[m->number_count++] = one;
    }
    return 1;
}

/* One channel of a clip: a track, or nothing when it moves no node of the scene. */
static int put_track(Reader *r, int channel, int samplers, const char *clip)
{
    static const char *const paths[] = {"translation", "rotation", "scale"}, *const ways[] = {"STEP", "LINEAR", "CUBICSPLINE"};
    GlbMotion *m = r->scene->motion;
    const int target = member(r, channel, "target"), path = member(r, target, "path"), node = whole(r, member(r, target, "node"), LIST_MOST, -1);
    const int which = whole(r, member(r, channel, "sampler"), length_of(r, samplers) - 1, -2);
    int at = samplers + 1, i, way;
    GlbTrack t = {0}, *more;
    Values times, values;
    for (t.what = 0; t.what < 3 && !(path >= 0 && is(r, path, paths[t.what])); t.what++) continue;
    if (t.what == 3 || node < 0 || node >= r->list_count[NODES] || (t.node = r->node_of[node]) < 0 || m->nodes[t.node].fixed) {
        r->left |= LEFT_TRACKS;
        return 1;
    }
    if (which < 0) return no(r, "the clip %s asks for a sampler that it does not have", clip);
    if (!spend(r, (size_t)which * MEMBER_COST)) return 0;
    for (i = 0; i < which; i++) at = r->tokens[at].next;
    way = member(r, at, "interpolation");
    for (t.how = way < 0 ? GLB_LINE : 0; way >= 0 && t.how < 3 && !is(r, way, ways[t.how]); t.how++) continue;
    if (t.how == 3) return no(r, "the clip %s goes from key to key in a way that is not known", clip);
    if (!values_of(r, whole(r, member(r, at, "input"), LIST_MOST, -2), "a clip's times", &times) ||
        !values_of(r, whole(r, member(r, at, "output"), LIST_MOST, -2), "a clip's keys", &values)) return 0;
    if (times.parts != 1 || values.parts != (t.what == GLB_TURN ? 4 : 3) ||
        (int64_t)values.count != (int64_t)times.count * (t.how == GLB_CURVE ? 3 : 1)) return no(r, "the clip %s has keys that do not go with their times", clip);
    t.count = times.count;
    if (!put_numbers(r, &times, &t.times) || !put_numbers(r, &values, &t.values)) return 0;
    for (i = 0; i < t.count; i++) {
        const float *time = m->numbers + t.times;
        if (time[i] < 0 || (i && time[i] < time[i - 1])) return no(r, "the clip %s has keys that are not in order", clip);
    }
    if (!(m->track_count & (m->track_count - 1))) { /* room for twice as many at each power of two */
        if (!(more = realloc(m->tracks, (size_t)(m->track_count ? m->track_count * 2 : 1) * sizeof(*more)))) return no(r, "no memory left for its clips");
        m->tracks = more;
    }
    m->tracks[m->track_count++] = t;
    r->moved[t.node] = 1;
    return 1;
}

static int put_clips(Reader *r)
{
    GlbMotion *m = r->scene->motion;
    const int animations = member(r, 0, "animations"), count = length_of(r, animations);
    int i, k, at, channel;
    if (!(r->moved = calloc((size_t)m->node_count + 1, 1))) return no(r, "no memory left for it");
    if (count > GLB_CLIPS_MOST) return no(r, "it has %d clips, and %d is the most", count, GLB_CLIPS_MOST);
    if (count && !(m->clips = calloc((size_t)count, sizeof(*m->clips)))) return no(r, "no memory left for its clips");
    for (i = 0, at = animations + 1; i < count; i++, at = r->tokens[at].next) {
        const int channels = member(r, at, "channels"), samplers = member(r, at, "samplers");
        GlbClip *clip = &m->clips[m->clip_count];
        float to = 0;
        copy_name(r, member_of(r, at, "name", STRING), clip->name, sizeof(clip->name));
        clip->first = m->track_count;
        for (k = 0, channel = channels + 1; k < length_of(r, channels); k++, channel = r->tokens[channel].next)
            if (!put_track(r, channel, samplers, clip->name)) return 0;
        clip->count = m->track_count - clip->first;
        if (!clip->count) continue; /* its place in the list goes to the next */
        clip->from = 1e9f;
        for (k = clip->first; k < m->track_count; k++) {
            const float *time = m->numbers + m->tracks[k].times;
            if (time[0] < clip->from) clip->from = time[0];
            if (time[m->tracks[k].count - 1] > to) to = time[m->tracks[k].count - 1];
        }
        clip->length = to - clip->from;
        m->clip_count++;
    }
    for (i = 0; i < m->node_count; i++) if (m->nodes[i].parent >= 0) r->moved[i] |= r->moved[m->nodes[i].parent];
    return 1;
}

static int put_bone(Reader *r, int node, const Values *binds, int i)
{
    GlbMotion *m = r->scene->motion;
    GlbBone *bone;
    int k;
    if (m->bone_count == GLB_BONES_MOST) return no(r, "it has more than %d bones and moving objects", GLB_BONES_MOST) - 1;
    if (!m->bones && !(m->bones = calloc(GLB_BONES_MOST, sizeof(*m->bones)))) return no(r, "no memory left for it") - 1;
    bone = &m->bones[m->bone_count];
    bone->node = node;
    for (k = 0; k < 12; k++) {
        bone->bind[k / 4][k % 4] = binds ? value(binds, i, k % 4 * 4 + k / 4) : k % 5 ? 0 : 1; /* a matrix of the file's is column by column */
        if (!isfinite(bone->bind[k / 4][k % 4])) return no(r, "a bone of its skeleton is nowhere") - 1;
    }
    return m->bone_count++;
}

/* The bones that each piece hangs on. `first`: each skeleton's first, -1 not made yet. */
static int put_bones(Reader *r, int *first)
{
    GlbScene *s = r->scene;
    GlbMotion *m = s->motion;
    GlbTurn *turns;
    float (*bones)[3][4];
    int i, k, at;
    if (!(r->bone_of = malloc(((size_t)m->node_count + 1) * sizeof(*r->bone_of)))) return no(r, "no memory left for it");
    for (i = 0; i < m->node_count; i++) r->bone_of[i] = -1;
    for (i = 0; i < r->piece_count; i++) {
        Piece *p = &r->pieces[i];
        const int attributes = member(r, p->primitive, "attributes");
        if (p->skin < -1 || p->skin >= r->list_count[SKINS]) return no(r, "an object has a skeleton that the file does not");
        if (member(r, attributes, "JOINTS_0") < 0 || member(r, attributes, "WEIGHTS_0") < 0) p->skin = -1;
        if (member(r, attributes, "JOINTS_1") >= 0) r->left |= LEFT_HOLDS;
        if (p->skin >= 0 && first[p->skin] < 0) {
            const int skin = r->list[SKINS][p->skin], joints = member(r, skin, "joints"), binds = member(r, skin, "inverseBindMatrices");
            Values v;
            char name[80];
            if (!length_of(r, joints)) return no(r, "%s has no bones", named(r, SKINS, p->skin, name, sizeof(name)));
            if (binds >= 0 && (!values_of(r, whole(r, binds, LIST_MOST, -2), "a skeleton's places", &v) || v.parts != 16 || v.count < length_of(r, joints)))
                return no(r, "the places of %s do not go with its bones", named(r, SKINS, p->skin, name, sizeof(name)));
            first[p->skin] = m->bone_count;
            for (k = 0, at = joints + 1; k < length_of(r, joints); k++, at = r->tokens[at].next) {
                const int node = whole(r, at, r->list_count[NODES] - 1, -2);
                if (node < 0 || r->node_of[node] < 0) return no(r, "%s has a bone that is not in the scene", named(r, SKINS, p->skin, name, sizeof(name)));
                if (put_bone(r, r->node_of[node], binds >= 0 ? &v : NULL, k) < 0) return 0;
            }
        } else if (p->skin < 0 && r->moved[p->node]) {
            if (r->bone_of[p->node] < 0 && (r->bone_of[p->node] = put_bone(r, p->node, NULL, 0)) < 0) return 0;
        } else if (p->skin < 0 && r->still < 0 && (r->still = put_bone(r, -1, NULL, 0)) < 0) return 0;
    }
    /* A skeleton's corners go where its bones have them, whichever way round that is. */
    turns = malloc((size_t)(m->node_count + 1) * sizeof(*turns));
    bones = malloc((size_t)(m->bone_count + 1) * sizeof(*bones));
    if (turns) Glb_Pose(s, -1, 0, turns);
    if (!turns || !bones || !Glb_Bones(s, turns, bones)) {
        free(turns);
        free(bones);
        return no(r, "no memory left for it");
    }
    for (i = 0; i < r->piece_count; i++) if (r->pieces[i].skin >= 0) r->pieces[i].flipped = turned(bones[first[r->pieces[i].skin]]) < 0;
    free(turns);
    free(bones);
    return 1;
}

/* Which bones hold a piece's corners. */
static int put_holds(Reader *r, const Piece *p, const int *first, int vertex)
{
    GlbHold *hold = r->scene->holds + vertex;
    Values bones, shares;
    int i, k, joints;
    if (p->skin < 0) {
        const int bone = r->moved[p->node] ? r->bone_of[p->node] : r->still;
        for (i = 0; i < p->vertices; i++) {
            hold[i].bone[0] = (uint16_t)bone;
            hold[i].share[0] = 255;
        }
        return 1;
    }
    joints = length_of(r, member(r, r->list[SKINS][p->skin], "joints"));
    if (attribute(r, p, "JOINTS_0", 4, 4, &bones) <= 0 || attribute(r, p, "WEIGHTS_0", 4, 4, &shares) <= 0) return no(r, "a mesh's bones do not go with its positions");
    for (i = 0; i < p->vertices; i++) {
        float share[4], sum = 0;
        int most = 0, left = 255;
        for (k = 0; k < 4; k++) {
            const float w = value(&shares, i, k), bone = value(&bones, i, k);
            share[k] = w > 0 && w < 1e6f ? w : 0;
            sum += share[k];
            if (share[k] > share[most]) most = k;
            if (share[k] > 0 && !(bone >= 0 && bone < (float)joints)) return no(r, "a corner hangs on a bone that its skeleton does not have");
            hold[i].bone[k] = (uint16_t)(first[p->skin] + (share[k] > 0 ? (int)bone : 0));
        }
        if (!(sum > 0)) share[0] = sum = 1;
        for (k = 0; k < 4; k++) left -= hold[i].share[k] = (uint8_t)(share[k] / sum * 255);
        hold[i].share[most] = (uint8_t)(hold[i].share[most] + left);
    }
    return 1;
}

static float curve(const float *v, int parts, int key, int part, float share, float span)
{
    const float a = v[(key * 3 + 1) * parts + part], out = v[(key * 3 + 2) * parts + part] * span;
    const float b = v[(key * 3 + 4) * parts + part], in = v[(key * 3 + 3) * parts + part] * span, s2 = share * share, s3 = s2 * share;
    return (2 * s3 - 3 * s2 + 1) * a + (s3 - 2 * s2 + share) * out + (3 * s2 - 2 * s3) * b + (s3 - s2) * in;
}

static void turn_between(const float a[4], const float b[4], float share, float out[4])
{
    float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3], one = 1 - share, other = share;
    const float sign = dot < 0 ? -1.0f : 1.0f;
    float made[4];
    int k;
    dot *= sign;
    if (dot < 0.9995f) {
        const float angle = acosf(dot), whole_sin = sinf(angle);
        one = sinf(one * angle) / whole_sin;
        other = sinf(other * angle) / whole_sin;
    }
    for (k = 0; k < 4; k++) made[k] = one * a[k] + other * sign * b[k];
    if (!rounded(made)) memcpy(made, a, sizeof(made));
    memcpy(out, made, sizeof(made));
}

void Glb_Pose(const GlbScene *scene, int clip, float seconds, GlbTurn *out)
{
    const GlbMotion *m = scene->motion;
    const GlbClip *c = clip >= 0 && clip < m->clip_count ? &m->clips[clip] : NULL;
    int i, k;
    for (i = 0; i < m->node_count; i++) out[i] = m->nodes[i].rest;
    if (!c) return;
    seconds = c->from + (seconds > 0 ? seconds < c->length ? seconds : c->length : 0); /* and no NaN */
    for (i = c->first; i < c->first + c->count; i++) {
        const GlbTrack *t = &m->tracks[i];
        const float *times = m->numbers + t->times, *values = m->numbers + t->values;
        const int parts = t->what == GLB_TURN ? 4 : 3;
        float *to = t->what == GLB_MOVE ? out[t->node].move : t->what == GLB_TURN ? out[t->node].turn : out[t->node].size, share = 0, made[4];
        int low = 0, high = t->count - 1, on;
        while (low < high) { /* the last key that is not after it */
            const int half = (low + high + 1) / 2;
            if (times[half] <= seconds) low = half;
            else high = half - 1;
        }
        on = low + 1 < t->count && seconds > times[low] && times[low + 1] > times[low];
        if (on) share = (seconds - times[low]) / (times[low + 1] - times[low]);
        if (t->how == GLB_CURVE) {
            for (k = 0; k < parts; k++) made[k] = on ? curve(values, parts, low, k, share, times[low + 1] - times[low]) : values[(low * 3 + 1) * parts + k];
        } else if (on && t->how == GLB_LINE && t->what == GLB_TURN) {
            turn_between(values + low * parts, values + (low + 1) * parts, share, made);
        } else {
            for (k = 0; k < parts; k++) {
                const float a = values[low * parts + k];
                made[k] = on && t->how == GLB_LINE ? a + (values[(low + 1) * parts + k] - a) * share : a;
            }
        }
        if (t->what != GLB_TURN || rounded(made)) memcpy(to, made, (size_t)parts * sizeof(*to));
    }
}

void Glb_Between(const GlbScene *scene, const GlbTurn *from, GlbTurn *to, float share)
{
    int i, k;
    for (i = 0; i < scene->motion->node_count; i++) {
        for (k = 0; k < 3; k++) {
            to[i].move[k] = from[i].move[k] + (to[i].move[k] - from[i].move[k]) * share;
            to[i].size[k] = from[i].size[k] + (to[i].size[k] - from[i].size[k]) * share;
        }
        turn_between(from[i].turn, to[i].turn, share, to[i].turn);
    }
}

int Glb_Bones(const GlbScene *scene, const GlbTurn *turns, float (*out)[3][4])
{
    static const Matrix none = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    const GlbMotion *m = scene->motion;
    Matrix *nodes = malloc(((size_t)m->node_count + 1) * sizeof(*nodes)), game, own;
    int i;
    if (!nodes) return 0;
    memcpy(game, to_game, sizeof(game));
    for (i = 0; i < m->node_count; i++) {
        if (m->nodes[i].fixed) memcpy(own, m->nodes[i].matrix, sizeof(own));
        else turn_matrix(&turns[i], own);
        times(m->nodes[i].parent >= 0 ? nodes[m->nodes[i].parent] : game, own, nodes[i]);
    }
    for (i = 0; i < m->bone_count; i++) {
        if (m->bones[i].node < 0) {
            memcpy(out[i], none, sizeof(none));
            continue;
        }
        memcpy(own, m->bones[i].bind, sizeof(own));
        times(nodes[m->bones[i].node], own, out[i]);
    }
    free(nodes);
    return 1;
}

/* Where a corner is with these bones. */
static void placed(const GlbScene *s, const float (*bones)[3][4], int vertex, float out[3])
{
    const float *at = s->places[vertex];
    const GlbHold *hold = &s->holds[vertex];
    int i, k;
    for (k = 0; k < 3; k++) {
        out[k] = 0;
        for (i = 0; i < 4; i++) {
            const float *row = bones[hold->bone[i]][k];
            if (hold->share[i]) out[k] += (row[0] * at[0] + row[1] * at[1] + row[2] * at[2] + row[3]) * (float)hold->share[i] / 255;
        }
    }
}

int Glb_Reach(const GlbScene *scene, const float (*bones)[3][4], float low[3], float high[3])
{
    int i, k;
    for (k = 0; k < 3; k++) low[k] = PLACE_MOST, high[k] = -PLACE_MOST;
    for (i = 0; i < scene->vertex_count; i++) {
        float at[3];
        placed(scene, bones, i, at);
        for (k = 0; k < 3; k++) {
            if (!(at[k] >= -PLACE_MOST && at[k] <= PLACE_MOST)) return 0;
            low[k] = at[k] < low[k] ? at[k] : low[k];
            high[k] = at[k] > high[k] ? at[k] : high[k];
        }
    }
    return 1;
}

/* A piece's vertices and indices into the scene, from `vertex` and `index` on. */
static int put_piece(Reader *r, const Piece *p, int vertex, int index)
{
    GlbScene *s = r->scene;
    const int indices = member(r, p->primitive, "indices"), token = p->material < r->list_count[MATERIALS] ? r->list[MATERIALS][p->material] : -1;
    const int texture = member(r, member(r, token, "pbrMetallicRoughness"), "baseColorTexture");
    Values at, normals, uvs, colors, order;
    Mapping mapping;
    int has_normals, has_uvs, has_colors, i, k;
    const int own = s->motion && (p->skin >= 0 || r->moved[p->node]); /* its bones place it, and turn its normals */
    float turn_sin, turn_cos;
    char set[16];
    if (!values_of(r, whole(r, member(r, member(r, p->primitive, "attributes"), "POSITION"), LIST_MOST, -2), "positions", &at)) return 0;
    if (!mapping_of(r, texture, &mapping)) return no(r, "a texture has no sound place");
    snprintf(set, sizeof(set), "TEXCOORD_%d", mapping.set);
    if ((has_normals = attribute(r, p, "NORMAL", 3, 3, &normals)) < 0 || (has_uvs = attribute(r, p, set, 2, 2, &uvs)) < 0 ||
        (has_colors = attribute(r, p, "COLOR_0", 3, 4, &colors)) < 0) return 0;
    turn_sin = sinf(mapping.turn);
    turn_cos = cosf(mapping.turn);
    for (i = 0; i < p->vertices; i++) {
        const float x = value(&at, i, 0), y = value(&at, i, 1), z = value(&at, i, 2);
        float *place = s->places[vertex + i];
        GlbLook *look = &s->looks[vertex + i];
        for (k = 0; k < 3; k++) {
            place[k] = own ? k == 0 ? x : k == 1 ? y : z : p->m[k][0] * x + p->m[k][1] * y + p->m[k][2] * z + p->m[k][3];
            if (!(place[k] >= -PLACE_MOST && place[k] <= PLACE_MOST)) return no(r, "a vertex lies more than %d metres away, or nowhere", (int)PLACE_MOST / GLB_UNITS);
            if (place[k] < s->low[k]) s->low[k] = place[k];
            if (place[k] > s->high[k]) s->high[k] = place[k];
        }
        if (has_normals) { /* by the matrix's cofactors: a stretched object's stay upright on it */
            const float n[3] = {value(&normals, i, 0), value(&normals, i, 1), value(&normals, i, 2)};
            float out[3];
            for (k = 0; own && k < 3; k++) out[k] = n[k];
            for (k = 0; !own && k < 3; k++) {
                const float *a = p->m[(k + 1) % 3], *b = p->m[(k + 2) % 3];
                out[k] = n[0] * (a[1] * b[2] - a[2] * b[1]) + n[1] * (a[2] * b[0] - a[0] * b[2]) + n[2] * (a[0] * b[1] - a[1] * b[0]);
                if (p->flipped) out[k] = -out[k];
            }
            put_normal(look, out);
        }
        if (has_uvs) {
            const float u = value(&uvs, i, 0) * mapping.scale[0], v = value(&uvs, i, 1) * mapping.scale[1];
            look->uv[0] = turn_cos * u + turn_sin * v + mapping.offset[0];
            look->uv[1] = turn_cos * v - turn_sin * u + mapping.offset[1];
            for (k = 0; k < 2; k++) if (!(look->uv[k] > -1e6f && look->uv[k] < 1e6f)) look->uv[k] = 0;
        }
        for (k = 0; k < 4; k++) {
            const float c = has_colors && k < colors.parts ? value(&colors, i, k) : 1;
            look->color[k] = (uint8_t)lrintf((k < 3 ? to_screen(c) : c > 0 ? c < 1 ? c : 1 : 0) * 255);
        }
    }
    if (indices >= 0 && !values_of(r, whole(r, indices, LIST_MOST, -2), "indices", &order)) return 0;
    for (i = 0; i < p->indices; i++) {
        const uint32_t one = indices >= 0 ? index_at(&order, i) : (uint32_t)i;
        if (one >= (uint32_t)p->vertices) return no(r, "a triangle has vertex %u of %d", (unsigned)one, p->vertices);
        s->indices[index + (p->flipped && i % 3 ? i - i % 3 + 3 - i % 3 : i)] = (uint32_t)vertex + one;
    }
    if (has_normals || !make_normals(r, vertex, p->vertices, index, p->indices)) return has_normals;
    /* Of triangles that go round the other way only once their bones have turned them inside out. */
    for (i = vertex; own && p->flipped && i < vertex + p->vertices; i++) for (k = 0; k < 3; k++) s->looks[i].normal[k] = (int8_t)-s->looks[i].normal[k];
    return 1;
}

/* The pieces in the order they are drawn: opaque ones by material, so that each is one draw, then those that blend. */
static const GlbMaterial *sorting;
static int before(const void *a, const void *b)
{
    const Piece *p = a, *q = b;
    const int blends = (sorting[p->material].alpha == GLB_BLEND) - (sorting[q->material].alpha == GLB_BLEND);
    return blends ? blends : p->material != q->material ? p->material - q->material : p->primitive != q->primitive ? p->primitive - q->primitive : p->order - q->order;
}

static int build(Reader *r)
{
    GlbScene *s = r->scene;
    const int materials = r->list_count[MATERIALS] + 1;
    int i, k, vertex = 0, index = 0, *skeletons = NULL;
    float (*bones)[3][4] = NULL;
    unsigned char *used;
    s->materials = calloc((size_t)materials, sizeof(*s->materials));
    s->material_count = materials;
    s->images = calloc(GLB_IMAGES_MOST, sizeof(*s->images));
    s->places = calloc((size_t)s->vertex_count, sizeof(*s->places));
    s->looks = calloc((size_t)s->vertex_count, sizeof(*s->looks));
    s->indices = malloc((size_t)s->index_count * sizeof(*s->indices));
    s->parts = calloc((size_t)r->piece_count, sizeof(*s->parts));
    r->image_of = malloc(((size_t)r->list_count[IMAGES] + 1) * sizeof(*r->image_of));
    used = calloc((size_t)materials, 1);
    if (!s->materials || !s->images || !s->places || !s->looks || !s->indices || !s->parts || !r->image_of || !used) {
        free(used);
        return no(r, "no memory left for it");
    }
    for (i = 0; i < r->list_count[IMAGES]; i++) r->image_of[i] = -1;
    for (i = 0; i < r->piece_count; i++) used[r->pieces[i].material] = 1;
    for (i = 0; i < materials; i++) {
        if (used[i] && !material_at(r, i)) {
            free(used);
            return 0;
        }
    }
    free(used);
    if (s->motion) {
        GlbTurn *turns = NULL;
        int ok;
        s->holds = calloc((size_t)s->vertex_count, sizeof(*s->holds));
        skeletons = malloc(((size_t)r->list_count[SKINS] + 1) * sizeof(*skeletons));
        for (i = 0; skeletons && i < r->list_count[SKINS]; i++) skeletons[i] = -1;
        ok = s->holds && skeletons ? put_clips(r) && put_bones(r, skeletons) : no(r, "no memory left for it");
        if (ok) {
            turns = malloc((size_t)(s->motion->node_count + 1) * sizeof(*turns));
            bones = malloc((size_t)(s->motion->bone_count + 1) * sizeof(*bones));
            if (turns) Glb_Pose(s, -1, 0, turns);
            ok = turns && bones && Glb_Bones(s, turns, bones) ? 1 : no(r, "no memory left for it");
            free(turns);
        }
        if (!ok) goto failed;
    }
    sorting = s->materials;
    qsort(r->pieces, (size_t)r->piece_count, sizeof(*r->pieces), before);
    for (k = 0; k < 3; k++) s->low[k] = PLACE_MOST, s->high[k] = -PLACE_MOST;
    for (i = 0; i < r->piece_count; i++) {
        const Piece *p = &r->pieces[i];
        GlbPart *part = s->part_count ? &s->parts[s->part_count - 1] : NULL;
        if (!put_piece(r, p, vertex, index) || (s->motion && !put_holds(r, p, skeletons, vertex))) goto failed;
        if (!part || part->material != p->material || s->materials[p->material].alpha == GLB_BLEND) {
            part = &s->parts[s->part_count++];
            part->first = index;
            part->material = p->material;
        }
        part->count += p->indices;
        vertex += p->vertices;
        index += p->indices;
    }
    for (i = 0; i < s->part_count; i++) {
        GlbPart *part = &s->parts[i];
        for (k = 0; k < 3; k++) {
            float low = PLACE_MOST, high = -PLACE_MOST;
            int n;
            for (n = part->first; n < part->first + part->count; n++) {
                float there[3], at = s->places[s->indices[n]][k];
                if (bones) {
                    placed(s, (const float (*)[3][4])bones, (int)s->indices[n], there);
                    at = there[k];
                }
                low = at < low ? at : low;
                high = at > high ? at : high;
            }
            part->centre[k] = (low + high) / 2;
        }
    }
    s->bytes = sizeof(*s) + (size_t)s->vertex_count * (sizeof(*s->places) + sizeof(*s->looks)) + (size_t)s->index_count * sizeof(*s->indices);
    for (i = 0; i < s->image_count; i++) s->bytes += (size_t)s->images[i].w * (size_t)s->images[i].h * 4;
    if (s->motion) {
        s->bytes += sizeof(*s->motion) + (size_t)s->vertex_count * sizeof(*s->holds) + s->motion->number_count * sizeof(float) +
                    (size_t)s->motion->node_count * sizeof(GlbNode) + (size_t)s->motion->track_count * sizeof(GlbTrack) + GLB_BONES_MOST * sizeof(GlbBone);
        if (!Glb_Reach(s, (const float (*)[3][4])bones, s->low, s->high)) {
            no(r, "a vertex lies more than %d metres away, or nowhere", (int)PLACE_MOST / GLB_UNITS);
            goto failed;
        }
    }
    free(bones);
    free(skeletons);
    return 1;
failed:
    free(bones);
    free(skeletons);
    return 0;
}

/* What the file cannot be read without, but for what is read here. */
static int requirements(Reader *r)
{
    static const char *const known[] = {"KHR_materials_unlit", "KHR_texture_transform", "KHR_mesh_quantization"};
    const int required = member(r, 0, "extensionsRequired"), asset = member(r, 0, "asset"), version = member(r, asset, "version");
    int i, at;
    size_t k;
    if (version < 0 || r->tokens[version].kind != STRING || r->text[r->tokens[version].from] != '2') return no(r, "it is not glTF 2.0");
    for (i = 0, at = required + 1; i < length_of(r, required); i++, at = r->tokens[at].next) {
        const Token *t = &r->tokens[at];
        for (k = 0; k < sizeof(known) / sizeof(known[0]) && !is(r, at, known[k]); k++) continue;
        if (k < sizeof(known) / sizeof(known[0])) continue;
        return no(r, "it needs the extension %.*s, which is not supported%s", t->to - t->from > 60 ? 60 : t->to - t->from, r->text + t->from,
                  is(r, at, "KHR_draco_mesh_compression") ? ": export it without Compression" : "");
    }
    if (!r->scene->motion && length_of(r, member(r, 0, "animations"))) r->left |= LEFT_ANIMATIONS;
    return 1;
}

static int lists(Reader *r)
{
    int which, i, at;
    for (which = 0; which < LISTS; which++) {
        const int array = member(r, 0, list_names[which]), count = length_of(r, array);
        if (count >= LIST_MOST || (which == MATERIALS && count > GLB_MATERIALS_MOST))
            return no(r, "it has %d %s, and %d is the most", count, list_names[which], which == MATERIALS ? GLB_MATERIALS_MOST : LIST_MOST - 1);
        if (!(r->list[which] = malloc(((size_t)count + 1) * sizeof(int)))) return no(r, "no memory left for it");
        for (i = 0, at = array + 1; i < count; i++, at = r->tokens[at].next) r->list[which][i] = at;
        r->list_count[which] = count;
    }
    return 1;
}

/* The file's two chunks, the JSON and the binary part. `size` of its `all` bytes are here: no less than Glb_Head's. */
static int chunks(Reader *r, const uint8_t *bytes, size_t size, size_t all)
{
    size_t length, at;
    if (size < 20 || word(bytes) != 0x46546C67u) return no(r, "it is no .glb file (glTF Binary)");
    if (word(bytes + 4) != 2) return no(r, "it is glTF %u, and 2 is what is supported", (unsigned)word(bytes + 4));
    if (all > GLB_FILE_MOST) return no(r, "it is larger than %u MB", GLB_FILE_MOST >> 20);
    if (word(bytes + 8) > all) return no(r, "it is cut short");
    length = word(bytes + 12);
    if (word(bytes + 16) != 0x4E4F534Au || length > size - 20) return no(r, "its JSON is not where it belongs");
    if (length > JSON_MOST) return no(r, "its JSON is larger than %u MB", JSON_MOST >> 20);
    r->text = (const char *)bytes + 20;
    r->length = (int)length;
    at = 20 + length;
    if (at <= size && size - at >= 8 && word(bytes + at + 4) == 0x004E4942u) {
        if (word(bytes + at) > all - at - 8) return no(r, "it is cut short");
        r->data = bytes + at + 8;
        r->data_size = word(bytes + at);
    }
    return 1;
}

/* About what the scene will take, of what `walk` counted and the images' own words of how large they are. */
static size_t memory_of(Reader *r, const uint8_t *bytes, GlbLookIn look, void *file)
{
    const GlbScene *s = r->scene;
    size_t memory = sizeof(*s) + (size_t)s->vertex_count * (sizeof(*s->places) + sizeof(*s->looks) + (s->motion ? sizeof(*s->holds) : 0)) +
                    (size_t)s->index_count * sizeof(*s->indices);
    const size_t data = 28 + (size_t)word(bytes + 12);
    unsigned char *seen = calloc((size_t)r->list_count[IMAGES] + 1, 1);
    int i;
    for (i = 0; seen && i < r->piece_count; i++) {
        const int m = r->pieces[i].material, token = m >= 0 && m < r->list_count[MATERIALS] ? r->list[MATERIALS][m] : -1;
        const int texture = member(r, member(r, token, "pbrMetallicRoughness"), "baseColorTexture"), at = whole(r, member(r, texture, "index"), LIST_MOST, -2);
        const int image = whole(r, member(r, at >= 0 && at < r->list_count[TEXTURES] ? r->list[TEXTURES][at] : -1, "source"), LIST_MOST, -2);
        size_t from, size, w, h;
        uint8_t head[24];
        char why[200] = "";
        Reader quiet = *r; /* what is wrong with an image is told as it is read */
        int stride;
        if (texture < 0 || image < 0 || image >= r->list_count[IMAGES] || seen[image]) continue;
        seen[image] = 1;
        quiet.why = why, quiet.why_size = sizeof(why);
        if (!view_at(&quiet, whole(r, member(r, r->list[IMAGES][image], "bufferView"), LIST_MOST, -2), &from, &size, &stride)) continue;
        if (size < sizeof(head) || !look(file, data + from, head, sizeof(head)) || memcmp(head + 12, "IHDR", 4)) continue;
        w = (size_t)head[18] << 8 | head[19] | (size_t)(head[16] | head[17]) << 16;
        h = (size_t)head[22] << 8 | head[23] | (size_t)(head[20] | head[21]) << 16;
        if (w > GLB_IMAGE_SIDE * 2 || h > GLB_IMAGE_SIDE * 2) continue; /* it will be refused */
        for (; w > GLB_IMAGE_SIDE || h > GLB_IMAGE_SIDE; h = h > 1 ? h / 2 : 1) w = w > 1 ? w / 2 : 1;
        memory += w * h * 4;
    }
    free(seen);
    return memory;
}

/* `count`: only how many triangles there are, into it, from what Glb_Head says is needed. */
static GlbScene *read_file(const void *bytes, size_t size, size_t all, char *why, size_t why_size, int moving, int *count, GlbLookIn look, void *file, size_t *memory)
{
    Reader r = {0};
    int64_t work = WORK_MOST;
    GlbScene *made;
    int i, ok;
    r.work = &work;
    r.why = why;
    r.why_size = why_size;
    if (why_size) why[0] = 0;
    r.still = -1;
    if (!(r.scene = calloc(1, sizeof(*r.scene))) || (moving && !(r.scene->motion = calloc(1, sizeof(*r.scene->motion))))) {
        no(&r, "no memory left for it");
        free(r.scene);
        return NULL;
    }
    ok = chunks(&r, bytes, size, all) && parse(&r);
    if (ok && (r.tokens[0].kind != OBJECT)) ok = bad(&r);
    ok = ok && requirements(&r) && lists(&r) && walk(&r) && (count || build(&r));
    if (work < 0) { /* and not for what was not found any more */
        if (why_size) why[0] = 0;
        ok = no(&r, "it would take too long to read: something in it is very long and used over and over");
    }
    made = r.scene;
    if (ok && count && memory) *memory = memory_of(&r, bytes, look, file);
    for (i = 0; ok && i < (int)(sizeof(left_names) / sizeof(left_names[0])); i++) {
        const size_t used = strlen(made->left_out);
        if (r.left >> i & 1) snprintf(made->left_out + used, sizeof(made->left_out) - used, "%s%s", used ? ", " : "", left_names[i]);
    }
    for (i = 0; i < LISTS; i++) free(r.list[i]);
    free(r.tokens);
    free(r.pieces);
    free(r.image_of);
    free(r.node_of);
    free(r.bone_of);
    free(r.moved);
    if (ok && !count) return made;
    if (count) *count = ok ? made->index_count / 3 : 0;
    Glb_Free(made);
    return NULL;
}

GlbScene *Glb_Read(const void *bytes, size_t size, char *why, size_t why_size) { return read_file(bytes, size, size, why, why_size, 0, NULL, NULL, NULL, NULL); }
GlbScene *Glb_ReadMoving(const void *bytes, size_t size, char *why, size_t why_size) { return read_file(bytes, size, size, why, why_size, 1, NULL, NULL, NULL, NULL); }

size_t Glb_Head(const void *bytes, size_t all)
{
    const uint8_t *head = bytes;
    size_t length;
    if (all < 20 || word(head) != 0x46546C67u || (length = word(head + 12)) > JSON_MOST || length > all - 20) return 0;
    return length + 28 < all ? length + 28 : all;
}

int Glb_Count(const void *head, size_t size, size_t all, GlbLookIn look, void *file, size_t *memory, char *why, size_t why_size)
{
    int count = 0;
    read_file(head, size, all, why, why_size, 1, &count, look, file, memory);
    return count;
}

void Glb_Free(GlbScene *scene)
{
    int i;
    if (!scene) return;
    for (i = 0; scene->images && i < scene->image_count; i++) free(scene->images[i].rgba);
    free(scene->images);
    free(scene->materials);
    free(scene->places);
    free(scene->looks);
    free(scene->indices);
    free(scene->parts);
    if (scene->motion) {
        free(scene->motion->nodes);
        free(scene->motion->bones);
        free(scene->motion->tracks);
        free(scene->motion->clips);
        free(scene->motion->numbers);
        free(scene->motion);
    }
    free(scene->holds);
    free(scene);
}
