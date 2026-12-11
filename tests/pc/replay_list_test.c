/* The replays in the app's own folder, as Android's menus see them (src/pc/debug/replay_list.h):
 *
 *   - File > My replays lists the newest whole replays of replays/ and replays/received/, newest first, never one a
 *     pack is writing or about to replace (a .parts folder or a .partial beside it, a pack under way), a copy that is
 *     not finished, a hidden name or a folder;
 *   - a replay from boot is told from one from a moment saved during play by its zip's directory;
 *   - replays/received/ keeps its newest few at startup, and never the one this start plays or the one next.txt
 *     named, nor anything that is not a replay;
 *   - a received document's name: its last part, plain letters, never hidden, never a taken name;
 *   - a from-here replay whose start cannot load here (another system's state, or a translated state whose regions
 *     have another REGIONS_FORMAT, #563) is refused before the restart, with the sentence the player reads. */
#define _POSIX_C_SOURCE 200809L
#include "pc/compat/fs.h"
#include "pc/debug/replay_file.h"
#include "pc/debug/replay_list.h"
#include "pc/mods/import.h"
#include "pc/platform/paths.h"
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>
#include "scratch.h"
#ifdef _WIN32
#include <wchar.h>
#endif

static int failures;
#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #condition);                             \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static char root[1024], replays[1200], received[1200];
static int gate; /* atomic: the held pack goes on when it is 1 */

static void nap(long milliseconds)
{
    struct timespec span = {milliseconds / 1000, (milliseconds % 1000) * 1000000L};
    nanosleep(&span, NULL);
}

#ifdef _WIN32
static int set_times(const char *path, time_t when)
{
    struct _utimbuf times;
    wchar_t *wide = Memories_Utf8ToWide(path);
    int result;
    times.actime = times.modtime = when;
    result = wide ? _wutime(wide, &times) : -1;
    free(wide);
    return result;
}
#else
static int set_times(const char *path, time_t when)
{
    struct utimbuf times;
    times.actime = times.modtime = when;
    return utime(path, &times);
}
#endif

static int exists(const char *path)
{
    struct stat info;
    return !stat(path, &info);
}

static void write_file(const char *path, const void *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    if (!file || fwrite(data, 1, size, file) != size || fclose(file)) {
        fprintf(stderr, "cannot write %s\n", path);
        exit(1);
    }
}

/* A zip of named entries (each a string's bytes, or `state` of `state_size` for "start.state"). */
static void make_zip(const char *path, const char *const *names, const void *state, size_t state_size)
{
    char why[300];
    ModsZipOut *zip = Mods_ZipCreate(path, why, sizeof(why));
    int ok = zip != NULL, i;
    for (i = 0; ok && names[i]; i++) {
        if (!strcmp(names[i], "start.state"))
            ok = Mods_ZipAddData(zip, names[i], state, state_size, why, sizeof(why));
        else
            ok = Mods_ZipAddData(zip, names[i], names[i], strlen(names[i]), why, sizeof(why));
    }
    if (!zip || !ok || !Mods_ZipFinish(zip, why, sizeof(why))) {
        fprintf(stderr, "cannot make %s: %s\n", path, why);
        exit(1);
    }
}

static const char *const BOOT[] = {"replay.json", "recording.txt", "progress/saves/slot01.sav", NULL};
static const char *const HERE[] = {"replay.json", "recording.txt", "start.state", NULL};

/* A replay in `folder` (replays or received), its modification time `age` seconds ago. */
static void replay_at(char *out, size_t size, const char *folder, const char *name, long age, int from_here)
{
    static const unsigned char state[16] = "YFMSTATE";
    snprintf(out, size, "%s/%s", folder, name);
    make_zip(out, from_here ? HERE : BOOT, state, sizeof(state));
    CHECK(!set_times(out, time(NULL) - age));
}

static const char BOOT_RECORDING[] =
    "yfm-recording 1\nbuild 0badf00d\nstart boot\nF build: test\nF os: test\nF settings: \nF mods: none\n"
    "F clock: virtual\nH 0 0 0123456789abcdef\nE 1 1\n";

static void hold(const char *file)
{
    (void)file;
    while (!__atomic_load_n(&gate, __ATOMIC_ACQUIRE)) nap(1);
}

static int listed(const ReplayListed *list, int count, const char *name)
{
    int i;
    for (i = 0; i < count; i++)
        if (!strcmp(list[i].name, name)) return i;
    return -1;
}

static void my_replays_list_whole_files_newest_first(void)
{
    ReplayListed list[REPLAY_LIST_MAX];
    char path[1300], parts[1400], recording[1300], state[1300], why[300], taken[1300];
    int count, quiet, i;
    replay_at(path, sizeof(path), replays, "old.yfmreplay", 5000, 0);
    replay_at(path, sizeof(path), replays, "new.yfmreplay", 100, 1);
    replay_at(path, sizeof(path), received, "sent.yfmreplay", 200, 0);
    /* a pack's: its folder beside it (a newer recording to that name), its .partial beside it, a pack under way */
    replay_at(path, sizeof(path), replays, "parts.yfmreplay", 10, 0);
    snprintf(parts, sizeof(parts), "%s.parts", path);
    CHECK(!Paths_MakeDirs(parts));
    replay_at(path, sizeof(path), replays, "partial.yfmreplay", 10, 0);
    snprintf(parts, sizeof(parts), "%s.partial", path);
    write_file(parts, "x", 1);
    /* a copy not finished, a hidden name, a folder, a file of another kind */
    snprintf(path, sizeof(path), "%s/coming.yfmreplay.partial", received);
    write_file(path, "PK", 2);
    replay_at(path, sizeof(path), replays, ".hidden.yfmreplay", 10, 0);
    snprintf(path, sizeof(path), "%s/folder.yfmreplay", replays);
    CHECK(!Paths_MakeDirs(path));
    snprintf(path, sizeof(path), "%s/notes.txt", replays);
    write_file(path, "x", 1);
    count = ReplayList_Take(list, REPLAY_LIST_MAX);
    CHECK(count == 3);
    CHECK(count >= 3 && !strcmp(list[0].name, "new.yfmreplay") && !list[0].received);
    CHECK(count >= 3 && !strcmp(list[1].name, "sent.yfmreplay") && list[1].received);
    CHECK(count >= 3 && !strcmp(list[2].name, "old.yfmreplay"));
    CHECK(count >= 1 && strstr(list[0].path, "/replays/new.yfmreplay") != NULL && list[0].size > 0);

    /* A file whose name a pack is writing to (a recording that replaces it): left out until the pack has ended. */
    replay_at(taken, sizeof(taken), replays, "packing.yfmreplay", 1, 0);
    CHECK(!ReplayFile_Begin(taken, recording, sizeof(recording), state, sizeof(state), why, sizeof(why)));
    write_file(recording, BOOT_RECORDING, strlen(BOOT_RECORDING));
    __atomic_store_n(&gate, 0, __ATOMIC_RELEASE);
    ReplayFile_SetPackHook(hold);
    CHECK(!ReplayFile_PackStart(taken, 0, 1, why, sizeof(why)));
    count = ReplayList_Take(list, REPLAY_LIST_MAX);
    CHECK(listed(list, count, "packing.yfmreplay") < 0);
    __atomic_store_n(&gate, 1, __ATOMIC_RELEASE);
    CHECK(ReplayFile_PackWait(NULL, 20000));
    while (ReplayFile_PackTake(path, sizeof(path), &quiet, why, sizeof(why)) != 0) {}
    ReplayFile_SetPackHook(NULL);
    count = ReplayList_Take(list, REPLAY_LIST_MAX);
    CHECK(listed(list, count, "packing.yfmreplay") == 0); /* whole now, and the newest */

    /* No more than asked for, the newest of both folders. */
    for (i = 0; i < 10; i++) {
        char name[64];
        snprintf(name, sizeof(name), "many-%d.yfmreplay", i);
        replay_at(path, sizeof(path), i & 1 ? received : replays, name, 50 - i, 0);
    }
    count = ReplayList_Take(list, REPLAY_LIST_MAX);
    CHECK(count == REPLAY_LIST_MAX);
    CHECK(count == REPLAY_LIST_MAX && !strcmp(list[0].name, "packing.yfmreplay"));
    CHECK(count == REPLAY_LIST_MAX && !strcmp(list[1].name, "many-9.yfmreplay") && list[1].received);
    CHECK(count == REPLAY_LIST_MAX && !strcmp(list[7].name, "many-3.yfmreplay"));
    CHECK(ReplayList_Take(list, 2) == 2);
}

static void boot_or_here_by_the_directory(void)
{
    char path[1300];
    replay_at(path, sizeof(path), root, "boot.yfmreplay", 0, 0);
    CHECK(ReplayList_FromBoot(path) == 1);
    replay_at(path, sizeof(path), root, "here.yfmreplay", 0, 1);
    CHECK(ReplayList_FromBoot(path) == 0);
    snprintf(path, sizeof(path), "%s/junk.yfmreplay", root);
    write_file(path, "not a zip", 9);
    CHECK(ReplayList_FromBoot(path) == -1);
}

static int count_received(void)
{
    int count = 0, i;
    for (i = 0; i < 30; i++) {
        char path[1300];
        snprintf(path, sizeof(path), "%s/sweep-%d.yfmreplay", received, i);
        count += exists(path);
    }
    return count;
}

static void empty_received(void)
{
    DIR *listing = opendir(received);
    struct dirent *entry;
    while (listing && (entry = readdir(listing)) != NULL) {
        char path[1300];
        if (snprintf(path, sizeof(path), "%s/%s", received, entry->d_name) < (int)sizeof(path) && entry->d_name[0] != '.')
            remove(path);
    }
    if (listing) closedir(listing);
}

static void received_keeps_the_newest_and_the_playing(void)
{
    char path[1300], playing[1300], next[1300], other[1300];
    int i;
    empty_received(); /* what the listing case left */
    for (i = 0; i < 12; i++) {
        char name[64];
        snprintf(name, sizeof(name), "sweep-%d.yfmreplay", i);
        replay_at(path, sizeof(path), received, name, 1000 + i * 10, 0); /* sweep-0 the newest */
    }
    snprintf(playing, sizeof(playing), "%s/sweep-11.yfmreplay", received); /* the oldest */
    snprintf(next, sizeof(next), "%s/sweep-10.yfmreplay", received);
    snprintf(path, sizeof(path), "%s/cut.yfmreplay.partial", received);
    write_file(path, "PK", 2);
    snprintf(other, sizeof(other), "%s/readme.txt", received);
    write_file(other, "x", 1);
    snprintf(path, sizeof(path), "%s/.peek-start.state", replays); /* a state read when the app was closed */
    write_file(path, "YFMSTATE", 8);
    CHECK(ReplayList_SweepReceived(playing, next) == 3); /* sweep-8, sweep-9 and the .partial */
    CHECK(!exists(path));
    CHECK(count_received() == REPLAY_RECEIVED_KEEP + 2);
    CHECK(exists(playing) && exists(next));
    snprintf(path, sizeof(path), "%s/sweep-7.yfmreplay", received);
    CHECK(exists(path));
    snprintf(path, sizeof(path), "%s/sweep-8.yfmreplay", received);
    CHECK(!exists(path));
    snprintf(path, sizeof(path), "%s/cut.yfmreplay.partial", received);
    CHECK(!exists(path));
    CHECK(exists(other)); /* not a replay: not the sweep's */
    /* The next start, with nothing to keep: the newest eight. */
    CHECK(ReplayList_SweepReceived(NULL, NULL) == 2);
    CHECK(count_received() == REPLAY_RECEIVED_KEEP);
    CHECK(!exists(playing));
    /* replays/ itself is never swept */
    snprintf(path, sizeof(path), "%s/old.yfmreplay", replays);
    CHECK(exists(path));
}

static void received_names_are_plain_and_new(void)
{
    char path[1300], partial[1400], expected[1300];
    CHECK(!ReplayList_ReceivedName("../../evil/x.yfmreplay", path, sizeof(path), partial, sizeof(partial)));
    snprintf(expected, sizeof(expected), "%s/x.yfmreplay", received);
    CHECK(!strcmp(path, expected));
    snprintf(expected, sizeof(expected), "%s/x.yfmreplay.partial", received);
    CHECK(!strcmp(partial, expected));
    CHECK(!ReplayList_ReceivedName("C:\\Users\\me\\Duel: 1?.ZIP", path, sizeof(path), partial, sizeof(partial)));
    snprintf(expected, sizeof(expected), "%s/Duel_ 1_.yfmreplay", received);
    CHECK(!strcmp(path, expected));
    CHECK(!ReplayList_ReceivedName("a..b...c.zip", path, sizeof(path), partial, sizeof(partial)));
    snprintf(expected, sizeof(expected), "%s/a._b._.c.yfmreplay", received); /* never "..", which Share refuses */
    CHECK(!strcmp(path, expected));
    CHECK(!ReplayList_ReceivedName(NULL, path, sizeof(path), partial, sizeof(partial)));
    snprintf(expected, sizeof(expected), "%s/received.yfmreplay", received);
    CHECK(!strcmp(path, expected));
    CHECK(!ReplayList_ReceivedName("...hidden.YFMREPLAY", path, sizeof(path), partial, sizeof(partial)));
    snprintf(expected, sizeof(expected), "%s/hidden.yfmreplay", received);
    CHECK(!strcmp(path, expected));
    CHECK(!ReplayList_ReceivedName("caf\xc3\xa9.yfmreplay", path, sizeof(path), partial, sizeof(partial)));
    snprintf(expected, sizeof(expected), "%s/caf__.yfmreplay", received);
    CHECK(!strcmp(path, expected));
    /* at most 60 characters before the suffix */
    CHECK(!ReplayList_ReceivedName("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", path,
                                   sizeof(path), partial, sizeof(partial)));
    CHECK(strlen(strrchr(path, '/') + 1) == 60 + strlen(".yfmreplay"));
    /* taken by a file, then by a copy under way */
    snprintf(expected, sizeof(expected), "%s/taken.yfmreplay", received);
    write_file(expected, "PK", 2);
    CHECK(!ReplayList_ReceivedName("taken.yfmreplay", path, sizeof(path), partial, sizeof(partial)));
    snprintf(expected, sizeof(expected), "%s/taken-2.yfmreplay", received);
    CHECK(!strcmp(path, expected));
    write_file(partial, "PK", 2);
    CHECK(!ReplayList_ReceivedName("taken.yfmreplay", path, sizeof(path), partial, sizeof(partial)));
    snprintf(expected, sizeof(expected), "%s/taken-3.yfmreplay", received);
    CHECK(!strcmp(path, expected));
}

/* --- the start state ------------------------------------------------ */

static unsigned char state[4096];
static size_t state_used;

static void state_begin(void)
{
    uint32_t header[2] = {3, 0x1234};
    memcpy(state, "YFMSTATE", 8);
    memcpy(state + 8, header, 8);
    state_used = 16;
}

static void chunk(const char *tag, const void *data, uint32_t length)
{
    memset(state + state_used, 0, 16);
    memcpy(state + state_used, tag, strlen(tag));
    memcpy(state + state_used + 16, &length, 4);
    memcpy(state + state_used + 20, data, length);
    state_used += 20 + length;
}

/* A translated build's state: arm64-entry, memory, arm64-regions whose last region has `identity`, and a seal. */
static void translated_state(uint64_t identity, unsigned regions)
{
    unsigned char entry[64] = {1}, memory[32] = {0}, block[4 + 3 * 32 + 16];
    uint32_t count = regions;
    unsigned i;
    state_begin();
    chunk("arm64-entry", entry, sizeof(entry));
    chunk("memory", memory, sizeof(memory));
    memset(block, 0, sizeof(block));
    memcpy(block, &count, 4);
    for (i = 0; i < regions; i++) {
        uint64_t value = i + 1 == regions ? identity : 77;
        memcpy(block + 4 + i * 32 + 16, &value, 8);
    }
    chunk("arm64-regions", block, 4 + regions * 32 + 16); /* the stored regions' bytes follow the table */
    memcpy(state + state_used, "SEAL", 4);                 /* a footer shorter than a chunk */
    state_used += 12;
}

/* A desktop build's state: entry (20 bytes: the 32-bit game; 72: the 64-bit one) and system. */
static void native_state(const char *system, uint32_t entry_size)
{
    unsigned char entry[72] = {0}, stack[16] = {0};
    char name[16] = {0};
    state_begin();
    chunk("entry", entry, entry_size);
    if (system) {
        memcpy(name, system, strlen(system));
        chunk("system", name, 16);
    }
    chunk("stack", stack, sizeof(stack));
}

static int refusal(const char *name, int translated, const char *system, int bits, char *why, size_t size)
{
    char path[1300];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    make_zip(path, HERE, state, state_used);
    return ReplayList_StartRefusal(path, translated, system, bits, 3, why, size);
}

static void a_start_that_cannot_load_here_is_refused_first(void)
{
    char why[600], path[1300];
    /* the translated game (Android, macOS): its own format loads */
    translated_state(3, 3);
    CHECK(refusal("t3.yfmreplay", 1, "Android", 64, why, sizeof(why)) == REPLAY_START_FINE);
    /* recorded before #563 (format 2): refused, as an older version's */
    translated_state(2, 3);
    CHECK(refusal("t2.yfmreplay", 1, "Android", 64, why, sizeof(why)) == REPLAY_START_REFUSED);
    CHECK(strstr(why, "recorded by an older version of the game") != NULL);
    CHECK(strstr(why, "Replays recorded from boot are not affected.") != NULL);
    translated_state(4, 1);
    CHECK(refusal("t4.yfmreplay", 1, "Android", 64, why, sizeof(why)) == REPLAY_START_REFUSED);
    CHECK(strstr(why, "recorded by a newer version") != NULL);
    translated_state(3, 0); /* no region at all: no format to match */
    CHECK(refusal("t0.yfmreplay", 1, "Android", 64, why, sizeof(why)) == REPLAY_START_REFUSED);
    /* another system's state on the translated game */
    native_state("Windows", 20);
    CHECK(refusal("w32.yfmreplay", 1, "Android", 64, why, sizeof(why)) == REPLAY_START_REFUSED);
    CHECK(!strcmp(why, "This replay starts from a moment saved on Windows (32-bit), and plays only there. Replays "
                       "recorded from boot play on every system."));
    native_state("Linux", 72);
    CHECK(refusal("l64.yfmreplay", 1, "Android", 64, why, sizeof(why)) == REPLAY_START_REFUSED);
    CHECK(strstr(why, "saved on Linux (64-bit)") != NULL);
    native_state(NULL, 20); /* before the system chunk only Windows had one */
    CHECK(refusal("old.yfmreplay", 1, "Android", 64, why, sizeof(why)) == REPLAY_START_REFUSED);
    CHECK(strstr(why, "saved on Windows (32-bit)") != NULL);
    /* a desktop game: its own system and size load, the others and the translated one do not */
    native_state("Windows", 20);
    CHECK(refusal("w32b.yfmreplay", 0, "Windows", 32, why, sizeof(why)) == REPLAY_START_FINE);
    CHECK(refusal("w32c.yfmreplay", 0, "Windows", 64, why, sizeof(why)) == REPLAY_START_REFUSED);
    translated_state(3, 3);
    CHECK(refusal("t3b.yfmreplay", 0, "Windows", 32, why, sizeof(why)) == REPLAY_START_REFUSED);
    CHECK(strstr(why, "64-bit ARM") != NULL);
    /* not a state, not a zip, and a replay from boot (no state: it plays everywhere) */
    memcpy(state, "NOTSTATE", 8);
    CHECK(refusal("bad.yfmreplay", 1, "Android", 64, why, sizeof(why)) == REPLAY_START_UNREADABLE);
    snprintf(path, sizeof(path), "%s/junk.yfmreplay", root);
    CHECK(ReplayList_StartRefusal(path, 1, "Android", 64, 3, why, sizeof(why)) == REPLAY_START_UNREADABLE);
    snprintf(path, sizeof(path), "%s/boot.yfmreplay", root);
    CHECK(ReplayList_StartRefusal(path, 1, "Android", 64, 3, why, sizeof(why)) == REPLAY_START_FINE);
    /* the state it unpacked to read is gone */
    CHECK(Paths_User(path, sizeof(path), "replays/.peek-start.state") == 0 && !exists(path));
}

int main(void)
{
    char user[1100];
    CHECK(scratch_dir(root, sizeof(root), "memories-replay-list"));
    snprintf(user, sizeof(user), "%s/user", root);
    CHECK(!setenv("MEMORIES_USER_DIR", user, 1));
    snprintf(replays, sizeof(replays), "%s/replays", user);
    snprintf(received, sizeof(received), "%s/replays/received", user);
    CHECK(!Paths_MakeDirs(received));
    my_replays_list_whole_files_newest_first();
    boot_or_here_by_the_directory();
    received_keeps_the_newest_and_the_playing();
    received_names_are_plain_and_new();
    a_start_that_cannot_load_here_is_refused_first();
    if (failures) {
        fprintf(stderr, "replay_list_test: %d checks failed\n", failures);
        return 1;
    }
    printf("replay_list_test: passed\n");
    return 0;
}
