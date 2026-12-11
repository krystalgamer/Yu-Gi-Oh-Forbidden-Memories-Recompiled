/* The replays in the app's own folder, as Android's menus see them (replay_list.h). */
#if defined(__ANDROID__) || defined(MEMORIES_REPLAY_LIST_TEST)
#define _POSIX_C_SOURCE 200809L /* lstat under -std=c11 on glibc */
#include "pc/compat/fs.h"
#include "replay_list.h"
#include "replay_file.h"
#include "pc/mods/import.h"
#include "pc/platform/paths.h"
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define SUFFIX ".yfmreplay"
#define PARTIAL ".partial"
#define STATE_MOST (256ul << 20) /* a start state unpacked to be read: an arm64 one is about 15 MB */

static int is_link(const char *path)
{
#ifdef _WIN32
    return Memories_IsLink(path);
#else
    struct stat info;
    return !lstat(path, &info) && S_ISLNK(info.st_mode);
#endif
}

static int exists(const char *path)
{
    struct stat info;
    return !stat(path, &info) || is_link(path);
}

static int ends_with(const char *text, const char *end)
{
    size_t length = strlen(text), n = strlen(end), i;
    if (length < n) return 0;
    for (i = 0; i < n; i++) {
        char c = text[length - n + i];
        if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != end[i]) return 0;
    }
    return 1;
}

/* replays/ or replays/received/ of the user folder, made if it is not there: 0, or -1. */
static int folder(char *out, size_t size, int received)
{
    char *slash;
    if (Paths_User(out, size, received ? "replays/received/.folder" : "replays/.folder")) return -1;
    if (!(slash = strrchr(out, '/'))) return -1;
    *slash = '\0';
    return Paths_MakeDirs(out) ? -1 : 0;
}

/* Whether `path` is a pack's: being written (its folder or its .partial beside it) or about to be replaced. */
static int packing(const char *path)
{
    char beside[1200];
    if (snprintf(beside, sizeof(beside), "%s.parts", path) >= (int)sizeof(beside) || exists(beside)) return 1;
    if (snprintf(beside, sizeof(beside), "%s" PARTIAL, path) >= (int)sizeof(beside) || exists(beside)) return 1;
    return ReplayFile_PackRunning(path) != 0;
}

/* `a` comes before `b`: newer, then the greater name. */
static int newer(const ReplayListed *a, const ReplayListed *b)
{
    if (a->modified != b->modified) return a->modified > b->modified;
    return strcmp(a->name, b->name) > 0;
}

/* The whole replays of one folder into `out` (kept sorted, at most `max`), from `count` there already: the new count. */
static int gather(ReplayListed *out, int count, int max, int received)
{
    char directory[1100];
    DIR *listing;
    struct dirent *entry;
    if (folder(directory, sizeof(directory), received) || !(listing = opendir(directory))) return count;
    while ((entry = readdir(listing)) != NULL) {
        ReplayListed found;
        struct stat info;
        int at;
        if (entry->d_name[0] == '.' || !ends_with(entry->d_name, SUFFIX) || strlen(entry->d_name) >= sizeof(found.name))
            continue;
        if (snprintf(found.path, sizeof(found.path), "%s/%s", directory, entry->d_name) >= (int)sizeof(found.path))
            continue;
        if (is_link(found.path) || stat(found.path, &info) || !S_ISREG(info.st_mode) || packing(found.path)) continue;
        memcpy(found.name, entry->d_name, strlen(entry->d_name) + 1); /* shorter than found.name: checked above */
        found.modified = (long long)info.st_mtime;
        found.size = (long long)info.st_size;
        found.received = received;
        for (at = count; at > 0 && newer(&found, &out[at - 1]); at--)
            if (at < max) out[at] = out[at - 1];
        if (at < max) {
            out[at] = found;
            if (count < max) count++;
        }
    }
    closedir(listing);
    return count;
}

int ReplayList_Take(ReplayListed *out, int max)
{
    int count;
    if (max <= 0) return 0;
    count = gather(out, 0, max, 0);
    return gather(out, count, max, 1);
}

int ReplayList_FromBoot(const char *file)
{
    char why[300];
    const char *name;
    ModsImport *import = Mods_ImportOpen(file, why, sizeof(why));
    int i, boot = 1;
    if (!import) return -1;
    for (i = 0; (name = Mods_ImportFile(import, i)) != NULL; i++)
        if (!strcmp(name, "start.state")) boot = 0;
    Mods_ImportClose(import);
    return boot;
}

/* `a` and `b` are one file: the same device and inode where the system tells them, else the same path. */
static int same_file(const char *a, const char *b)
{
    struct stat one, two;
    if (!a || !b) return 0;
    if (!stat(a, &one) && !stat(b, &two) && one.st_ino && two.st_ino)
        return one.st_dev == two.st_dev && one.st_ino == two.st_ino;
    return !strcmp(a, b);
}

int ReplayList_SweepReceived(const char *keep, const char *keep_too)
{
    char directory[1100], path[1300];
    ReplayListed kept[REPLAY_RECEIVED_KEEP];
    DIR *listing;
    struct dirent *entry;
    int count = 0, removed = 0, i;
    /* the start state ReplayList_StartRefusal unpacks to read, left by an app closed while it read it */
    if (!Paths_User(path, sizeof(path), "replays/.peek-start.state") && !remove(path))
        fprintf(stderr, "memories-pc: replay: removed replays/.peek-start.state, left by an earlier start\n");
    if (folder(directory, sizeof(directory), 1)) return 0;
    count = gather(kept, 0, REPLAY_RECEIVED_KEEP, 1);
    if (!(listing = opendir(directory))) return 0;
    while ((entry = readdir(listing)) != NULL) {
        struct stat info;
        int stays = 0;
        if (snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name) >= (int)sizeof(path)) continue;
        if (entry->d_name[0] == '.' || is_link(path) || stat(path, &info) || !S_ISREG(info.st_mode)) continue;
        if (ends_with(entry->d_name, SUFFIX PARTIAL)) {
            stays = same_file(path, keep) || same_file(path, keep_too);
        } else if (ends_with(entry->d_name, SUFFIX)) {
            stays = same_file(path, keep) || same_file(path, keep_too);
            for (i = 0; i < count && !stays; i++) stays = !strcmp(kept[i].name, entry->d_name);
        } else {
            continue; /* not a replay: not the sweep's */
        }
        if (stays) continue;
        if (!remove(path)) {
            removed++;
            fprintf(stderr, "memories-pc: replay: received/%s removed (the folder keeps the newest %d)\n", entry->d_name,
                    REPLAY_RECEIVED_KEEP);
        }
    }
    closedir(listing);
    return removed;
}

int ReplayList_ReceivedName(const char *display, char *path, size_t size, char *partial, size_t partial_size)
{
    char base[64], directory[1100];
    const char *name = display ? display : "", *slash;
    size_t length = 0, n;
    int number;
    if ((slash = strrchr(name, '/')) != NULL) name = slash + 1;
    if ((slash = strrchr(name, '\\')) != NULL) name = slash + 1;
    while (*name == '.' || *name == ' ') name++;
    n = strlen(name);
    if (ends_with(name, SUFFIX)) n -= sizeof(SUFFIX) - 1;
    else if (ends_with(name, ".zip")) n -= 4;
    for (; n && length < 60; name++, n--) {
        unsigned char c = (unsigned char)*name;
        int plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '.' ||
                    c == '_' || c == '-' || c == '(' || c == ')';
        /* a dot after a dot would make "..", which the provider refuses to serve (Share) */
        base[length] = plain && !(c == '.' && length && base[length - 1] == '.') ? (char)c : '_';
        length++;
    }
    while (length && (base[length - 1] == ' ' || base[length - 1] == '.')) length--;
    base[length] = '\0';
    if (!length) snprintf(base, sizeof(base), "received");
    if (folder(directory, sizeof(directory), 1)) return -1;
    for (number = 1; number < 100; number++) {
        int fits = number == 1 ? snprintf(path, size, "%s/%s" SUFFIX, directory, base) < (int)size
                               : snprintf(path, size, "%s/%s-%d" SUFFIX, directory, base, number) < (int)size;
        if (!fits || snprintf(partial, partial_size, "%s" PARTIAL, path) >= (int)partial_size) return -1;
        if (!exists(path) && !exists(partial)) return 0;
    }
    return -1;
}

/* --- the start state ------------------------------------------------- */

typedef struct {
    int translated_entry;          /* "arm64-entry" */
    int regions;                   /* "arm64-regions", and its last region's identity */
    int regions_whole;
    unsigned long long identity;
    char system[17];               /* "system", "" when none */
    long long entry_size;          /* "entry", -1 when none */
} StateFacts;

/* The chunks of a YFMSTATE file (state_io.c: 16 bytes of header, then a 16-byte tag, a 32-bit length and the bytes):
 * 0 with what they say, -1 when it is not one. */
static int read_facts(const char *path, StateFacts *facts)
{
    unsigned char head[20];
    FILE *file = fopen(path, "rb");
    long long at = 16, total;
    int ok = 0;
    memset(facts, 0, sizeof(*facts));
    facts->entry_size = -1;
    if (!file) return -1;
    if (fseek(file, 0, SEEK_END) || (total = (long long)ftell(file)) < 16 || fseek(file, 0, SEEK_SET) ||
        fread(head, 1, 16, file) != 16 || memcmp(head, "YFMSTATE", 8)) {
        fclose(file);
        return -1;
    }
    for (;;) {
        char tag[17];
        uint32_t length;
        if (total - at < 20) {
            ok = 1; /* the end (a seal's footer is shorter than a chunk) */
            break;
        }
        if (fseek(file, (long)at, SEEK_SET) || fread(head, 1, 20, file) != 20) break;
        memcpy(tag, head, 16);
        tag[16] = '\0';
        memcpy(&length, head + 16, 4);
        if ((long long)length > total - at - 20) {
            ok = 1; /* not a chunk: what follows the last one */
            break;
        }
        if (!strcmp(tag, "arm64-entry")) {
            facts->translated_entry = 1;
        } else if (!strcmp(tag, "system") && length == 16) {
            if (fread(facts->system, 1, 15, file) != 15) break;
            facts->system[15] = '\0';
        } else if (!strcmp(tag, "entry")) {
            facts->entry_size = (long long)length;
        } else if (!strcmp(tag, "arm64-regions") && length >= 4) {
            uint32_t count;
            unsigned char last[32];
            facts->regions = 1;
            if (fread(&count, 1, 4, file) != 4) break;
            /* SavedRegion: host, length, identity (64-bit each), guest, flags (32-bit) */
            if (count && (unsigned long long)count * 32u <= (unsigned long long)length - 4u &&
                !fseek(file, (long)(at + 20 + 4 + (long long)(count - 1) * 32), SEEK_SET) && fread(last, 1, 32, file) == 32) {
                uint64_t identity;
                memcpy(&identity, last + 16, 8);
                facts->identity = identity;
                facts->regions_whole = 1;
            }
        }
        at += 20 + (long long)length;
    }
    fclose(file);
    return ok ? 0 : -1;
}

/* "Windows (32-bit)": the build that saved a state of another kind than this game's. */
static void saved_by(const StateFacts *facts, char *out, size_t size)
{
    if (facts->translated_entry)
        snprintf(out, size, "Android or a Mac (64-bit ARM)");
    else
        snprintf(out, size, "%s (%d-bit)", facts->system[0] ? facts->system : "Windows", facts->entry_size == 20 ? 32 : 64);
}

int ReplayList_StartRefusal(const char *file, int translated, const char *system, int bits, unsigned regions_format,
                            char *why, size_t why_size)
{
    char error[300], temporary[1100], where[64];
    const char *name;
    ModsImport *import;
    StateFacts facts;
    int i, has_state = 0, got;
    if (why_size) why[0] = '\0';
    if (!(import = Mods_ImportOpen(file, error, sizeof(error)))) {
        snprintf(why, why_size, "The replay could not be read: %s", error);
        return REPLAY_START_UNREADABLE;
    }
    for (i = 0; (name = Mods_ImportFile(import, i)) != NULL; i++)
        if (!strcmp(name, "start.state")) has_state = 1;
    if (!has_state) {
        Mods_ImportClose(import);
        return REPLAY_START_FINE; /* from boot: it plays on every system */
    }
    if (Paths_User(temporary, sizeof(temporary), "replays/.peek-start.state")) {
        Mods_ImportClose(import);
        snprintf(why, why_size, "The replay's start could not be read: the app's folder has too long a name.");
        return REPLAY_START_UNREADABLE;
    }
    got = Mods_ImportExtract(import, "start.state", temporary, STATE_MOST, error, sizeof(error));
    Mods_ImportClose(import);
    if (got <= 0) {
        remove(temporary);
        snprintf(why, why_size, "The replay's start could not be read: %s", got < 0 ? error : "it is not there.");
        return REPLAY_START_UNREADABLE;
    }
    got = read_facts(temporary, &facts);
    remove(temporary);
    if (got) {
        snprintf(why, why_size, "The replay's start could not be read: it is not a save state.");
        return REPLAY_START_UNREADABLE;
    }
    if (translated ? !facts.translated_entry
                   : facts.translated_entry || strcmp(facts.system[0] ? facts.system : "Windows", system) ||
                         (facts.entry_size == 20 ? 32 : 64) != bits) {
        saved_by(&facts, where, sizeof(where));
        snprintf(why, why_size, "This replay starts from a moment saved on %s, and plays only there. Replays recorded "
                 "from boot play on every system.", where);
        return REPLAY_START_REFUSED;
    }
    if (translated && (!facts.regions_whole || facts.identity != regions_format)) {
        snprintf(why, why_size, "This replay was recorded by %s version of the game: it starts from a moment saved "
                 "during play, and such a start does not load in this version. Replays recorded from boot are not "
                 "affected.", facts.regions_whole && facts.identity > regions_format ? "a newer" : "an older");
        return REPLAY_START_REFUSED;
    }
    return REPLAY_START_FINE;
}
#endif
