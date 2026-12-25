/* A player's replay as one file (replay_file.h). */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE   /* realpath, under -std=c11 on glibc (mods.c asks the same) */
#include "pc/compat/fs.h"
#include "replay_file.h"
#include "replay_folders.h"
#include "pc/mods/import.h"
#include "pc/mods/json.h"
#include "pc/platform/paths.h"
#include <dirent.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <wchar.h>
#include <unistd.h> /* access, F_OK (compat/fs.h has it on Windows) */

#define RECORDING_MAX (256ul << 20) /* about 50 hours of pad changes and frame hashes */
#define STATE_MAX (64ul << 20)      /* a save state is some 8 MB, an arm64 one 15, and 8 more with the mods' packet area full */
#define PROGRESS_MAX (16ul << 20)   /* one progress file: a slot is 8 KB, a card 128 KB */

static int copy_file(const char *from, const char *to)
{
    static char buffer[65536];
    FILE *in = fopen(from, "rb"), *out;
    size_t got;
    int ok = 1;
    if (!in) return -1;
    if (!(out = fopen(to, "wb"))) {
        fclose(in);
        return -1;
    }
    while ((got = fread(buffer, 1, sizeof(buffer), in)) > 0) {
        if (fwrite(buffer, 1, got, out) != got) {
            ok = 0;
            break;
        }
    }
    if (ferror(in)) ok = 0;
    fclose(in);
    if (fclose(out)) ok = 0;
    if (!ok) remove(to);
    return ok ? 0 : -1;
}

static int is_directory(const char *path)
{
    struct stat info;
    return !stat(path, &info) && S_ISDIR(info.st_mode);
}

static int is_file(const char *path)
{
    struct stat info;
    return !stat(path, &info) && S_ISREG(info.st_mode);
}

/* Calls `each` for every plain file right in `directory` (no deeper: the
 * progress folders are flat). */
static int each_file(const char *directory, int (*each)(const char *path, const char *name, void *context),
                     void *context)
{
    DIR *listing = opendir(directory);
    struct dirent *entry;
    int failed = 0;
    if (!listing) return 0;
    while (!failed && (entry = readdir(listing))) {
        char path[1200];
        if (entry->d_name[0] == '.') continue;
        if (snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name) >= (int)sizeof(path)) continue;
        if (Mods_ImportIsLink(path) || !is_file(path)) continue;
        failed = each(path, entry->d_name, context);
    }
    closedir(listing);
    return failed;
}

static int work_folder(const char *file, char *out, size_t size)
{
    return snprintf(out, size, "%s.parts", file) >= (int)size ? -1 : 0;
}

/* --- one file, however it is spelled ------------------------------------ */

#ifdef _WIN32
__declspec(dllimport) unsigned long __stdcall GetFullPathNameW(const wchar_t *, unsigned long, wchar_t *, wchar_t **);
__declspec(dllimport) unsigned long __stdcall GetLongPathNameW(const wchar_t *, wchar_t *, unsigned long);
__declspec(dllimport) int __stdcall LCMapStringEx(const wchar_t *, unsigned long, const wchar_t *, int, wchar_t *, int, void *,
                                                  void *, intptr_t);
#define REPLAY_LCMAP_UPPERCASE 0x200u /* LCMAP_UPPERCASE */
#endif
#define CANON_MAX 1300

#ifndef _WIN32
/* "/a//b/./c/../d" as "/a/b/d": a path that starts with "/", spelled one way. */
static void flatten(char *path)
{
    char out[CANON_MAX];
    size_t used = 0;
    const char *at = path;
    while (*at) {
        size_t length;
        while (*at == '/') at++;
        length = strcspn(at, "/");
        if (!length) break;
        if (length == 1 && at[0] == '.') {
            /* here */
        } else if (length == 2 && at[0] == '.' && at[1] == '.') {
            while (used && out[used - 1] != '/') used--;
            if (used) used--;
        } else {
            out[used++] = '/';
            memcpy(out + used, at, length);
            used += length;
        }
        at += length;
    }
    if (!used) out[used++] = '/';
    out[used] = '\0';
    memcpy(path, out, used + 1);
}
#endif

/* The file `path` names, as one string for comparing two names of it: absolute,
 * without "." and "..", one kind of slash, and where it exists with its links
 * followed (the longest part that exists is resolved: the file itself need not
 * be there yet). Where the file system does not tell "A" from "a" (Windows,
 * macOS) also in one case. On Windows the long name of an 8.3 short one, and
 * the extended-length prefix taken off; a junction is not followed there (stat follows it, which is
 * why nothing below removes through one). 0, or -1 when it is not a name or
 * does not fit. */
static int canonical_file(const char *path, char *out, size_t size)
{
    char work[CANON_MAX];
#ifdef _WIN32
    wchar_t *wide, full[CANON_MAX], head[CANON_MAX], longer[CANON_MAX];
    char plain[CANON_MAX], *narrow;
    unsigned long length;
    size_t cut, i;
    if (snprintf(plain, sizeof(plain), "%s", path) >= (int)sizeof(plain)) return -1;
    for (i = 0; plain[i]; i++)
        if (plain[i] == '\\') plain[i] = '/';
    if (!strncmp(plain, "//?/UNC/", 8)) memmove(plain + 2, plain + 8, strlen(plain + 8) + 1);
    else if (!strncmp(plain, "//?/", 4) || !strncmp(plain, "//./", 4)) memmove(plain, plain + 4, strlen(plain + 4) + 1);
    if (!(wide = Memories_Utf8ToWide(plain))) return -1;
    length = GetFullPathNameW(wide, CANON_MAX, full, NULL);
    free(wide);
    if (!length || length >= CANON_MAX) return -1;
    /* A short name ("PROGRA~1") spells the same file as the long one: the longest part that exists. */
    for (cut = wcslen(full); cut > 3;) {
        memcpy(head, full, cut * sizeof(wchar_t));
        head[cut] = 0;
        length = GetLongPathNameW(head, longer, CANON_MAX);
        if (length && length < CANON_MAX && length + wcslen(full + cut) < CANON_MAX) {
            memcpy(longer + length, full + cut, (wcslen(full + cut) + 1) * sizeof(wchar_t));
            memcpy(full, longer, (wcslen(longer) + 1) * sizeof(wchar_t));
            break;
        }
        while (cut > 3 && full[cut - 1] != L'\\') cut--;
        if (cut > 3) cut--;
    }
    /* One case, as the file system has it: NTFS folds every letter by a table of upper cases (an E with an
     * acute accent is the small one), which the invariant upper case follows; towlower folds A-Z only. */
    for (i = 0; full[i]; i++)
        if (full[i] == L'\\') full[i] = L'/';
    if (!LCMapStringEx(L"", REPLAY_LCMAP_UPPERCASE, full, -1, full, CANON_MAX, NULL, NULL, 0)) return -1;
    if (!(narrow = Memories_WideToUtf8(full))) return -1;
    length = (unsigned long)snprintf(work, sizeof(work), "%s", narrow);
    free(narrow);
    if (length >= sizeof(work)) return -1;
#else
    char whole[CANON_MAX];
    size_t cut;
    if (path[0] == '/') {
        if (snprintf(whole, sizeof(whole), "%s", path) >= (int)sizeof(whole)) return -1;
    } else {
        char here[CANON_MAX];
        if (!getcwd(here, sizeof(here)) || snprintf(whole, sizeof(whole), "%s/%s", here, path) >= (int)sizeof(whole))
            return -1;
    }
    for (cut = strlen(whole);;) {
        char head[CANON_MAX], *real;
        memcpy(head, whole, cut);
        head[cut] = '\0';
        real = realpath(cut ? head : "/", NULL);
        if (real) {
            int fits = snprintf(work, sizeof(work), "%s/%s", real, whole + cut) < (int)sizeof(work);
            free(real);
            if (!fits) return -1;
            break;
        }
        while (cut > 0 && whole[cut - 1] != '/') cut--;
        while (cut > 0 && whole[cut - 1] == '/') cut--;
    }
    flatten(work);
#ifdef __APPLE__
    {
        size_t i;
        for (i = 0; work[i]; i++) work[i] = (char)tolower((unsigned char)work[i]);
    }
#endif
#endif
    return (size_t)snprintf(out, size, "%s", work) >= size ? -1 : 0;
}

/* The name to compare: the canonical one, or the text itself when it has none. */
static void identity_of(const char *file, char *out, size_t size)
{
    if (canonical_file(file, out, size)) snprintf(out, size, "%s", file);
}

/* --- recording --------------------------------------------------------- */

typedef struct {
    const char *to;
} CopyInto;

static int copy_into(const char *path, const char *name, void *context)
{
    const CopyInto *into = context;
    char target[1200];
    if (snprintf(target, sizeof(target), "%s/%s", into->to, name) >= (int)sizeof(target)) return 0;
    return copy_file(path, target);
}

int ReplayFile_Begin(const char *file, char *recording, size_t recording_size, char *state, size_t state_size,
                     char *why, size_t why_size)
{
    char work[1100], from[1200], to[1200];
    const char *name;
    int i;
    if (work_folder(file, work, sizeof(work)) ||
        snprintf(recording, recording_size, "%s/recording.txt", work) >= (int)recording_size ||
        snprintf(state, state_size, "%s/start.state", work) >= (int)state_size) {
        snprintf(why, why_size, "The replay's path is too long.");
        return -1;
    }
    /* The folder of a recording being packed is the pack's (ReplayFile_PackStart): a new
     * recording to the same file waits for it, and the player is told why. */
    if (ReplayFile_PackRunning(file)) {
        snprintf(why, why_size, "An earlier recording to this file is still being packed: try again in a moment.");
        return -1;
    }
    if (!access(work, F_OK)) Mods_ImportRemoveTree(work);
    snprintf(to, sizeof(to), "%s/progress", work);
    if (Paths_MakeDirs(to)) {
        snprintf(why, why_size, "Could not make %s: %s.", to, strerror(errno));
        return -1;
    }
    /* The player's progress as it is now: what the start state's game reads
     * of the saves when the replay plays. */
    for (i = 0; (name = Paths_ProgressName(i)) != NULL; i++) {
        snprintf(from, sizeof(from), "%s/%s", Paths_UserDir(), name);
        snprintf(to, sizeof(to), "%s/progress/%s", work, name);
        if (Mods_ImportIsLink(from)) continue;
        if (is_directory(from)) {
            CopyInto into = {to};
            if (Paths_MakeDirs(to) || each_file(from, copy_into, &into)) {
                snprintf(why, why_size, "Could not copy %s into the replay.", from);
                return -1;
            }
        } else if (is_file(from) && copy_file(from, to)) {
            snprintf(why, why_size, "Could not copy %s into the replay.", from);
            return -1;
        }
    }
    return 0;
}

/* --- a code mod's mod-data/, carried in the file (replay_file.h) --------------------------------------------- */

/* One file's name as an entry of mod-data/<id>/, in a replay that is someone's: a plain name that every file system the game runs
 * on can make and that reaches nothing but itself. Not empty or longer than REPLAY_DATA_NAME_MAX, no slash, backslash or colon (a
 * path, a drive, on Windows a stream), no control character and none of < > " | ? *, not ending in a dot or a space (Windows drops
 * them; that is also what keeps "." and ".." out), and not a device name Windows keeps for itself, with any extension: CON PRN
 * AUX NUL COM1-9 LPT1-9 CONIN$ CONOUT$ CLOCK$ and COM and LPT with a superscript 1, 2 or 3 ("nul.txt" and "nul .txt" are the
 * device). A leading dot is a name like another: a mod may keep a ".config", and it is copied. */
static int plain_name(const char *name)
{
    static const char *const devices[] = {"con", "prn", "aux", "nul", "conin$", "conout$", "clock$"};
    size_t length = strlen(name), base, i, k;
    char lower[16];
    if (!length || length > REPLAY_DATA_NAME_MAX || name[length - 1] == '.' || name[length - 1] == ' ') return 0;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7f || strchr("/\\:<>\"|?*", c)) return 0;
    }
    base = strcspn(name, ".");
    while (base && name[base - 1] == ' ') base--;
    if (base && base < sizeof(lower)) {
        for (i = 0; i < base; i++) lower[i] = (char)tolower((unsigned char)name[i]);
        lower[base] = '\0';
        for (k = 0; k < sizeof(devices) / sizeof(devices[0]); k++)
            if (!strcmp(lower, devices[k])) return 0;
        if (base == 4 && (!strncmp(lower, "com", 3) || !strncmp(lower, "lpt", 3)) && lower[3] >= '0' && lower[3] <= '9') return 0;
        /* COM1, COM2, COM3 with a superscript digit (UTF-8: C2 B9, C2 B2, C2 B3) are devices too */
        if (base == 5 && (!strncmp(lower, "com", 3) || !strncmp(lower, "lpt", 3)) && (unsigned char)lower[3] == 0xC2 &&
            ((unsigned char)lower[4] == 0xB9 || (unsigned char)lower[4] == 0xB2 || (unsigned char)lower[4] == 0xB3))
            return 0;
    }
    return 1;
}

static int same_letters(const char *a, const char *b)
{
    for (; *a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b); a++, b++) {}
    return !*a && !*b;
}

/* A mod's id as a folder name: what the mod loader takes for one. */
static int plain_id(const char *id)
{
    size_t length = id ? strlen(id) : 0;
    return length && length < 64 && strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == length;
}

/* A folder's hash: for each file in name order, the name, a zero byte, the bytes, and their count (FNV-1a over little-endian
 * words of four bytes, and the last few bytes one at a time: a fourth of the multiplications, 16 MB in a few ms). A file is hashed
 * in pieces of 64 KB that are whole words (copy_hashed), whatever way it is read. Equal for two folders only when they hold
 * the same names and bytes; it checks a copy, it is no defence against a hand that makes one. */
#define HASH_START 2166136261u

static unsigned fnv(unsigned hash, const void *bytes, size_t count)
{
    const unsigned char *at = bytes;
    for (; count >= 4; count -= 4, at += 4)
        hash = (hash ^ ((unsigned)at[0] | (unsigned)at[1] << 8 | (unsigned)at[2] << 16 | (unsigned)at[3] << 24)) * 16777619u;
    while (count--) hash = (hash ^ *at++) * 16777619u;
    return hash;
}

static unsigned hash_name(unsigned hash, const char *name) { return fnv(fnv(hash, name, strlen(name)), "", 1); }

static unsigned hash_size(unsigned hash, unsigned long long size)
{
    unsigned count[2];
    count[0] = (unsigned)size;
    count[1] = (unsigned)(size >> 32);
    return fnv(hash, count, sizeof(count));
}

/* Copies `from` to `to` (NULL: only reads it) and folds the file into `*hash`. Fails when it is longer than `limit` (it may
 * have grown since it was listed) or cannot be read or written. Its length in *size. */
static int copy_hashed(const char *from, const char *to, const char *name, unsigned *hash, unsigned long long *size,
                       unsigned long long limit)
{
    static char buffer[65536];
    FILE *in = fopen(from, "rb"), *out = NULL;
    size_t got;
    unsigned long long total = 0;
    unsigned h = hash_name(*hash, name);
    int ok = 1;
    if (!in) return -1;
    if (to && !(out = fopen(to, "wb"))) {
        fclose(in);
        return -1;
    }
    while ((got = fread(buffer, 1, sizeof(buffer), in)) > 0) {
        total += got;
        if (total > limit || (out && fwrite(buffer, 1, got, out) != got)) {
            ok = 0;
            break;
        }
        h = fnv(h, buffer, got);
    }
    if (ferror(in)) ok = 0;
    fclose(in);
    if (out && fclose(out)) ok = 0;
    if (!ok) {
        if (to) remove(to);
        return -1;
    }
    *hash = hash_size(h, total);
    *size = total;
    return 0;
}

typedef struct {
    char name[REPLAY_DATA_NAME_MAX + 1];
    unsigned long long size;
    long long modified;
} DataFile;

static int by_name(const void *a, const void *b) { return strcmp(((const DataFile *)a)->name, ((const DataFile *)b)->name); }

/* The plain files right in `folder`, by name, at most `room` of them (more is *over), and how many things were left out: a
 * folder, a link, anything but a regular file, a name plain_name refuses. Nothing is dropped without being counted (a hidden
 * file is a file). -1 when the folder is not there. */
static int list_data(const char *folder, DataFile *files, unsigned room, unsigned *count, unsigned *left_out, int *over)
{
    DIR *listing = opendir(folder);
    struct dirent *entry;
    *count = *left_out = 0;
    *over = 0;
    if (!listing) return -1;
    while ((entry = readdir(listing))) {
        char path[1300];
        struct stat info;
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name) >= (int)sizeof(path) || Mods_ImportIsLink(path) ||
            stat(path, &info) || !S_ISREG(info.st_mode) || !plain_name(entry->d_name)) {
            (*left_out)++;
            continue;
        }
        if (*count == room) {
            *over = 1;
            continue;
        }
        snprintf(files[*count].name, sizeof(files[*count].name), "%.*s", REPLAY_DATA_NAME_MAX, entry->d_name);   /* plain_name: at most that */
        files[*count].size = (unsigned long long)info.st_size;
        files[*count].modified = (long long)info.st_mtime;
        (*count)++;
    }
    closedir(listing);
    qsort(files, *count, sizeof(files[0]), by_name);
    return 0;
}

/* --- a recording from boot reads the folder before the mod's code starts: kept in memory until the file is made --- */

typedef struct {
    char name[REPLAY_DATA_NAME_MAX + 1];
    unsigned char *bytes;
    size_t size;
} SnapFile;

typedef struct {
    char id[64];
    int status;             /* NONE, COPIED (files held), BIG, OPTOUT, FAILED */
    unsigned count, left_out;
    unsigned long long total;
    SnapFile *files;
} Snapshot;

#define SNAPSHOT_MAX 256   /* MODS_MAX: every mod can have one */
static Snapshot snapshots[SNAPSHOT_MAX];
static int snapshot_count;
static unsigned long long snapshot_held;

void ReplayFile_DropModDataSnapshots(void)
{
    int i;
    unsigned j;
    for (i = 0; i < snapshot_count; i++) {
        for (j = 0; j < snapshots[i].count && snapshots[i].files; j++) free(snapshots[i].files[j].bytes);
        free(snapshots[i].files);
    }
    memset(snapshots, 0, sizeof(snapshots));
    snapshot_count = 0;
    snapshot_held = 0;
}

void ReplayFile_SnapshotModData(const char *id, int opt_out)
{
    static DataFile listed[REPLAY_DATA_FILES + 1];
    char from[1300], path[1500];
    Snapshot *snap;
    unsigned count, left_out, i;
    unsigned long long total = 0;
    int over;
    if (!plain_id(id) || snapshot_count == SNAPSHOT_MAX) return;
    snap = &snapshots[snapshot_count++];
    snprintf(snap->id, sizeof(snap->id), "%s", id);
    if (opt_out) {
        snap->status = REPLAY_DATA_OPTOUT;
        return;
    }
    if (snprintf(from, sizeof(from), "%s/mod-data/%s", Paths_UserDir(), id) >= (int)sizeof(from) || !is_directory(from) ||
        Mods_ImportIsLink(from) || list_data(from, listed, REPLAY_DATA_FILES, &count, &left_out, &over))
        return;   /* no folder: the mod starts with none */
    if (!count && !left_out && !over) return;
    for (i = 0; i < count; i++) {
        total += listed[i].size;
        if (listed[i].size > REPLAY_DATA_FILE_MAX) over = 1;
    }
    snap->count = count;
    snap->left_out = left_out;
    snap->total = total;
    if (over || total > REPLAY_DATA_BYTES - (snapshot_held < REPLAY_DATA_BYTES ? snapshot_held : REPLAY_DATA_BYTES)) {
        snap->status = REPLAY_DATA_BIG;
        snap->count = count;
        return;
    }
    snap->status = REPLAY_DATA_FAILED;
    if (count && !(snap->files = calloc(count, sizeof(*snap->files)))) {
        snap->count = 0;
        return;
    }
    for (i = 0; i < count; i++) {
        FILE *file;
        unsigned char *bytes = malloc((size_t)listed[i].size + 1);   /* one byte more than it was listed with: a file that grew */
        size_t got = 0;
        int ok = 0;
        snprintf(path, sizeof(path), "%s/%s", from, listed[i].name);
        file = bytes ? fopen(path, "rb") : NULL;
        if (file) {
            got = fread(bytes, 1, (size_t)listed[i].size + 1, file);
            ok = !ferror(file) && got == (size_t)listed[i].size;   /* it opened, and is the size it was listed with */
            fclose(file);
        }
        snprintf(snap->files[i].name, sizeof(snap->files[i].name), "%s", listed[i].name);
        snap->files[i].bytes = bytes;
        snap->files[i].size = got;
        if (!ok) {   /* not a copy to trust: nothing of it is kept, and what was read is not held */
            unsigned j;
            for (j = 0; j <= i; j++) free(snap->files[j].bytes);
            free(snap->files);
            snap->files = NULL;
            snap->count = 0;
            snap->total = 0;
            return;
        }
    }
    snapshot_held += total;
    snap->status = REPLAY_DATA_COPIED;
}

/* One snapshot into the working folder: all of its files or none. */
static void write_snapshot(const char *work, const Snapshot *snap, ReplayDataResult *result, unsigned long long *bytes_left,
                           unsigned *files_left)
{
    char to[1300], path[1500];
    unsigned i, hash = HASH_START;
    memset(result, 0, sizeof(*result));
    if (snap->status != REPLAY_DATA_COPIED) {
        result->status = snap->status;
        if (snap->status == REPLAY_DATA_BIG) {
            result->files = snap->count;
            result->bytes = snap->total;
        }
        return;
    }
    if (snap->total > *bytes_left || snap->count > *files_left) {
        result->status = REPLAY_DATA_BIG;
        result->files = snap->count;
        result->bytes = snap->total;
        return;
    }
    snprintf(to, sizeof(to), "%s/mod-data/%s", work, snap->id);
    if (Paths_MakeDirs(to)) {
        result->status = REPLAY_DATA_FAILED;
        return;
    }
    for (i = 0; i < snap->count; i++) {
        FILE *out;
        int ok;
        snprintf(path, sizeof(path), "%s/%s", to, snap->files[i].name);
        out = fopen(path, "wb");
        ok = out && (!snap->files[i].size || fwrite(snap->files[i].bytes, 1, snap->files[i].size, out) == snap->files[i].size);
        if (out && fclose(out)) ok = 0;
        if (!ok) {
            Mods_ImportRemoveTree(to);
            memset(result, 0, sizeof(*result));
            result->status = REPLAY_DATA_FAILED;
            return;
        }
        hash = hash_size(fnv(hash_name(hash, snap->files[i].name), snap->files[i].bytes, snap->files[i].size), snap->files[i].size);
    }
    result->status = REPLAY_DATA_COPIED;
    result->files = snap->count;
    result->bytes = snap->total;
    result->left_out = snap->left_out;
    result->hash = hash;
    *bytes_left -= snap->total;
    *files_left -= snap->count;
}

/* The same file name, as the file system tells: Windows and macOS do not tell "Config.ini" from "config.ini". */
static int same_file_name(const char *a, const char *b)
{
#if defined(_WIN32) || defined(__APPLE__)
    return same_letters(a, b);
#else
    return !strcmp(a, b);
#endif
}

/* Whether the mod read a file (one that was there), or read too many to say. */
static int read_something(const ReplayDataMod *mod)
{
    unsigned r;
    if (mod->read_overflow) return 1;
    for (r = 0; r < mod->read_count; r++)
        if (mod->reads[r].size >= 0) return 1;
    return 0;
}

/* Whether a file the mod read is not the one it read: gone, or another modification time or size than it had when the mod
 * opened it; or a file it looked for and did not find (size -1) that is there now. Too many reads for the mod's record is changed
 * too. */
static int reads_changed(const ReplayDataMod *mod, const DataFile *files, unsigned count)
{
    unsigned r, i;
    if (mod->read_overflow) return 1;
    for (r = 0; r < mod->read_count; r++) {
        const ReplayDataRead *read = &mod->reads[r];
        for (i = 0; i < count && !same_file_name(files[i].name, read->name); i++) {}
        if (read->size < 0) {
            if (i < count) return 1;   /* it had none, and has one now */
            continue;
        }
        if (i == count || files[i].modified != read->modified || (long long)files[i].size != read->size) return 1;
    }
    return 0;
}

/* One mod's folder, as it is now, into the working folder: all of its plain files or none (a part of a mod's files is a
 * state the mod was never in). */
static void copy_one_mod(const char *work, const ReplayDataMod *mod, ReplayDataResult *result, unsigned long long *bytes_left,
                         unsigned *files_left)
{
    static DataFile files[REPLAY_DATA_FILES + 1];
    char from[1300], to[1300], source[1500], target[1500];
    unsigned count, left_out, i, hash = HASH_START;
    unsigned long long total = 0;
    int over, changed = 0;
    memset(result, 0, sizeof(*result));
    if (mod->opt_out) {
        result->status = REPLAY_DATA_OPTOUT;
        return;
    }
    if (snprintf(from, sizeof(from), "%s/mod-data/%s", Paths_UserDir(), mod->id) >= (int)sizeof(from) || !is_directory(from) ||
        Mods_ImportIsLink(from) || list_data(from, files, REPLAY_DATA_FILES, &count, &left_out, &over)) {
        /* no folder: the mod has no data of its own (yet), unless it read a file that has since gone */
        if (read_something(mod)) result->status = REPLAY_DATA_CHANGED;
        return;
    }
    if (!count && !left_out && !over) {
        if (read_something(mod)) result->status = REPLAY_DATA_CHANGED;
        return;
    }
    for (i = 0; i < count; i++) {
        total += files[i].size;
        if (files[i].size > REPLAY_DATA_FILE_MAX) over = 1;
    }
    changed = reads_changed(mod, files, count);
    if (over || total > *bytes_left || count > *files_left) {
        result->status = REPLAY_DATA_BIG;
        result->files = count;
        result->bytes = total;
        return;
    }
    if (changed) {
        result->status = REPLAY_DATA_CHANGED;
        return;
    }
    snprintf(to, sizeof(to), "%s/mod-data/%s", work, mod->id);
    if (Paths_MakeDirs(to)) {
        result->status = REPLAY_DATA_FAILED;
        return;
    }
    for (i = 0; i < count; i++) {
        unsigned long long size = 0;
        snprintf(source, sizeof(source), "%s/%s", from, files[i].name);
        snprintf(target, sizeof(target), "%s/%s", to, files[i].name);
        if (copy_hashed(source, target, files[i].name, &hash, &size, REPLAY_DATA_FILE_MAX) || size != files[i].size) {
            Mods_ImportRemoveTree(to);   /* the folder this made, no more */
            memset(result, 0, sizeof(*result));
            result->status = REPLAY_DATA_FAILED;
            return;
        }
        result->bytes += size;
    }
    result->status = REPLAY_DATA_COPIED;
    result->files = count;
    result->left_out = left_out;
    result->hash = hash;
    *bytes_left -= result->bytes;
    *files_left -= count;
}

int ReplayFile_AddModData(const char *file, const ReplayDataMod *mods, ReplayDataResult *results, int count, int from_boot)
{
    char work[1100];
    unsigned long long bytes_left = REPLAY_DATA_BYTES;
    unsigned files_left = REPLAY_DATA_FILES_ALL;
    int i, j, copied = 0;
    for (i = 0; i < count; i++) memset(&results[i], 0, sizeof(results[i]));
    if (work_folder(file, work, sizeof(work))) return 0;
    for (i = 0; i < count; i++) {
        if (!plain_id(mods[i].id)) continue;
        if (!from_boot) {
            copy_one_mod(work, &mods[i], &results[i], &bytes_left, &files_left);
        } else {
            for (j = 0; j < snapshot_count; j++)
                if (!strcmp(snapshots[j].id, mods[i].id)) write_snapshot(work, &snapshots[j], &results[i], &bytes_left, &files_left);
            if (mods[i].opt_out && !results[i].status) results[i].status = REPLAY_DATA_OPTOUT;
        }
        copied += results[i].status == REPLAY_DATA_COPIED;
    }
    return copied;
}

const char *ReplayFile_ModDataStatus(int status)
{
    static const char *const names[] = {"none", "copied", "big", "optout", "changed", "failed"};
    return status >= 0 && status < (int)(sizeof(names) / sizeof(names[0])) ? names[status] : "none";
}

size_t ReplayFile_ModDataLine(char *out, size_t size, const ReplayDataMod *mods, const ReplayDataResult *results, int count)
{
    size_t needed = 0;
    int i;
    if (size) out[0] = '\0';
    for (i = 0; i < count; i++) {
        char word[200];
        int length;
        if (!results[i].status || !plain_id(mods[i].id)) continue;
        if (results[i].status == REPLAY_DATA_COPIED)
            length = snprintf(word, sizeof(word), "%s=copied/%u/%llu/%08x/%u", mods[i].id, results[i].files, results[i].bytes,
                              results[i].hash, results[i].left_out);
        else if (results[i].status == REPLAY_DATA_BIG)
            length = snprintf(word, sizeof(word), "%s=big/%u/%llu", mods[i].id, results[i].files, results[i].bytes);
        else
            length = snprintf(word, sizeof(word), "%s=%s", mods[i].id, ReplayFile_ModDataStatus(results[i].status));
        if (length <= 0 || length >= (int)sizeof(word)) continue;
        if (needed + (size_t)length + (needed ? 1 : 0) < size)
            snprintf(out + needed, size - needed, "%s%s", needed ? " " : "", word);
        needed += (size_t)length + (needed ? 1 : 0);
    }
    return needed;
}

int ReplayFile_ModDataWord(const char *word, char *id, size_t id_size, ReplayDataResult *result)
{
    const char *equals = strchr(word, '=');
    char status[16];
    unsigned files = 0, hash = 0, left_out = 0;
    unsigned long long bytes = 0;
    size_t length;
    memset(result, 0, sizeof(*result));
    if (!equals || (size_t)(equals - word) >= id_size) return -1;
    memcpy(id, word, (size_t)(equals - word));
    id[equals - word] = '\0';
    if (!plain_id(id)) return -1;
    for (length = 0; equals[1 + length]; length++) {   /* a status and numbers: no sign (sscanf takes "-1" for a number) */
        char c = equals[1 + length];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '/')) return -1;
    }
    length = strcspn(equals + 1, "/");
    if (length >= sizeof(status)) return -1;
    memcpy(status, equals + 1, length);
    status[length] = '\0';
    if (!strcmp(status, "copied")) {
        result->status = REPLAY_DATA_COPIED;
        if (sscanf(equals + 1 + length, "/%u/%llu/%x/%u", &files, &bytes, &hash, &left_out) < 3) return -1;
    } else if (!strcmp(status, "big")) {
        result->status = REPLAY_DATA_BIG;
        if (sscanf(equals + 1 + length, "/%u/%llu", &files, &bytes) < 2) files = 0, bytes = 0;
    } else if (!strcmp(status, "optout")) {
        result->status = REPLAY_DATA_OPTOUT;
    } else if (!strcmp(status, "changed")) {
        result->status = REPLAY_DATA_CHANGED;
    } else if (!strcmp(status, "failed")) {
        result->status = REPLAY_DATA_FAILED;
    } else {
        return -1;
    }
    result->files = files;
    result->bytes = bytes;
    result->hash = hash;
    result->left_out = left_out;
    return 0;
}

/* JSON text: quotes, backslashes and control characters escaped. */
static void json_string(char **at, char *end, const char *text, size_t length)
{
    size_t i;
    if (*at < end) *(*at)++ = '"';
    for (i = 0; i < length && *at + 7 < end; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c == '"' || c == '\\') {
            *(*at)++ = '\\';
            *(*at)++ = (char)c;
        } else if (c < 0x20) {
            *at += snprintf(*at, (size_t)(end - *at), "\\u%04x", c);
        } else {
            *(*at)++ = (char)c;
        }
    }
    if (*at < end) *(*at)++ = '"';
}

static void json_raw(char **at, char *end, const char *text)
{
    size_t length = strlen(text);
    if ((size_t)(end - *at) > length) {
        memcpy(*at, text, length);
        *at += length;
    }
}

/* Space-separated words as a JSON list, or k=v words as an object. */
static void json_words(char **at, char *end, const char *words, int pairs)
{
    int first = 1;
    json_raw(at, end, pairs ? "{" : "[");
    while (*words) {
        size_t length = strcspn(words, " \t"), key;
        if (length && (!pairs || memchr(words, '=', length))) {
            if (!first) json_raw(at, end, ", ");
            first = 0;
            if (pairs) {
                key = (size_t)((const char *)memchr(words, '=', length) - words);
                json_string(at, end, words, key);
                json_raw(at, end, ": ");
                json_string(at, end, words + key + 1, length - key - 1);
            } else {
                json_string(at, end, words, length);
            }
        }
        words += length;
        while (*words == ' ' || *words == '\t') words++;
    }
    json_raw(at, end, pairs ? "}" : "]");
}

/* The next line of `file`, whatever its length, without its end of line: in *line, a heap buffer that grows
 * with it (`capacity` is its size). 1 for a line, 0 at the end of the file, -1 when memory ran out. */
static int read_line(FILE *file, char **line, size_t *capacity)
{
    size_t length = 0;
    for (;;) {
        if (*capacity - length < 2048) {
            char *grown = realloc(*line, *capacity * 2);
            if (!grown) return -1;
            *line = grown;
            *capacity *= 2;
        }
        if (!fgets(*line + length, (int)(*capacity - length), file)) {
            if (!length) return 0;
            break;
        }
        length += strlen(*line + length);
        if (length && (*line)[length - 1] == '\n') break;
    }
    (*line)[strcspn(*line, "\r\n")] = '\0';
    return 1;
}

/* replay.json from the recording's own header lines (replay.py's format 1). A value is kept whole, however
 * long its line: nothing here has a size of its own that a line could outgrow. */
static char *header_json(const char *recording, size_t *size, int *from_boot)
{
    static const char *const keys[] = {"build: ", "os: ", "settings: ", "mods: ", "clock: ", "mod-set: ", "mod-settings: ",
                                       "mod-signature: ", "data-signatures: ", "mod-data: "};
    enum { KEY_COUNT = sizeof(keys) / sizeof(keys[0]) };
    /* On the heap and not static: it runs on a pack's thread, and two packs may run at once. */
    char *values[KEY_COUNT] = {NULL}, *line = malloc(8192);
    int present[KEY_COUNT] = {0};   /* the optional lines (the mods'), left out of the JSON when the file has none */
    size_t capacity = 8192, json_size = 16384;
    char build[64] = "", language[16] = "0";
    int boot = 0; /* "start boot": no start state in the file */
    char *json = NULL, *at, *end;
    FILE *file = fopen(recording, "r");
    const char *found;
    size_t i;
    int more = line ? 1 : -1;
    while (file && more > 0 && (more = read_line(file, &line, &capacity)) > 0) {
        if (!strncmp(line, "build ", 6)) snprintf(build, sizeof(build), "%s", line + 6);
        if (!strcmp(line, "start boot")) boot = 1;
        if (strncmp(line, "F ", 2)) continue;
        for (i = 0; i < KEY_COUNT; i++) {
            if (!strncmp(line + 2, keys[i], strlen(keys[i]))) {
                char *copy = strdup(line + 2 + strlen(keys[i]));
                if (!copy) {
                    more = -1;
                    break;
                }
                free(values[i]);
                values[i] = copy;
            }
        }
    }
    if (file) fclose(file);
    free(line);
    for (i = 0; i < KEY_COUNT && more >= 0; i++) {
        present[i] = values[i] != NULL;
        if (!values[i]) values[i] = strdup("");
        if (!values[i]) more = -1;
        else json_size += 8 * strlen(values[i]); /* a word's quotes and a control character's \u00xx at worst */
    }
    json = more >= 0 ? malloc(json_size) : NULL;
    if (!json) {
        for (i = 0; i < KEY_COUNT; i++) free(values[i]);
        return NULL;
    }
    at = json;
    end = json + json_size - 1;
    if ((found = strstr(values[2], "language=")) && (found == values[2] || found[-1] == ' '))
        snprintf(language, sizeof(language), "%.*s", (int)strcspn(found + 9, " "), found + 9);
    json_raw(&at, end, "{\n \"format\": 1,\n \"kind\": \"recorded\",\n \"player\": true,\n \"header\": {\n  \"build\": ");
    json_string(&at, end, build, strlen(build));
    json_raw(&at, end, ",\n  \"clock\": ");
    json_string(&at, end, values[4][0] ? values[4] : "virtual", strlen(values[4][0] ? values[4] : "virtual"));
    json_raw(&at, end, ",\n  \"os\": ");
    json_string(&at, end, values[1], strlen(values[1]));
    json_raw(&at, end, ",\n  \"commit\": ");
    json_string(&at, end, values[0], strlen(values[0]));
    json_raw(&at, end, ",\n  \"settings\": ");
    json_words(&at, end, values[2], 1);
    json_raw(&at, end, ",\n  \"mods\": ");
    json_words(&at, end, strcmp(values[3], "none") ? values[3] : "", 0);
    /* What the replay's mods were (notes/replays.md, "Mods"): each mod as hash/kind/version, the load order and
     * options, what a start state checks. None of it in a file made before them. */
    if (present[5]) {
        json_raw(&at, end, ",\n  \"mod_set\": ");
        json_words(&at, end, strcmp(values[5], "none") ? values[5] : "", 1);
    }
    if (present[6]) {
        json_raw(&at, end, ",\n  \"mod_settings\": ");
        json_words(&at, end, values[6], 1);
    }
    if (present[8]) {
        json_raw(&at, end, ",\n  \"data_signatures\": ");
        json_words(&at, end, values[8], 1);
    }
    if (present[9]) {
        json_raw(&at, end, ",\n  \"mod_data\": ");
        json_words(&at, end, values[9], 1);
    }
    if (present[7]) {
        json_raw(&at, end, ",\n  \"mod_signature\": ");
        json_string(&at, end, values[7], strlen(values[7]));
    }
    json_raw(&at, end, ",\n  \"language\": ");
    json_string(&at, end, language, strlen(language));
    json_raw(&at, end, boot ? "\n },\n \"start\": {\"kind\": \"boot\"},\n"
                            : "\n },\n \"start\": {\"kind\": \"state\", \"file\": \"start.state\"},\n");
    json_raw(&at, end, " \"recording\": \"recording.txt\",\n \"progress\": \"progress\",\n \"states_every\": 0,\n");
    json_raw(&at, end, boot ? " \"notes\": \"Game > Record replay from boot\"\n}\n" : " \"notes\": \"Game > Record replay\"\n}\n");
    for (i = 0; i < KEY_COUNT; i++) free(values[i]);
    *at = '\0';
    *size = (size_t)(at - json);
    *from_boot = boot;
    return json;
}

typedef struct {
    ModsZipOut *zip;
    const char *prefix;
    char *why;
    size_t why_size;
} AddTo;

static int add_one(const char *path, const char *name, void *context)
{
    AddTo *add = context;
    char entry[400];
    if (snprintf(entry, sizeof(entry), "%s/%s", add->prefix, name) >= (int)sizeof(entry)) return 0;
    return Mods_ZipAddFile(add->zip, entry, path, add->why, add->why_size) ? 0 : -1;
}

/* Like each_file, and a hidden file is a file (a mod's own folder keeps what it likes: plain_name). The walker is
 * replay_folders.c's, which a seek's listing of the play's folders walks too. */
static int each_data_file(const char *directory, int (*each)(const char *path, const char *name, void *context),
                          void *context)
{
    return ReplayFolders_Each(directory, each, NULL, context);
}

/* The mods' folders in the working folder, as the entries "mod-data/<id>/<name>". */
static int add_mod_data_entries(ModsZipOut *zip, const char *work, char *why, size_t why_size)
{
    char folder[1200], inner[1500], prefix[300];
    DIR *listing;
    struct dirent *entry;
    int ok = 1;
    snprintf(folder, sizeof(folder), "%s/mod-data", work);
    if (!is_directory(folder) || !(listing = opendir(folder))) return 1;
    while (ok && (entry = readdir(listing))) {
        AddTo add;
        if (!plain_id(entry->d_name)) continue;
        snprintf(inner, sizeof(inner), "%s/%s", folder, entry->d_name);
        if (Mods_ImportIsLink(inner) || !is_directory(inner)) continue;
        snprintf(prefix, sizeof(prefix), "mod-data/%s", entry->d_name);
        add.zip = zip;
        add.prefix = prefix;
        add.why = why;
        add.why_size = why_size;
        ok = !each_data_file(inner, add_one, &add);
    }
    closedir(listing);
    return ok;
}

/* The packing itself, on whichever thread: the zip is written beside the
 * file as "<file>.partial" and renamed over it when it is whole, so that the
 * file is never half a zip (a game that is killed leaves the .partial and the
 * folder). `recording_size` is the recording's length when it was stopped,
 * 0 when not known. */
static int pack_files(const char *file, unsigned long long recording_size, char *why, size_t why_size)
{
    char work[1100], path[1200], prefix[300], state[1200], partial[1200];
    const char *name;
    char *json;
    size_t json_size = 0;
    ModsZipOut *zip;
    struct stat info;
    int i, ok, boot = 0;
    if (work_folder(file, work, sizeof(work)) || snprintf(partial, sizeof(partial), "%s.partial", file) >= (int)sizeof(partial)) {
        snprintf(why, why_size, "The replay's path is too long.");
        return -1;
    }
    snprintf(path, sizeof(path), "%s/recording.txt", work);
    /* header_json reads "start boot" from it: unread, it would say "from a
     * state" and the refusal below would blame the state, not the recording. */
    if (!is_file(path)) {
        snprintf(why, why_size, "The recording (recording.txt) is missing or cannot be read.");
        return -1;
    }
    /* What the game thread handed over is what is packed: a recording that is
     * not the length it had at the stop was touched by something else. */
    if (recording_size && (stat(path, &info) || (unsigned long long)info.st_size != recording_size)) {
        snprintf(why, why_size, "The recording changed after it was stopped.");
        return -1;
    }
    if (!(json = header_json(path, &json_size, &boot))) {
        snprintf(why, why_size, "Out of memory.");
        return -1;
    }
    /* What the recording says it starts from decides, not what the folder
     * holds: a recording from a state that lost its state is refused (the
     * folder is kept), not packed as a recording from boot. */
    snprintf(state, sizeof(state), "%s/start.state", work);
    if (!boot && !is_file(state)) {
        free(json);
        snprintf(why, why_size, "The recording starts from a state, and its start state is missing.");
        return -1;
    }
    if (!(zip = Mods_ZipCreate(partial, why, why_size))) {
        free(json);
        return -1;
    }
    ok = Mods_ZipAddData(zip, "replay.json", json, json_size, why, why_size) &&
         Mods_ZipAddFile(zip, "recording.txt", path, why, why_size);
    free(json);
    /* A recording from boot never made a state: the file holds none. */
    if (ok && !boot) ok = Mods_ZipAddFile(zip, "start.state", state, why, why_size);
    for (i = 0; ok && (name = Paths_ProgressName(i)) != NULL; i++) {
        snprintf(path, sizeof(path), "%s/progress/%s", work, name);
        snprintf(prefix, sizeof(prefix), "progress/%s", name);
        if (is_directory(path)) {
            AddTo add = {zip, prefix, why, why_size};
            ok = !each_file(path, add_one, &add);
        } else if (is_file(path)) {
            ok = Mods_ZipAddFile(zip, prefix, path, why, why_size);
        }
    }
    if (ok) ok = add_mod_data_entries(zip, work, why, why_size);
    if (!ok) Mods_ZipAbandon(zip);
    if (!Mods_ZipFinish(zip, why, why_size)) return -1; /* it removes the .partial */
    if (rename(partial, file)) {
        snprintf(why, why_size, "Could not name the replay %s: %s.", file, strerror(errno));
        remove(partial);
        return -1;
    }
    Mods_ImportRemoveTree(work);
    return 0;
}

int ReplayFile_Finish(const char *file, char *why, size_t why_size)
{
    if (ReplayFile_PackRunning(file)) {
        snprintf(why, why_size, "It is being packed on its own thread.");
        return -1;
    }
    return pack_files(file, 0, why, why_size);
}

/* --- packing off the game's thread -------------------------------------
 *
 * A few slots, each a thread that runs pack_files for one recording. The game
 * thread owns a slot while it is FREE and after it is taken; the thread owns
 * it while it is RUNNING and publishes the end in `state` (atomic, the last
 * thing it writes, as import_job.c does). The thread touches only the files
 * of its recording: no guest memory, no clock, no notice (the recorder
 * tells the player, on the game's thread, when it takes the result). */

#define PACK_SLOTS REPLAY_PACK_SLOTS
enum { PACK_FREE, PACK_RUNNING, PACK_ENDED };

static struct PackJob {
    int state; /* atomic */
    pthread_t thread;
    int quiet, failed;
    unsigned tenths; /* how long it took, in tenths of a millisecond */
    unsigned long long recording_size;
    char file[1100];
    char canon[CANON_MAX]; /* identity_of(file): the name that decides which recording a pack is of */
    char why[400];
} jobs[PACK_SLOTS];
static void (*pack_hook)(const char *file);

static double milliseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec * 1000.0 + (double)now.tv_nsec / 1e6;
}

static void *pack_thread(void *argument)
{
    struct PackJob *job = argument;
    double began;
    if (pack_hook) pack_hook(job->file);
    began = milliseconds();
    job->failed = pack_files(job->file, job->recording_size, job->why, sizeof(job->why)) != 0;
    job->tenths = (unsigned)((milliseconds() - began) * 10.0);
    /* No fprintf from here, to stderr or anywhere. A thread that prints a number while the process is in
     * exit() hung it on the Windows C runtime (seen with "%.1f" here, and in a bare test program with
     * "%ld"; it did not when the main thread had printed numbers before, so it is a first use of
     * something, which snprintf and the file calls this thread makes do not trip). PackTake says how it
     * went, on the caller's thread. */
    __atomic_store_n(&job->state, PACK_ENDED, __ATOMIC_RELEASE);
    return NULL;
}

void ReplayFile_SetPackHook(void (*hook)(const char *file)) { pack_hook = hook; }

int ReplayFile_PackStart(const char *file, unsigned long long recording_size, int quiet, char *why, size_t why_size)
{
    struct PackJob *job = NULL;
    int i, running = 0, created;
    if (strlen(file) >= sizeof(job->file)) {
        snprintf(why, why_size, "The replay's path is too long.");
        return -1;
    }
    if (ReplayFile_PackRunning(file)) {
        snprintf(why, why_size, "It is already being packed.");
        return -1;
    }
    for (i = 0; i < PACK_SLOTS; i++) {
        if (__atomic_load_n(&jobs[i].state, __ATOMIC_ACQUIRE) == PACK_FREE) {
            if (!job) job = &jobs[i];
        } else if (__atomic_load_n(&jobs[i].state, __ATOMIC_ACQUIRE) == PACK_RUNNING) {
            running++;
        }
    }
    if (!job) {
        snprintf(why, why_size, "Too many replays are being packed at once.");
        return -1;
    }
    memset(job->why, 0, sizeof(job->why));
    snprintf(job->file, sizeof(job->file), "%s", file);
    identity_of(file, job->canon, sizeof(job->canon));
    job->recording_size = recording_size;
    job->quiet = quiet;
    job->failed = 0;
    __atomic_store_n(&job->state, PACK_RUNNING, __ATOMIC_RELEASE);
#ifndef _WIN32
    /* The interrupt clock's signal (MEMORIES_CLOCK=interrupt) belongs to the game's thread: blocked here,
     * the new thread starts with it blocked, and no tick can land on it before it could mask it. (On
     * Windows the clock interrupts the main thread only: compat/signal.h.) */
    sigset_t alarm, before;
    sigemptyset(&alarm);
    sigaddset(&alarm, SIGALRM);
    pthread_sigmask(SIG_BLOCK, &alarm, &before);
    created = pthread_create(&job->thread, NULL, pack_thread, job);
    pthread_sigmask(SIG_SETMASK, &before, NULL);
#else
    created = pthread_create(&job->thread, NULL, pack_thread, job);
#endif
    if (created) {
        __atomic_store_n(&job->state, PACK_FREE, __ATOMIC_RELEASE);
        snprintf(why, why_size, "The packing could not get a thread of its own.");
        return -1;
    }
    fprintf(stderr, "memories-pc: replay: packing %s on a thread of its own (%d other%s running)\n", file, running,
            running == 1 ? "" : "s");
    return 0;
}

int ReplayFile_PackTake(char *file, size_t file_size, int *quiet, char *why, size_t why_size)
{
    int i;
    for (i = 0; i < PACK_SLOTS; i++) {
        struct PackJob *job = &jobs[i];
        int failed;
        if (__atomic_load_n(&job->state, __ATOMIC_ACQUIRE) != PACK_ENDED) continue;
        pthread_join(job->thread, NULL);
        snprintf(file, file_size, "%s", job->file);
        snprintf(why, why_size, "%s", job->why);
        *quiet = job->quiet;
        failed = job->failed;
        fprintf(stderr, "memories-pc: replay: packed %s in %u.%u ms on a thread of its own%s%s\n", job->file,
                job->tenths / 10, job->tenths % 10, failed ? ": " : "", failed ? job->why : "");
        __atomic_store_n(&job->state, PACK_FREE, __ATOMIC_RELEASE);
        return failed ? -1 : 1;
    }
    return 0;
}

/* By identity (canonical_file), not by the text: "replays\A.yfmreplay" and "C:/u/replays/a.yfmreplay" are one
 * file, and its folder is the pack's whichever way a new recording names it. */
int ReplayFile_PackRunning(const char *file)
{
    char identity[CANON_MAX];
    int i, count = 0;
    if (file) identity_of(file, identity, sizeof(identity));
    for (i = 0; i < PACK_SLOTS; i++) {
        if (__atomic_load_n(&jobs[i].state, __ATOMIC_ACQUIRE) == PACK_RUNNING && (!file || !strcmp(identity, jobs[i].canon)))
            count++;
    }
    return count;
}

int ReplayFile_PackWait(const char *file, unsigned timeout_ms)
{
    double deadline = milliseconds() + timeout_ms;
    while (ReplayFile_PackRunning(file)) {
        struct timespec nap = {0, 2000000L};
        if (milliseconds() >= deadline) return 0;
        nanosleep(&nap, NULL);
    }
    return 1;
}

void ReplayFile_Abandon(const char *file)
{
    char work[1100];
    if (ReplayFile_PackRunning(file)) return; /* its folder is the pack's */
    if (!work_folder(file, work, sizeof(work)) && !access(work, F_OK)) Mods_ImportRemoveTree(work);
}

/* --- what a game that did not finish left -------------------------------- */

/* The newest modification time of the files in `path` and below it (of `path` itself when it is a
 * file, or a folder with none), or LLONG_MAX when it must be left alone: a link anywhere (nothing
 * below follows one; Mods_ImportRemoveTree does, on Windows), something unreadable, or a tree deeper
 * than a replay's folders ever are. A folder's own time says only when a name came or went in it:
 * the files say when the recording or the zip was last written. */
static long long newest_time(const char *path, int depth)
{
    struct stat info;
    long long newest = -1;
    DIR *listing;
    struct dirent *entry;
    if (depth > 5 || Mods_ImportIsLink(path) || stat(path, &info)) return LLONG_MAX;
    if (!S_ISDIR(info.st_mode)) return (long long)info.st_mtime;
    if (!(listing = opendir(path))) return LLONG_MAX;
    while (newest != LLONG_MAX && (entry = readdir(listing))) {
        char inner[1500];
        long long other;
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (snprintf(inner, sizeof(inner), "%s/%s", path, entry->d_name) >= (int)sizeof(inner)) {
            newest = LLONG_MAX;
            break;
        }
        other = newest_time(inner, depth + 1);
        if (other > newest) newest = other;
    }
    closedir(listing);
    return newest < 0 ? (long long)info.st_mtime : newest;
}

/* Whether `name` ends in `suffix` (lower case), in any case: ReplayFile_Is does the same. */
static int ends_with(const char *name, const char *suffix)
{
    size_t length = strlen(name), n = strlen(suffix), i;
    if (length < n) return 0;
    for (i = 0; i < n; i++) {
        if (tolower((unsigned char)name[length - n + i]) != suffix[i]) return 0;
    }
    return 1;
}

int ReplayFile_RemoveLeftovers(const char *keep, unsigned min_age_seconds)
{
    static const char *const suffixes[2] = {".yfmreplay.partial", ".yfmreplay.parts"};
    char folder[1100], kept[2][CANON_MAX];
    DIR *listing;
    struct dirent *entry;
    long long now = (long long)time(NULL);
    int removed = 0, i;
    if (snprintf(folder, sizeof(folder), "%s/replays", Paths_UserDir()) >= (int)sizeof(folder) ||
        !(listing = opendir(folder)))
        return 0;
    for (i = 0; i < 2; i++) {
        char name[1200];
        kept[i][0] = '\0';
        /* "<keep>.partial" and "<keep>.parts": the suffixes without ".yfmreplay". */
        if (keep && snprintf(name, sizeof(name), "%s%s", keep, suffixes[i] + 10) < (int)sizeof(name))
            identity_of(name, kept[i], sizeof(kept[i]));
    }
    while ((entry = readdir(listing))) {
        char path[1300], identity[CANON_MAX], file[1300];
        long long newest;
        size_t length;
        int which = ends_with(entry->d_name, suffixes[0]) ? 0 : ends_with(entry->d_name, suffixes[1]) ? 1 : -1;
        if (which < 0 || snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name) >= (int)sizeof(path)) continue;
        /* The recording this process is about to take over, and a pack of its own. */
        identity_of(path, identity, sizeof(identity));
        if (kept[which][0] && !strcmp(identity, kept[which])) continue;
        length = strlen(path) - strlen(suffixes[which] + 10);
        memcpy(file, path, length);
        file[length] = '\0';
        if (ReplayFile_PackRunning(file)) continue;
        /* A plain file for the .partial, a folder for the .parts: nothing else of that name is touched. */
        if (Mods_ImportIsLink(path) || (which == 0 ? !is_file(path) : !is_directory(path))) continue;
        newest = newest_time(path, 0);
        if (newest == LLONG_MAX || now - newest < (long long)min_age_seconds) continue;
        if (which == 0 ? remove(path) : Mods_ImportRemoveTree(path)) {
            fprintf(stderr, "memories-pc: replay: could not remove the leftover %s\n", path);
            continue;
        }
        fprintf(stderr, "memories-pc: replay: removed %s, left by a recording that was never packed (%lld s old)\n", path,
                now - newest);
        removed++;
    }
    closedir(listing);
    return removed;
}

/* --- a recording the game was closed in ----------------------------------- */

#define SALVAGE_FAILED "salvage-failed" /* in a .parts whose salvage's pack failed (ReplayFile_SalvageFailed) */

/* The recording.txt of the working folder `work`, ended at its last H line when it has no E line: what follows that line
 * is cut (a line the kill tore, the inputs of a VBlank whose frame never came) and "E <index> <frame>" of that H line is
 * written after it, into a file beside it that then takes its name (rename replaces a file everywhere: compat/fs.h on
 * Windows). 1 with *size the new length; 2 with *size its length when it has its E line already (stopped, and the game
 * went while it was packed); -1 when it cannot be packed (unreadable, no start line, no H line and no E line, a recording
 * from here without its start.state, or the file could not be written: then it is as it was). */
static int end_at_last_hash(const char *work, unsigned long long *size, int *has_end)
{
    char path[1400], temporary[1400], end_line[64];
    FILE *file;
    char *text;
    long length;
    size_t at, next, cut = 0, written;
    unsigned index = 0, frame = 0;
    int boot = 0, started = 0, ended = 0, ok;
    *has_end = 0;
    if (snprintf(path, sizeof(path), "%s/recording.txt", work) >= (int)sizeof(path) ||
        snprintf(temporary, sizeof(temporary), "%s/recording.txt.salvage", work) >= (int)sizeof(temporary) || !is_file(path) ||
        !(file = fopen(path, "rb")))
        return -1;
    if (fseek(file, 0, SEEK_END) || (length = ftell(file)) < 0 || (unsigned long)length > RECORDING_MAX ||
        fseek(file, 0, SEEK_SET) || !(text = malloc((size_t)length + 1))) {
        fclose(file);
        return -1;
    }
    ok = fread(text, 1, (size_t)length, file) == (size_t)length;
    fclose(file);
    if (!ok) {
        free(text);
        return -1;
    }
    text[length] = '\0';
    for (at = 0; at < (size_t)length; at = next) {
        const char *newline = memchr(text + at, '\n', (size_t)length - at);
        char line[64];
        unsigned line_index, line_frame;
        unsigned long long hash;
        size_t copied;
        if (!newline) break; /* a line the kill tore: no line */
        next = (size_t)(newline - text) + 1;
        /* A short copy of the line: sscanf on the whole text would measure all of it at every line. */
        copied = next - at < sizeof(line) - 1 ? next - at : sizeof(line) - 1;
        memcpy(line, text + at, copied);
        line[copied] = '\0';
        line[strcspn(line, "\r\n")] = '\0';   /* a line written with \r\n reads the same */
        if (!strcmp(line, "start boot")) boot = started = 1;
        else if (!strncmp(line, "start state ", 12)) started = 1;
        else if (line[0] == 'E' && line[1] == ' ') ended = 1;
        else if (line[0] == 'H' && sscanf(line, "H %u %u %llx", &line_index, &line_frame, &hash) == 3) {
            index = line_index;
            frame = line_frame;
            cut = next;
        }
    }
    *has_end = ended;
    if (!started || (!ended && !cut)) {
        free(text);
        return -1;
    }
    if (!boot) {
        char state[1400];
        if (snprintf(state, sizeof(state), "%s/start.state", work) >= (int)sizeof(state) || !is_file(state)) {
            free(text);
            return -1;
        }
    }
    if (ended) {
        free(text);
        *size = (unsigned long long)length;
        return 2;
    }
    snprintf(end_line, sizeof(end_line), "E %u %u\n", index, frame);
    ok = (file = fopen(temporary, "wb")) != NULL;
    if (ok) {
        written = fwrite(text, 1, cut, file);
        ok = written == cut && fputs(end_line, file) >= 0;
        ok = !fclose(file) && ok;
    }
    free(text);
    if (!ok || rename(temporary, path)) {
        remove(temporary);
        return -1;
    }
    *size = (unsigned long long)cut + strlen(end_line);
    return 1;
}

int ReplayFile_Salvage(const char *keep,
                       void (*salvaged)(const char *file, unsigned long long recording_size, int had_end, void *context),
                       void *context)
{
    static const char suffix[] = ".yfmreplay.parts";
    char folder[1100], kept[CANON_MAX];
    DIR *listing;
    struct dirent *entry;
    int count = 0;
    if (snprintf(folder, sizeof(folder), "%s/replays", Paths_UserDir()) >= (int)sizeof(folder) ||
        !(listing = opendir(folder)))
        return 0;
    kept[0] = '\0';
    if (keep) {
        char name[1200];
        if (snprintf(name, sizeof(name), "%s.parts", keep) < (int)sizeof(name)) identity_of(name, kept, sizeof(kept));
    }
    while ((entry = readdir(listing))) {
        char path[1300], identity[CANON_MAX], file[1300], marker[1400];
        unsigned long long size = 0;
        size_t length;
        int got, has_end;
        if (!ends_with(entry->d_name, suffix) || snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name) >= (int)sizeof(path))
            continue;
        identity_of(path, identity, sizeof(identity));
        if (kept[0] && !strcmp(identity, kept)) continue;
        length = strlen(path) - strlen(".parts");
        memcpy(file, path, length);
        file[length] = '\0';
        /* A pack's own folder, and a link or a file of that name: left alone. */
        if (ReplayFile_PackRunning(file) || Mods_ImportIsLink(path) || !is_directory(path)) continue;
        if (length >= sizeof(jobs[0].file)) {   /* longer than a pack takes (ReplayFile_PackStart) */
            fprintf(stderr, "memories-pc: replay: %s cannot be recovered: its path is too long; left to the sweep\n", path);
            continue;
        }
        /* Its salvage's pack failed at an earlier start (a disk full: told then, ReplayFile_SalvageFailed): the sweep's,
         * not tried at every start. One whose pack was cut off (the game closed again) has no mark, and is tried again. */
        if (snprintf(marker, sizeof(marker), "%s/" SALVAGE_FAILED, path) >= (int)sizeof(marker) || !access(marker, F_OK)) {
            fprintf(stderr, "memories-pc: replay: %s could not be packed at an earlier start: left to the sweep\n", path);
            continue;
        }
        got = end_at_last_hash(path, &size, &has_end);
        /* One with its E line whose .yfmreplay is there (its pack ended, and the game went before it removed the
         * folder): the sweep's. */
        if (has_end && !access(file, F_OK)) continue;
        if (got < 0) {
            fprintf(stderr, "memories-pc: replay: %s cannot be recovered (no readable recording with a frame or an end in it, "
                            "or its start state is missing): left to the sweep\n", path);
            continue;
        }
        if (got == 1)
            fprintf(stderr, "memories-pc: replay: %s had no end: the game was closed while it recorded; ended at its last "
                            "frame\n", path);
        else
            fprintf(stderr, "memories-pc: replay: %s was stopped, but the game was closed while it was packed: packed now\n",
                    path);
        /* One that had no E line beside a .yfmreplay is a newer recording to that name: the older file goes now, so a
         * pack of it that is cut off leaves an ended folder with no file, which the next start packs again (the rule
         * above would give it to the sweep). */
        if (got == 1 && !access(file, F_OK)) {
            if (remove(file))
                fprintf(stderr, "memories-pc: replay: the older %s could not be removed: the pack replaces it\n", file);
            else
                fprintf(stderr, "memories-pc: replay: the older %s was removed: this newer recording takes its name\n", file);
        }
        count++;
        if (salvaged) salvaged(file, size, got == 2, context);
    }
    closedir(listing);
    return count;
}

void ReplayFile_SalvageFailed(const char *file)
{
    char marker[1400];
    FILE *mark;
    if (snprintf(marker, sizeof(marker), "%s.parts/" SALVAGE_FAILED, file) >= (int)sizeof(marker) || access(marker, F_OK) == 0)
        return;
    if (!(mark = fopen(marker, "wb")) || fclose(mark))
        fprintf(stderr, "memories-pc: replay: %s cannot be marked: its salvage is tried again at the next start\n", file);
}

/* --- playing ------------------------------------------------------------ */

int ReplayFile_Open(const char *file, char *recording, size_t recording_size, char *state, size_t state_size,
                    char *progress, size_t progress_size, char *why, size_t why_size)
{
    char folder[1100], target[1300];
    const char *name;
    ModsImport *import;
    int i, got;
    if (Paths_User(folder, sizeof(folder), "replays/.playing")) {
        snprintf(why, why_size, "The user folder's path is too long.");
        return -1;
    }
    /* The last play's folder goes first, and a play whose folder cannot be emptied does not start: what is left in
     * it (a mod's data, a save) would be the new play's. */
    if (!access(folder, F_OK) && (Mods_ImportRemoveTree(folder) || !access(folder, F_OK))) {
        snprintf(why, why_size, "The last replay's folder %s could not be emptied.", folder);
        return -1;
    }
    if (snprintf(progress, progress_size, "%s/progress", folder) >= (int)progress_size ||
        snprintf(recording, recording_size, "%s/recording.txt", folder) >= (int)recording_size ||
        snprintf(state, state_size, "%s/start.state", folder) >= (int)state_size || Paths_MakeDirs(progress)) {
        snprintf(why, why_size, "Could not make %s.", folder);
        return -1;
    }
    if (!(import = Mods_ImportOpen(file, why, why_size))) return -1;
    got = Mods_ImportExtract(import, "recording.txt", recording, RECORDING_MAX, why, why_size);
    if (got == 0) snprintf(why, why_size, "It is not a replay: it has no recording.txt.");
    if (got > 0 && (got = Mods_ImportExtract(import, "start.state", state, STATE_MAX, why, why_size)) == 0) {
        state[0] = '\0'; /* from boot */
        got = 1;
    }
    /* The progress: only the names the game keeps it under, one level down. */
    for (i = 0; got > 0 && (name = Mods_ImportFile(import, i)) != NULL; i++) {
        const char *rest = name + 9, *slash;
        if (strncmp(name, "progress/", 9) || !Paths_Contained(rest) || !Paths_IsProgress(rest)) continue;
        slash = strchr(rest, '/');
        if (slash && strchr(slash + 1, '/')) continue;
        if (snprintf(target, sizeof(target), "%s/%s", progress, rest) >= (int)sizeof(target)) continue;
        if (slash) {
            char parent[1300];
            snprintf(parent, sizeof(parent), "%s/%.*s", progress, (int)(slash - rest), rest);
            if (Paths_MakeDirs(parent)) continue;
        }
        if (Mods_ImportExtract(import, name, target, PROGRESS_MAX, why, why_size) < 0) got = -1;
    }
    Mods_ImportClose(import);
    return got > 0 ? 0 : -1;
}

/* The files of mod-data/<id>/ in `file`, unpacked into `folder`/<id>/ for the mod `id` whose code is about to start (the
 * recorder asks as each mod loads, so only a mod that is installed and on gets any). An entry is taken only when it is
 * exactly "mod-data/<id>/<name>" with a plain name (plain_name): nothing below a folder, no path, no device name, no
 * name some system refuses (a hidden file is taken: a leading dot is a name like another), and no name another entry
 * spells in other letters (a file system that does not tell "A" from "a" would make one file of two).
 * What the hardened reader refuses never gets here (Mods_ImportOpen: a name that leaves its folder,
 * a link, a size that lies; Mods_ImportExtract: a bad CRC). Over a cap (replay_file.h) refuses all of the mod's files and
 * leaves none: -1 with why. `folder`/<id> must not be there (the play's mod-data starts empty: recorder.c). 0 with *found
 * made from what is on disk, status NONE when the file has no file for the mod. */
int ReplayFile_UnpackModData(const char *file, const char *folder, const char *id, unsigned long long *bytes_left,
                             unsigned *files_left, ReplayDataResult *found, char *why, size_t why_size)
{
    static DataFile listed[REPLAY_DATA_FILES + 1];
    static char taken[REPLAY_DATA_FILES + 1][REPLAY_DATA_NAME_MAX + 1];
    char prefix[100], target[1300], path[1500];
    ModsImport *import;
    const char *name;
    unsigned count = 0, left_out = 0, listed_count, other_left, hash = HASH_START;
    unsigned long long total = 0, sum = 0;
    int i, j, over, refused = 0, made = 0;
    memset(found, 0, sizeof(*found));
    if (!plain_id(id)) {
        snprintf(why, why_size, "That is not a mod's id.");
        return -1;
    }
    if (snprintf(prefix, sizeof(prefix), "mod-data/%s/", id) >= (int)sizeof(prefix) ||
        snprintf(target, sizeof(target), "%s/%s", folder, id) >= (int)sizeof(target)) {
        snprintf(why, why_size, "The path is too long.");
        return -1;
    }
    if (!access(target, F_OK) || Mods_ImportIsLink(target)) {
        snprintf(why, why_size, "%s is there already.", target);
        return -1;
    }
    if (!(import = Mods_ImportOpen(file, why, why_size))) return -1;
    for (i = 0; !refused && (name = Mods_ImportFile(import, i)) != NULL; i++) {
        const char *rest;
        unsigned long long room, max;
        int got, same = 0;
        struct stat info;
        if (strncmp(name, prefix, strlen(prefix))) continue;
        rest = name + strlen(prefix);
        if (!plain_name(rest)) {
            left_out++;
            continue;
        }
        for (j = 0; j < (int)count && !same; j++) same = same_letters(taken[j], rest);
        if (same) {
            left_out++;
            continue;
        }
        if (count == REPLAY_DATA_FILES || count >= *files_left) {
            snprintf(why, why_size, "It holds more files for %s than a replay carries.", id);
            refused = 1;
            break;
        }
        room = *bytes_left > total ? *bytes_left - total : 0;
        if (!room) {
            snprintf(why, why_size, "Its files for %s are more than a replay carries.", id);
            refused = 1;
            break;
        }
        if (!made) {
            if (Paths_MakeDirs(target)) {
                snprintf(why, why_size, "Could not make %s.", target);
                refused = 1;
                break;
            }
            made = 1;
        }
        if (snprintf(path, sizeof(path), "%s/%s", target, rest) >= (int)sizeof(path)) {
            left_out++;
            continue;
        }
        max = room < REPLAY_DATA_FILE_MAX ? room : REPLAY_DATA_FILE_MAX;   /* never 0: the reader takes that for no limit */
        got = Mods_ImportExtract(import, name, path, (unsigned long)max, why, why_size);
        if (got <= 0) {
            if (!got) snprintf(why, why_size, "%s is not in the file.", name);
            refused = 1;
            break;
        }
        snprintf(taken[count], sizeof(taken[count]), "%s", rest);
        count++;
        if (!stat(path, &info)) total += (unsigned long long)info.st_size;
    }
    Mods_ImportClose(import);
    if (refused) {
        if (made) Mods_ImportRemoveTree(target);   /* the folder this made */
        return -1;
    }
    /* What is on disk now, by name: its hash is the recording's when the files are the ones that were made. */
    if (made && !list_data(target, listed, REPLAY_DATA_FILES, &listed_count, &other_left, &over)) {
        for (j = 0; j < (int)listed_count; j++) {
            unsigned long long size = 0;
            snprintf(path, sizeof(path), "%s/%s", target, listed[j].name);
            if (!copy_hashed(path, NULL, listed[j].name, &hash, &size, REPLAY_DATA_FILE_MAX)) sum += size;
        }
        found->files = listed_count;
        found->bytes = sum;
        found->hash = hash;
        *bytes_left -= sum < *bytes_left ? sum : *bytes_left;
        *files_left -= listed_count < *files_left ? listed_count : *files_left;
    }
    found->status = made ? REPLAY_DATA_COPIED : REPLAY_DATA_NONE;
    found->left_out = left_out;
    return 0;
}

/* Only replay.json is taken from the .yfmreplay, to a file of its own that is read and removed: nothing else is
 * unpacked, and the folder a replay plays from (ReplayFile_Open) is not touched. */
int ReplayFile_Peek(const char *file, void (*mod)(const char *id, const char *detail, void *context), void *context,
                    int *language)
{
    char path[1100], why[300], error[160];
    ModsImport *import;
    JsonDocument *document;
    const JsonValue *header, *list, *item;
    int got;
    *language = -1;
    if (Paths_User(path, sizeof(path), "replays/.peek-replay.json")) return -1;
    if (!(import = Mods_ImportOpen(file, why, sizeof(why)))) return -1;
    got = Mods_ImportExtract(import, "replay.json", path, 1ul << 20, why, sizeof(why));
    Mods_ImportClose(import);
    if (got <= 0) return -1;
    document = Json_ParseFile(path, error, sizeof(error));
    remove(path);
    if (!document) return -1;
    header = Json_Member(Json_Root(document), "header");
    if (Json_Member(header, "language")) *language = (int)strtol(Json_String(Json_Member(header, "language"), "-1"), NULL, 10);
    list = Json_Member(header, "mod_set");
    if (list) {
        /* "<id>": "<hash>/<kind>/<version>": the version is %XX-escaped (manager.c, Mods_ReplaySetLine). */
        for (item = Json_At(list, 0); item; item = Json_Next(item))
            if (Json_Name(item)) mod(Json_Name(item), Json_String(item, ""), context);
    } else {
        for (item = Json_At(Json_Member(header, "mods"), 0); item; item = Json_Next(item))
            mod(Json_String(item, ""), "", context);
    }
    Json_Free(document);
    return 0;
}

/* The bytes a "%XX" word stands for (manager.c, Mods_ReplaySetLine writes a version so). A file is someone's: a
 * control character is a '?', so that what is printed or shown from it is one line of text. */
void ReplayFile_UnescapeWord(char *out, size_t size, const char *text)
{
    size_t n = 0;
    while (*text && n + 1 < size) {
        unsigned value = (unsigned char)*text;
        if (*text == '%' && text[1] && text[2]) {
            char pair[3] = {text[1], text[2], 0};
            unsigned hex;
            if (sscanf(pair, "%2x", &hex) == 1) {
                value = hex;
                text += 2;
            }
        }
        text++;
        out[n++] = value < 0x20 || value == 0x7f ? '?' : (char)value;
    }
    out[n] = '\0';
}

typedef struct {
    char *text;
    size_t size, used;
    int missing;
    int (*installed)(const char *id);
} Missing;

static void note_missing(const char *id, const char *detail, void *context)
{
    Missing *list = context;
    const char *slash = strchr(detail, '/'), *last = slash ? strchr(slash + 1, '/') : NULL;
    char version[64], raw[200], *end;
    size_t length;
    if (!*id || strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(id)) return;
    if (slash && !strncmp(slash + 1, "look/", 5)) return;   /* a look-only mod's absence changes nothing */
    if (list->installed(id) || list->used + 1 >= list->size) return;
    /* What follows the version, after a '/', is the code's fingerprint: cut there first, as a "%2F" in a version is its own. */
    snprintf(raw, sizeof(raw), "%s", last ? last + 1 : "");
    if ((end = strchr(raw, '/')) != NULL) *end = '\0';
    ReplayFile_UnescapeWord(version, sizeof(version), raw);
    length = (size_t)snprintf(list->text + list->used, list->size - list->used, "%s%s%s%s", list->missing++ ? ", " : "", id,
                              version[0] ? " " : "", version);
    list->used = list->used + length >= list->size ? list->size - 1 : list->used + length;
}

int ReplayFile_Warning(const char *file, int (*installed)(const char *id), int (*available)(int language),
                       const char *(*label)(int language), char *text, size_t size)
{
    char names[300] = "";
    Missing list = {names, sizeof(names), 0, 0, installed};
    int language = -1;
    size_t used = 0;
    if (size) text[0] = '\0';
    if (ReplayFile_Peek(file, note_missing, &list, &language) || !size) return 0;
    if (list.missing)
        used += (size_t)snprintf(text, size, "This replay was made with mods you don't have: %s.", names);
    if (language >= 0 && !available(language) && used < size) {
        const char *name = label(language);
        used += (size_t)snprintf(text + used, size - used, "%sIt was made in %s, which is not installed here.", used ? " " : "",
                                 name && *name ? name : "?");
    }
    if (used >= size) used = size - 1;
    if (used && used + 40 < size) snprintf(text + used, size - used, " It may not play as it was recorded.");
    return text[0] != '\0';
}

int ReplayFile_Is(const char *path)
{
    size_t length = strlen(path);
    static const char suffix[] = ".yfmreplay";
    size_t i, n = sizeof(suffix) - 1;
    if (length < n) return 0;
    for (i = 0; i < n; i++) {
        char c = path[length - n + i];
        if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != suffix[i]) return 0;
    }
    return 1;
}

int ReplayFile_NewName(char *path, size_t size)
{
    char relative[128], stamp[32];
    time_t now = time(NULL);
    struct tm *local = localtime(&now);
    int n;
    if (!local || !strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", local)) snprintf(stamp, sizeof(stamp), "%ld", (long)now);
    for (n = 1; n < 100; n++) {
        if (n == 1) snprintf(relative, sizeof(relative), "replays/replay-%s.yfmreplay", stamp);
        else snprintf(relative, sizeof(relative), "replays/replay-%s-%d.yfmreplay", stamp, n);
        if (Paths_User(path, size, relative)) return -1;
        /* A recording being packed has no file yet, and its name is taken. */
        if (access(path, F_OK) && !ReplayFile_PackRunning(path)) return 0;
    }
    return -1;
}

/* The name a restart leaves for the next start, in replays/`marker`: its
 * first line is the time it was made (seconds since the epoch), the second
 * the file, and for a jump the third `seek <frame>` (`seek` < 0: none). */
static int set_marker(const char *marker, const char *file, long long seek)
{
    char relative[64], path[1100];
    FILE *out;
    snprintf(relative, sizeof(relative), "replays/%s", marker);
    if (Paths_User(path, sizeof(path), relative) || !(out = fopen(path, "w"))) return -1;
    fprintf(out, "%lld\n%s\n", (long long)time(NULL), file);
    if (seek >= 0) fprintf(out, "seek %lld\n", seek);
    return fclose(out) ? -1 : 0;
}

/* The third line of a marker: exactly `seek <decimal>`, the frame under UINT_MAX, its end of line dropped. */
static int seek_line(const char *line, long long *frame)
{
    const char *digits = line + 5;
    size_t count;
    unsigned long long value = 0;
    size_t i;
    if (strncmp(line, "seek ", 5)) return -1;   /* first: a shorter line has nothing at line + 5 */
    count = strspn(digits, "0123456789");
    if (!count || count > 10 || digits[count]) return -1;
    for (i = 0; i < count; i++) value = value * 10u + (unsigned)(digits[i] - '0');
    if (value >= UINT_MAX) return -1;
    *frame = (long long)value;
    return 0;
}

/* A restart starts the game within seconds, a slow disk or an antivirus scan
 * within a minute or two. A marker older than this is the leftover of a
 * restart that never came (the monitor's start_game failed, or the new
 * process died before Recorder_Prepare): not an order any more. The clock may
 * also have been set back between the Set and the Take (a time sync, summer
 * time does not count: it is the epoch): a marker from the future by up to
 * MARKER_SKEW_SECONDS is still the order it was. */
#define MARKER_FRESH_SECONDS 120
#define MARKER_SKEW_SECONDS 10

/* Takes the marker: the file it names, only when the marker is an order, that
 * is fresh and removed. A stale one, one of the older format (no time line)
 * and one that cannot be removed (an antivirus holds it, a read-only folder:
 * it would be honoured at every start) are dropped, said on stderr, and never
 * honoured. A marker is two lines, or three where the third is exactly
 * `seek <decimal>` (a jump before the first checkpoint, `seek` not NULL):
 * anything else is dropped as well. 0 with `file` (and *seek, -1 for none);
 * REPLAY_MARKER_NONE (no marker); REPLAY_MARKER_DROPPED (one was there and
 * was not honoured: the caller tells the player). */
static int take_marker(const char *marker, char *file, size_t size, long long *seek)
{
    char path[1100], stamp[40], third[64], fourth[8];
    FILE *in;
    char *end;
    long long made, now, frame = -1;
    int has_third, has_fourth;
    if (seek) *seek = -1;
    /* Asked at every start: no folder is made for it (Paths_User would). */
    if (snprintf(path, sizeof(path), "%s/replays/%s", Paths_UserDir(), marker) >= (int)sizeof(path) ||
        !(in = fopen(path, "r")))
        return REPLAY_MARKER_NONE;
    if (!fgets(stamp, (int)sizeof(stamp), in)) stamp[0] = '\0';
    if (!fgets(file, (int)size, in)) file[0] = '\0';
    has_third = fgets(third, (int)sizeof(third), in) != NULL;
    has_fourth = has_third && fgets(fourth, (int)sizeof(fourth), in) != NULL;
    fclose(in);
    file[strcspn(file, "\r\n")] = '\0';
    /* Taken once: a replay that crashes the game does not come back at every start. */
    if (remove(path)) {
        fprintf(stderr, "memories-pc: replay: %s cannot be removed, so it is not honoured\n", path);
        return REPLAY_MARKER_DROPPED;
    }
    made = strtoll(stamp, &end, 10);
    now = (long long)time(NULL);
    if (end == stamp || *end != '\n' || made - now > MARKER_SKEW_SECONDS || now - made > MARKER_FRESH_SECONDS) {
        fprintf(stderr, "memories-pc: replay: %s is a leftover (made %lld, now %lld), dropped\n", path,
                end == stamp ? 0LL : made, now);
        return REPLAY_MARKER_DROPPED;
    }
    if (has_third) {
        int whole = strchr(third, '\n') != NULL || !has_fourth;   /* not a line cut by the buffer */
        const size_t end = strcspn(third, "\r\n");
        /* Only the line's own end goes: a CR inside it ("seek 100\rmore") leaves the rest, which seek_line refuses. */
        if (!strcmp(third + end, "\r\n") || !strcmp(third + end, "\n") || !strcmp(third + end, "\r")) third[end] = '\0';
        if (!seek || !whole || has_fourth || seek_line(third, &frame)) {
            fprintf(stderr, "memories-pc: replay: %s has a line after the file that is not `seek <frame>`%s, dropped\n", path,
                    has_fourth ? " (or more lines)" : "");
            return REPLAY_MARKER_DROPPED;
        }
        *seek = frame;
    }
    return file[0] ? 0 : REPLAY_MARKER_DROPPED;
}

/* A request taken back: the restart it was for did not happen. */
static void drop_marker(const char *marker)
{
    char path[1100];
    if (snprintf(path, sizeof(path), "%s/replays/%s", Paths_UserDir(), marker) < (int)sizeof(path) && remove(path) &&
        access(path, F_OK) == 0)
        fprintf(stderr, "memories-pc: replay: %s cannot be removed\n", path);
}

int ReplayFile_SetNext(const char *file) { return set_marker("next.txt", file, -1); }
int ReplayFile_SetNextSeek(const char *file, unsigned frame) { return set_marker("next.txt", file, (long long)frame); }
int ReplayFile_TakeNext(char *file, size_t size, long long *seek) { return take_marker("next.txt", file, size, seek); }
int ReplayFile_SetNextRecord(const char *file) { return set_marker("next-record.txt", file, -1); }
int ReplayFile_TakeNextRecord(char *file, size_t size) { return take_marker("next-record.txt", file, size, NULL); }
void ReplayFile_DropNext(void) { drop_marker("next.txt"); }
void ReplayFile_DropNextRecord(void) { drop_marker("next-record.txt"); }
