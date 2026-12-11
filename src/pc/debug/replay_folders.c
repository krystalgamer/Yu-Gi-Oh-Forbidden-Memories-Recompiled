/* The files of a player's replay in play, as a checkpoint had them (replay_folders.h). */
#define _POSIX_C_SOURCE 200809L /* lstat and clock_gettime under -std=c11 on glibc */
#include "pc/compat/fs.h"
#include "replay_folders.h"
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define FILE_MAX ((size_t)64 << 20) /* one file a listing keeps: a progress file is under 16 MiB, a mod's data 16 MB in all */
#define NAME_MAX_ 1024              /* a name under its root, folders and all */

/* One file's bytes, shared by every listing in which the file was the same. */
typedef struct Blob {
    size_t refs, size;
    unsigned char *bytes;   /* NULL for an empty file */
} Blob;

typedef struct Entry {
    int root;               /* the position of its folder in the roots */
    char *name;             /* under the root, '/' between folders */
    size_t size;
    uint64_t hash;
    int unreadable;         /* listed, its bytes not kept: never written back nor removed */
    Blob *blob;
} Entry;

struct ReplayFolders {
    size_t refs, count;
    Entry *entries;         /* by root, then by name */
};

static size_t live_bytes;   /* every blob alive, once */
static unsigned char *scratch;
static size_t scratch_room;

static int is_link(const char *path)
{
#ifdef _WIN32
    return Memories_IsLink(path);
#else
    struct stat info;
    return !lstat(path, &info) && S_ISLNK(info.st_mode);
#endif
}

int ReplayFolders_Each(const char *directory, ReplayFoldersVisit file, ReplayFoldersVisit folder, void *context)
{
    DIR *listing = opendir(directory);
    struct dirent *entry;
    int failed = 0;
    if (!listing) return 0;
    while (!failed && (entry = readdir(listing))) {
        char path[1500];
        struct stat info;
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name) >= (int)sizeof(path)) continue;
        if (is_link(path) || stat(path, &info)) continue;
        if (S_ISREG(info.st_mode)) {
            if (file) failed = file(path, entry->d_name, context);
        } else if (S_ISDIR(info.st_mode) && folder) {
            failed = folder(path, entry->d_name, context);
        }
    }
    closedir(listing);
    return failed;
}

static unsigned long long now_us(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned long long)now.tv_sec * 1000000ull + (unsigned long long)now.tv_nsec / 1000u;
}

/* FNV-1a, 64 bits, over little-endian words of four bytes, then the rest a byte at a time, then the length. */
static uint64_t hash_of(const unsigned char *at, size_t size)
{
    uint64_t hash = 14695981039346656037ull;
    size_t left = size;
    for (; left >= 4; left -= 4, at += 4)
        hash = (hash ^ ((uint64_t)at[0] | (uint64_t)at[1] << 8 | (uint64_t)at[2] << 16 | (uint64_t)at[3] << 24)) * 1099511628211ull;
    while (left--) hash = (hash ^ *at++) * 1099511628211ull;
    return (hash ^ (uint64_t)size) * 1099511628211ull;
}

/* The whole file into the scratch buffer: 0 with its size, -1 when it cannot be read (or is over FILE_MAX). */
static int read_whole(const char *path, size_t *size)
{
    FILE *in = fopen(path, "rb");
    size_t used = 0, got;
    if (!in) return -1;
    for (;;) {
        if (used == scratch_room) {
            size_t wanted = scratch_room ? scratch_room * 2 : (size_t)256 << 10;
            unsigned char *grown;
            if (scratch_room >= FILE_MAX || !(grown = realloc(scratch, wanted))) {
                fclose(in);
                return -1;
            }
            scratch = grown;
            scratch_room = wanted;
        }
        got = fread(scratch + used, 1, scratch_room - used, in);
        used += got;
        if (got == 0) break;
    }
    if (ferror(in) || used > FILE_MAX) {
        fclose(in);
        return -1;
    }
    fclose(in);
    *size = used;
    return 0;
}

static void blob_release(Blob *blob)
{
    if (!blob || --blob->refs) return;
    live_bytes -= blob->size;
    free(blob->bytes);
    free(blob);
}

static void entries_free(Entry *entries, size_t count)
{
    size_t i;
    for (i = 0; i < count; i++) {
        blob_release(entries[i].blob);
        free(entries[i].name);
    }
    free(entries);
}

static int by_root_and_name(const void *a, const void *b)
{
    const Entry *x = a, *y = b;
    return x->root != y->root ? (x->root < y->root ? -1 : 1) : strcmp(x->name, y->name);
}

static const Entry *find(const ReplayFolders *listing, int root, const char *name)
{
    Entry key;
    if (!listing || !listing->count) return NULL;
    key.root = root;
    key.name = (char *)name;
    return bsearch(&key, listing->entries, listing->count, sizeof(Entry), by_root_and_name);
}

/* --- the listing ------------------------------------------------------------------------------------------------ */

typedef struct Walk {
    const ReplayFolders *previous;
    Entry *list;
    size_t count, room;
    int root, depth, failed;
    char prefix[NAME_MAX_];
    /* Restore's walk: the listing to keep, what was removed. */
    const ReplayFolders *keep;
    ReplayFoldersPut *put;
} Walk;

static int relative(const Walk *walk, const char *name, char *out, size_t size)
{
    return snprintf(out, size, "%s%s%s", walk->prefix, walk->prefix[0] ? "/" : "", name) >= (int)size ? -1 : 0;
}

static int list_file(const char *path, const char *name, void *context)
{
    Walk *walk = context;
    char rel[NAME_MAX_];
    Entry entry;
    const Entry *before;
    size_t size = 0;
    if (relative(walk, name, rel, sizeof(rel))) return 0;   /* deeper than any name the game writes */
    if (walk->count == walk->room) {
        size_t wanted = walk->room ? walk->room * 2 : 32;
        Entry *grown = realloc(walk->list, wanted * sizeof(*grown));
        if (!grown) return walk->failed = 1;
        walk->list = grown;
        walk->room = wanted;
    }
    memset(&entry, 0, sizeof(entry));
    entry.root = walk->root;
    if (!(entry.name = malloc(strlen(rel) + 1))) return walk->failed = 1;
    memcpy(entry.name, rel, strlen(rel) + 1);
    if (read_whole(path, &size)) {
        entry.unreadable = 1;
        fprintf(stderr, "memories-pc: replay: %s could not be read for the checkpoint: a jump leaves it as it is\n", path);
    } else {
        entry.size = size;
        entry.hash = hash_of(scratch, size);
        before = find(walk->previous, walk->root, rel);
        if (before && !before->unreadable && before->size == size && before->hash == entry.hash) {
            entry.blob = before->blob;
            entry.blob->refs++;
        } else {
            Blob *blob = malloc(sizeof(*blob));
            if (!blob || (size && !(blob->bytes = malloc(size)))) {
                free(blob);
                free(entry.name);
                return walk->failed = 1;
            }
            if (!size) blob->bytes = NULL;
            else memcpy(blob->bytes, scratch, size);
            blob->size = size;
            blob->refs = 1;
            live_bytes += size;
            entry.blob = blob;
        }
    }
    walk->list[walk->count++] = entry;
    return 0;
}

/* A folder under the root, one deeper (to REPLAY_FOLDERS_DEPTH): walked with its name on the prefix, then the prefix back. */
static int descend(Walk *walk, const char *path, const char *name, ReplayFoldersVisit file, ReplayFoldersVisit folder)
{
    char saved[NAME_MAX_], deeper[NAME_MAX_];
    int failed;
    if (walk->depth + 1 >= REPLAY_FOLDERS_DEPTH || relative(walk, name, deeper, sizeof(deeper))) return 0;
    memcpy(saved, walk->prefix, sizeof(saved));
    memcpy(walk->prefix, deeper, sizeof(deeper));
    walk->depth++;
    failed = ReplayFolders_Each(path, file, folder, walk);
    walk->depth--;
    memcpy(walk->prefix, saved, sizeof(saved));
    return failed;
}

static int list_folder(const char *path, const char *name, void *context)
{
    return descend(context, path, name, list_file, list_folder);
}

static int same_entries(const ReplayFolders *a, const Entry *list, size_t count)
{
    size_t i;
    if (!a || a->count != count) return 0;
    for (i = 0; i < count; i++) {
        const Entry *x = &a->entries[i], *y = &list[i];
        if (x->root != y->root || strcmp(x->name, y->name) || x->unreadable != y->unreadable || x->size != y->size ||
            x->hash != y->hash)
            return 0;
    }
    return 1;
}

ReplayFolders *ReplayFolders_Take(const char *const roots[REPLAY_FOLDERS_ROOTS], const ReplayFolders *previous, unsigned *us)
{
    const unsigned long long began = now_us();
    ReplayFolders *listing = NULL;
    Walk walk;
    int root;
    memset(&walk, 0, sizeof(walk));
    walk.previous = previous;
    for (root = 0; root < REPLAY_FOLDERS_ROOTS && !walk.failed; root++) {
        if (!roots || !roots[root] || !*roots[root]) continue;
        walk.root = root;
        walk.depth = 0;
        walk.prefix[0] = '\0';
        ReplayFolders_Each(roots[root], list_file, list_folder, &walk);
    }
    if (!walk.failed && walk.count) qsort(walk.list, walk.count, sizeof(Entry), by_root_and_name);
    if (!walk.failed && same_entries(previous, walk.list, walk.count)) {
        entries_free(walk.list, walk.count);
        listing = (ReplayFolders *)previous;
        listing->refs++;
    } else if (!walk.failed && (listing = malloc(sizeof(*listing))) != NULL) {
        listing->refs = 1;
        listing->count = walk.count;
        listing->entries = walk.list;
    } else {
        entries_free(walk.list, walk.count);
        fprintf(stderr, "memories-pc: replay: the play's files could not be listed for the checkpoint: out of memory\n");
    }
    /* The scratch buffer goes when it grew past what a progress folder needs: a mod's big file is read once in a while. */
    if (scratch_room > ((size_t)4 << 20)) {
        free(scratch);
        scratch = NULL;
        scratch_room = 0;
    }
    if (us) *us = (unsigned)(now_us() - began);
    return listing;
}

void ReplayFolders_Keep(ReplayFolders *listing)
{
    if (listing) listing->refs++;
}

void ReplayFolders_Release(ReplayFolders *listing)
{
    if (!listing || --listing->refs) return;
    entries_free(listing->entries, listing->count);
    free(listing);
}

unsigned ReplayFolders_Files(const ReplayFolders *listing) { return listing ? (unsigned)listing->count : 0u; }

size_t ReplayFolders_Size(const ReplayFolders *listing)
{
    size_t total = 0, i;
    for (i = 0; listing && i < listing->count; i++) total += listing->entries[i].size;
    return total;
}

size_t ReplayFolders_Bytes(void) { return live_bytes; }

/* --- putting them back ------------------------------------------------------------------------------------------- */

static void failure(ReplayFoldersPut *put, const char *path, const char *what)
{
    put->failed++;
    if (!put->first_failure[0])
        snprintf(put->first_failure, sizeof(put->first_failure), "%s could not be %s (%s)", path, what, strerror(errno));
}

/* A file of the folder now that the listing does not have: removed. */
static int remove_stray(const char *path, const char *name, void *context)
{
    Walk *walk = context;
    char rel[NAME_MAX_];
    if (relative(walk, name, rel, sizeof(rel))) return 0;
    if (find(walk->keep, walk->root, rel)) return 0;
    errno = 0;
    if (remove(path)) failure(walk->put, path, "removed");
    else walk->put->removed++;
    return 0;
}

static int stray_folder(const char *path, const char *name, void *context)
{
    return descend(context, path, name, remove_stray, stray_folder);
}

/* The folders between the root and the file, made when missing. */
static void make_parents(const char *root, const char *name)
{
    char path[1500];
    size_t at;
    if (snprintf(path, sizeof(path), "%s/%s", root, name) >= (int)sizeof(path)) return;
    mkdir(root, 0777);
    for (at = strlen(root) + 1; path[at]; at++) {
        if (path[at] != '/') continue;
        path[at] = '\0';
        mkdir(path, 0777);
        path[at] = '/';
    }
}

/* The temporary file over the file, once: 0 when it took its place, 1 when the file is held open, -1 for any other failure
 * (errno set). Windows refuses to replace a file another handle holds without delete sharing (the CRT's fopen, a mod's
 * open_data): that is not tried again (Memories_Rename's second of retries is for a cloud sync), and the caller writes in
 * place, as a file so held allows. */
static int replace_with(const char *temporary, const char *path)
{
#ifdef _WIN32
    wchar_t *from = Memories_Utf8ToWide(temporary), *to = Memories_Utf8ToWide(path);
    int result = 0;
    if (!from || !to) {
        errno = ENOMEM;
        result = -1;
    } else if (!MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING)) {
        const DWORD error = GetLastError();
        result = error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION ? 1 : -1;
        errno = result > 0 ? EACCES : error == ERROR_DISK_FULL ? ENOSPC : EIO;
    }
    free(from);
    free(to);
    return result;
#else
    return rename(temporary, path) ? -1 : 0;
#endif
}

static int write_file(const char *path, const Blob *blob)
{
    FILE *out = fopen(path, "wb");
    int ok, saved;
    if (!out) return -1;
    ok = !blob->size || fwrite(blob->bytes, 1, blob->size, out) == blob->size;
    saved = errno;
    if (fclose(out) && ok) {
        ok = 0;
        saved = errno;
    }
    errno = saved;
    return ok ? 0 : -1;
}

/* Written beside it and renamed over it: a write that fails part way (a full disk) leaves the file as it was, not cut. A
 * file the rename cannot replace because it is held open (Windows) is written in place, as before; any other failure
 * leaves it as it was. A leftover of a process killed meanwhile is a file the next listing has and the next put-back
 * removes. */
static int write_back(const char *path, const Blob *blob)
{
    char temporary[1520];
    int held, saved;
    if (snprintf(temporary, sizeof(temporary), "%s.jump-new", path) >= (int)sizeof(temporary)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (write_file(temporary, blob)) {   /* a full disk: the file stays as it was */
        saved = errno;
        remove(temporary);
        errno = saved;
        return -1;
    }
    held = replace_with(temporary, path);
    if (!held) return 0;
    saved = errno;
    remove(temporary);
    if (held > 0) return write_file(path, blob);   /* held open: in place */
    errno = saved;
    return -1;
}

int ReplayFolders_Restore(const ReplayFolders *listing, const char *const roots[REPLAY_FOLDERS_ROOTS], ReplayFoldersPut *put)
{
    const unsigned long long began = now_us();
    Walk walk;
    size_t i;
    int root;
    memset(put, 0, sizeof(*put));
    memset(&walk, 0, sizeof(walk));
    walk.keep = listing;
    walk.put = put;
    for (root = 0; root < REPLAY_FOLDERS_ROOTS; root++) {
        if (!roots || !roots[root] || !*roots[root]) continue;
        /* What is there now and was not then goes first: a name it frees may be the listing's. */
        walk.root = root;
        walk.depth = 0;
        walk.prefix[0] = '\0';
        ReplayFolders_Each(roots[root], remove_stray, stray_folder, &walk);
        for (i = 0; listing && i < listing->count; i++) {
            const Entry *entry = &listing->entries[i];
            char path[1500];
            size_t size;
            if (entry->root != root || entry->unreadable) continue;
            if (snprintf(path, sizeof(path), "%s/%s", roots[root], entry->name) >= (int)sizeof(path)) continue;
            if (!read_whole(path, &size) && size == entry->size && hash_of(scratch, size) == entry->hash) continue;
            make_parents(roots[root], entry->name);
            errno = 0;
            if (write_back(path, entry->blob)) failure(put, path, "written back");
            else put->written++;
        }
    }
    put->us = (unsigned)(now_us() - began);
    return put->failed ? -1 : 0;
}
