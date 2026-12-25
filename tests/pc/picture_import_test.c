/* A picture a modder chose, copied into a mod (pc/cards/picture_import.c) over the
 * real art.c: read once, capped at 32 MiB, checked as a PNG, then renamed to the
 * first free images/<stem>-<n>.png, and nothing left behind when it fails. The
 * pictures are made here with libpng, in a folder of the test's own. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "pc/cards/picture_import.h"
#include "pc/compat/fs.h"
#include "pc/compat/posix.h"
#include "pc/platform/paths.h"
#include <assert.h>
#include <dirent.h>
#include <png.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* art.c's two outside needs. */
uint32_t Glyphs_NextCharacter(const char **text)
{
    const unsigned char *s = (const unsigned char *)*text;
    uint32_t c = *s++;
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (more) c &= 0x3Fu >> more;
    while (more-- > 0 && (*s & 0xC0) == 0x80) c = c << 6 | (*s++ & 0x3F);
    *text = (const char *)s;
    return c;
}

#ifdef _WIN32
const char *Win32_SerifFontPath(void) { return NULL; }
#endif

#define WORK "picture-import-test"

static int file_exists(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    fclose(file);
    return 1;
}

static int folder_exists(const char *path)
{
    DIR *dir = opendir(path);
    if (!dir) return 0;
    closedir(dir);
    return 1;
}

/* Everything under path, then path itself. */
static void remove_tree(const char *path)
{
    DIR *dir = opendir(path), *inside;
    struct dirent *entry;
    char child[1200];
    if (!dir) {
        remove(path);
        return;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
        inside = opendir(child);
        if (inside) {
            closedir(inside);
            remove_tree(child);
        } else {
            remove(child);
        }
    }
    closedir(dir);
    rmdir(path);
}

/* An empty mod folder of its own. */
static void fresh(const char *mod)
{
    remove_tree(mod);
    assert(Paths_MakeDirs(mod) == 0);
}

static unsigned char *slurp(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    unsigned char *bytes;
    long length;
    assert(file);
    assert(!fseek(file, 0, SEEK_END));
    length = ftell(file);
    assert(length >= 0 && !fseek(file, 0, SEEK_SET));
    bytes = malloc((size_t)length + 1);
    assert(bytes);
    assert(fread(bytes, 1, (size_t)length, file) == (size_t)length);
    fclose(file);
    *size = (size_t)length;
    return bytes;
}

static void write_bytes(const char *path, const void *bytes, size_t size)
{
    FILE *file = fopen(path, "wb");
    assert(file);
    assert(fwrite(bytes, 1, size, file) == size);
    assert(!fclose(file));
}

/* The two files have the same bytes. */
static int same_file(const char *one, const char *two)
{
    size_t a, b;
    unsigned char *x = slurp(one, &a), *y = slurp(two, &b);
    int same = a == b && !memcmp(x, y, a);
    free(x);
    free(y);
    return same;
}

static void write_png(const char *path, int w, int h)
{
    png_image image;
    unsigned char *rgba = malloc((size_t)w * h * 4);
    int x, y;
    assert(rgba);
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            unsigned char *p = rgba + ((size_t)y * w + x) * 4;
            p[0] = (unsigned char)x;
            p[1] = (unsigned char)y;
            p[2] = 40;
            p[3] = 255;
        }
    }
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    image.width = (png_uint_32)w;
    image.height = (png_uint_32)h;
    image.format = PNG_FORMAT_RGBA;
    assert(png_image_write_to_file(&image, path, 0, rgba, 0, NULL));
    free(rgba);
}

/* Memory given a piece at a time: chunk bytes a call at most, failing at fail_at (-1 never). */
typedef struct {
    const unsigned char *bytes;
    size_t size, at, chunk;
    long fail_at;
} Reader;

static long reader_read(void *context, void *out, size_t size)
{
    Reader *reader = context;
    size_t give;
    if (reader->fail_at >= 0 && reader->at >= (size_t)reader->fail_at) return -1;
    if (reader->at >= reader->size) return 0;
    give = reader->size - reader->at;
    if (give > size) give = size;
    if (give > reader->chunk) give = reader->chunk;
    memcpy(out, reader->bytes + reader->at, give);
    reader->at += give;
    return (long)give;
}

/* Zeros without an end, up to limit, counting what it gave. */
typedef struct {
    size_t given, limit, chunk;
} Endless;

static long endless_read(void *context, void *out, size_t size)
{
    Endless *endless = context;
    size_t give = size < endless->chunk ? size : endless->chunk;
    if (give > endless->limit - endless->given) give = endless->limit - endless->given;
    if (!give) return 0;
    memset(out, 0, give);
    endless->given += give;
    return (long)give;
}

int main(void)
{
    char relative[256], why[256];
    Reader reader;
    size_t size;
    unsigned char *bytes;

    remove_tree(WORK);
    assert(Paths_MakeDirs(WORK) == 0);

    /* A good one: the bytes written are the source's, named card-058-1.png. */
    fresh(WORK "/good");
    write_png(WORK "/good/source.png", 32, 32);
    assert(PictureImport_CopyFile(WORK "/good", "card-058", WORK "/good/source.png", relative, sizeof(relative), why,
                                  sizeof(why)));
    assert(!strcmp(relative, "images/card-058-1.png"));
    assert(same_file(WORK "/good/source.png", WORK "/good/images/card-058-1.png"));
    /* A second one is card-058-2.png beside it, and the first is untouched. */
    write_png(WORK "/good/second.png", 40, 20);
    assert(PictureImport_CopyFile(WORK "/good", "card-058", WORK "/good/second.png", relative, sizeof(relative), why,
                                  sizeof(why)));
    assert(!strcmp(relative, "images/card-058-2.png"));
    assert(same_file(WORK "/good/source.png", WORK "/good/images/card-058-1.png"));
    assert(same_file(WORK "/good/second.png", WORK "/good/images/card-058-2.png"));

    /* A name another hand put there is skipped: card-009-1.png stays as it was. */
    fresh(WORK "/taken");
    assert(Paths_MakeDirs(WORK "/taken/images") == 0);
    write_bytes(WORK "/taken/images/card-009-1.png", "another hand's\n", 15);
    write_png(WORK "/taken/source.png", 16, 16);
    assert(PictureImport_CopyFile(WORK "/taken", "card-009", WORK "/taken/source.png", relative, sizeof(relative), why,
                                  sizeof(why)));
    assert(!strcmp(relative, "images/card-009-2.png"));
    assert(same_file(WORK "/taken/images/card-009-1.png", WORK "/taken/images/card-009-1.png"));
    bytes = slurp(WORK "/taken/images/card-009-1.png", &size);
    assert(size == 15 && !memcmp(bytes, "another hand's\n", 15));
    free(bytes);

    /* A reader that gives one byte at a time reads the same picture. */
    fresh(WORK "/slow");
    write_png(WORK "/slow/source.png", 24, 18);
    bytes = slurp(WORK "/slow/source.png", &size);
    reader = (Reader){bytes, size, 0, 1, -1};
    assert(PictureImport_Copy(WORK "/slow", "card-012", reader_read, &reader, relative, sizeof(relative), why,
                              sizeof(why)));
    assert(!strcmp(relative, "images/card-012-1.png"));
    assert(same_file(WORK "/slow/source.png", WORK "/slow/images/card-012-1.png"));
    /* A reader that fails in the middle leaves nothing: no file, no images folder. */
    fresh(WORK "/failed");
    reader = (Reader){bytes, size, 0, 16, (long)(size / 2)};
    assert(!PictureImport_Copy(WORK "/failed", "card-013", reader_read, &reader, relative, sizeof(relative), why,
                               sizeof(why)));
    assert(!strcmp(why, "the picture could not be copied"));
    assert(!file_exists(WORK "/failed/images/card-013.tmp"));
    assert(!folder_exists(WORK "/failed/images"));
    free(bytes);

    /* A reader with no end stops near the limit, counting what it gave. */
    fresh(WORK "/endless");
    {
        Endless endless = {0, PICTURE_IMPORT_BYTES + 5000, 4096};
        assert(!PictureImport_Copy(WORK "/endless", "card-014", endless_read, &endless, relative, sizeof(relative), why,
                                   sizeof(why)));
        assert(!strcmp(why, "the picture is larger than 32 MB"));
        /* One read past the limit tells that there is more, and none after it. */
        assert(endless.given > PICTURE_IMPORT_BYTES && endless.given <= PICTURE_IMPORT_BYTES + 64 * 1024);
        assert(!file_exists(WORK "/endless/images/card-014.tmp"));
        assert(!folder_exists(WORK "/endless/images"));
    }

    /* An empty one is not a PNG. */
    fresh(WORK "/empty");
    write_bytes(WORK "/empty/empty.png", "", 0);
    assert(!PictureImport_CopyFile(WORK "/empty", "card-015", WORK "/empty/empty.png", relative, sizeof(relative), why,
                                   sizeof(why)));
    assert(!strcmp(why, "not a PNG: choose a .png file"));
    assert(!file_exists(WORK "/empty/images/card-015.tmp"));
    assert(!folder_exists(WORK "/empty/images"));

    /* A text file is not a PNG either. */
    fresh(WORK "/text");
    write_bytes(WORK "/text/text.png", "hello, not a picture\n", 21);
    assert(!PictureImport_CopyFile(WORK "/text", "card-015", WORK "/text/text.png", relative, sizeof(relative), why,
                                   sizeof(why)));
    assert(!strcmp(why, "not a PNG: choose a .png file"));
    assert(!folder_exists(WORK "/text/images"));

    /* A PNG cut in half is damaged. */
    fresh(WORK "/cut");
    write_png(WORK "/cut/full.png", 64, 64);
    bytes = slurp(WORK "/cut/full.png", &size);
    write_bytes(WORK "/cut/half.png", bytes, size / 2);
    free(bytes);
    assert(!PictureImport_CopyFile(WORK "/cut", "card-016", WORK "/cut/half.png", relative, sizeof(relative), why,
                                   sizeof(why)));
    assert(!strcmp(why, "the PNG is damaged, or too big for the memory left"));
    assert(!file_exists(WORK "/cut/images/card-016.tmp"));
    assert(!folder_exists(WORK "/cut/images"));

    /* A PNG 4097 pixels wide is too large, before any decoding; 4096 is not. */
    fresh(WORK "/wide");
    write_png(WORK "/wide/wide.png", 4097, 1);
    assert(!PictureImport_CopyFile(WORK "/wide", "card-017", WORK "/wide/wide.png", relative, sizeof(relative), why,
                                   sizeof(why)));
    assert(!strcmp(why, "the picture is too large: at most 4096 x 4096"));
    assert(!folder_exists(WORK "/wide/images"));

    write_png(WORK "/wide/edge.png", 1, 4096);
    assert(PictureImport_CopyFile(WORK "/wide", "card-017", WORK "/wide/edge.png", relative, sizeof(relative), why,
                                  sizeof(why)));

    /* CopyFile from a missing file: the name the last one gave is gone. */
    fresh(WORK "/missing");
    assert(relative[0] != '\0');
    assert(!PictureImport_CopyFile(WORK "/missing", "card-018", WORK "/missing/none.png", relative, sizeof(relative),
                                   why, sizeof(why)));
    assert(!strcmp(why, "the picture could not be copied"));
    assert(!folder_exists(WORK "/missing/images") && relative[0] == '\0');

    /* A mod that was never saved has no folder: it is made with the picture, and goes again when there is none. */
    fresh(WORK "/new");
    write_png(WORK "/new/source.png", 20, 20);
    assert(PictureImport_CopyFile(WORK "/new/mod", "card-019", WORK "/new/source.png", relative, sizeof(relative), why,
                                  sizeof(why)));
    assert(!strcmp(relative, "images/card-019-1.png") && file_exists(WORK "/new/mod/images/card-019-1.png"));
    assert(!file_exists(WORK "/new/mod/images/card-019.tmp"));
    write_bytes(WORK "/new/text.png", "no picture", 10);
    assert(!PictureImport_CopyFile(WORK "/new/other", "card-019", WORK "/new/text.png", relative, sizeof(relative), why,
                                   sizeof(why)));
    assert(!folder_exists(WORK "/new/other") && relative[0] == '\0');
    /* A failure beside pictures that were there takes none of them, nor their folders. */
    assert(!PictureImport_CopyFile(WORK "/new/mod", "card-019", WORK "/new/text.png", relative, sizeof(relative), why,
                                   sizeof(why)));
    assert(file_exists(WORK "/new/mod/images/card-019-1.png") && !file_exists(WORK "/new/mod/images/card-019.tmp"));

    /* A name or a path with no room is refused, never cut: nothing is left, and no name is given. */
    {
        char small[12] = "x", longer[1400];
        assert(!PictureImport_CopyFile(WORK "/new/mod", "card-020", WORK "/new/source.png", small, sizeof(small), why,
                                       sizeof(why)));
        assert(small[0] == '\0' && !strcmp(why, "the picture could not be copied"));
        assert(!file_exists(WORK "/new/mod/images/card-020.tmp") && !file_exists(WORK "/new/mod/images/card-020-1.png"));
        memset(longer, 'a', sizeof(longer) - 1);
        longer[sizeof(longer) - 1] = '\0';
        assert(!PictureImport_CopyFile(longer, "card-020", WORK "/new/source.png", relative, sizeof(relative), why,
                                       sizeof(why)));
        assert(relative[0] == '\0' && !strcmp(why, "the picture could not be copied"));
    }

    /* A stem that is not 1 to 90 letters of a-z A-Z 0-9 _ - is refused: no folder, no .tmp, no name. */
    {
        static const char *const bad[] = {"", "../x", "a/b", "a b", NULL};
        char too_long[PICTURE_STEM_MAX + 2];
        for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
            fresh(WORK "/refused");
            assert(!PictureImport_CopyFile(WORK "/refused/mod", bad[i], WORK "/new/source.png", relative,
                                           sizeof(relative), why, sizeof(why)));
            assert(relative[0] == '\0' && !strcmp(why, "the picture could not be copied"));
            assert(!folder_exists(WORK "/refused/mod") && !folder_exists(WORK "/refused/mod/images"));
        }
        memset(too_long, 'k', PICTURE_STEM_MAX + 1); /* 91 letters */
        too_long[PICTURE_STEM_MAX + 1] = '\0';
        fresh(WORK "/refused");
        assert(!PictureImport_CopyFile(WORK "/refused/mod", too_long, WORK "/new/source.png", relative,
                                       sizeof(relative), why, sizeof(why)));
        assert(relative[0] == '\0' && !strcmp(why, "the picture could not be copied"));
        assert(!folder_exists(WORK "/refused/mod"));
    }

    /* A stem of exactly PICTURE_STEM_MAX letters is taken, the name as long as it is. */
    {
        char stem[PICTURE_STEM_MAX + 1], want[256], picture[sizeof(WORK "/long/") + sizeof(want)];
        memset(stem, 'k', PICTURE_STEM_MAX);
        stem[PICTURE_STEM_MAX] = '\0';
        fresh(WORK "/long");
        write_png(WORK "/long/source.png", 20, 20);
        assert(PictureImport_CopyFile(WORK "/long", stem, WORK "/long/source.png", relative, sizeof(relative), why,
                                      sizeof(why)));
        snprintf(want, sizeof(want), "images/%s-1.png", stem);
        snprintf(picture, sizeof(picture), WORK "/long/%s", want);
        assert(!strcmp(relative, want) && file_exists(picture));
        remove_tree(WORK "/long");
    }

    /* A stem of a card a mod adds, by its key: new-ding-1-1.png, and Drop takes it back. */
    fresh(WORK "/key");
    write_png(WORK "/key/source.png", 20, 20);
    assert(PictureImport_CopyFile(WORK "/key/mod", "new-ding-1", WORK "/key/source.png", relative, sizeof(relative),
                                  why, sizeof(why)));
    assert(!strcmp(relative, "images/new-ding-1-1.png") && file_exists(WORK "/key/mod/images/new-ding-1-1.png"));
    assert(PictureImport_Drop(WORK "/key/mod", relative));
    assert(!file_exists(WORK "/key/mod/images/new-ding-1-1.png") && !folder_exists(WORK "/key/mod/images") &&
           !folder_exists(WORK "/key/mod"));

    /* A picture copied is taken back by Drop, once: the file goes, and a second drop gives 0. */
    fresh(WORK "/drop");
    write_png(WORK "/drop/source.png", 20, 20);
    assert(PictureImport_CopyFile(WORK "/drop/mod", "card-021", WORK "/drop/source.png", relative, sizeof(relative),
                                  why, sizeof(why)));
    assert(!strcmp(relative, "images/card-021-1.png") && file_exists(WORK "/drop/mod/images/card-021-1.png"));
    assert(PictureImport_Drop(WORK "/drop/mod", relative));
    assert(!file_exists(WORK "/drop/mod/images/card-021-1.png"));
    assert(!PictureImport_Drop(WORK "/drop/mod", relative));

    /* A file put there by another hand, under the next free name, is no copy of this run: it stays. */
    assert(PictureImport_CopyFile(WORK "/drop/mod", "card-021", WORK "/drop/source.png", relative, sizeof(relative),
                                  why, sizeof(why)));
    assert(!strcmp(relative, "images/card-021-1.png"));
    write_bytes(WORK "/drop/mod/images/card-021-2.png", "not mine", 8);
    assert(!PictureImport_Drop(WORK "/drop/mod", "images/card-021-2.png"));
    assert(file_exists(WORK "/drop/mod/images/card-021-2.png"));
    /* The right name with another mod's directory: refused too. */
    assert(!PictureImport_Drop(WORK "/drop/other", relative));
    assert(file_exists(WORK "/drop/mod/images/card-021-1.png"));
    /* A path of its own is no listed name, even one that leads to the file. */
    assert(!PictureImport_Drop(WORK "/drop/mod", "../x"));
    assert(!PictureImport_Drop(WORK "/drop/mod", "images/../x"));
    assert(!PictureImport_Drop(WORK "/drop/mod", "images/../images/card-021-1.png"));
    assert(PictureImport_Drop(WORK "/drop/mod", relative));

    /* A new mod's folders go with its only picture, and stay while another is in them. */
    fresh(WORK "/made");
    write_png(WORK "/made/source.png", 20, 20);
    assert(PictureImport_CopyFile(WORK "/made/mod", "card-022", WORK "/made/source.png", relative, sizeof(relative),
                                  why, sizeof(why)));
    assert(PictureImport_Drop(WORK "/made/mod", relative));
    assert(!folder_exists(WORK "/made/mod/images") && !folder_exists(WORK "/made/mod"));
    assert(PictureImport_CopyFile(WORK "/made/mod", "card-022", WORK "/made/source.png", relative, sizeof(relative),
                                  why, sizeof(why)));
    assert(PictureImport_CopyFile(WORK "/made/mod", "card-022", WORK "/made/source.png", relative, sizeof(relative),
                                  why, sizeof(why)));
    assert(!strcmp(relative, "images/card-022-2.png"));
    assert(PictureImport_Drop(WORK "/made/mod", "images/card-022-1.png"));
    assert(folder_exists(WORK "/made/mod/images") && file_exists(WORK "/made/mod/images/card-022-2.png"));
    assert(PictureImport_Drop(WORK "/made/mod", relative));
    assert(!folder_exists(WORK "/made/mod/images") && !folder_exists(WORK "/made/mod"));

    /* The images folder of a mod that had one already is left by the last drop. */
    fresh(WORK "/had");
    assert(Paths_MakeDirs(WORK "/had/mod/images") == 0);
    assert(PictureImport_CopyFile(WORK "/had/mod", "card-023", WORK "/made/source.png", relative, sizeof(relative),
                                  why, sizeof(why)));
    assert(PictureImport_Drop(WORK "/had/mod", relative));
    assert(folder_exists(WORK "/had/mod/images") && !file_exists(WORK "/had/mod/images/card-023-1.png"));

    /* A name dropped is off the list: what another hand puts there later is not this run's to remove. */
    fresh(WORK "/again");
    write_png(WORK "/again/source.png", 20, 20);
    assert(PictureImport_CopyFile(WORK "/again", "card-022", WORK "/again/source.png", relative, sizeof(relative),
                                  why, sizeof(why)));
    assert(PictureImport_Drop(WORK "/again", relative) == 1);
    assert(Paths_MakeDirs(WORK "/again/images") == 0);
    write_bytes(WORK "/again/images/card-022-1.png", "another hand's\n", 15);
    assert(!PictureImport_Drop(WORK "/again", relative) && file_exists(WORK "/again/images/card-022-1.png"));

    remove_tree(WORK);
    puts("picture import: passed");
    return 0;
}
