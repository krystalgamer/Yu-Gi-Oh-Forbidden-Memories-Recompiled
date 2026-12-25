/* A picture a modder chose, copied into the mod (picture_import.h): read once,
 * written beside its final name, checked, then renamed to the first free one. */
#include "picture_import.h"
#include "art.h"
#include "pc/compat/fs.h"
#include "pc/compat/posix.h" /* fsync */
#include "pc/platform/paths.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define IMPORT_FOLDER "images"
#define PATH_SIZE 1200
#define NAMES_TO_TRY 10000
#define PNG_HEAD 24
#define MADE_MAX 512
/* The longest name kept: "images/", a stem of PICTURE_STEM_MAX, "-", four digits and ".png". */
#define RELATIVE_MAX 128

/* The pictures copied in this run, so that one can be taken back (PictureImport_Drop):
 * the mod's directory and the relative name, and the folders that were made for it. */
static struct {
    char mod[PATH_SIZE], relative[RELATIVE_MAX];
    int made_mod, made_folder;
} made[MADE_MAX];
static int made_count;

static void remember(const char *mod_directory, const char *relative, int made_mod, int made_folder)
{
    if (made_count >= MADE_MAX) return; /* not listed: it stays, as one this run did not make */
    snprintf(made[made_count].mod, sizeof(made[made_count].mod), "%s", mod_directory);
    snprintf(made[made_count].relative, sizeof(made[made_count].relative), "%s", relative);
    made[made_count].made_mod = made_mod;
    made[made_count].made_folder = made_folder;
    made_count++;
}

int PictureImport_Drop(const char *mod_directory, const char *relative)
{
    char path[PATH_SIZE + RELATIVE_MAX], folder[PATH_SIZE + RELATIVE_MAX]; /* a listed directory and its name always fit */
    int found = -1;
    if (!mod_directory || !relative) return 0;
    for (int i = 0; i < made_count; i++)
        if (!strcmp(made[i].mod, mod_directory) && !strcmp(made[i].relative, relative)) {
            found = i;
            break;
        }
    if (found < 0) return 0; /* never a file this run did not make */
    snprintf(path, sizeof(path), "%s/%s", made[found].mod, made[found].relative);
    if (remove(path)) return 0; /* still there: still listed */
    snprintf(folder, sizeof(folder), "%s/" IMPORT_FOLDER, made[found].mod);
    /* Each fails on one that is not empty: then it is for the copies that are still in it to take away. */
    if (made[found].made_folder && rmdir(folder))
        for (int i = 0; i < made_count; i++)
            if (!strcmp(made[i].mod, made[found].mod)) made[i].made_folder = 1;
    if (made[found].made_mod && rmdir(made[found].mod))
        for (int i = 0; i < made_count; i++)
            if (!strcmp(made[i].mod, made[found].mod)) made[i].made_mod = 1;
    made[found] = made[--made_count];
    return 1;
}

static void say(char *why, size_t why_size, const char *text)
{
    if (why && why_size) snprintf(why, why_size, "%s", text);
}

/* Only a name the system says no file has is free: one that cannot be asked about is not. */
static int exists(const char *path)
{
    struct stat info;
    return !stat(path, &info) || errno != ENOENT;
}

/* Whether `stem` may name a card's pictures: 1 to PICTURE_STEM_MAX letters of a-z A-Z 0-9 _ -, and no other. */
static int stem_ok(const char *stem)
{
    size_t length, i;
    if (!stem) return 0;
    length = strlen(stem);
    if (length < 1 || length > PICTURE_STEM_MAX) return 0;
    for (i = 0; i < length; i++) {
        char c = stem[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') continue;
        return 0;
    }
    return 1;
}

/* The relative name of a card's `number`th picture and its path under `mod_directory`: 0 when one does not fit. */
static int name_of(char *relative, size_t relative_size, char *path, size_t path_size, const char *mod_directory,
                   const char *stem, int number)
{
    int named = snprintf(relative, relative_size, IMPORT_FOLDER "/%s-%d.png", stem, number);
    int full = snprintf(path, path_size, "%s/%s", mod_directory, relative);
    return named > 0 && (size_t)named < relative_size && full > 0 && (size_t)full < path_size;
}

/* A PNG's width and height from its header, which says whether it is one at all: 0 when it is not. */
static int png_size(const char *path, int *width, int *height)
{
    unsigned char head[PNG_HEAD];
    FILE *file = fopen(path, "rb");
    size_t got;
    if (!file) return 0;
    got = fread(head, 1, sizeof(head), file);
    fclose(file);
    if (got < sizeof(head)) return 0;
    if (memcmp(head, "\x89PNG\r\n\x1A\n", 8) || memcmp(head + 12, "IHDR", 4)) return 0;
    *width = (int)((unsigned)head[16] << 24 | (unsigned)head[17] << 16 | (unsigned)head[18] << 8 | head[19]);
    *height = (int)((unsigned)head[20] << 24 | (unsigned)head[21] << 16 | (unsigned)head[22] << 8 | head[23]);
    return *width > 0 && *height > 0;
}

/* Writes what `read` gives into `path`, at most PICTURE_IMPORT_BYTES: 1, or 0 with `why`. */
static int write_source(const char *path, PictureImportRead read, void *context, char *why, size_t why_size)
{
    unsigned char buffer[64 * 1024];
    FILE *file = NULL;
    long total = 0, got;
    int ok = 1, larger = 0;
    for (;;) {
        got = read(context, buffer, sizeof(buffer));
        if (got < 0 || got > (long)sizeof(buffer)) { ok = 0; break; }
        if (!got) break;
        if (total + got > (long)PICTURE_IMPORT_BYTES) { larger = 1; ok = 0; break; }
        if (!file && !(file = fopen(path, "wb"))) { ok = 0; break; }
        if (fwrite(buffer, 1, (size_t)got, file) != (size_t)got) { ok = 0; break; }
        total += got;
    }
    if (ok && !file) file = fopen(path, "wb"); /* an empty source is still a file, checked below */
    if (!file) ok = 0;
    else {
        if (fflush(file)) ok = 0;
        if (fsync(fileno(file))) ok = 0;
        if (fclose(file)) ok = 0;
    }
    if (larger) say(why, why_size, "the picture is larger than 32 MB");
    else if (!ok) say(why, why_size, "the picture could not be copied");
    return ok;
}

/* The written file is a usable picture: 1, or 0 with `why`. */
static int check_source(const char *path, char *why, size_t why_size)
{
    unsigned char record[CARD_ART_RECORD];
    char art_why[256] = "";
    int width, height;
    if (!png_size(path, &width, &height)) {
        say(why, why_size, "not a PNG: choose a .png file");
        return 0;
    }
    if (width > PICTURE_IMPORT_SIDE || height > PICTURE_IMPORT_SIDE) {
        say(why, why_size, "the picture is too large: at most 4096 x 4096");
        return 0;
    }
    if (!CardArt_FromImage(path, record, art_why, sizeof(art_why))) {
        say(why, why_size, "the PNG is damaged, or too big for the memory left");
        return 0;
    }
    return 1;
}

int PictureImport_Copy(const char *mod_directory, const char *stem, PictureImportRead read, void *context,
                       char *relative, size_t relative_size, char *why, size_t why_size)
{
    char folder[PATH_SIZE], temporary[PATH_SIZE], path[PATH_SIZE];
    int made_mod, made_folder, number, ok;
    if (relative && relative_size) relative[0] = '\0';
    if (!mod_directory || !*mod_directory || !read || !relative || !relative_size || !stem_ok(stem) ||
        snprintf(temporary, sizeof(temporary), "%s/" IMPORT_FOLDER "/%s.tmp", mod_directory, stem) >=
            (int)sizeof(temporary)) {
        say(why, why_size, "the picture could not be copied");
        return 0;
    }
    snprintf(folder, sizeof(folder), "%s/" IMPORT_FOLDER, mod_directory); /* shorter than `temporary`, which fits */
    made_mod = !exists(mod_directory); /* a mod that was never saved has no folder yet */
    made_folder = !exists(folder);
    if (made_folder && Paths_MakeDirs(folder)) {
        say(why, why_size, "the picture could not be copied");
        if (made_mod) rmdir(mod_directory);
        return 0;
    }
    ok = write_source(temporary, read, context, why, why_size) && check_source(temporary, why, why_size);
    if (ok) {
        for (number = 1; number < NAMES_TO_TRY; number++) {
            int fits = name_of(relative, relative_size, path, sizeof(path), mod_directory, stem, number);
            if (fits && exists(path)) continue; /* never over another picture */
            if (!fits || rename(temporary, path)) {
                say(why, why_size, "the picture could not be copied");
                break;
            }
            remember(mod_directory, relative, made_mod, made_folder);
            return 1;
        }
        if (number == NAMES_TO_TRY) say(why, why_size, "too many pictures for this card");
    }
    relative[0] = '\0'; /* there is no such file */
    remove(temporary);
    if (made_folder) rmdir(folder); /* each fails when something is in it */
    if (made_mod) rmdir(mod_directory);
    return 0;
}

typedef struct {
    FILE *file;
} FileReader;

static long file_read(void *context, void *out, size_t size)
{
    FileReader *reader = context;
    size_t got = fread(out, 1, size, reader->file);
    if (got < size && ferror(reader->file)) return -1;
    return (long)got;
}

int PictureImport_CopyFile(const char *mod_directory, const char *stem, const char *from, char *relative,
                           size_t relative_size, char *why, size_t why_size)
{
    FileReader reader;
    int ok;
    if (relative && relative_size) relative[0] = '\0';
    reader.file = from ? fopen(from, "rb") : NULL;
    if (!reader.file) {
        say(why, why_size, "the picture could not be copied");
        return 0;
    }
    ok = PictureImport_Copy(mod_directory, stem, file_read, &reader, relative, relative_size, why, why_size);
    fclose(reader.file);
    return ok;
}
