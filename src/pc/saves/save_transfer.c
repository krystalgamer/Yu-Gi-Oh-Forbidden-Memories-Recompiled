/* Moving the player's progress to another phone or PC, and back (save_transfer.h). */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1
#include "save_transfer.h"
#include "save_slots.h"
#include "pc/compat/posix.h"
#include "pc/platform/paths.h"
#include "pc/mods/import.h"
#include "pc/guest/sha256.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MANIFEST "saves.txt"
#define PREFIX "progress/"
#define MOD_DATA "mod-data/"
#define PATH_SIZE 1200
#define NAME_SIZE 256        /* a progress name, "saves/slot01.sav" */
#define ID_SIZE 64           /* a mod's id (import.c id_valid) */
#define NAMES_MAX 300        /* what one import replaces: paths.h's names and mod-data folders */
#define STAMP_SIZE 40
#define SLOT_HEADER 0x200    /* a save slot file: save_slots.h */
#define SLOT_STATE 0x680

static char notice[1000], notice_mods[1000];

/* --- names and files --- */

static int join(char *out, size_t size, const char *folder, const char *name)
{
    return snprintf(out, size, "%s/%s", folder, name) < (int)size;
}

static int too_long(char *why, size_t why_size)
{
    snprintf(why, why_size, "The game's folder has too long a path.");
    return 0;
}

static int plain_id(const char *id, size_t length)
{
    return length && length < ID_SIZE &&
           strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") >= length;
}

/* A file of the progress, as both ends take it: one of paths.h's names or a file in a mod's folder, and a
 * name every system can have. */
static int progress_file(const char *name)
{
    const char *at;
    if (strlen(name) >= NAME_SIZE || !Paths_Contained(name) || strpbrk(name, "<>:\"|?*\\")) return 0;
    for (at = name; *at; at++)
        if ((unsigned char)*at < 0x20) return 0;
    if (strncmp(name, MOD_DATA, sizeof(MOD_DATA) - 1)) return Paths_IsProgress(name);
    name += sizeof(MOD_DATA) - 1;
    return strchr(name, '/') && plain_id(name, strcspn(name, "/"));
}

/* Anything at all with that name, a link that leads nowhere too. */
static int taken(const char *path)
{
    struct stat info;
#ifdef _WIN32
    return Memories_IsLink(path) || !stat(path, &info) || errno != ENOENT;
#else
    return !lstat(path, &info) || (errno != ENOENT && errno != ENOTDIR);
#endif
}

static int is_link(const char *path)
{
#ifdef _WIN32
    return Memories_IsLink(path);
#else
    struct stat info;
    return !lstat(path, &info) && S_ISLNK(info.st_mode);
#endif
}

static int is_dir(const char *path)
{
    struct stat info;
    return !stat(path, &info) && S_ISDIR(info.st_mode);
}

static void make_parent(const char *path)
{
    char folder[PATH_SIZE], *slash;
    snprintf(folder, sizeof(folder), "%s", path);
    if ((slash = strrchr(folder, '/')) != NULL) {
        *slash = '\0';
        Paths_MakeDirs(folder);
    }
}

static void sync_path(const char *path)
{
#ifdef _WIN32
    FILE *file = fopen(path, "rb+");
    if (!file) return;
    fsync(fileno(file));
    fclose(file);
#else
    int fd = open(path, O_RDONLY);   /* a folder too: its names */
    if (fd < 0) return;
    fsync(fd);
    close(fd);
#endif
}

static int ends_with(const char *name, const char *end)
{
    size_t length = strlen(name), tail = strlen(end);
    return length >= tail && !strcmp(name + length - tail, end);
}

/* A file whole in memory, at most `most` bytes: freed by the caller, NULL when it cannot be read. */
static unsigned char *read_file(const char *path, unsigned long most, size_t *size)
{
    struct stat info;
    FILE *file;
    unsigned char *data = NULL;
    if (stat(path, &info) || !S_ISREG(info.st_mode) || (unsigned long long)info.st_size > most) return NULL;
    if (!(file = fopen(path, "rb"))) return NULL;
    if ((data = malloc((size_t)info.st_size + 1)) != NULL) {
        *size = fread(data, 1, (size_t)info.st_size, file);
        if (ferror(file) || *size != (size_t)info.st_size) {
            free(data);
            data = NULL;
        } else {
            data[*size] = 0;
        }
    }
    fclose(file);
    return data;
}

static void hex_hash(const unsigned char *data, size_t size, char out[65])
{
    uint8_t digest[32];
    int i;
    Sha256(data, size, digest);
    for (i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", digest[i]);
}

/* --- the names this module gives: saves-YYYYMMDD-HHMMSS, and -2, -3 .. for a backup taken already --- */

static void new_stamp(char *out, size_t size)
{
    time_t now = time(NULL);
    struct tm when;
#ifdef _WIN32
    when = *localtime(&now);
#else
    localtime_r(&now, &when);
#endif
    strftime(out, size, "saves-%Y%m%d-%H%M%S", &when);
}

static size_t stamp_length(const char *name)
{
    static const char form[] = "saves-dddddddd-dddddd";
    size_t i;
    for (i = 0; form[i]; i++)
        if (form[i] == 'd' ? name[i] < '0' || name[i] > '9' : name[i] != form[i]) return 0;
    return i;
}

static int own_name(const char *name, const char *end)
{
    size_t at = stamp_length(name);
    if (!at) return 0;
    if (!*end && name[at] == '-' && name[at + 1]) at += 1 + strspn(name + at + 1, "0123456789");
    return !strcmp(name + at, end);
}

/* Keeps `newest` and the SAVE_TRANSFER_KEPT - 1 next ones of the names this module gave (own_name) in
 * `folder`: the time in a name sorts it. Anything else there, and a link, stays. */
static void prune(const char *folder, const char *end, const char *newest)
{
    for (;;) {
        DIR *directory = opendir(folder);
        struct dirent *item;
        char oldest[NAME_SIZE] = "", path[PATH_SIZE];
        int count = 0;
        if (!directory) return;
        while ((item = readdir(directory)) != NULL) {
            if (strlen(item->d_name) >= sizeof(oldest) || !own_name(item->d_name, end) ||
                !strcmp(item->d_name, newest) || !join(path, sizeof(path), folder, item->d_name) || is_link(path))
                continue;
            count++;
            if (!oldest[0] || strcmp(item->d_name, oldest) < 0) snprintf(oldest, sizeof(oldest), "%s", item->d_name);
        }
        closedir(directory);
        if (count < SAVE_TRANSFER_KEPT) return;
        join(path, sizeof(path), folder, oldest);
        if (is_dir(path) ? Mods_ImportRemoveTree(path) : remove(path)) return;
        fprintf(stderr, "memories-pc: saves: the old %s is gone (%d are kept)\n", path, SAVE_TRANSFER_KEPT);
    }
}

void SaveTransfer_NewName(char *out, size_t size)
{
    char stamp[STAMP_SIZE];
    new_stamp(stamp, sizeof(stamp));
    snprintf(out, size, "%s.yfmsaves", stamp);
}

/* --- export --- */

typedef struct Export {
    ModsZipOut *zip;
    char *manifest;
    size_t used, room;
    unsigned long long bytes;
    int count, left_out;
    char *why;
    size_t why_size;
} Export;

static int manifest_add(Export *export, const char *format, ...)
{
    va_list arguments;
    int length;
    if (export->used + NAME_SIZE + 1200 > export->room) {
        size_t room = export->room ? export->room * 2 : 16384;
        char *grown = realloc(export->manifest, room);
        if (!grown) {
            snprintf(export->why, export->why_size, "Out of memory.");
            return 0;
        }
        export->manifest = grown;
        export->room = room;
    }
    va_start(arguments, format);
    length = vsnprintf(export->manifest + export->used, export->room - export->used, format, arguments);
    va_end(arguments);
    if (length < 0 || (size_t)length >= export->room - export->used) return 0;
    export->used += (size_t)length;
    return 1;
}

static int export_file(Export *export, const char *path, const char *name)
{
    struct stat info;
    unsigned char *data;
    char entry[NAME_SIZE + 16], hash[65];
    size_t size = 0;
    int ok;
    /* What a write cut short left is nobody's progress. */
    if (ends_with(name, ".partial") || ends_with(name, ".tmp")) return 1;
    if (!progress_file(name)) {
        fprintf(stderr, "memories-pc: saves: %s is not exported: its name cannot be on every system\n", name);
        export->left_out++;
        return 1;
    }
    if (stat(path, &info)) return 1;   /* gone meanwhile */
    if ((unsigned long long)info.st_size > SAVE_TRANSFER_ENTRY_MAX || export->count >= SAVE_TRANSFER_ENTRIES - 1 ||
        export->bytes + (unsigned long long)info.st_size > SAVE_TRANSFER_BYTES - (1ul << 20)) {
        if (!strncmp(name, MOD_DATA, sizeof(MOD_DATA) - 1)) {
            fprintf(stderr, "memories-pc: saves: %s is not exported: too large\n", name);
            export->left_out++;
            return 1;
        }
        snprintf(export->why, export->why_size, "Your progress is too large for one file (%s).", name);
        return 0;
    }
    if (!(data = read_file(path, SAVE_TRANSFER_ENTRY_MAX, &size))) {
        snprintf(export->why, export->why_size, "Could not read %s.", path);
        return 0;
    }
    /* The bytes hashed are the bytes written, whatever happens to the file. */
    hex_hash(data, size, hash);
    snprintf(entry, sizeof(entry), PREFIX "%s", name);
    ok = Mods_ZipAddData(export->zip, entry, (const char *)data, size, export->why, export->why_size) &&
         manifest_add(export, "file %s %lu %s\n", hash, (unsigned long)size, entry);
    free(data);
    export->bytes += size;
    export->count += ok;
    return ok;
}

/* A file, or a folder with what is in it. A link at the top is the player's own arrangement (the saves on
 * another disk) and is followed; one inside is not. */
static int export_path(Export *export, const char *path, const char *name, int depth)
{
    struct stat info;
    DIR *folder;
    struct dirent *item;
    int ok = 1;
    if (depth && is_link(path)) return 1;
    if (stat(path, &info)) {
        if (errno == ENOENT) return 1;
        snprintf(export->why, export->why_size, "Could not read %s: %s.", path, strerror(errno));
        return 0;
    }
    if (S_ISREG(info.st_mode)) return export_file(export, path, name);
    if (!S_ISDIR(info.st_mode)) return 1;
    if (depth > 8) {
        fprintf(stderr, "memories-pc: saves: %s is not exported: too many folders deep\n", name);
        export->left_out++;
        return 1;
    }
    if (!(folder = opendir(path))) {
        snprintf(export->why, export->why_size, "Could not read %s: %s.", path, strerror(errno));
        return 0;
    }
    while (ok && (item = readdir(folder)) != NULL) {
        char inner[PATH_SIZE], inner_name[NAME_SIZE];
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, "..")) continue;
        if (join(inner, sizeof(inner), path, item->d_name) && join(inner_name, sizeof(inner_name), name, item->d_name))
            ok = export_path(export, inner, inner_name, depth + 1);
        else {
            fprintf(stderr, "memories-pc: saves: %s/%s is not exported: its path is too long\n", path, item->d_name);
            export->left_out++;
        }
    }
    closedir(folder);
    return ok;
}

int SaveTransfer_Export(const char *user, const char *file, const char *mods, char *why, size_t why_size)
{
    Export export = {0};
    char partial[PATH_SIZE], path[PATH_SIZE], exports[PATH_SIZE];
    const char *name;
    int i, ok;
    size_t length;
    export.why = why;
    export.why_size = why_size;
    why[0] = '\0';
    if (snprintf(partial, sizeof(partial), "%s.partial", file) >= (int)sizeof(partial)) return too_long(why, why_size);
    make_parent(file);
    if (!(export.zip = Mods_ZipCreate(partial, why, why_size))) return 0;
    ok = manifest_add(&export, "yfm-saves %d\nmods %.1000s\n", SAVE_TRANSFER_FORMAT, mods ? mods : "");
    for (i = 0; ok && (name = Paths_ProgressName(i)) != NULL; i++)
        ok = join(path, sizeof(path), user, name) ? export_path(&export, path, name, 0) : too_long(why, why_size);
    if (ok && join(path, sizeof(path), user, "mod-data")) ok = export_path(&export, path, "mod-data", 0);
    if (ok && !export.count) {
        snprintf(why, why_size, "There is no saved progress to export yet: save your game first.");
        ok = 0;
    }
    if (ok) ok = Mods_ZipAddData(export.zip, MANIFEST, export.manifest, export.used, why, why_size);
    free(export.manifest);
    if (!ok) {
        char ignored[400];
        Mods_ZipAbandon(export.zip);
        Mods_ZipFinish(export.zip, ignored, sizeof(ignored));   /* frees it and removes the file */
        if (!why[0]) snprintf(why, why_size, "Something went wrong.");
        return 0;
    }
    if (!Mods_ZipFinish(export.zip, why, why_size)) return 0;
    sync_path(partial);
    Paths_WriteBegin();
    if (rename(partial, file)) {
        Paths_WriteError(why, why_size, file);
        remove(partial);
        return 0;
    }
    fprintf(stderr, "memories-pc: saves: %d files exported to %s\n", export.count, file);
    why[0] = '\0';
    if (export.left_out)
        snprintf(why, why_size, "%d file%s of your mods could not go in it (the size or the name).", export.left_out,
                 export.left_out == 1 ? "" : "s");
    if (join(exports, sizeof(exports), user, "exports/") && !strncmp(file, exports, length = strlen(exports))) {
        exports[length - 1] = '\0';
        prune(exports, ".yfmsaves", file + length);
    }
    return 1;
}

/* --- checking and staging --- */

typedef struct Listed {
    char name[NAME_SIZE + 16], hash[65];
    int found;
} Listed;

/* The next line of `text`, ended in place; NULL past the last. */
static char *next_line(char **text)
{
    char *line = *text, *end;
    if (!line || !*line) return NULL;
    end = line + strcspn(line, "\r\n");
    *text = *end ? end + 1 + (end[0] == '\r' && end[1] == '\n') : end;
    *end = '\0';
    return line;
}

static int damaged(char *why, size_t why_size, const char *detail)
{
    snprintf(why, why_size, "That saves file is damaged, so nothing was changed (%s).", detail);
    return 0;
}

/* The manifest's text read into `list` (SAVE_TRANSFER_ENTRIES): how many files, or -1 with why. */
static int read_manifest(char *text, Listed *list, char *mods, size_t mods_size, char *why, size_t why_size)
{
    char *line = next_line(&text);
    int format = 0, count = 0;
    if (!line || sscanf(line, "yfm-saves %d", &format) != 1 || format < 1) {
        snprintf(why, why_size, "That is not a saves file of this game.");
        return -1;
    }
    if (format > SAVE_TRANSFER_FORMAT) {
        snprintf(why, why_size, "That saves file is from a newer version of the game: update the game to import it.");
        return -1;
    }
    while ((line = next_line(&text)) != NULL) {
        unsigned long size;
        int at = 0;
        if (!strncmp(line, "mods ", 5)) snprintf(mods, mods_size, "%s", line + 5);
        if (strncmp(line, "file ", 5)) continue;
        if (count == SAVE_TRANSFER_ENTRIES || sscanf(line, "file %64s %lu %n", list[count].hash, &size, &at) != 2 ||
            !at || strlen(line + at) >= sizeof(list[0].name)) {
            damaged(why, why_size, "its list of files is not one the game makes");
            return -1;
        }
        snprintf(list[count++].name, sizeof(list[0].name), "%s", line + at);
    }
    return count;
}

/* The file's entries, checked against the manifest, unpacked into `checking`. */
static int unpack(ModsImport *import, const char *checking, char *mods, size_t mods_size, char *why, size_t why_size)
{
    char path[PATH_SIZE], detail[NAME_SIZE + 60];
    Listed *list;
    unsigned char *data;
    unsigned long long total = 0;
    const char *entry;
    size_t size = 0;
    int i, k, count = -1, files = 0;
    if (!join(path, sizeof(path), checking, MANIFEST)) return too_long(why, why_size);
    if (!(list = calloc(SAVE_TRANSFER_ENTRIES, sizeof(*list)))) {
        snprintf(why, why_size, "Out of memory.");
        return 0;
    }
    why[0] = '\0';
    if (Mods_ImportExtract(import, MANIFEST, path, 4ul << 20, why, why_size) == 1 &&
        (data = read_file(path, 4ul << 20, &size)) != NULL) {
        count = read_manifest((char *)data, list, mods, mods_size, why, why_size);
        free(data);
    } else if (!why[0]) {
        snprintf(why, why_size, "That is not a saves file of this game.");
    }
    remove(path);
    for (i = 0; count >= 0 && (entry = Mods_ImportFile(import, i)) != NULL; i++) {
        const char *name = entry + sizeof(PREFIX) - 1;
        char hash[65];
        if (!strcmp(entry, MANIFEST)) continue;
        if (strncmp(entry, PREFIX, sizeof(PREFIX) - 1) || !progress_file(name)) {
            snprintf(why, why_size, "That file holds something that is not saved progress, so nothing was changed.");
            fprintf(stderr, "memories-pc: saves: import refused: the entry %s\n", entry);
            goto failed;
        }
        for (k = 0; k < count && strcmp(list[k].name, entry); k++) {}
        snprintf(detail, sizeof(detail), "%s", name);
        if (k == count || list[k].found++ || !join(path, sizeof(path), checking, name)) {
            damaged(why, why_size, detail);
            goto failed;
        }
        make_parent(path);
        if (Mods_ImportExtract(import, entry, path, SAVE_TRANSFER_ENTRY_MAX, why, why_size) != 1) goto failed;
        if (!(data = read_file(path, SAVE_TRANSFER_ENTRY_MAX, &size))) {
            snprintf(why, why_size, "Could not read %s.", path);
            goto failed;
        }
        hex_hash(data, size, hash);
        free(data);
        if (strcmp(hash, list[k].hash)) {
            damaged(why, why_size, detail);
            goto failed;
        }
        if ((total += size) > SAVE_TRANSFER_BYTES) {
            snprintf(why, why_size, "That saves file is too large.");
            goto failed;
        }
        sync_path(path);
        files++;
    }
    if (count >= 0 && files != count) {
        damaged(why, why_size, "some of its files are missing");
        goto failed;
    }
    if (!count) snprintf(why, why_size, "That saves file holds no saves.");
    free(list);
    return count > 0;
failed:
    free(list);
    return 0;
}

/* "2 saves (YUGI, KAIBA)": the slots of `folder`, and the names in those that are sound. */
static void describe(const char *folder, int (*slot_check)(unsigned char *state), char *out, size_t size)
{
    /* Static, as the slot menu's: the check is the game's, which on a translated build takes only memory the
       runtime knows. */
    static unsigned char image[0x2000];
    char names[300] = "", path[PATH_SIZE];
    int slot, slots = 0;
    for (slot = 1; slot <= 99; slot++) {
        unsigned char *data, *state = NULL;
        char name[16] = "";
        size_t got = 0, used;
        int copy;
        if (snprintf(path, sizeof(path), "%s/saves/slot%02d.sav", folder, slot) >= (int)sizeof(path)) break;
        if (!(data = read_file(path, 1ul << 20, &got))) continue;
        slots++;
        if (got > sizeof(image)) got = sizeof(image);
        memcpy(image, data, got);
        free(data);
        for (copy = 0; copy < 2 && !state && slot_check; copy++) {
            size_t at = SLOT_HEADER + (size_t)copy * SLOT_STATE;
            if (got >= at + SLOT_STATE && slot_check(image + at)) state = image + at;
        }
        if (state) SaveSlots_StateName(state, name, sizeof(name));
        used = strlen(names);
        if (state && name[0] && used + sizeof(name) + 2 < sizeof(names))
            snprintf(names + used, sizeof(names) - used, "%s%s", used ? ", " : "", name);
    }
    snprintf(out, size, "%d save%s%s%s%s", slots, slots == 1 ? "" : "s", names[0] ? " (" : "", names,
             names[0] ? ")" : "");
}

static int import_paths(const char *user, char staged[PATH_SIZE], char marker[PATH_SIZE], char checking[PATH_SIZE])
{
    /* With room for the longest path below it: a backup's name, a mod's folder and a number. */
    return strlen(user) < PATH_SIZE - 200 && join(staged, PATH_SIZE, user, "imports/staged") && join(marker, PATH_SIZE, user, "imports/pending.txt") &&
           join(checking, PATH_SIZE, user, "imports/checking");
}

/* The mods of the import staged last, kept for Commit's marker. */
static char staged_mods[1000];

int SaveTransfer_Prepare(const char *user, const char *file, int (*slot_check)(unsigned char *state), char *summary,
                         size_t summary_size, char *why, size_t why_size)
{
    char staged[PATH_SIZE], marker[PATH_SIZE], checking[PATH_SIZE];
    struct stat info;
    ModsImport *import;
    int ok;
    why[0] = '\0';
    if (!import_paths(user, staged, marker, checking)) return too_long(why, why_size);
    if (taken(marker)) {
        snprintf(why, why_size, "Another import waits for the game to start again: close the game and open it first.");
        return 0;
    }
    if (stat(file, &info) || !S_ISREG(info.st_mode)) {
        snprintf(why, why_size, "Could not read that file.");
        return 0;
    }
    if ((unsigned long long)info.st_size > SAVE_TRANSFER_BYTES) {
        snprintf(why, why_size, "That file is too large to be a saves file.");
        return 0;
    }
    Mods_ImportRemoveTree(checking);
    Mods_ImportRemoveTree(staged);
    if (Paths_MakeDirs(checking)) {
        snprintf(why, why_size, "Could not make %s: %s.", checking, strerror(errno));
        return 0;
    }
    if (!(import = Mods_ImportOpen(file, why, why_size))) {
        Mods_ImportRemoveTree(checking);
        return 0;
    }
    staged_mods[0] = '\0';
    ok = unpack(import, checking, staged_mods, sizeof(staged_mods), why, why_size);
    Mods_ImportClose(import);
    Paths_WriteBegin();
    if (ok && rename(checking, staged)) {
        Paths_WriteError(why, why_size, staged);
        ok = 0;
    }
    if (!ok) {
        fprintf(stderr, "memories-pc: saves: %s not imported: %s\n", file, why);
        Mods_ImportRemoveTree(checking);
        return 0;
    }
    describe(staged, slot_check, summary, summary_size);
    return 1;
}

void SaveTransfer_Cancel(const char *user)
{
    char staged[PATH_SIZE], marker[PATH_SIZE], checking[PATH_SIZE];
    if (!import_paths(user, staged, marker, checking)) return;
    remove(marker);
    Mods_ImportRemoveTree(staged);
    Mods_ImportRemoveTree(checking);
}

/* The marker's text: the backup's name, the file's mods, and each name the import holds. */
static int marker_text(const char *staged, const char *stamp, char *text, size_t size)
{
    char path[PATH_SIZE];
    const char *name;
    size_t used = (size_t)snprintf(text, size, "stamp %s\nmods %s\n", stamp, staged_mods);
    int i, count = 0;
    DIR *folder;
    struct dirent *item;
    for (i = 0; (name = Paths_ProgressName(i)) != NULL; i++) {
        if (!join(path, sizeof(path), staged, name) || !taken(path)) continue;
        used += (size_t)snprintf(text + used, size - used, "name %s\n", name);
        count++;
    }
    if (join(path, sizeof(path), staged, "mod-data") && (folder = opendir(path)) != NULL) {
        while ((item = readdir(folder)) != NULL) {
            if (!plain_id(item->d_name, strlen(item->d_name))) continue;
            if (count == NAMES_MAX || used + ID_SIZE + 20 > size) {
                closedir(folder);
                return 0;
            }
            used += (size_t)snprintf(text + used, size - used, "name " MOD_DATA "%s\n", item->d_name);
            count++;
        }
        closedir(folder);
    }
    return 1;
}

int SaveTransfer_Commit(const char *user, char *why, size_t why_size)
{
    static char text[NAMES_MAX * (ID_SIZE + 20) + 2000];
    char staged[PATH_SIZE], marker[PATH_SIZE], checking[PATH_SIZE], temporary[PATH_SIZE + 8], backup[PATH_SIZE];
    char first[STAMP_SIZE], stamp[STAMP_SIZE + 12];
    FILE *file;
    int n, ok;
    if (!import_paths(user, staged, marker, checking)) return too_long(why, why_size);
    if (!is_dir(staged)) {
        snprintf(why, why_size, "The saves to import are not there any more.");
        return 0;
    }
    new_stamp(first, sizeof(first));
    snprintf(stamp, sizeof(stamp), "%s", first);
    for (n = 2; snprintf(backup, sizeof(backup), "%s/backups/%s", user, stamp) < (int)sizeof(backup) && taken(backup); n++)
        snprintf(stamp, sizeof(stamp), "%s-%d", first, n);
    if (!marker_text(staged, stamp, text, sizeof(text))) {
        snprintf(why, why_size, "That saves file holds the data of too many mods.");
        return 0;
    }
    /* Whole on the disk before it has its name. */
    snprintf(temporary, sizeof(temporary), "%s.tmp", marker);
    Paths_WriteBegin();
    ok = (file = fopen(temporary, "wb")) != NULL;
    if (file) {
        ok = fwrite(text, 1, strlen(text), file) == strlen(text) && !fflush(file) && !fsync(fileno(file));
        if (fclose(file)) ok = 0;
    }
    if (!ok || rename(temporary, marker)) {
        Paths_WriteError(why, why_size, marker);
        remove(temporary);
        return 0;
    }
    return 1;
}

/* --- the start --- */

#ifdef SAVE_TRANSFER_TEST_HOOKS
int (*SaveTransfer_TestMove)(const char *from, const char *to);
#endif

/* `from` becomes `to`: 0, -1 with why, or -2 where a test ends the process. A folder of another app or account
 * (a phone's files put back by hand) does not move: it is renewed, as a save does with it (paths.h). */
static int move(const char *from, const char *to, char *why, size_t why_size)
{
    int attempt, error = 0;
    make_parent(to);
    for (attempt = 0; attempt < 2; attempt++) {
        char aside[PATH_SIZE + 40];
        Paths_WriteBegin();
#ifdef SAVE_TRANSFER_TEST_HOOKS
        if (SaveTransfer_TestMove && (error = SaveTransfer_TestMove(from, to)) < 0) return -2;
        if (!error)
#endif
        {
            if (!rename(from, to)) return 0;
            error = errno;
        }
        if (attempt || (error != EACCES && error != EPERM) || is_link(from) || !is_dir(from) ||
            Paths_RenewFolder(from, aside, sizeof(aside)))
            break;
        fprintf(stderr, "memories-pc: saves: %s was not the game's own: renewed, the old one is %s\n", from, aside);
    }
    errno = error;
    Paths_WriteError(why, why_size, from);
    return -1;
}

typedef struct Marker {
    char stamp[STAMP_SIZE + 12], mods[1000];
    char names[NAMES_MAX + 20][ID_SIZE + 16];   /* the import's, then the rest of paths.h's */
    int count, listed;
} Marker;

static int read_marker(const char *path, Marker *marker)
{
    size_t size;
    char *data = (char *)read_file(path, 1ul << 20, &size), *text = data, *line;
    const char *name;
    int i, k;
    memset(marker, 0, sizeof(*marker));
    while ((line = next_line(&text)) != NULL) {
        if (!strncmp(line, "stamp ", 6)) snprintf(marker->stamp, sizeof(marker->stamp), "%s", line + 6);
        else if (!strncmp(line, "mods ", 5)) snprintf(marker->mods, sizeof(marker->mods), "%s", line + 5);
        else if (!strncmp(line, "name ", 5) && marker->listed < NAMES_MAX)
            snprintf(marker->names[marker->listed++], sizeof(marker->names[0]), "%s", line + 5);
    }
    free(data);
    marker->count = marker->listed;
    for (i = 0; (name = Paths_ProgressName(i)) != NULL; i++) {
        for (k = 0; k < marker->listed && strcmp(marker->names[k], name); k++) {}
        if (k == marker->listed && marker->count < NAMES_MAX + 20)
            snprintf(marker->names[marker->count++], sizeof(marker->names[0]), "%s", name);
    }
    return marker->listed && own_name(marker->stamp, "");
}

int SaveTransfer_Apply(const char *user)
{
    static Marker marker;
    char staged[PATH_SIZE], marker_path[PATH_SIZE], checking[PATH_SIZE], backups[PATH_SIZE], backup[PATH_SIZE];
    char why[600] = "";
    int i, moved = 0, result = 0;
    if (!import_paths(user, staged, marker_path, checking) || !taken(marker_path)) return 0;
    if (!read_marker(marker_path, &marker) || !is_dir(staged)) {
        fprintf(stderr, "memories-pc: saves: the import's marker has no saves with it: dropped\n");
        SaveTransfer_Cancel(user);
        snprintf(notice, sizeof(notice),
                 "Nothing was imported: the saves to import are not there any more. Your progress is as it was.");
        return -1;
    }
    if (!join(backups, sizeof(backups), user, "backups") || !join(backup, sizeof(backup), backups, marker.stamp)) return 0;
    Paths_MakeDirs(backup);
    for (i = 0; i < marker.count && !result; i++) {
        char live[PATH_SIZE], next[PATH_SIZE], old[PATH_SIZE];
        int n, waits;
        if (!join(live, sizeof(live), user, marker.names[i]) || !join(next, sizeof(next), staged, marker.names[i]) ||
            !join(old, sizeof(old), backup, marker.names[i]))
            continue;   /* not with import_paths' limit */
        waits = i < marker.listed && taken(next);
        if (i < marker.listed && !waits) moved = 1;   /* by a start cut short */
        if (taken(live) && (waits || i >= marker.listed)) {
            /* Never over anything: what was played between two tries of an import gets a number. */
            for (n = 2; taken(old); n++)
                if (snprintf(old, sizeof(old), "%s/%s-%d", backup, marker.names[i], n) >= (int)sizeof(old)) break;
            if (!(result = move(live, old, why, sizeof(why)))) moved = 1;
        }
        if (waits && !result && !(result = move(next, live, why, sizeof(why)))) moved = 1;
    }
    if (result == -2) return -2;
    if (result) {
        fprintf(stderr, "memories-pc: saves: import %s: %s\n", marker.stamp, why);
        /* Not one name has moved, now or before: an empty backup alone does not say it (a name the player did not
           have yet leaves nothing there). */
        if (!moved && !rmdir(backup)) {
            SaveTransfer_Cancel(user);
            snprintf(notice, sizeof(notice), "Nothing was imported. %.600s Your progress is as it was.", why);
        } else {
            snprintf(notice, sizeof(notice),
                     "Only a part of your saves could be imported. %.600s Close the game and open it again to finish. "
                     "Your earlier progress is safe in backups/%s, in the game's folder.", why, marker.stamp);
        }
        return -1;
    }
    /* All the names are on the disk before the marker goes. */
    sync_path(user);
    sync_path(backup);
#ifdef SAVE_TRANSFER_TEST_HOOKS
    if (SaveTransfer_TestMove && SaveTransfer_TestMove(marker_path, "") < 0) return -2;
#endif
    if (remove(marker_path)) fprintf(stderr, "memories-pc: saves: %s stays: %s\n", marker_path, strerror(errno));
    Mods_ImportRemoveTree(staged);
    if (!rmdir(backup)) snprintf(notice, sizeof(notice), "Your saves were imported.");   /* there was nothing before */
    else {
        prune(backups, "", marker.stamp);
        snprintf(notice, sizeof(notice),
                 "Your saves were imported. The progress you had before is in backups/%s, in the game's folder.",
                 marker.stamp);
    }
    snprintf(notice_mods, sizeof(notice_mods), "%s", marker.mods);
    fprintf(stderr, "memories-pc: saves: import %s applied\n", marker.stamp);
    return 1;
}

int SaveTransfer_TakeNotice(char *text, size_t size, char *mods, size_t mods_size)
{
    if (!notice[0]) return 0;
    snprintf(text, size, "%s", notice);
    snprintf(mods, mods_size, "%s", notice_mods);
    notice[0] = notice_mods[0] = '\0';
    return 1;
}
