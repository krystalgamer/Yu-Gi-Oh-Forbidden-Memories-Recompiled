/* src/pc/models/model_check.c: a small model made here, that it takes, and the same with one thing wrong at a time, which it
 * says; then with any word changed to anything, where it only has to come back (the sanitizers' builds see where it reads). */
#include "pc/models/model_check.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WORDS = 1024, ROOM = 1200, COORDINATE_PARENT = 20 };
#define TOP 0x80000000u
static uint32_t w[WORDS];
/* where its things are */
static unsigned headers, animated, plain, shared, first_block, polygons_block, shared_block, sequence, kinds, commands, keys, places, corners, normals,
    results, lit, plain_records, shared_records, picture_header, picture_block, pixels, end;

static unsigned put(unsigned at, unsigned count, const uint32_t *values)
{
    memcpy(w + at, values, count * 4);
    return at + count;
}
#define PUT(at, ...) put(at, sizeof((uint32_t[]){__VA_ARGS__}) / 4, (uint32_t[]){__VA_ARGS__})
#define TO(at) (0x80000000u | (at))
#define RECORD_AND_MORE (0x100000u) /* the most model data there is */

static void make(void)
{
    unsigned at;
    memset(w, 0, sizeof(w));
    headers = 16, animated = 17, plain = 23, shared = 28, picture_header = 34;
    first_block = 40, picture_block = 60, polygons_block = 80, shared_block = 90;
    kinds = 120, commands = 130, keys = 150, places = 200, corners = 300, normals = 320, results = 340, lit = 360;
    plain_records = 400, shared_records = 420, pixels = 500, end = 700;
    PUT(headers, 4);
    PUT(animated, 5, 5, TO(kinds), TO(commands), TO(keys), TO(places));
    PUT(plain, 4, TO(plain_records), TO(corners), TO(normals), TO(places));
    PUT(shared, 5, TO(shared_records), TO(corners), TO(results), TO(normals), TO(lit));
    PUT(picture_header, 2, TO(pixels), TO(pixels + 64));
    PUT(0, end * 4, 0, headers, 3, first_block, polygons_block, 0);
    /* its first unit: the animation, one part of it; then a picture with its palette */
    sequence = PUT(first_block, picture_block, animated, TOP | 1, 0x03800000, TOP | 1 << 16 | 8);
    PUT(sequence, 0x04000001, 1 << 16 | 7, 0, 0xFFFF1000, 0, 0, 1);
    PUT(picture_block, 0xFFFFFFFF, picture_header, TOP | 1, 0x02000001, TOP | 1 << 16 | 7, 256 << 16 | 640, 4 << 16 | 16, 0, 248 << 16 | 640, 1 << 16 | 16, 0);
    /* its second: a triangle and a quad, and two triangles that share their corners */
    at = PUT(polygons_block, shared_block, plain, TOP | 1, 0x0080000D, TOP | 1 << 16 | 2, 0);
    (void)at;
    PUT(shared_block, 0xFFFFFFFF, shared, TOP | 2, 0x01000000, TOP | 7, 4, 0, 0, 2, 0, 0, 0x01000015, TOP | 1 << 16 | 2, 0);
    PUT(kinds, TOP | 1, 0x03002019);
    PUT(commands, 0x80000002, 0x00040000, 0x00040005, 0x80020006, 0x80000001, 0x80000007, 0x00080008, 0x00080003, 0x80020006, 0x80000006);
    PUT(places, 1); /* one part, its own root; all zeros is a place */
    PUT(plain_records, 0, 0x001A0000, 0, 0u | 0u << 16, 1u | 2u << 16, 1u | 3u << 16);
    ((uint16_t *)(void *)(w + plain_records))[7] = 0;
    PUT(shared_records, 0, 0x001A0000, 1u << 16, 0, 0, 1, 2u << 16);
}

static char why[200];
static int its_pages; /* a bigger model's, whose rule for pages is another */
static int check(void) { return ModelCheck_Data((const unsigned char *)w, sizeof(w), ROOM * 4, its_pages, why, sizeof(why)); }
static int failures;
/* The model with `count` words of it changed, from `at` on: refused, with `says` in the reason. */
static void wrong(const char *says, unsigned at, uint32_t value)
{
    make();
    w[at] = value;
    if (check() || !strstr(why, says)) fprintf(stderr, "word %u as %08x: \"%s\", not \"%s\"\n", at, value, why, says), failures++;
}
/* What is only odd: taken, with `says` in what the log is told. */
static void odd(const char *says, unsigned at, uint32_t value)
{
    make();
    w[at] = value;
    if (!check() || !strstr(why, says)) fprintf(stderr, "word %u as %08x: %s: \"%s\", not \"%s\"\n", at, value, "odd", why, says), failures++;
}
static void taken(const char *what)
{
    if (!check()) fprintf(stderr, "%s: refused: %s\n", what, why), failures++;
}

/* A bigger model of so many polygons, each with a record of its own: of `kind` (a type's low byte), `words` a record. */
static int many(unsigned kind, unsigned words, unsigned count)
{
    const size_t size = RECORD_AND_MORE;
    uint32_t *data = calloc(1, size);
    unsigned at = 1024, i, k;
    int ok;
    make();
    memcpy(data, w, sizeof(w));
    data[plain + 1] = TO(at);
    data[polygons_block + 2] = TOP | 1;
    data[polygons_block + 3] = 0x00800000 | kind;
    data[polygons_block + 4] = TOP | count << 16 | 2;
    for (i = 0; i < count; i++)
        for (k = 0; k < words; k++) data[at + i * words + k] = k == 1 ? 0x001A0000 : 0;
    data[0] = (uint32_t)size;
    ok = ModelCheck_Data((const unsigned char *)data, size, size + 0x40000, 0, why, sizeof(why));
    free(data);
    return ok;
}

/* What it covers at rest: its plain triangle's corners 0, 2 and 3, and those of the quad whose corners are worked out before; not a
 * corner that no surface has. */
static void rests(void)
{
    static const int16_t at[4][4] = {{-10, -200, 5, 0}, {50, -300, 0, 0}, {30, -20, 0, 0}, {0, -100, 90, 0}};
    uint16_t *const quad = (uint16_t *)(void *)(w + shared_records);
    ModelRest r;
    make();
    if (ModelCheck_Rest((const unsigned char *)w, sizeof(w), &r) || r.high[1]) fprintf(stderr, "a model that is one point has a size\n"), failures++;
    memcpy(w + corners, at, sizeof(at));
    if (!ModelCheck_Rest((const unsigned char *)w, sizeof(w), &r) || r.low[0] != -10 || r.high[0] != 30 || r.low[1] != -200 || r.high[1] != -20 || r.high[2] != 90 || r.middle[1])
        fprintf(stderr, "at rest it is y %d to %d, x %d to %d\n", (int)r.low[1], (int)r.high[1], (int)r.low[0], (int)r.high[0]), failures++;
    for (int k = 0; k < 4; k++) quad[7 + k * 2] = (uint16_t)k;
    if (!ModelCheck_Rest((const unsigned char *)w, sizeof(w), &r) || r.low[1] != -300 || r.high[0] != 50) fprintf(stderr, "shared corners: y %d to %d\n", (int)r.low[1], (int)r.high[1]), failures++;
    if (ModelCheck_Rest((const unsigned char *)w, 100, &r)) fprintf(stderr, "a part of a model has a size\n"), failures++;
}

int main(int argc, char **argv)
{
    const int changed = argc > 1 ? atoi(argv[1]) : 60000;
    uint32_t seed = 1;
    make();
    taken("the model");
    rests();
    {
        /* The one limit of a bigger model's polygons, to the polygon: shaded and flat triangles and quads. */
        static const struct { unsigned kind, words, bytes; } kinds_of[] = {{0x0D, 6, 40}, {0x15, 7, 52}, {0x09, 5, 32}, {0x11, 6, 40}};
        for (unsigned i = 0; i < 4; i++) {
            const unsigned most = (MODEL_PACKETS_MOST - 52) / kinds_of[i].bytes; /* and a quad that shares its corners */
            if (!many(kinds_of[i].kind, kinds_of[i].words, most))
                fprintf(stderr, "%u polygons of kind %02X: refused: %s\n", most, kinds_of[i].kind, why), failures++;
            if (many(kinds_of[i].kind, kinds_of[i].words, most + 1) || !strstr(why, "520000 bytes"))
                fprintf(stderr, "%u polygons of kind %02X: \"%s\", not the limit\n", most + 1, kinds_of[i].kind, why), failures++;
        }
    }
    wrong("flags", 1, 1);
    wrong("sections' headers", 2, WORDS);
    wrong("over something else", 2, 3);
    wrong("units", 3, 2);
    wrong("16 at most", plain, 17);
    wrong("without its sections", animated + 2, TO(WORDS));
    wrong("a block of primitives: outside", 5, WORDS - 2);
    wrong("unit 2 is nowhere", 6, 0xFFFFFFFF);
    wrong("without a header", polygons_block + 1, plain + 1);
    wrong("a block of", polygons_block + 2, 1);           /* not said to be offsets */
    wrong("a block of", shared_block + 2, TOP);           /* none, in a later one */
    wrong("a block of primitives: over", shared_block, polygons_block); /* round and round */
    wrong("leads nowhere", shared_block, 0);
    wrong("a primitive", polygons_block + 4, 1 << 16 | 2); /* it would never be given what draws it */
    wrong("of another length", polygons_block + 4, TOP | 1 << 16 | 1);
    wrong("polygons: outside", polygons_block + 4, TOP | 0x7FFF << 16 | 2);
    wrong("polygons: outside", polygons_block + 5, WORDS);

    wrong("corner", plain_records + 3, 0xFFFFu << 16);
    wrong("corner", plain_records + 4, 0xFFFFu);
    wrong("texture page", plain_records + 1, 0x041Au << 16);   /* a bank of its own */
    wrong("past the end", shared_block + 5, 0x10000);
    wrong("past the end", shared_block + 6, 0x7FFFFFFF);
    wrong("work area of shared corners: outside", shared_block + 7, 500);
    wrong("work area of shared corners: over", shared + 3, TO(places));
    wrong("no places", polygons_block + 3, 0xD);
    wrong("twice", shared_block + 11, 0x01800015);
    wrong("places for", places, 61);
    wrong("hangs on", places + COORDINATE_PARENT, places + 1); /* on itself */
    wrong("hangs on", places + COORDINATE_PARENT, places + 2);
    wrong("outside its place", picture_block + 5, 256 << 16 | 0);
    wrong("outside its place", picture_block + 6, 4 << 16 | 300);
    wrong("outside its place", picture_block + 9, 9 << 16 | 16);
    wrong("past the end", picture_block + 7, WORDS);
    wrong("a palette it carries: over", picture_header + 2, TO(sequence));
    wrong("a picture unit", picture_block + 4, TOP | 2 << 16 | 7);
    wrong("animated parts", first_block + 4, TOP | 59 << 16 | 8);
    wrong("no animation", first_block + 3, 0x01000008);
    wrong("none of its parts", sequence, 0x04000002);
    wrong("none of its parts", sequence, 0x04000015);
    wrong("none of its parts", sequence, 0x03000001);
    wrong("none of its parts", sequence + 1, 1 << 16 | 8);
    wrong("something else than its parts", animated + 5, TO(corners));
    wrong("does not know", kinds + 1, 0x03002020);
    wrong("kinds are wrong", kinds, TOP | 200);
    wrong("rows are wrong", sequence + 6, 0);                 /* nothing before its first */
    wrong("rows are wrong", sequence + 6, 0xFFF0);
    wrong("rows are wrong", commands + 3, 0x800A0006);        /* a row there is none of */
    wrong("rows are wrong", commands + 9, 0x00040000);        /* never an end */
    wrong("rows are wrong", commands + 2, 0x01040005);        /* a kind that it does not have */
    wrong("rows are wrong", commands + 2, 0x0004FFFF);        /* a key that is not there */
    wrong("first key of a row", commands + 6, 0x00080000 | (places - keys));
    wrong("work area", picture_header + 1, TO(commands));
    wrong("rows are wrong", commands + 2, 0x0000FFFF);        /* the same, and no frame of it */
    wrong("shared corners without", shared + 2, TO(WORDS));
    wrong("polygons without", plain + 2, TO(WORDS));
    wrong("places are not there", plain + 4, TO(WORDS));
    wrong("rows are wrong", commands + 7, 0x0008FFFF);        /* in a row that only play() starts */
    wrong("parts' places: outside", plain + 4, TO(first_block));
    wrong("not at the start", polygons_block + 3, 0x03800000);
    wrong("a primitive: outside", polygons_block + 4, TOP | 1 << 16 | 0x7FF0);
    make();
    w[2] = WORDS - 1, w[WORDS - 1] = 1;
    if (check() || !strstr(why, "a sections' header: outside")) fprintf(stderr, "the last header: \"%s\"\n", why), failures++;
    make();
    w[2] = WORDS - 2, w[WORDS - 2] = 1, w[WORDS - 1] = 2;
    if (check() || !strstr(why, "a sections' header: outside")) fprintf(stderr, "the last header's sections: \"%s\"\n", why), failures++;
    make(); /* a block that ends with the data, before what it holds */
    w[5] = WORDS - 3, w[WORDS - 3] = 0xFFFFFFFF, w[WORDS - 2] = plain, w[WORDS - 1] = TOP | 1;
    if (check() || !strstr(why, "a primitive: outside")) fprintf(stderr, "the last block: \"%s\"\n", why), failures++;
    make(); /* a texture window: a word before the polygon, and only such a one */
    w[shared_block + 2] = TOP | 1, w[shared_block + 3] = 0x0000020D, w[shared_block + 4] = TOP | 1 << 16 | 2, w[shared_block + 1] = plain, w[shared_block + 5] = 20;
    PUT(plain_records + 20, 0xE2000000, 0, 0x001A0000, 0, 0, 1u | 2u << 16, 0);
    taken("a texture window");
    w[plain_records + 20] = 0x64000000;
    if (check() || !strstr(why, "window")) fprintf(stderr, "no window: \"%s\"\n", why), failures++;
    make(); /* a row of twenty keys, 255 frames each */
    w[animated + 3] = TO(700);
    w[700] = 0x80000002;
    for (int i = 1; i <= 20; i++) w[700 + i] = 0x00FF0000;
    PUT(721, 0x80020018, 0x80000001, 0x80000007, 0x00080008, 0x00080003, 0x80020018, 0x80000018);
    if (check() || !strstr(why, "too long")) fprintf(stderr, "a long row: \"%s\"\n", why), failures++;
    for (int i = 1; i <= 20; i++) w[700 + i] = 0x00100000;
    PUT(721, 0x80020018, 0x80000001, 0x80000007, 0x00080008, 0x00080003, 0x80020018, 0x80000018);
    w[700] = 0x80000002;
    taken("twenty keys");
    /* A row's first key is written over by the turn before it, and with a size where that turn has one: five words, not three. */
    make();
    PUT(kinds, TOP | 2, 0x03002019, 0x03002119);
    w[commands + 1] = 0x00040000 | (places - 3 - keys);
    taken("a key right before the places");
    make();
    PUT(kinds, TOP | 2, 0x03002019, 0x03002119);
    w[commands + 1] = 0x00040000 | (places - 3 - keys);
    w[commands + 6] = 0x01080008, w[commands + 7] = 0x01080003;
    if (check() || !strstr(why, "first key of a row")) fprintf(stderr, "a longer key over it: \"%s\"\n", why), failures++;
    /* Two parts that share a turn with a size, which the second comes to from a key of its own, right before the places. */
    for (int bad = 0; bad < 2; bad++) {
        make();
        PUT(kinds, TOP | 3, 0x03002019, 0x03002019, 0x03002119);
        w[animated + 3] = TO(700), w[places] = 2;
        w[first_block + 4] = TOP | 2 << 16 | 15;
        PUT(sequence + 7, 0x04000015, 1 << 16 | 7, 0, 0xFFFF1000, 0, 0, 21);
        PUT(700, 0x80000002, 0x00040000, bad ? 0x02040005 : 0x00040005, 0x80000001);
        PUT(720, 0x80000001, 0x00040000 | (places - 3 - keys), 0x80010001, 0x80000015);
        if (!bad) taken("a shared turn");
        else if (check() || !strstr(why, "first key of a row")) fprintf(stderr, "a shared turn with a size: \"%s\"\n", why), failures++;
    }
    /* A row that only the second of two parts has any time in: the first stays where it is, and goes by that row's jumps. */
    for (int bad = 0; bad < 2; bad++) {
        make();
        w[animated + 3] = TO(700), w[places] = 2;
        w[first_block + 4] = TOP | 2 << 16 | 15;
        PUT(sequence + 7, 0x04000015, 1 << 16 | 7, 0, 0xFFFF1000, 0, 0, 21);
        PUT(700, 0x80000002, 0x00040000, 0x00040005, 0x80020008, 0x8003000D, 0x80000001, 0, 0x80000007, 0x00080008, 0x00080003, 0x80020008, 0x80000008,
            0x80000001, bad ? 0x05000000 : 0, 0x8003000D, 0x8000000D);
        PUT(720, 0x80000002, 0x0004000C, 0x0004000F, 0x8003001A, 0x80000015, 0x80000002, 0x00080012, 0x00080015, 0x8003001A, 0x8000001A);
        if (!bad) taken("a row for one part");
        else if (check() || !strstr(why, "rows are wrong (part 0)")) fprintf(stderr, "a row it has nothing in: \"%s\"\n", why), failures++;
    }
    /* A row of no time at all: the game would look for a frame to show for good. */
    make();
    w[commands + 1] = 0, w[commands + 2] = 5, w[commands + 6] = 8, w[commands + 7] = 3;
    if (check() || !strstr(why, "rows are wrong")) fprintf(stderr, "no time: \"%s\"\n", why), failures++;
    /* The work area may go past the data, in the memory it is given, and not past that. */
    make();
    w[2 + 0] = headers, w[picture_block + 3] = 0x01000008, w[picture_block + 4] = TOP | 7; /* without a picture it is where the size says */
    w[0] = WORDS * 4;
    taken("a work area after the data");
    if (ModelCheck_Data((const unsigned char *)w, sizeof(w), sizeof(w), 0, why, sizeof(why)) || !strstr(why, "work area")) fprintf(stderr, "no room: \"%s\"\n", why), failures++;
    if (ModelCheck_Data((const unsigned char *)w, 0, ROOM * 4, 0, why, sizeof(why))) failures++;
    /* Too little of a file, and texture pages of its own. */
    if (ModelCheck_Data((const unsigned char *)w, 40, ROOM * 4, 0, why, sizeof(why))) failures++;
    wrong("of no kind", polygons_block + 3, 0);
    /* What the game passes over, or that only looks wrong. */
    odd("more than there are", 0, WORDS * 4 + 4);
    odd("is said to be worked out", places + 1, 1);
    odd("page 9 of row 1", plain_records + 1, 0x0019u << 16);
    odd("page 14 of row 1", plain_records + 1, 0x009Eu << 16);
    odd("page 10 of row 0", plain_records + 1, 0x000Au << 16);
    odd("passes over", shared_block + 11, 0x05000015);
    odd("passes over", shared_block + 11, 0x0101FFFF);
    odd("does not draw", shared_block + 11, 0x01000011);
    odd("does not draw", polygons_block + 3, 0x0084000D);
    odd("row 3 (attack) is empty", 1, 2); /* flags that nobody reads */
    odd("row 3 (attack) is empty", plain_records + 1, 0x009Du << 16); /* eight bits in the last column: its left half is there */
    wrong("worked on already", 1, 3);
    make(); /* polygons that no driver draws are moved all the same, and need no corners */
    w[shared_block + 11] = 0x01000011, w[shared_records + 3] = 0xFFFFFFFF;
    taken("corners of what is not drawn");
    w[shared_block + 13] = WORDS;
    if (check() || !strstr(why, "polygons: outside")) fprintf(stderr, "moved outside: \"%s\"\n", why), failures++;
    make(); /* two units with one empty block */
    w[3] = 5, w[6] = w[7] = 720, w[places] = 3;
    PUT(720, 0xFFFFFFFF, plain, TOP);
    taken("one empty block for two");
    w[7] = polygons_block;
    if (check() || !strstr(why, "over something else")) fprintf(stderr, "one block of polygons for two: \"%s\"\n", why), failures++;
    w[7] = 720, w[720] = polygons_block;
    if (check()) fprintf(stderr, "polygons behind an empty block, for two\n"), failures++;
    make(); /* a picture and a palette of no size, and a palette where the game puts it itself */
    w[picture_block + 6] = 16, w[picture_block + 9] = 16;
    taken("a picture of no size");
    w[picture_block + 8] = 248 << 16 | 5, w[picture_block + 9] = 1 << 16 | 16;
    taken("a palette elsewhere");
    w[picture_block + 9] = 8 << 16, w[picture_block + 10] = WORDS - 2 - (pixels + 64); /* no width: a color of each row is written */
    if (check() || !strstr(why, "past the end")) fprintf(stderr, "a palette of no width: \"%s\"\n", why), failures++;
    /* A second animation, whose own numbers nobody would look at. */
    make();
    w[first_block] = 720;
    PUT(720, 0xFFFFFFFF, animated, TOP | 1, 0x03800000, TOP | 1 << 16 | 8, 0x04000001, 1 << 16 | 7, 0, 0xFFFF1000, 0, 0, 1);
    w[5] = 80;
    if (check() || !strstr(why, "two animations")) fprintf(stderr, "a second animation: \"%s\"\n", why), failures++;
    /* Its own, but not of one block with the places: the header is a section shorter for all who draw by it. */
    make();
    w[plain] = 3, w[plain + 1] = TO(plain_records), w[plain + 2] = TO(corners), w[plain + 3] = TO(places); /* the places in the place of the normals */
    w[plain + 4] = 0, w[headers] = 5;
    if (check() || !strstr(why, "that its parts' places are taken from")) fprintf(stderr, "a section short: \"%s\"\n", why), failures++;
    make();
    w[polygons_block + 1] = animated, w[polygons_block + 3] = 0x00800001;
    if (check() || !strstr(why, "shares a header")) fprintf(stderr, "the animation's header: \"%s\"\n", why), failures++;
    make(); /* more units than the game takes: it finds the blocks of the others, and no more */
    w[3] = 256 + 3;
    if (check() || !strstr(why, "over something else")) fprintf(stderr, "many units: \"%s\"\n", why), failures++; /* their list runs over the headers here */
    /* Pages of a bigger model: its own are there, and no others. */
    make();
    its_pages = 1;
    wrong("page 9 of row 1", plain_records + 1, 0x0019u << 16);
    wrong("texture page", plain_records + 1, 0x009Fu << 16);
    wrong("more than there are", 0, WORDS * 4 + 4);
    its_pages = 0;
    make();
    w[plain_records + 1] = 0x001E0000;
    if (!ModelCheck_Data((const unsigned char *)w, sizeof(w), ROOM * 4, 1, why, sizeof(why))) fprintf(stderr, "page 14: %s\n", why), failures++;
    {   /* a whole record: its bank's notes and its rows' sounds */
        static unsigned char record[sizeof(w) + 180 * 2048];
        unsigned char *const bank = record + sizeof(w) + 128 * 2048, *const sounds = record + sizeof(w) + 179 * 2048;
        static const struct { int bank; unsigned at; unsigned char value; const char *says; } bad[] = {
            {1, 0, 33, "33 notes"}, {1, 3, 0x80, "notes"}, {1, 9, 0x12, "which the game does not have"}};
        make();
        memcpy(record, w, sizeof(w));
        bank[0] = 2, bank[8] = 0x01, bank[9] = 0x11, bank[10] = bank[11] = 0xFF;
        sounds[0] = 3, sounds[1] = 31, sounds[4] = 9, sounds[5] = 200, sounds[7] = 0x80;
        if (!ModelCheck_Record(record, sizeof(w), ROOM * 4, 0, why, sizeof(why))) fprintf(stderr, "a record: %s\n", why), failures++;
        for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            unsigned char *const at = (bad[i].bank ? bank : sounds) + bad[i].at, before = *at;
            *at = bad[i].value;
            if (ModelCheck_Record(record, sizeof(w), ROOM * 4, 0, why, sizeof(why)) || !strstr(why, bad[i].says)) fprintf(stderr, "record %u: \"%s\"\n", i, why), failures++;
            *at = before;
        }
        w[1] = 1;
        memcpy(record, w, sizeof(w));
        if (ModelCheck_Record(record, sizeof(w), ROOM * 4, 0, why, sizeof(why))) failures++;
    }
    /* Anything. */
    for (int i = 0; i < changed; i++) {
        make();
        for (int changes = 1 + i % 3; changes; changes--) {
            seed = seed * 1103515245u + 12345u;
            unsigned at = (seed >> 8) % end;
            seed = seed * 1103515245u + 12345u;
            w[at] = seed & 0x10000 ? w[at] ^ 1u << (seed >> 20) % 32 : seed & 0x20000 ? w[at] + (seed >> 24) - 128 : seed * 7u;
        }
        (void)check();
        {
            ModelRest r;
            if (i % 2) for (int k = 0; k < 24; k++) ((int16_t *)(void *)(w + corners))[k] = (int16_t)(seed >> k % 16);
            (void)ModelCheck_Rest((const unsigned char *)w, sizeof(w), &r);
        }
    }
    if (failures) return 1;
    puts("model_check_test: ok");
    return 0;
}
