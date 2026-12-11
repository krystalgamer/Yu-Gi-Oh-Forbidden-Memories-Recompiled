/* A recording's .yfmreplay packed on a thread of its own (replay_file.h,
 * ReplayFile_PackStart): the working folder in, the zip out, the game's
 * thread free in between.
 *
 *   - the file appears whole and at once (its .partial is renamed), the
 *     working folder goes, and the zip holds what the recorder left;
 *   - a pack that fails leaves no file and no .partial, and keeps the folder;
 *   - while a pack runs, its folder is not touched: a new recording to the
 *     same file is refused, Abandon leaves it, a new name is not its name;
 *   - several packs run at once, up to the slots there are; one past them is
 *     refused (the recorder then packs on its own thread);
 *   - the waits are bounded, and a pack ended is taken once;
 *   - "the same file" is the file, not its spelling: other spellings of one
 *     path are refused while it is packed too;
 *   - the leftovers of games that did not finish go at startup, and nothing
 *     else (ReplayFile_RemoveLeftovers);
 *   - a recording the game was closed in (no E line) is ended at its last
 *     whole H line and packs into a whole replay, and nothing else is touched
 *     (ReplayFile_Salvage, Android's start);
 *   - the recorder's notices queue (notice_queue.h): a failure is never taken
 *     by a later notice;
 *   - a code mod's mod-data/ in the file: copied, listed, packed and unpacked,
 *     from boot as the mod found it, and what a stranger's file cannot make it do.
 *
 * The thread is held at its start by the test's hook, so none of this
 * depends on how fast the zip is made. */
#define _POSIX_C_SOURCE 200809L
#include "pc/compat/fs.h"
#include "pc/debug/notice_queue.h"
#include "pc/debug/replay_file.h"
#include "pc/mods/import.h"
#include "pc/platform/paths.h"
#include <ctype.h>
#include <dirent.h>
#include <zlib.h>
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

static char root[1024];
static int gate; /* atomic: the held threads go on when it is 1 */
static int started; /* atomic: how many threads reached the hook */

static void nap(long milliseconds)
{
    struct timespec span = {milliseconds / 1000, (milliseconds % 1000) * 1000000L};
    nanosleep(&span, NULL);
}

/* chdir, getcwd and utime on a UTF-8 path: the narrow Windows calls read it in the ANSI code page, which
 * a folder with accents and symbols in its name (tools/pc/test_path_layout.py makes the whole run's
 * temporary folder one) does not survive. */
#ifdef _WIN32
static int change_dir(const char *path)
{
    wchar_t *wide = Memories_Utf8ToWide(path);
    int result = wide ? _wchdir(wide) : -1;
    free(wide);
    return result;
}

static int current_dir(char *out, size_t size)
{
    wchar_t wide[1100];
    char *narrow;
    int ok;
    if (!_wgetcwd(wide, sizeof(wide) / sizeof(wide[0])) || !(narrow = Memories_WideToUtf8(wide))) return -1;
    ok = strlen(narrow) < size;
    if (ok) memcpy(out, narrow, strlen(narrow) + 1);
    free(narrow);
    return ok ? 0 : -1;
}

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
static int change_dir(const char *path) { return chdir(path); }

static int current_dir(char *out, size_t size) { return getcwd(out, size) ? 0 : -1; }

static int set_times(const char *path, time_t when)
{
    struct utimbuf times;
    times.actime = times.modtime = when;
    return utime(path, &times);
}
#endif

static void hold(const char *file)
{
    (void)file;
    __atomic_add_fetch(&started, 1, __ATOMIC_ACQ_REL);
    while (!__atomic_load_n(&gate, __ATOMIC_ACQUIRE)) nap(1);
}

static void hold_threads(void)
{
    __atomic_store_n(&gate, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&started, 0, __ATOMIC_RELEASE);
}

static void release_threads(void) { __atomic_store_n(&gate, 1, __ATOMIC_RELEASE); }

static int exists(const char *path)
{
    struct stat info;
    return !stat(path, &info);
}

static int is_directory(const char *path)
{
    struct stat info;
    return !stat(path, &info) && S_ISDIR(info.st_mode);
}

static void write_file(const char *path, const void *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    if (!file || fwrite(data, 1, size, file) != size || fclose(file)) {
        fprintf(stderr, "cannot write %s\n", path);
        exit(1);
    }
}

/* What a recording leaves in its working folder: recording.txt (from a state
 * or from boot), start.state when from a state, and the progress copied in. */
static const char RECORDING[] =
    "yfm-recording 1\nbuild 0badf00d\nstart state start.state\nF build: test\nF os: test\n"
    "F settings: language=2 a=b\nF mods: none\nF clock: virtual\nI 3 0040 0000 0000 0000 0\nH 3 3 0123456789abcdef\n"
    "E 4 4\n";
static const char BOOT_RECORDING[] =
    "yfm-recording 1\nbuild 0badf00d\nstart boot\nF build: test\nF os: test\nF settings: \nF mods: none\n"
    "F clock: virtual\nH 0 0 0123456789abcdef\nE 1 1\n";
#define STATE_SIZE (3u << 20)
static unsigned char state_bytes[STATE_SIZE];

/* A working folder as ReplayFile_Begin and the recorder leave it. `from_state`
 * 0 is a recording from boot. 0 or -1 */
static int make_recording(const char *file, int from_state, size_t *recording_size)
{
    char recording[1100], state[1100], why[300];
    const char *text = from_state ? RECORDING : BOOT_RECORDING;
    if (ReplayFile_Begin(file, recording, sizeof(recording), state, sizeof(state), why, sizeof(why))) {
        fprintf(stderr, "begin: %s\n", why);
        return -1;
    }
    write_file(recording, text, strlen(text));
    if (from_state) write_file(state, state_bytes, sizeof(state_bytes));
    *recording_size = strlen(text);
    return 0;
}

static void path_in(char *out, size_t size, const char *name) { snprintf(out, size, "%s/%s", root, name); }

/* The zip's entry `name` read back: its bytes in a new buffer, or NULL. */
static unsigned char *entry(const char *zip, const char *name, size_t *size)
{
    char why[300], path[1100];
    ModsImport *import = Mods_ImportOpen(zip, why, sizeof(why));
    unsigned char *bytes = NULL;
    FILE *file;
    long length;
    snprintf(path, sizeof(path), "%s/entry.tmp", root);
    if (!import) return NULL;
    if (Mods_ImportExtract(import, name, path, 64ul << 20, why, sizeof(why)) > 0 && (file = fopen(path, "rb")) != NULL) {
        fseek(file, 0, SEEK_END);
        length = ftell(file);
        fseek(file, 0, SEEK_SET);
        bytes = malloc((size_t)length + 1);
        if (bytes && fread(bytes, 1, (size_t)length, file) == (size_t)length) {
            *size = (size_t)length;
            bytes[length] = 0;
        } else {
            free(bytes);
            bytes = NULL;
        }
        fclose(file);
    }
    Mods_ImportClose(import);
    remove(path);
    return bytes;
}

static int has_entry(const char *zip, const char *name)
{
    size_t size;
    unsigned char *bytes = entry(zip, name, &size);
    free(bytes);
    return bytes != NULL;
}

static int wait_for_all(unsigned milliseconds) { return ReplayFile_PackWait(NULL, milliseconds); }

/* Takes what ended until nothing has: how many were saved, and how many failed. */
static void take_all(int *saved, int *failed, char *last_why, size_t why_size)
{
    char file[1100], why[400];
    int quiet, got;
    *saved = *failed = 0;
    while ((got = ReplayFile_PackTake(file, sizeof(file), &quiet, why, sizeof(why))) != 0) {
        if (got > 0) (*saved)++;
        else {
            (*failed)++;
            if (last_why) snprintf(last_why, why_size, "%s", why);
        }
    }
}

static void whole_and_at_once(void)
{
    char file[1100], partial[1200], parts[1200], why[400], taken[1100];
    size_t recording_size, size = 0;
    unsigned char *bytes;
    int quiet = 7, got;
    CHECK(!ReplayFile_NewName(file, sizeof(file)));
    snprintf(partial, sizeof(partial), "%s.partial", file);
    snprintf(parts, sizeof(parts), "%s.parts", file);
    CHECK(!make_recording(file, 1, &recording_size));
    write_file(partial, "junk of a game that was killed", 30); /* a leftover is no obstacle */
    hold_threads();
    ReplayFile_SetPackHook(hold);
    CHECK(!ReplayFile_PackStart(file, recording_size, 1, why, sizeof(why)));
    CHECK(ReplayFile_PackRunning(file) == 1 && ReplayFile_PackRunning(NULL) == 1);
    CHECK(!ReplayFile_PackRunning("elsewhere.yfmreplay"));
    CHECK(!exists(file)); /* not there until it is whole */
    CHECK(ReplayFile_PackWait(file, 30) == 0); /* bounded: the thread is held */
    CHECK(ReplayFile_PackTake(taken, sizeof(taken), &quiet, why, sizeof(why)) == 0);
    /* The folder is the job's: no new recording to this file, no Abandon... */
    {
        char recording[1100], state[1100];
        CHECK(ReplayFile_Begin(file, recording, sizeof(recording), state, sizeof(state), why, sizeof(why)) == -1);
        CHECK(strstr(why, "still being packed") != NULL);
    }
    ReplayFile_Abandon(file);
    CHECK(is_directory(parts));
    /* ... and a new name is not this one's, though its file does not exist yet. */
    {
        char second[1100];
        CHECK(!ReplayFile_NewName(second, sizeof(second)));
        CHECK(strcmp(file, second) != 0);
    }
    release_threads();
    CHECK(ReplayFile_PackWait(file, 20000) == 1);
    got = ReplayFile_PackTake(taken, sizeof(taken), &quiet, why, sizeof(why));
    CHECK(got == 1 && !strcmp(taken, file) && quiet == 1);
    CHECK(ReplayFile_PackTake(taken, sizeof(taken), &quiet, why, sizeof(why)) == 0); /* taken once */
    CHECK(exists(file) && !exists(partial) && !exists(parts));
    CHECK(has_entry(file, "replay.json") && has_entry(file, "recording.txt") && has_entry(file, "start.state"));
    CHECK(has_entry(file, "progress/saves/slot01.sav") && has_entry(file, "progress/memcard1.mcd"));
    bytes = entry(file, "recording.txt", &size);
    CHECK(bytes && size == recording_size && !memcmp(bytes, RECORDING, size));
    free(bytes);
    bytes = entry(file, "start.state", &size);
    CHECK(bytes && size == sizeof(state_bytes) && !memcmp(bytes, state_bytes, size));
    free(bytes);
    bytes = entry(file, "replay.json", &size);
    CHECK(bytes && strstr((char *)bytes, "\"kind\": \"state\"") && strstr((char *)bytes, "\"language\": \"2\""));
    free(bytes);
    ReplayFile_SetPackHook(NULL);
}

static void replaces_an_old_file_and_boot_has_no_state(void)
{
    char file[1100], why[400];
    size_t recording_size, size = 0;
    unsigned char *bytes;
    path_in(file, sizeof(file), "boot.yfmreplay");
    write_file(file, "an older replay of the same name", 32);
    CHECK(!make_recording(file, 0, &recording_size));
    CHECK(!ReplayFile_PackStart(file, recording_size, 0, why, sizeof(why)));
    CHECK(ReplayFile_PackWait(file, 20000) == 1);
    {
        int saved, failed;
        take_all(&saved, &failed, NULL, 0);
        CHECK(saved == 1 && !failed);
    }
    CHECK(has_entry(file, "replay.json") && !has_entry(file, "start.state") && has_entry(file, "recording.txt"));
    bytes = entry(file, "replay.json", &size);
    CHECK(bytes && strstr((char *)bytes, "\"kind\": \"boot\""));
    /* A recording from before the mods' lines has none of their fields (they are optional). */
    CHECK(bytes && !strstr((char *)bytes, "mod_set") && !strstr((char *)bytes, "mod_settings") &&
          !strstr((char *)bytes, "mod_signature") && !strstr((char *)bytes, "data_signatures"));
    free(bytes);
}

/* The settings and the mods of a recording are whole in replay.json, whatever their length: the line of every
 * key (a long one: far past what a fixed buffer held, 900, 1024, 4096 and 8192 bytes) and every mod. */
static void a_long_header_is_kept_whole(void)
{
    enum { SETTINGS = 800, MODS = 300 };
    char file[1100], why[400], recording[1100], state[1100], word[64];
    char *text = malloc(200000), *at = text;
    unsigned char *bytes;
    size_t size = 0, recording_size, i, found = 0;
    const char *json;
    path_in(file, sizeof(file), "long.yfmreplay");
    CHECK(text != NULL);
    if (!text) return;
    at += sprintf(at, "yfm-recording 1\nbuild 0badf00d\nstart boot\nF build: test\nF os: test\nF settings:");
    for (i = 0; i < SETTINGS; i++) at += sprintf(at, " setting_key_number_%03u=%u", (unsigned)i, (unsigned)(i % 7));
    at += sprintf(at, " language=3\nF mods:");
    for (i = 0; i < MODS; i++) at += sprintf(at, " mod-number-%03u", (unsigned)i);
    /* The mods' own lines (notes/replays.md, "Mods"): each mod's hash, kind and version, the options, what a
     * start state checks. */
    at += sprintf(at, "\nF mod-set:");
    for (i = 0; i < MODS; i++) at += sprintf(at, " mod-number-%03u=%08x/%s/1.%u%%20beta", (unsigned)i, (unsigned)(i * 2654435761u),
                                             i % 3 ? "data" : "code", (unsigned)i);
    at += sprintf(at, "\nF data-signatures: cards=0000abcd packs=00000000 disc=deadbeef\nF mod-settings:");
    for (i = 0; i < MODS; i++) at += sprintf(at, " mod.mod-number-%03u.order=%u mod.mod-number-%03u.level=%u", (unsigned)i,
                                             (unsigned)i, (unsigned)i, (unsigned)(i % 5));
    at += sprintf(at, "\nF mod-signature: 12345678\nF clock: virtual\nH 0 0 0123456789abcdef\nE 1 1\n");
    CHECK(strstr(text, "setting_key_number_799=") - text > 16384); /* past every size a fixed buffer had */
    CHECK(!ReplayFile_Begin(file, recording, sizeof(recording), state, sizeof(state), why, sizeof(why)));
    write_file(recording, text, strlen(text));
    recording_size = strlen(text);
    free(text);
    CHECK(!ReplayFile_PackStart(file, recording_size, 0, why, sizeof(why)));
    CHECK(ReplayFile_PackWait(file, 20000) == 1);
    {
        int saved, failed;
        take_all(&saved, &failed, NULL, 0);
        CHECK(saved == 1 && !failed);
    }
    bytes = entry(file, "replay.json", &size);
    CHECK(bytes != NULL);
    if (!bytes) return;
    json = (const char *)bytes;
    for (i = 0; i < SETTINGS; i++) {
        snprintf(word, sizeof(word), "\"setting_key_number_%03u\": \"%u\"", (unsigned)i, (unsigned)(i % 7));
        found += strstr(json, word) != NULL;
    }
    CHECK(found == SETTINGS);
    CHECK(strstr(json, "\"language\": \"3\"") != NULL);
    CHECK(strstr(json, "\"mod-number-000\"") != NULL && strstr(json, "\"mod-number-299\"") != NULL);
    /* The mods' lines come out as optional fields, whole: every mod with its hash, kind and version, the options,
     * the signatures. */
    CHECK(strstr(json, "\"mod_set\": {\"mod-number-000\": \"00000000/code/1.0%20beta\"") != NULL);
    CHECK(strstr(json, "\"mod-number-299\": \"") != NULL && strstr(json, "/data/1.299%20beta\"") != NULL);
    CHECK(strstr(json, "\"mod_settings\": {\"mod.mod-number-000.order\": \"0\"") != NULL);
    CHECK(strstr(json, "\"mod.mod-number-299.level\": \"4\"") != NULL);
    CHECK(strstr(json, "\"data_signatures\": {\"cards\": \"0000abcd\", \"packs\": \"00000000\", \"disc\": \"deadbeef\"}") != NULL);
    CHECK(strstr(json, "\"mod_signature\": \"12345678\"") != NULL);
    CHECK(strstr(json, "\"start\": {\"kind\": \"boot\"}") != NULL && json[size - 2] == '}'); /* the document ends whole */
    free(bytes);
}

/* File > Play replay...'s question: the mods that count and are not installed, and the language, from replay.json only,
 * and nothing a file says reaches the text as a control character. */
static int fake_installed(const char *id) { return !strcmp(id, "here-mod"); }
static int fake_available(int language) { return language != 7; }
static const char *fake_label(int language) { (void)language; return ""; }

static void the_question_names_what_is_missing(void)
{
    char file[1100], why[400], recording[1100], state[1100], text[400];
    const char *recorded =
        "yfm-recording 1\nbuild 0badf00d\nstart boot\nF build: test\nF os: test\nF settings: language=7\nF mods: none\n"
        "F mod-set: here-mod=aabbccdd/data/1.0 gone-mod=00000000/data/2.0%0A5 look-gone=00000000/look/1 "
        "code-gone=00000001/code/3/i386:deadbeef slash-mod=00000000/data/1%2F2/i386:00000001 bad%0Aid=00000000/data/1\n"
        "F clock: virtual\nH 0 0 0123456789abcdef\nE 1 1\n";
    int saved, failed;
    path_in(file, sizeof(file), "question.yfmreplay");
    CHECK(!ReplayFile_Begin(file, recording, sizeof(recording), state, sizeof(state), why, sizeof(why)));
    write_file(recording, recorded, strlen(recorded));
    CHECK(!ReplayFile_PackStart(file, strlen(recorded), 0, why, sizeof(why)));
    CHECK(ReplayFile_PackWait(file, 20000) == 1);
    take_all(&saved, &failed, NULL, 0);
    CHECK(saved == 1 && !failed);
    CHECK(ReplayFile_Warning(file, fake_installed, fake_available, fake_label, text, sizeof(text)));
    CHECK(!strcmp(text, "This replay was made with mods you don't have: gone-mod 2.0?5, code-gone 3, slash-mod 1/2. "
                        "It was made in ?, which is not installed here. It may not play as it was recorded."));
    /* No room for a sentence: nothing is said. */
    CHECK(!ReplayFile_Warning(file, fake_installed, fake_available, fake_label, text, 0));
    {
        char version[16];
        ReplayFile_UnescapeWord(version, sizeof(version), "1%0A2%zz%41");
        CHECK(!strcmp(version, "1?2%zzA"));
    }
}

/* The last play's folder (replays/.playing) is emptied before a play starts, and a play whose folder cannot be emptied
 * does not start: what is left in it (a mod's data, a save) would be the new play's. A file kept open keeps Windows
 * from removing it; elsewhere a folder that is not writable does (and a user who may write to it anyway, root, has
 * no such folder to test with). */
static void a_folder_that_cannot_be_emptied_stops_the_play(void)
{
    char folder[1100], held[1200], recording[1100], state[1100], progress[1100], why[400] = "";
    FILE *hold;
    CHECK(!Paths_User(folder, sizeof(folder), "replays/.playing") && !Paths_MakeDirs(folder));
    snprintf(held, sizeof(held), "%s/held.txt", folder);
    hold = fopen(held, "wb");
    CHECK(hold != NULL);
    if (!hold) return;
#ifndef _WIN32
    chmod(folder, 0555);
    if (!access(folder, W_OK)) {   /* the user can write to it all the same */
        fclose(hold);
        chmod(folder, 0755);
        printf("replay_pack_test: a folder that cannot be emptied: skipped (this user can write to a read-only folder)\n");
        Mods_ImportRemoveTree(folder);
        return;
    }
#endif
    CHECK(ReplayFile_Open("none.yfmreplay", recording, sizeof(recording), state, sizeof(state), progress, sizeof(progress),
                          why, sizeof(why)) == -1);
    CHECK(strstr(why, "could not be emptied") != NULL);   /* not "no such file": it stopped before it looked */
    CHECK(exists(held));
    fclose(hold);
#ifndef _WIN32
    chmod(folder, 0755);
#endif
    CHECK(!Mods_ImportRemoveTree(folder) && !exists(folder));
}

static void failures_leave_no_file(void)
{
    char file[1100], partial[1200], parts[1200], state[1300], recording[1300], why[400], last[400] = "";
    size_t recording_size;
    int saved, failed;
    path_in(file, sizeof(file), "lost.yfmreplay");
    snprintf(partial, sizeof(partial), "%s.partial", file);
    snprintf(parts, sizeof(parts), "%s.parts", file);
    /* A recording from a state whose state is gone. */
    CHECK(!make_recording(file, 1, &recording_size));
    snprintf(state, sizeof(state), "%s/start.state", parts);
    CHECK(!remove(state));
    CHECK(!ReplayFile_PackStart(file, recording_size, 0, why, sizeof(why)));
    CHECK(ReplayFile_PackWait(file, 20000) == 1);
    take_all(&saved, &failed, last, sizeof(last));
    CHECK(!saved && failed == 1 && strstr(last, "start state") != NULL);
    CHECK(!exists(file) && !exists(partial) && is_directory(parts));
    /* A recording that is not the length it was at the stop. */
    path_in(file, sizeof(file), "grown.yfmreplay");
    snprintf(partial, sizeof(partial), "%s.partial", file);
    snprintf(parts, sizeof(parts), "%s.parts", file);
    CHECK(!make_recording(file, 0, &recording_size));
    snprintf(recording, sizeof(recording), "%s/recording.txt", parts);
    CHECK(!ReplayFile_PackStart(file, recording_size + 1, 0, why, sizeof(why)));
    CHECK(ReplayFile_PackWait(file, 20000) == 1);
    last[0] = '\0';
    take_all(&saved, &failed, last, sizeof(last));
    CHECK(!saved && failed == 1 && strstr(last, "changed") != NULL);
    CHECK(!exists(file) && !exists(partial) && is_directory(parts));
    /* A folder that is not there. */
    path_in(file, sizeof(file), "never.yfmreplay");
    CHECK(!ReplayFile_PackStart(file, 10, 0, why, sizeof(why)));
    CHECK(ReplayFile_PackWait(file, 20000) == 1);
    last[0] = '\0';
    take_all(&saved, &failed, last, sizeof(last));
    CHECK(!saved && failed == 1 && strstr(last, "recording.txt") != NULL);
}

static void several_at_once_up_to_the_slots(void)
{
    char names[8][1100], why[400];
    size_t recording_size;
    int i, started_ok = 0, refused = 0, saved, failed;
    hold_threads();
    ReplayFile_SetPackHook(hold);
    for (i = 0; i < 8; i++) {
        char name[64];
        snprintf(name, sizeof(name), "many-%d.yfmreplay", i);
        path_in(names[i], sizeof(names[i]), name);
        CHECK(!make_recording(names[i], 0, &recording_size));
    }
    for (i = 0; i < 8; i++) {
        if (!ReplayFile_PackStart(names[i], recording_size, 0, why, sizeof(why))) started_ok++;
        else {
            refused++;
            CHECK(strstr(why, "at once") != NULL);
        }
    }
    /* Held, none ends: the slots there are are the packs that start, the rest are refused. */
    CHECK(started_ok == REPLAY_PACK_SLOTS && refused == 8 - REPLAY_PACK_SLOTS);
    CHECK(ReplayFile_PackRunning(NULL) == started_ok);
    CHECK(wait_for_all(30) == 0);
    release_threads();
    CHECK(wait_for_all(20000) == 1);
    take_all(&saved, &failed, NULL, 0);
    CHECK(saved == started_ok && !failed);
    /* The refused ones are packed as they always were: on the caller's thread. */
    for (i = 0; i < 8; i++) {
        if (!exists(names[i])) {
            CHECK(!ReplayFile_Finish(names[i], why, sizeof(why)));
            CHECK(exists(names[i]));
        }
    }
    ReplayFile_SetPackHook(NULL);
    CHECK(wait_for_all(10) == 1); /* nothing runs: no wait */
}


/* The same file under other names: while its pack runs, none of them gets its folder. */
static void other_spellings_of_a_file(void)
{
    char file[1100], other[1100], here[1100], why[400], recording[1100], state[1100], taken[1100];
    char spellings[8][1300];
    size_t recording_size, n = 0, i;
    int quiet, in_here;
    path_in(file, sizeof(file), "spell.yfmreplay");
    CHECK(!make_recording(file, 0, &recording_size));
    hold_threads();
    ReplayFile_SetPackHook(hold);
    CHECK(!ReplayFile_PackStart(file, recording_size, 0, why, sizeof(why)));
    snprintf(spellings[n++], sizeof(spellings[0]), "%s/./spell.yfmreplay", root);
    snprintf(spellings[n++], sizeof(spellings[0]), "%s//spell.yfmreplay", root);
    snprintf(spellings[n++], sizeof(spellings[0]), "%s/nowhere/../spell.yfmreplay", root);
#ifdef _WIN32
    /* Backslashes, and Windows does not tell A from a. */
    snprintf(spellings[n], sizeof(spellings[0]), "%s/spell.yfmreplay", root);
    for (i = 0; spellings[n][i]; i++)
        spellings[n][i] = spellings[n][i] == '/' ? '\\' : (char)toupper((unsigned char)spellings[n][i]);
    n++;
#elif defined(__APPLE__)
    snprintf(spellings[n++], sizeof(spellings[0]), "%s/SPELL.YFMREPLAY", root);
#else
    /* Another name for the folder: a link to it. */
    snprintf(other, sizeof(other), "%s/linked", root);
    if (!symlink(root, other)) snprintf(spellings[n++], sizeof(spellings[0]), "%s/linked/spell.yfmreplay", root);
    CHECK(n == 4);
#endif
    /* Names relative to where the game runs: from root. */
    in_here = n;
    snprintf(spellings[n++], sizeof(spellings[0]), "spell.yfmreplay");
    snprintf(spellings[n++], sizeof(spellings[0]), "./spell.yfmreplay");
    CHECK(!current_dir(here, sizeof(here)));
    for (i = 0; i < n; i++) {
        const char *name = spellings[i];
        if ((int)i >= in_here) CHECK(!change_dir(root));
        CHECK(ReplayFile_PackRunning(name) == 1);
        CHECK(ReplayFile_Begin(name, recording, sizeof(recording), state, sizeof(state), why, sizeof(why)) == -1);
        CHECK(strstr(why, "still being packed") != NULL);
        CHECK(ReplayFile_PackStart(name, recording_size, 0, why, sizeof(why)) == -1);
        CHECK(ReplayFile_Finish(name, why, sizeof(why)) == -1);
        ReplayFile_Abandon(name);
        if ((int)i >= in_here) CHECK(!change_dir(here));
    }
    {
        char parts[1200];
        snprintf(parts, sizeof(parts), "%s.parts", file);
        CHECK(is_directory(parts)); /* none of it touched the folder of the pack */
        snprintf(other, sizeof(other), "%s/spell2.yfmreplay", root);
        CHECK(!ReplayFile_PackRunning(other)); /* a name of its own is another file */
    }
    release_threads();
    CHECK(ReplayFile_PackWait(file, 20000) == 1);
    CHECK(ReplayFile_PackTake(taken, sizeof(taken), &quiet, why, sizeof(why)) == 1);
    CHECK(exists(file));
    CHECK(!ReplayFile_PackRunning(spellings[0])); /* ended: no spelling is refused */
#if !defined(_WIN32) && !defined(__APPLE__)
    snprintf(other, sizeof(other), "%s/linked", root);
    unlink(other);
#endif
    ReplayFile_SetPackHook(NULL);
}

/* --- the leftovers of games that did not finish --------------------------- */

static void age(const char *path, long seconds)
{
    if (set_times(path, time(NULL) - seconds)) {
        fprintf(stderr, "cannot age %s\n", path);
        failures++;
    }
}

#define DAY (24L * 3600L)

/* A pack folder as a cut-off game leaves it: recording.txt and progress/saves/slot01.sav in it. */
static void make_parts(const char *folder, long recording_age, long other_age)
{
    char path[1500], progress[1400];
    snprintf(progress, sizeof(progress), "%s/progress/saves", folder);
    CHECK(!Paths_MakeDirs(progress));
    snprintf(path, sizeof(path), "%s/recording.txt", folder);
    write_file(path, "yfm-recording 1\n", 16);
    age(path, recording_age);
    snprintf(path, sizeof(path), "%s/slot01.sav", progress);
    write_file(path, "slot", 4);
    age(path, other_age);
}

static void make_old_file(const char *path)
{
    write_file(path, "a pack cut off", 14);
    age(path, 2 * DAY);
}

static void drop_link(const char *link)
{
#ifdef _WIN32
    rmdir(link); /* a junction: the link only */
#else
    unlink(link);
#endif
}

/* A link to a folder, as the system makes it (a junction on Windows): 1 when there is one now. */
static int make_link(const char *link, const char *target)
{
#ifdef _WIN32
    /* _wsystem: a narrow command line is read in the ANSI code page (see change_dir). */
    wchar_t *a = Memories_Utf8ToWide(link), *b = Memories_Utf8ToWide(target), line[3000];
    size_t i;
    if (a && b) {
        for (i = 0; a[i]; i++)
            if (a[i] == L'/') a[i] = L'\\';
        for (i = 0; b[i]; i++)
            if (b[i] == L'/') b[i] = L'\\';
        _snwprintf(line, sizeof(line) / sizeof(line[0]), L"mklink /J \"%ls\" \"%ls\" >nul 2>&1", a, b);
        line[sizeof(line) / sizeof(line[0]) - 1] = 0;
        (void)!_wsystem(line);
    }
    free(a);
    free(b);
#else
    (void)!symlink(target, link);
#endif
    return Mods_ImportIsLink(link);
}

static void leftovers_go_and_nothing_else(void)
{
    char replays[1100], p[1500], q[1600], keep[1500], why[400], deep[1700], outside[1100], target[1100];
    size_t recording_size;
    int removed, links;
    snprintf(replays, sizeof(replays), "%s/user/replays", root);
    CHECK(!Paths_MakeDirs(replays));
    /* What goes: old, and of a name this game makes. */
    snprintf(p, sizeof(p), "%s/old.yfmreplay.partial", replays);
    make_old_file(p);
    snprintf(p, sizeof(p), "%s/Upper.YFMREPLAY.PARTIAL", replays);
    make_old_file(p);
    snprintf(p, sizeof(p), "%s/old.yfmreplay.parts", replays);
    make_parts(p, 2 * DAY, 2 * DAY);
    /* What stays: the replay itself, however old. */
    snprintf(p, sizeof(p), "%s/done.yfmreplay", replays);
    make_old_file(p);
    /* Fresh: another game's pack under way, and a recording another game is still writing (its
     * recording.txt is the newest file, its start state is old). */
    snprintf(p, sizeof(p), "%s/fresh.yfmreplay.partial", replays);
    write_file(p, "being written", 13);
    snprintf(p, sizeof(p), "%s/live.yfmreplay.parts", replays);
    make_parts(p, 5, 2 * DAY);
    /* Not ours by name or by kind. */
    snprintf(p, sizeof(p), "%s/note.txt", replays);
    make_old_file(p);
    snprintf(p, sizeof(p), "%s/x.partial", replays);
    make_old_file(p);
    snprintf(p, sizeof(p), "%s/x.parts", replays);
    make_parts(p, 2 * DAY, 2 * DAY);
    snprintf(p, sizeof(p), "%s/odd.yfmreplay.parts", replays); /* a file, not a folder */
    make_old_file(p);
    snprintf(p, sizeof(p), "%s/odd2.yfmreplay.partial", replays); /* a folder, not a file */
    make_parts(p, 2 * DAY, 2 * DAY);
    /* The recording this start takes over, named another way than its folder is. */
    snprintf(p, sizeof(p), "%s/take.yfmreplay.partial", replays);
    make_old_file(p);
    snprintf(p, sizeof(p), "%s/take.yfmreplay.parts", replays);
    make_parts(p, 2 * DAY, 2 * DAY);
    snprintf(keep, sizeof(keep), "%s/./take.yfmreplay", replays);
    /* A pack of this process that is under way, its folder old-looking notwithstanding. */
    snprintf(p, sizeof(p), "%s/busy.yfmreplay", replays);
    CHECK(!make_recording(p, 0, &recording_size));
    snprintf(q, sizeof(q), "%s.parts/recording.txt", p);
    age(q, 2 * DAY);
    snprintf(q, sizeof(q), "%s.parts/progress/saves/slot01.sav", p);
    age(q, 2 * DAY);
    snprintf(q, sizeof(q), "%s.parts/progress/memcard1.mcd", p);
    age(q, 2 * DAY);
    hold_threads();
    ReplayFile_SetPackHook(hold);
    CHECK(!ReplayFile_PackStart(p, recording_size, 0, why, sizeof(why)));
    /* Outside replays/, and in it but not a pack's. */
    snprintf(outside, sizeof(outside), "%s/outside.yfmreplay.parts", root);
    make_parts(outside, 2 * DAY, 2 * DAY);
    snprintf(q, sizeof(q), "%s/.playing", replays);
    make_parts(q, 2 * DAY, 2 * DAY);
    /* Links are not followed: one by a pack's name, and one inside a pack's folder. What they lead
     * to holds old files that must not go, and the folder that holds a link is left whole. */
    snprintf(target, sizeof(target), "%s/link-target", root);
    make_parts(target, 2 * DAY, 2 * DAY);
    snprintf(q, sizeof(q), "%s/link.yfmreplay.parts", replays);
    links = make_link(q, target);
    if (links) {
        snprintf(q, sizeof(q), "%s/inner.yfmreplay.parts", replays);
        CHECK(!Paths_MakeDirs(q));
        snprintf(deep, sizeof(deep), "%s/inner.yfmreplay.parts/a.txt", replays);
        make_old_file(deep);
        snprintf(deep, sizeof(deep), "%s/inner.yfmreplay.parts/linked", replays);
        CHECK(make_link(deep, target));
    } else {
        fprintf(stderr, "replay_pack_test: no link could be made here: the link cases are skipped\n");
    }

    removed = ReplayFile_RemoveLeftovers(keep, 3600);

    snprintf(p, sizeof(p), "%s/old.yfmreplay.partial", replays);
    CHECK(!exists(p));
    snprintf(p, sizeof(p), "%s/Upper.YFMREPLAY.PARTIAL", replays);
    CHECK(!exists(p));
    snprintf(p, sizeof(p), "%s/old.yfmreplay.parts", replays);
    CHECK(!exists(p));
    CHECK(removed == 3);
    snprintf(p, sizeof(p), "%s/done.yfmreplay", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/fresh.yfmreplay.partial", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/live.yfmreplay.parts/progress/saves/slot01.sav", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/note.txt", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/x.partial", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/x.parts/recording.txt", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/odd.yfmreplay.parts", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/odd2.yfmreplay.partial/recording.txt", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/take.yfmreplay.partial", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/take.yfmreplay.parts/recording.txt", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/busy.yfmreplay.parts/recording.txt", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/recording.txt", outside);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/.playing/recording.txt", replays);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/recording.txt", target);
    CHECK(exists(p));
    snprintf(p, sizeof(p), "%s/progress/saves/slot01.sav", target);
    CHECK(exists(p));
    if (links) {
        snprintf(p, sizeof(p), "%s/link.yfmreplay.parts", replays);
        CHECK(Mods_ImportIsLink(p));
        snprintf(p, sizeof(p), "%s/inner.yfmreplay.parts/a.txt", replays);
        CHECK(exists(p));
    }
    /* A second pass has nothing left to remove; without the kept name, the one that was kept goes
     * (the pack of this process, the fresh and the linked stay). */
    CHECK(ReplayFile_RemoveLeftovers(keep, 3600) == 0);
    CHECK(ReplayFile_RemoveLeftovers(NULL, 3600) == 2); /* take.partial and take.parts */
    snprintf(p, sizeof(p), "%s/take.yfmreplay.parts", replays);
    CHECK(!exists(p));
    snprintf(p, sizeof(p), "%s/busy.yfmreplay.parts/recording.txt", replays);
    CHECK(exists(p)); /* its pack still runs */
    release_threads();
    CHECK(ReplayFile_PackWait(NULL, 20000) == 1);
    {
        int saved, failed;
        take_all(&saved, &failed, NULL, 0);
        CHECK(saved == 1 && !failed);
    }
    ReplayFile_SetPackHook(NULL);
    /* The pack's own folder went with it; nothing is left of the ones the pass kept by mistake. */
    snprintf(p, sizeof(p), "%s/busy.yfmreplay.parts", replays);
    CHECK(!exists(p));
    if (links) {
        snprintf(p, sizeof(p), "%s/link.yfmreplay.parts", replays);
        drop_link(p);
        snprintf(p, sizeof(p), "%s/inner.yfmreplay.parts/linked", replays);
        drop_link(p);
    }
    snprintf(p, sizeof(p), "%s/recording.txt", target);
    CHECK(exists(p)); /* still there after the links went */
}

/* --- a code mod's mod-data/ in the file (replay_file.h: ReplayFile_AddModData, ReplayFile_UnpackModData) ---------- */

static unsigned count_files(const char *path)
{
    struct stat info;
    DIR *listing;
    struct dirent *item;
    unsigned count = 0;
    if (stat(path, &info)) return 0;
    if (!S_ISDIR(info.st_mode)) return 1;
    if (!(listing = opendir(path))) return 0;
    while ((item = readdir(listing))) {
        char inner[1300];
        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, "..")) continue;
        snprintf(inner, sizeof(inner), "%s/%s", path, item->d_name);
        count += count_files(inner);
    }
    closedir(listing);
    return count;
}

/* A file of the player's mod-data/<id>/ (the test's user folder). */
static void data_file(const char *id, const char *name, const void *data, size_t size)
{
    char path[1300];
    const char *slash = strrchr(name, '/');
    snprintf(path, sizeof(path), "%s/user/mod-data/%s", root, id);
    if (slash) snprintf(path + strlen(path), sizeof(path) - strlen(path), "/%.*s", (int)(slash - name), name);
    CHECK(!Paths_MakeDirs(path));
    snprintf(path, sizeof(path), "%s/user/mod-data/%s/%s", root, id, name);
    write_file(path, data, size);
}

static int same_file(const char *path, const void *data, size_t size)
{
    char *bytes;
    FILE *file = fopen(path, "rb");
    long length;
    int same;
    if (!file) return 0;
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    fseek(file, 0, SEEK_SET);
    bytes = malloc((size_t)length + 1);
    same = bytes && (size_t)length == size && fread(bytes, 1, size, file) == size && !memcmp(bytes, data, size);
    free(bytes);
    fclose(file);
    return same;
}

static void pack_it(const char *file, const char *text, size_t recording_size)
{
    char why[400];
    int saved, failed;
    (void)text;
    CHECK(!ReplayFile_PackStart(file, recording_size, 0, why, sizeof(why)));
    CHECK(ReplayFile_PackWait(file, 20000) == 1);
    take_all(&saved, &failed, NULL, 0);
    CHECK(saved == 1 && !failed);
}

static unsigned char noise[300000];
static unsigned char zeros[(17u << 20)];

/* The mods of a recording from here: copied (two files), copied with a folder left out of it, opted out, over a cap, changed after
 * the mod read it, a folder with nothing but a hidden file, one with nothing but a folder, and a mod with no folder. Packed,
 * listed on `F mod-data:` and in replay.json, and unpacked for one mod at a time into a folder of the play's own. */
static void mod_data_is_packed_and_unpacked(void)
{
    static const char *const ids[] = {"data-a", "data-sub", "data-priv", "data-big", "data-changed", "data-same", "data-hidden",
                                      "data-dirs", "data-none", "bad id", "data-gone", "data-grown", "data-flood"};
    enum { COUNT = sizeof(ids) / sizeof(ids[0]) };
    ReplayDataMod mods[COUNT];
    ReplayDataRead reads[4];
    ReplayDataResult results[COUNT], found;
    char file[1100], recording[1100], state[1100], why[400], line[1200], text[2400], path[1400], play[1100];
    unsigned char *bytes;
    size_t size = 0, i;
    unsigned long long bytes_left = REPLAY_DATA_BYTES;
    unsigned files_left = REPLAY_DATA_FILES_ALL;
    time_t now = time(NULL);
    for (i = 0; i < sizeof(noise); i++) noise[i] = (unsigned char)((i * 2246822519u) >> 11);
    data_file("data-a", "card_name_color.ini", "[tiers]\r\nx = 1\r\n", 16);
    data_file("data-a", "notes.bin", noise, sizeof(noise));
    data_file("data-sub", "x.ini", "x\n", 2);
    data_file("data-sub", "deep/y.ini", "y\n", 2);
    data_file("data-priv", "secret.ini", "mine\n", 5);
    data_file("data-big", "small.ini", "s\n", 2);
    data_file("data-big", "huge.bin", zeros, (16u << 20) + 1);
    data_file("data-changed", "a.ini", "a\n", 2);
    snprintf(path, sizeof(path), "%s/user/mod-data/data-changed/a.ini", root);
    CHECK(!set_times(path, now + 100));
    data_file("data-same", "a.ini", "a\n", 2);
    snprintf(path, sizeof(path), "%s/user/mod-data/data-same/a.ini", root);
    CHECK(!set_times(path, now));   /* as new as the mod's last open, not newer: what it read */
    data_file("data-hidden", ".hidden", "h\n", 2);
    data_file("data-gone", "other.ini", "o\n", 2);
    data_file("data-grown", "g.ini", "gg\n", 3);
    data_file("data-flood", "f.ini", "f\n", 2);
    data_file("data-dirs", "only/inside.ini", "i\n", 2);
    /* What each mod read (its files as they were when it opened them): an edit, a file that is the same, one that is gone, one of
     * another size, too many. A file the mod never read is copied as it is. */
    reads[0].name = "a.ini";
    reads[0].modified = (long long)now;
    reads[0].size = 2;
    reads[1].name = "a.ini";
    reads[1].modified = (long long)now;
    reads[1].size = 2;
    reads[2].name = "gone.ini";
    reads[2].modified = (long long)now;
    reads[2].size = 2;
    reads[3].name = "g.ini";
    reads[3].modified = (long long)now;
    reads[3].size = 1;
    for (i = 0; i < COUNT; i++) {
        memset(&mods[i], 0, sizeof(mods[i]));
        mods[i].id = ids[i];
        mods[i].opt_out = !strcmp(ids[i], "data-priv");
        if (!strcmp(ids[i], "data-changed")) mods[i].reads = &reads[0], mods[i].read_count = 1;   /* its file is newer than that */
        if (!strcmp(ids[i], "data-same")) mods[i].reads = &reads[1], mods[i].read_count = 1;
        if (!strcmp(ids[i], "data-gone")) mods[i].reads = &reads[2], mods[i].read_count = 1;
        if (!strcmp(ids[i], "data-grown")) mods[i].reads = &reads[3], mods[i].read_count = 1;
        if (!strcmp(ids[i], "data-flood")) mods[i].read_overflow = 1;
    }
    path_in(file, sizeof(file), "data.yfmreplay");
    CHECK(!ReplayFile_Begin(file, recording, sizeof(recording), state, sizeof(state), why, sizeof(why)));
    CHECK(ReplayFile_AddModData(file, mods, results, COUNT, 0) == 5);
    CHECK(results[0].status == REPLAY_DATA_COPIED && results[0].files == 2 && results[0].bytes == 16 + sizeof(noise) &&
          results[0].left_out == 0);
    CHECK(results[1].status == REPLAY_DATA_COPIED && results[1].files == 1 && results[1].left_out == 1); /* deep/ is left out */
    CHECK(results[2].status == REPLAY_DATA_OPTOUT);
    CHECK(results[3].status == REPLAY_DATA_BIG && results[3].files == 2);
    CHECK(results[4].status == REPLAY_DATA_CHANGED);
    CHECK(results[5].status == REPLAY_DATA_COPIED);
    CHECK(results[6].status == REPLAY_DATA_COPIED && results[6].files == 1 && results[6].left_out == 0);   /* a hidden file is a file */
    CHECK(results[10].status == REPLAY_DATA_CHANGED && results[11].status == REPLAY_DATA_CHANGED && results[12].status == REPLAY_DATA_CHANGED);
    CHECK(results[7].status == REPLAY_DATA_COPIED && results[7].files == 0 && results[7].left_out == 1);   /* told, nothing to unpack */
    CHECK(results[8].status == REPLAY_DATA_NONE && results[9].status == REPLAY_DATA_NONE);
    ReplayFile_ModDataLine(line, sizeof(line), mods, results, COUNT);
    CHECK(strstr(line, "data-a=copied/2/300016/") && strstr(line, " data-sub=copied/1/2/") && strstr(line, "/1 data-priv=optout"));
    CHECK(strstr(line, "data-big=big/2/") && strstr(line, " data-changed=changed") && strstr(line, " data-hidden=copied/1/") && strstr(line, " data-gone=changed") &&
          strstr(line, " data-grown=changed") && strstr(line, " data-flood=changed") && !strstr(line, "data-none") && !strstr(line, "bad id") && strstr(line, " data-dirs=copied/0/0/"));
    /* The same words, read back: what a play compares what it unpacked with. */
    {
        char id[64];
        ReplayDataResult word;
        CHECK(!ReplayFile_ModDataWord("data-a=copied/2/300016/00c0ffee/0", id, sizeof(id), &word) && !strcmp(id, "data-a") &&
              word.status == REPLAY_DATA_COPIED && word.files == 2 && word.bytes == 300016 && word.hash == 0xc0ffeeu);
        CHECK(!ReplayFile_ModDataWord("data-big=big/2/17825793", id, sizeof(id), &word) && word.status == REPLAY_DATA_BIG &&
              word.bytes == 17825793ull);
        CHECK(!ReplayFile_ModDataWord("p=optout", id, sizeof(id), &word) && word.status == REPLAY_DATA_OPTOUT);
        CHECK(!ReplayFile_ModDataWord("p=changed", id, sizeof(id), &word) && word.status == REPLAY_DATA_CHANGED);
        CHECK(ReplayFile_ModDataWord("p=nonsense", id, sizeof(id), &word) && ReplayFile_ModDataWord("../x=optout", id, sizeof(id), &word) &&
              ReplayFile_ModDataWord("noequals", id, sizeof(id), &word) && ReplayFile_ModDataWord("a=copied", id, sizeof(id), &word));
    }
    snprintf(text, sizeof(text), "yfm-recording 1\nbuild 0badf00d\nstart boot\nF build: test\nF os: test\nF settings: \nF mods: none\n"
                                 "F clock: virtual\nF mod-data: %s\nH 0 0 0123456789abcdef\nE 1 1\n", line);
    write_file(recording, text, strlen(text));
    pack_it(file, text, strlen(text));
    CHECK(has_entry(file, "mod-data/data-a/card_name_color.ini") && has_entry(file, "mod-data/data-a/notes.bin") &&
          has_entry(file, "mod-data/data-sub/x.ini") && has_entry(file, "mod-data/data-same/a.ini"));
    CHECK(!has_entry(file, "mod-data/data-sub/deep/y.ini") && !has_entry(file, "mod-data/data-priv/secret.ini") &&
          !has_entry(file, "mod-data/data-big/small.ini") && !has_entry(file, "mod-data/data-changed/a.ini") &&
          !has_entry(file, "mod-data/data-dirs/only/inside.ini"));
    CHECK(has_entry(file, "mod-data/data-hidden/.hidden"));
    bytes = entry(file, "mod-data/data-a/notes.bin", &size);
    CHECK(bytes && size == sizeof(noise) && !memcmp(bytes, noise, size));
    free(bytes);
    bytes = entry(file, "replay.json", &size);
    CHECK(bytes && strstr((char *)bytes, "\"mod_data\": {\"data-a\": \"copied/2/300016/") && strstr((char *)bytes, "\"data-priv\": \"optout\"") &&
          strstr((char *)bytes, "\"data-big\": \"big/2/"));
    free(bytes);
    /* Unpacked for one mod at a time, into a folder of the play's own; the hash is the one the recording made. */
    snprintf(play, sizeof(play), "%s/play/mod-data", root);
    CHECK(!ReplayFile_UnpackModData(file, play, "data-a", &bytes_left, &files_left, &found, why, sizeof(why)));
    CHECK(found.status == REPLAY_DATA_COPIED && found.files == 2 && found.bytes == results[0].bytes && found.hash == results[0].hash);
    snprintf(path, sizeof(path), "%s/data-a/card_name_color.ini", play);
    CHECK(same_file(path, "[tiers]\r\nx = 1\r\n", 16));
    snprintf(path, sizeof(path), "%s/data-a/notes.bin", play);
    CHECK(same_file(path, noise, sizeof(noise)));
    CHECK(bytes_left == REPLAY_DATA_BYTES - results[0].bytes && files_left == REPLAY_DATA_FILES_ALL - 2);
    CHECK(!ReplayFile_UnpackModData(file, play, "data-sub", &bytes_left, &files_left, &found, why, sizeof(why)));
    CHECK(found.status == REPLAY_DATA_COPIED && found.files == 1 && found.hash == results[1].hash);
    /* The same mod twice: the folder is there already, and nothing is touched. */
    CHECK(ReplayFile_UnpackModData(file, play, "data-a", &bytes_left, &files_left, &found, why, sizeof(why)) == -1);
    snprintf(path, sizeof(path), "%s/data-a/notes.bin", play);
    CHECK(same_file(path, noise, sizeof(noise)));
    /* A mod the file has no files for, whatever it holds for others: nothing made. */
    for (i = 2; i < 9; i++) {   /* up to "data-none" */
        if (!strcmp(ids[i], "data-same") || !strcmp(ids[i], "data-hidden")) continue;
        CHECK(!ReplayFile_UnpackModData(file, play, ids[i], &bytes_left, &files_left, &found, why, sizeof(why)) &&
              found.status == REPLAY_DATA_NONE);
        snprintf(path, sizeof(path), "%s/%s", play, ids[i]);
        CHECK(!exists(path));
    }
    CHECK(count_files(play) == 3);
    CHECK(ReplayFile_UnpackModData(file, play, "bad id", &bytes_left, &files_left, &found, why, sizeof(why)) == -1);
    CHECK(ReplayFile_UnpackModData(file, play, "../data-a", &bytes_left, &files_left, &found, why, sizeof(why)) == -1);
    CHECK(ReplayFile_UnpackModData(file, play, "", &bytes_left, &files_left, &found, why, sizeof(why)) == -1);
    /* A budget the replay cannot meet: nothing of the mod stays. */
    {
        unsigned long long small = 1000;
        unsigned files = REPLAY_DATA_FILES_ALL;
        CHECK(ReplayFile_UnpackModData(file, play, "data-same", &small, &files, &found, why, sizeof(why)) == 0 && found.files == 1);
        snprintf(path, sizeof(path), "%s/data-same", play);
        CHECK(exists(path));
        snprintf(path, sizeof(path), "%s/data-a-too", play);
        small = 1000;
        files = REPLAY_DATA_FILES_ALL;
        CHECK(ReplayFile_UnpackModData(file, path, "data-a", &small, &files, &found, why, sizeof(why)) == -1);
        snprintf(path, sizeof(path), "%s/data-a-too/data-a", play);
        CHECK(!exists(path));
        snprintf(path, sizeof(path), "%s/data-b-too", play);
        small = REPLAY_DATA_BYTES;
        files = 1;
        CHECK(ReplayFile_UnpackModData(file, path, "data-a", &small, &files, &found, why, sizeof(why)) == -1);
        snprintf(path, sizeof(path), "%s/data-b-too/data-a", play);
        CHECK(!exists(path));
    }
}

/* A recording from boot reads each mod's folder as the mod's code starts (ReplayFile_SnapshotModData) and keeps that, whatever
 * the mod writes after: the file holds what the mod found, and a mod that started with nothing has nothing. */
static void a_recording_from_boot_keeps_what_the_mod_found(void)
{
    ReplayDataMod mods[5] = {{"snap-a", 0, NULL, 0, 0}, {"snap-priv", 1, NULL, 0, 0}, {"snap-none", 0, NULL, 0, 0},
                             {"snap-big", 0, NULL, 0, 0}, {"snap-late", 0, NULL, 0, 0}};
    ReplayDataResult results[5], disk[5];
    char file[1100], recording[1100], state[1100], why[400], path[1400];
    unsigned char *bytes;
    size_t size = 0;
    data_file("snap-a", "a.ini", "first\n", 6);
    data_file("snap-a", "wide.bin", noise, 300001);   /* not whole pieces of 64 KB, not whole words: the hash agrees either way */
    data_file("snap-priv", "secret.ini", "mine\n", 5);
    data_file("snap-big", "huge.bin", zeros, (16u << 20) + 1);
    ReplayFile_SnapshotModData("snap-a", 0);
    ReplayFile_SnapshotModData("snap-priv", 1);
    ReplayFile_SnapshotModData("snap-none", 0);
    ReplayFile_SnapshotModData("snap-big", 0);
    ReplayFile_SnapshotModData("bad id", 0);   /* no id of a mod: ignored */
    /* What the folder reads as from disk now is what the snapshot holds: the same hash, whichever way the bytes came. */
    path_in(file, sizeof(file), "snapshot-disk.yfmreplay");
    CHECK(!ReplayFile_Begin(file, recording, sizeof(recording), state, sizeof(state), why, sizeof(why)));
    ReplayFile_AddModData(file, mods, disk, 5, 0);
    ReplayFile_Abandon(file);
    /* The mods go on: one rewrites its file, one makes a folder it had none of. */
    data_file("snap-a", "a.ini", "second, after the start\n", 25);
    data_file("snap-a", "b.ini", "new\n", 4);
    data_file("snap-none", "made-later.ini", "m\n", 2);
    data_file("snap-late", "x.ini", "x\n", 2);
    path_in(file, sizeof(file), "snapshot.yfmreplay");
    CHECK(!ReplayFile_Begin(file, recording, sizeof(recording), state, sizeof(state), why, sizeof(why)));
    CHECK(ReplayFile_AddModData(file, mods, results, 5, 1) == 1);
    CHECK(results[0].status == REPLAY_DATA_COPIED && results[0].files == 2 && results[0].bytes == 6 + 300001);
    CHECK(disk[0].status == REPLAY_DATA_COPIED && disk[0].hash == results[0].hash && disk[0].bytes == results[0].bytes);
    CHECK(results[1].status == REPLAY_DATA_OPTOUT && results[2].status == REPLAY_DATA_NONE);
    CHECK(results[3].status == REPLAY_DATA_BIG);
    CHECK(results[4].status == REPLAY_DATA_NONE);   /* no snapshot: its code never started in this process */
    write_file(recording, BOOT_RECORDING, strlen(BOOT_RECORDING));
    pack_it(file, BOOT_RECORDING, strlen(BOOT_RECORDING));
    bytes = entry(file, "mod-data/snap-a/a.ini", &size);
    CHECK(bytes && size == 6 && !memcmp(bytes, "first\n", 6));
    free(bytes);
    CHECK(!has_entry(file, "mod-data/snap-a/b.ini") && !has_entry(file, "mod-data/snap-priv/secret.ini") &&
          !has_entry(file, "mod-data/snap-none/made-later.ini") && !has_entry(file, "mod-data/snap-late/x.ini"));
    ReplayFile_DropModDataSnapshots();
    path_in(file, sizeof(file), "snapshot-dropped.yfmreplay");
    CHECK(!ReplayFile_Begin(file, recording, sizeof(recording), state, sizeof(state), why, sizeof(why)));
    CHECK(ReplayFile_AddModData(file, mods, results, 5, 1) == 0 && results[0].status == REPLAY_DATA_NONE);
    snprintf(path, sizeof(path), "%s.parts/mod-data", file);
    CHECK(!exists(path));
    ReplayFile_Abandon(file);
}

/* A stranger's file: a zip with entries named to do harm. Each case is a zip of its own, unpacked for the id "evil" into a
 * sandbox of the test's own. Whatever the reader and the filter make of the names, the sandbox holds only what is allowed and
 * the rest of the scratch folder is as it was (every file of it is counted before and after). */
typedef struct {
    const char *name;
    unsigned long size;
} HostileEntry;

static int zip_has_name(const char *path, const char *name)
{
    FILE *file = fopen(path, "rb");
    size_t length = strlen(name), got = 0, used = 0;
    unsigned char *bytes = malloc(2u << 20);
    int found = 0;
    if (file && bytes) got = fread(bytes, 1, 2u << 20, file);
    if (file) fclose(file);
    for (used = 0; bytes && used + length <= got && !found; used++) found = !memcmp(bytes + used, name, length);
    free(bytes);
    return found;
}

static int hostile_zip(const char *path, const HostileEntry *entries, size_t count)
{
    char why[300];
    ModsZipOut *zip = Mods_ZipCreate(path, why, sizeof(why));
    size_t i;
    int ok = zip != NULL;
    for (i = 0; ok && i < count; i++) ok = Mods_ZipAddData(zip, entries[i].name, zeros, entries[i].size, why, sizeof(why));
    if (!zip) return 0;
    if (!ok) Mods_ZipAbandon(zip);
    return Mods_ZipFinish(zip, why, sizeof(why)) && ok;
}

/* The files that came, or -1 when the unpack refused the file or the mod. */
static int hostile_case(int number, const HostileEntry *entries, size_t count, unsigned long long bytes_left, unsigned files_left,
                        unsigned *left_out)
{
    char zip[1100], play[1200], why[400], up[1200];
    ReplayDataResult found;
    unsigned inside, before, after;
    size_t i;
    int rc;
    snprintf(zip, sizeof(zip), "%s/hostile-%d.yfmreplay", root, number);
    CHECK(hostile_zip(zip, entries, count));
    for (i = 0; i < count; i++) CHECK(zip_has_name(zip, entries[i].name));   /* the zip really carries the names */
    snprintf(play, sizeof(play), "%s/hostile/%d/play/mod-data", root, number);
    snprintf(up, sizeof(up), "%s/hostile/%d", root, number);
    CHECK(!Paths_MakeDirs(up));
    before = count_files(root);
    rc = ReplayFile_UnpackModData(zip, play, "evil", &bytes_left, &files_left, &found, why, sizeof(why));
    inside = count_files(up);
    after = count_files(root);
    CHECK(after == before + inside);   /* nothing came anywhere in the scratch folder but into the sandbox */
    CHECK(inside == (rc ? 0u : found.files));
    if (left_out) *left_out = rc ? 0 : found.left_out;
    return rc ? -1 : (int)inside;
}

static void a_stranger_cannot_make_the_file_write_elsewhere(void)
{
    char path[1300], base[1200];
    unsigned left;
    int n = 1, rc;
    static HostileEntry many[REPLAY_DATA_FILES + 2];
    static char names[REPLAY_DATA_FILES + 2][40];
    size_t i;
    const char *const bad[] = {"mod-data/evil/CON", "mod-data/evil/nul.txt", "mod-data/evil/COM1.ini", "mod-data/evil/lpt9",
                               "mod-data/evil/Aux", "mod-data/evil/conin$", "mod-data/evil/CLOCK$", "mod-data/evil/COM\xc2\xb9", "mod-data/evil/lpt\xc2\xb3.txt",
                               "mod-data/evil/dots.", "mod-data/evil/spaced ", "mod-data/evil/sub/deep.ini", "mod-data/other/x.ini",
                               "mod-data/Evil/x.ini", "mod-data/evil/a:b", "mod-data/evil/a<b", "mod-data/evil/q?",
                               "mod-data/evil/NUL .txt", "mod-data/evil/x\x01y"};
    const char *const out[] = {"mod-data/evil/../../../escape.txt", "mod-data/evil/../escape.txt", "/escape.txt", "C:/escape.txt",
                               "C:escape.txt", "mod-data\\evil\\..\\escape.txt", "mod-data/evil/..\\..\\escape.txt",
                               "../escape.txt", "mod-data/evil/./x.ini"};
    /* Each odd name beside a good one: the good one comes and the odd one does not (or the reader refuses the lot). */
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++, n++) {
        HostileEntry pair[2] = {{"mod-data/evil/good.ini", 10}, {bad[i], 10}};
        rc = hostile_case(n, pair, 2, REPLAY_DATA_BYTES, REPLAY_DATA_FILES_ALL, &left);
        snprintf(path, sizeof(path), "%s/hostile/%d/play/mod-data/evil/good.ini", root, n);
        CHECK(rc == -1 ? !exists(path) : (rc == 1 && exists(path)));
        if (rc == 1 && strncmp(bad[i], "mod-data/other/", 15) && strncmp(bad[i], "mod-data/Evil/", 14)) CHECK(left == 1);
    }
    /* A hidden file is a file like another: it comes, both are counted as taken. */
    {
        HostileEntry pair[2] = {{"mod-data/evil/good.ini", 10}, {"mod-data/evil/.hidden", 10}};
        CHECK(hostile_case(n++, pair, 2, REPLAY_DATA_BYTES, REPLAY_DATA_FILES_ALL, &left) == 2 && left == 0);
    }
    /* Names that leave the folder, absolute ones, a drive, a backslash: the hardened reader refuses the file. */
    for (i = 0; i < sizeof(out) / sizeof(out[0]); i++, n++) {
        HostileEntry pair[2] = {{"mod-data/evil/good.ini", 10}, {out[i], 10}};
        CHECK(hostile_case(n, pair, 2, REPLAY_DATA_BYTES, REPLAY_DATA_FILES_ALL, &left) == -1);
        snprintf(base, sizeof(base), "%s", root);
        snprintf(path, sizeof(path), "%s/escape.txt", base);
        CHECK(!exists(path));
        snprintf(path, sizeof(path), "%s/../escape.txt", base);
        CHECK(!exists(path));
        snprintf(path, sizeof(path), "%s/hostile/escape.txt", base);
        CHECK(!exists(path));
    }
    /* Another spelling of a name that is taken (one file on Windows and macOS): the reader refuses a file that lists two
     * names that land on one, and if it did not, one of them only would be taken. */
    {
        HostileEntry same[3] = {{"mod-data/evil/Good.ini", 10}, {"mod-data/evil/good.INI", 10}, {"mod-data/evil/other.ini", 10}};
        rc = hostile_case(n++, same, 3, REPLAY_DATA_BYTES, REPLAY_DATA_FILES_ALL, &left);
        CHECK(rc == -1 || (rc == 2 && left == 1));
    }
    /* More files than a mod has: all or nothing; and one past the replay's count of files. */
    for (i = 0; i < REPLAY_DATA_FILES + 2; i++) {
        snprintf(names[i], sizeof(names[i]), "mod-data/evil/f%03u.ini", (unsigned)i);
        many[i].name = names[i];
        many[i].size = 5;
    }
    CHECK(hostile_case(n++, many, REPLAY_DATA_FILES, REPLAY_DATA_BYTES, REPLAY_DATA_FILES_ALL, &left) == REPLAY_DATA_FILES);
    CHECK(hostile_case(n++, many, REPLAY_DATA_FILES + 1, REPLAY_DATA_BYTES, REPLAY_DATA_FILES_ALL, &left) == -1);
    CHECK(hostile_case(n++, many, REPLAY_DATA_FILES, REPLAY_DATA_BYTES, 10, &left) == -1);
    /* Too big: a file over the cap of a file, two that are over the replay's together, a budget already spent, and a budget
     * that the first file spends to the last byte (the reader takes a limit of 0 for none: the second file must not get there). */
    {
        HostileEntry huge[1] = {{"mod-data/evil/huge.bin", (16ul << 20) + 1}};
        HostileEntry two[2] = {{"mod-data/evil/one.bin", 9ul << 20}, {"mod-data/evil/two.bin", 9ul << 20}};
        HostileEntry one[1] = {{"mod-data/evil/one.bin", 9ul << 20}};
        HostileEntry exact[3] = {{"mod-data/evil/one.bin", 9ul << 20}, {"mod-data/evil/two.bin", 1}, {"mod-data/evil/three.bin", 1}};
        CHECK(hostile_case(n++, huge, 1, REPLAY_DATA_BYTES, REPLAY_DATA_FILES_ALL, &left) == -1);
        CHECK(hostile_case(n++, two, 2, REPLAY_DATA_BYTES, REPLAY_DATA_FILES_ALL, &left) == -1);
        CHECK(hostile_case(n++, one, 1, 1000, REPLAY_DATA_FILES_ALL, &left) == -1);
        CHECK(hostile_case(n++, one, 1, REPLAY_DATA_BYTES, REPLAY_DATA_FILES_ALL, &left) == 1);
        CHECK(hostile_case(n++, exact, 2, (9ul << 20) + 1, REPLAY_DATA_FILES_ALL, &left) == 2);   /* to the last byte: fits */
        CHECK(hostile_case(n++, exact, 3, (9ul << 20) + 1, REPLAY_DATA_FILES_ALL, &left) == -1);   /* then room 0: refused, not unlimited */
    }
    /* Another mod's entries only: the id asked for has none, and nothing is made for it. */
    {
        HostileEntry others[2] = {{"mod-data/other/a.ini", 10}, {"progress/saves/slot01.sav", 10}};
        CHECK(hostile_case(n++, others, 2, REPLAY_DATA_BYTES, REPLAY_DATA_FILES_ALL, &left) == 0);
        snprintf(path, sizeof(path), "%s/hostile/%d/play/mod-data/evil", root, n - 1);
        CHECK(!exists(path));
    }
}


/* --- a stranger's zip made of raw bytes (not through Mods_ZipAddData, which writes only what a zip should hold) ---------- */

typedef struct {
    const char *name;
    const void *data;
    size_t size;        /* the bytes that are in the file */
    size_t declared;    /* the size the headers say (0: the same) */
    int link;           /* the entry says it is a symbolic link (Unix attributes S_IFLNK) */
} RawEntry;

static void put16(unsigned char *at, unsigned value)
{
    at[0] = (unsigned char)value;
    at[1] = (unsigned char)(value >> 8);
}

static void put32(unsigned char *at, unsigned long value)
{
    put16(at, (unsigned)(value & 0xFFFFu));
    put16(at + 2, (unsigned)(value >> 16));
}

/* A stored zip, entry by entry: local headers and data, then the central directory. */
static void raw_zip(const char *path, const RawEntry *entries, size_t count)
{
    FILE *out = fopen(path, "wb");
    unsigned char header[46];
    size_t i, central;
    unsigned long *offsets = calloc(count + 1, sizeof(*offsets));
    unsigned long at = 0;
    CHECK(out && offsets);
    if (!out || !offsets) return;
    for (i = 0; i < count; i++) {
        size_t length = strlen(entries[i].name), declared = entries[i].declared ? entries[i].declared : entries[i].size;
        unsigned long crc = crc32(0, entries[i].data, (unsigned)entries[i].size);
        memset(header, 0, 30);
        put32(header, 0x04034b50ul);
        put16(header + 4, 10);
        put32(header + 14, crc);
        put32(header + 18, declared);
        put32(header + 22, declared);
        put16(header + 26, (unsigned)length);
        offsets[i] = at;
        fwrite(header, 1, 30, out);
        fwrite(entries[i].name, 1, length, out);
        fwrite(entries[i].data, 1, entries[i].size, out);
        at += 30 + length + entries[i].size;
    }
    central = (size_t)at;
    for (i = 0; i < count; i++) {
        size_t length = strlen(entries[i].name), declared = entries[i].declared ? entries[i].declared : entries[i].size;
        memset(header, 0, 46);
        put32(header, 0x02014b50ul);
        put16(header + 4, (3u << 8) | 20u);   /* made on Unix: the attributes below are its modes */
        put16(header + 6, 10);
        put32(header + 16, crc32(0, entries[i].data, (unsigned)entries[i].size));
        put32(header + 20, declared);
        put32(header + 24, declared);
        put16(header + 28, (unsigned)length);
        put32(header + 38, entries[i].link ? (0120777ul << 16) : (0100644ul << 16));
        put32(header + 42, offsets[i]);
        fwrite(header, 1, 46, out);
        fwrite(entries[i].name, 1, length, out);
        at += 46 + length;
    }
    memset(header, 0, 22);
    put32(header, 0x06054b50ul);
    put16(header + 8, (unsigned)count);
    put16(header + 10, (unsigned)count);
    put32(header + 12, at - central);
    put32(header + 16, central);
    fwrite(header, 1, 22, out);
    CHECK(!fclose(out));
    free(offsets);
}

/* One raw zip unpacked for "evil" into a sandbox: -1 when it was refused, else how many files came; nothing anywhere else. */
static int raw_case(const char *name, const RawEntry *entries, size_t count)
{
    char zip[1100], play[1300], up[1200], why[400];
    ReplayDataResult found;
    unsigned long long bytes_left = REPLAY_DATA_BYTES;
    unsigned files_left = REPLAY_DATA_FILES_ALL, before, inside;
    int rc;
    snprintf(zip, sizeof(zip), "%s/raw-%s.yfmreplay", root, name);
    raw_zip(zip, entries, count);
    snprintf(up, sizeof(up), "%s/raw/%s", root, name);
    snprintf(play, sizeof(play), "%s/play/mod-data", up);
    CHECK(!Paths_MakeDirs(up));
    before = count_files(root);
    rc = ReplayFile_UnpackModData(zip, play, "evil", &bytes_left, &files_left, &found, why, sizeof(why));
    inside = count_files(up);
    CHECK(count_files(root) == before + inside);
    CHECK(inside == (rc ? 0u : found.files));
    return rc ? -1 : (int)inside;
}

static void a_zip_of_raw_bytes_cannot_make_the_file_write_elsewhere(void)
{
    static const char good[] = "good\n";
    char zip[1100], play[1300], up[1200], why[400], id[16], name[1400];
    ReplayDataResult found;
    unsigned long long bytes_left = REPLAY_DATA_BYTES;
    unsigned files_left = REPLAY_DATA_FILES_ALL, before, mod, file;
    RawEntry one[1] = {{"mod-data/evil/good.ini", good, sizeof(good) - 1, 0, 0}};
    unsigned refused = 0;
    /* A good one: the hand-made zip is read at all. */
    CHECK(raw_case("good", one, 1) == 1);
    {   /* The size the headers give is not the bytes' (a short one, a very long one): the reader refuses it. */
        RawEntry short_[1] = {{"mod-data/evil/good.ini", good, sizeof(good) - 1, 2, 0}};
        RawEntry long_[1] = {{"mod-data/evil/good.ini", good, sizeof(good) - 1, 200u << 20, 0}};
        CHECK(raw_case("short", short_, 1) == -1);
        CHECK(raw_case("long", long_, 1) == -1);
    }
    {   /* A link (Unix attributes S_IFLNK): refused, and it is not written as a file either. */
        RawEntry link[2] = {{"mod-data/evil/good.ini", good, sizeof(good) - 1, 0, 0}, {"mod-data/evil/link.ini", "/etc/passwd", 11, 0, 1}};
        CHECK(raw_case("link", link, 2) == -1);
    }
    {   /* The same name twice. */
        RawEntry twice[2] = {{"mod-data/evil/good.ini", good, sizeof(good) - 1, 0, 0}, {"mod-data/evil/good.ini", "other\n", 6, 0, 0}};
        CHECK(raw_case("twice", twice, 2) == -1);
    }
    /* More than 256 files across several mods, each mod alone within its 64: the replay's whole budget stops the one past it,
     * and what came is within the budget, in the play's folder and nowhere else. */
    snprintf(zip, sizeof(zip), "%s/raw-many.yfmreplay", root);
    {
        enum { MODS = 5, FILES = 60 };
        static RawEntry many[MODS * FILES];
        static char names[MODS * FILES][48];
        size_t n = 0;
        for (mod = 0; mod < MODS; mod++) {
            for (file = 0; file < FILES; file++, n++) {
                snprintf(names[n], sizeof(names[n]), "mod-data/m%u/f%02u.ini", mod, file);
                many[n].name = names[n];
                many[n].data = good;
                many[n].size = sizeof(good) - 1;
                many[n].declared = 0;
                many[n].link = 0;
            }
        }
        raw_zip(zip, many, n);
    }
    snprintf(up, sizeof(up), "%s/raw/many", root);
    snprintf(play, sizeof(play), "%s/play/mod-data", up);
    CHECK(!Paths_MakeDirs(up));
    before = count_files(root);
    for (mod = 0; mod < 5; mod++) {
        snprintf(id, sizeof(id), "m%u", mod);
        if (ReplayFile_UnpackModData(zip, play, id, &bytes_left, &files_left, &found, why, sizeof(why))) refused |= 1u << mod;
        else CHECK(found.files == 60);
    }
    CHECK(refused == (1u << 4));   /* the fifth was refused, the four before it were not */
    CHECK(files_left == REPLAY_DATA_FILES_ALL - 240);
    CHECK(count_files(up) == 240 && count_files(root) == before + 240);
    snprintf(name, sizeof(name), "%s/m4", play);
    CHECK(!exists(name));   /* nothing of the refused mod is left */
}

/* A mod that looked for a file, did not find it and kept its defaults has read "nothing": an ini the player adds after is a change
 * (size -1 in its reads); and a name in other letters is the same file where the file system says so. */
static void a_file_the_mod_did_not_find_is_a_change_when_it_exists(void)
{
    static const char *const ids[] = {"look-a", "look-b", "look-c", "look-d"};
    ReplayDataMod mods[4];
    ReplayDataRead absent[1] = {{"config.ini", 0, -1}}, cased[1];
    ReplayDataResult results[4];
    char file[1100], recording[1100], state[1100], why[400], path[1400];
    time_t now = time(NULL);
    int i;
    data_file("look-a", "config.ini", "c\n", 2);   /* the player added it after the mod looked */
    data_file("look-a", "other.ini", "o\n", 2);
    data_file("look-b", "other.ini", "o\n", 2);      /* still no config.ini */
    data_file("look-d", "Config.ini", "c\n", 2);
    snprintf(path, sizeof(path), "%s/user/mod-data/look-d/Config.ini", root);
    CHECK(!set_times(path, now));
    cased[0].name = "config.ini";   /* what the mod asked for; the disk has "Config.ini" */
    cased[0].modified = (long long)now;
    cased[0].size = 2;
    for (i = 0; i < 4; i++) {
        memset(&mods[i], 0, sizeof(mods[i]));
        mods[i].id = ids[i];
        mods[i].reads = i == 3 ? cased : absent;
        mods[i].read_count = 1;
    }
    path_in(file, sizeof(file), "looked.yfmreplay");
    CHECK(!ReplayFile_Begin(file, recording, sizeof(recording), state, sizeof(state), why, sizeof(why)));
    ReplayFile_AddModData(file, mods, results, 4, 0);
    ReplayFile_Abandon(file);
    CHECK(results[0].status == REPLAY_DATA_CHANGED);   /* it looked, found none, and there is one now */
    CHECK(results[1].status == REPLAY_DATA_COPIED && results[1].files == 1);   /* it looked, found none, and there still is none */
    CHECK(results[2].status == REPLAY_DATA_NONE);      /* and no folder at all */
#if defined(_WIN32) || defined(__APPLE__)
    CHECK(results[3].status == REPLAY_DATA_COPIED);    /* "config.ini" and "Config.ini" are one file here, unchanged */
#else
    CHECK(results[3].status == REPLAY_DATA_CHANGED);   /* two files here: the one it read is not there */
#endif
}

/* --- the notices ---------------------------------------------------------- */

static void notices_queue_and_failures_stay(void)
{
    NoticeQueue queue;
    char title[64], text[700];
    int i;
    memset(&queue, 0, sizeof(queue));
    /* One poll: a pack that failed, then a recording that did not start, then another pack saved. */
    CHECK(!NoticeQueue_Push(&queue, "Replay not saved", "A could not be packed", 1));
    CHECK(!NoticeQueue_Push(&queue, "Recording not started", "no state point", 1));
    CHECK(!NoticeQueue_Push(&queue, "Replay saved", "B", 0));
    CHECK(NoticeQueue_Take(&queue, title, sizeof(title), text, sizeof(text)) && !strcmp(title, "Replay not saved") &&
          !strcmp(text, "A could not be packed"));
    CHECK(NoticeQueue_Take(&queue, title, sizeof(title), text, sizeof(text)) && !strcmp(title, "Recording not started"));
    CHECK(NoticeQueue_Take(&queue, title, sizeof(title), text, sizeof(text)) && !strcmp(title, "Replay saved"));
    CHECK(!NoticeQueue_Take(&queue, title, sizeof(title), text, sizeof(text)));
    /* Full: a failure, then saved ones fill it; a newer failure takes the room of the oldest success. */
    CHECK(!NoticeQueue_Push(&queue, "Replay not saved", "first", 1));
    for (i = 1; i < NOTICE_QUEUE_MAX; i++) {
        snprintf(text, sizeof(text), "saved %d", i);
        CHECK(!NoticeQueue_Push(&queue, "Replay saved", text, 0));
    }
    CHECK(NoticeQueue_Push(&queue, "Replay not saved", "second", 1) == 1);
    CHECK(NoticeQueue_Take(&queue, title, sizeof(title), text, sizeof(text)) && !strcmp(text, "first"));
    CHECK(NoticeQueue_Take(&queue, title, sizeof(title), text, sizeof(text)) && !strcmp(text, "saved 2")); /* "saved 1" went */
    for (i = 0; i < NOTICE_QUEUE_MAX - 3; i++) CHECK(NoticeQueue_Take(&queue, title, sizeof(title), text, sizeof(text)));
    CHECK(NoticeQueue_Take(&queue, title, sizeof(title), text, sizeof(text)) && !strcmp(text, "second"));
    CHECK(!NoticeQueue_Take(&queue, title, sizeof(title), text, sizeof(text)));
    /* All failures: the oldest goes, the newest stays. */
    for (i = 0; i < NOTICE_QUEUE_MAX; i++) {
        snprintf(text, sizeof(text), "failure %d", i);
        CHECK(!NoticeQueue_Push(&queue, "Replay not saved", text, 1));
    }
    CHECK(NoticeQueue_Push(&queue, "Replay not saved", "newest", 1) == 1);
    CHECK(NoticeQueue_Take(&queue, title, sizeof(title), text, sizeof(text)) && !strcmp(text, "failure 1"));
}

/* `replay_pack_test exit`, a process of its own and cold (no pack has run in it): a pack that is under
 * way when the game ends in exit(), where the recorder's atexit handler waits for it, must finish
 * there. A thread that printed a number while exit() ran hung the Windows process (replay_file.c,
 * pack_thread), and a warm test process, one that had packed before, did not show it. The pack is
 * started in main and held at its start; the handler lets it go and waits. */
static char exit_file[1100];

static void wait_at_exit(void)
{
    char file[1100], why[400];
    int quiet;
    release_threads();
    if (!ReplayFile_PackWait(exit_file, 20000) || !exists(exit_file) ||
        ReplayFile_PackTake(file, sizeof(file), &quiet, why, sizeof(why)) != 1) {
        fprintf(stderr, "replay_pack_test: the pack that was under way at exit did not end\n");
        _Exit(1);
    }
    printf("replay_pack_test: the pack that was under way at exit ended\n");
}

static int exit_case(void)
{
    size_t size;
    char why[400];
    path_in(exit_file, sizeof(exit_file), "at-exit.yfmreplay");
    CHECK(!make_recording(exit_file, 0, &size));
    hold_threads();
    ReplayFile_SetPackHook(hold);
    CHECK(!ReplayFile_PackStart(exit_file, size, 0, why, sizeof(why)));
    atexit(wait_at_exit); /* after scratch_dir's, so it runs first */
    return failures ? 1 : 0;
}

/* replays/next.txt (ReplayFile_SetNext, ReplayFile_TakeNext): two lines, or three where the third is exactly `seek <decimal>`
 * (a jump before the first checkpoint restarts the play); anything else is dropped and removed, as a stale one is. */
static void write_marker(const char *text)
{
    char path[1200];
    snprintf(path, sizeof(path), "%s/user/replays", root);
    CHECK(!Paths_MakeDirs(path));
    snprintf(path, sizeof(path), "%s/user/replays/next.txt", root);
    write_file(path, text, strlen(text));
}

static void markers_take_a_seek_line(void)
{
    char file[600], text[700], path[1200];
    long long seek = 7;
    const long long now = (long long)time(NULL);
    static const char *const bad[] = {"seek", "seek ", "seek -5", "seek 12x", "seek 4294967295", "seek  5", "Seek 5",
                                      "seek 5 6", "jump 5", "seek 99999999999", "se", "",
                                      "seek 5\rjunk", "seek 5\r\rjunk"};
    size_t i;
    snprintf(path, sizeof(path), "%s/user/replays/next.txt", root);
    /* Two lines: no seek. */
    CHECK(ReplayFile_SetNext("D:/plays/one.yfmreplay") == 0);
    CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == 0 && !strcmp(file, "D:/plays/one.yfmreplay") && seek == -1);
    CHECK(!exists(path));
    CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == REPLAY_MARKER_NONE);
    /* Three: the seek line, as SetNextSeek writes it (in text mode: CRLF on Windows) and as a file of LF lines has it. */
    CHECK(ReplayFile_SetNextSeek("D:/plays/two \xc3\xa9.yfmreplay", 1234) == 0);
    CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == 0 && !strcmp(file, "D:/plays/two \xc3\xa9.yfmreplay") && seek == 1234);
    CHECK(!exists(path));
    snprintf(text, sizeof(text), "%lld\nx.yfmreplay\nseek 0\n", now);
    write_marker(text);
    CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == 0 && seek == 0);
    snprintf(text, sizeof(text), "%lld\nx.yfmreplay\nseek 4294967294\n", now);
    write_marker(text);
    CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == 0 && seek == 4294967294ll && !strcmp(file, "x.yfmreplay"));
    snprintf(text, sizeof(text), "%lld\nx.yfmreplay\nseek 77\r\n", now);   /* a CRLF line, as a POSIX read sees it */
    write_marker(text);
    CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == 0 && seek == 77);
    snprintf(text, sizeof(text), "%lld\nx.yfmreplay\nseek 600", now);   /* no end of line at the end of the file */
    write_marker(text);
    CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == 0 && seek == 600);
    /* A bad third line, or a fourth: dropped, and removed. */
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        snprintf(text, sizeof(text), "%lld\nx.yfmreplay\n%s\n", now, bad[i]);
        write_marker(text);
        seek = 7;
        CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == REPLAY_MARKER_DROPPED);
        CHECK(!exists(path));
    }
    snprintf(text, sizeof(text), "%lld\nx.yfmreplay\nseek 5\nseek 6\n", now);
    write_marker(text);
    CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == REPLAY_MARKER_DROPPED && !exists(path));
    snprintf(text, sizeof(text), "%lld\nx.yfmreplay\nseek 5\n\n", now);
    write_marker(text);
    CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == REPLAY_MARKER_DROPPED && !exists(path));
    /* The freshness rule is the same with a seek line: a stale one is dropped. */
    snprintf(text, sizeof(text), "%lld\nx.yfmreplay\nseek 5\n", now - 1000);
    write_marker(text);
    CHECK(ReplayFile_TakeNext(file, sizeof(file), &seek) == REPLAY_MARKER_DROPPED && !exists(path));
    /* next-record.txt takes no seek line. */
    snprintf(path, sizeof(path), "%s/user/replays/next-record.txt", root);
    snprintf(text, sizeof(text), "%lld\nx.yfmreplay\nseek 5\n", now);
    write_file(path, text, strlen(text));
    CHECK(ReplayFile_TakeNextRecord(file, sizeof(file)) == REPLAY_MARKER_DROPPED && !exists(path));
    CHECK(ReplayFile_SetNextRecord("y.yfmreplay") == 0);
    CHECK(ReplayFile_TakeNextRecord(file, sizeof(file)) == 0 && !strcmp(file, "y.yfmreplay"));
}

/* --- a recording the game was closed in (ReplayFile_Salvage) --- */

static char salvaged_files[8][1100];
static unsigned long long salvaged_sizes[8];
static int salvaged_ends[8];
static int salvaged_count;

static void note_salvaged(const char *file, unsigned long long size, int had_end, void *context)
{
    CHECK(context == &salvaged_count);
    if (salvaged_count < 8) {
        snprintf(salvaged_files[salvaged_count], sizeof(salvaged_files[0]), "%s", file);
        salvaged_sizes[salvaged_count] = size;
        salvaged_ends[salvaged_count] = had_end;
    }
    salvaged_count++;
}

/* A working folder for `name` in replays/ holding `text` as its recording.txt, and a start state when `state`. */
static void make_salvage(const char *name, const char *text, int state, char *file, size_t file_size)
{
    char recording[1100], state_path[1100], why[300];
    snprintf(file, file_size, "%s/user/replays/%s", root, name);
    CHECK(!ReplayFile_Begin(file, recording, sizeof(recording), state_path, sizeof(state_path), why, sizeof(why)));
    write_file(recording, text, strlen(text));
    if (state) write_file(state_path, state_bytes, sizeof(state_bytes));
}

static int salvaged_index(const char *file)
{
    int i;
    for (i = 0; i < salvaged_count && i < 8; i++)
        if (!strcmp(salvaged_files[i], file)) return i;
    return -1;
}

/* What the kill left is ended at its last whole H line and packed; nothing else is touched, and the sweep keeps its rule. */
static void a_recording_the_game_was_closed_in_is_ended_at_its_last_frame(void)
{
    static const char boot_cut[] = "yfm-recording 1\nbuild 0badf00d\nstart boot\nF build: test\nF os: test\nF settings: \n"
                                   "F mods: none\nF clock: virtual\nH 0 0 0123456789abcdef\nI 1 0040 0000 0000 0000 0\n"
                                   "H 1 1 1111111111111111\nP 1 1 speed=200\nH 2 1 2222222222222222\nI 3 0000 0000 0000 0000 0\n";
    static const char torn_tail[] = "H 3 2 33333";   /* the kill came in the middle of the line */
    static const char here_cut[] = "yfm-recording 1\nbuild 0badf00d\nstart state start.state\nF build: test\nF os: test\n"
                                   "F settings: language=2 a=b\nF mods: none\nF clock: virtual\nI 3 0040 0000 0000 0000 0\n"
                                   "H 3 3 0123456789abcdef\nH 5 4 4444444444444444\n";
    static const char no_hash[] = "yfm-recording 1\nbuild 0badf00d\nstart boot\nF build: test\nF clock: virtual\n"
                                  "I 0 0040 0000 0000 0000 0\n";
    static const char no_start[] = "yfm-recording 1\nH 1 1 0123456789abcdef\n";
    /* Written with \r\n (an editor's copy): read the same. */
    static const char crlf_cut[] = "yfm-recording 1\r\nbuild 0badf00d\r\nstart boot\r\nF clock: virtual\r\n"
                                   "H 0 0 0123456789abcdef\r\nH 7 6 7777777777777777\r\nI 8 0040 0000 0000 0000 0\r\n";
    char replays[1100], boot[1100], here[1100], stateless[1100], hashless[1100], startless[1100], ended[1100], kept[1100],
        done[1100], crlf[1100], newer[1100], tried[1100], cut[1100], empty[1200], path[1300], text[sizeof(boot_cut) + 64],
        why[400];
    size_t length;
    int saved, failed, i;
    snprintf(replays, sizeof(replays), "%s/user/replays", root);
    CHECK(ReplayFile_PackWait(NULL, 20000) == 1);
    take_all(&saved, &failed, NULL, 0);
    Mods_ImportRemoveTree(replays);   /* what the cases before left: this one counts what is in the folder */
    CHECK(!Paths_MakeDirs(replays));
    /* From boot, its last line torn: cut after the last whole H line (the P and I lines after it are of frames that never
     * ended), and its E at that line's VBlank and frame. */
    make_salvage("boot.yfmreplay", boot_cut, 0, boot, sizeof(boot));
    snprintf(path, sizeof(path), "%s.parts/recording.txt", boot);
    snprintf(text, sizeof(text), "%s%s", boot_cut, torn_tail);
    write_file(path, text, strlen(text));
    /* From here with its start state; written with \r\n; ended already (stopped, killed while it was packed: packed as it
     * is); a newer recording to the name of a .yfmreplay that is there (ended, and its pack replaces the file); from here
     * without its start state; with no H line; with no start line; the one this start records to; one ended whose
     * .yfmreplay is there (its pack ended before the kill); one whose salvage's pack failed at an earlier start; one with
     * no recording; and one whose pack is cut off (the game closed again: no mark), tried again at the next start. */
    make_salvage("newer.yfmreplay", boot_cut, 0, newer, sizeof(newer));
    write_file(newer, "an older replay", 15);
    make_salvage("tried.yfmreplay", boot_cut, 0, tried, sizeof(tried));
    ReplayFile_SalvageFailed(tried);
    CHECK(snprintf(path, sizeof(path), "%s.parts/salvage-failed", tried) < (int)sizeof(path) && exists(path));
    make_salvage("cut.yfmreplay", boot_cut, 0, cut, sizeof(cut));
    make_salvage("crlf.yfmreplay", crlf_cut, 0, crlf, sizeof(crlf));
    make_salvage("here.yfmreplay", here_cut, 1, here, sizeof(here));
    make_salvage("stateless.yfmreplay", here_cut, 0, stateless, sizeof(stateless));
    make_salvage("hashless.yfmreplay", no_hash, 0, hashless, sizeof(hashless));
    make_salvage("startless.yfmreplay", no_start, 0, startless, sizeof(startless));
    make_salvage("ended.yfmreplay", BOOT_RECORDING, 0, ended, sizeof(ended));
    make_salvage("kept.yfmreplay", boot_cut, 0, kept, sizeof(kept));
    make_salvage("done.yfmreplay", BOOT_RECORDING, 0, done, sizeof(done));
    write_file(done, "a replay", 8);
    CHECK(snprintf(empty, sizeof(empty), "%s/empty.yfmreplay.parts", replays) < (int)sizeof(empty));
    CHECK(!Paths_MakeDirs(empty));

    salvaged_count = 0;
    CHECK(ReplayFile_Salvage(kept, note_salvaged, &salvaged_count) == 6);
    CHECK(salvaged_count == 6);
    i = salvaged_index(boot);
    CHECK(i >= 0 && !salvaged_ends[i]);
    i = salvaged_index(newer);
    CHECK(i >= 0 && !salvaged_ends[i]);
    CHECK(salvaged_index(cut) >= 0);
    CHECK(salvaged_index(tried) < 0 && salvaged_index(done) < 0);
    /* Nothing is marked before a pack (only a pack that failed is), and the newer recording's older file is gone before
     * its pack starts: a pack cut off leaves an ended folder with no file. */
    CHECK(snprintf(path, sizeof(path), "%s.parts/salvage-failed", boot) < (int)sizeof(path) && !exists(path));
    CHECK(!exists(newer));
    i = salvaged_index(ended);
    CHECK(i >= 0 && salvaged_ends[i] && salvaged_sizes[i] == strlen(BOOT_RECORDING));
    i = salvaged_index(crlf);
    CHECK(i >= 0 && !salvaged_ends[i]);
    snprintf(text, sizeof(text), "%.*sE 7 6\n", (int)(strstr(crlf_cut, "I 8 ") - crlf_cut), crlf_cut);
    snprintf(path, sizeof(path), "%s.parts/recording.txt", crlf);
    CHECK(same_file(path, text, strlen(text)));
    if (i >= 0) CHECK(salvaged_sizes[i] == strlen(text));
    i = salvaged_index(boot);
    snprintf(text, sizeof(text), "%.*sE 2 1\n", (int)(strstr(boot_cut, "I 3 ") - boot_cut), boot_cut);
    snprintf(path, sizeof(path), "%s.parts/recording.txt", boot);
    CHECK(same_file(path, text, strlen(text)));
    if (i >= 0) CHECK(salvaged_sizes[i] == strlen(text));
    i = salvaged_index(here);
    CHECK(i >= 0);
    snprintf(text, sizeof(text), "%sE 5 4\n", here_cut);
    snprintf(path, sizeof(path), "%s.parts/recording.txt", here);
    CHECK(same_file(path, text, strlen(text)));
    if (i >= 0) CHECK(salvaged_sizes[i] == strlen(text));
    snprintf(path, sizeof(path), "%s.parts/recording.txt.salvage", here);
    CHECK(!exists(path));
    /* The others, as they were. */
    snprintf(path, sizeof(path), "%s.parts/recording.txt", stateless);
    CHECK(same_file(path, here_cut, strlen(here_cut)));
    snprintf(path, sizeof(path), "%s.parts/recording.txt", hashless);
    CHECK(same_file(path, no_hash, strlen(no_hash)));
    snprintf(path, sizeof(path), "%s.parts/recording.txt", startless);
    CHECK(same_file(path, no_start, strlen(no_start)));
    snprintf(path, sizeof(path), "%s.parts/recording.txt", ended);
    CHECK(same_file(path, BOOT_RECORDING, strlen(BOOT_RECORDING)));
    snprintf(path, sizeof(path), "%s.parts/recording.txt", kept);
    CHECK(same_file(path, boot_cut, strlen(boot_cut)));
    snprintf(path, sizeof(path), "%s.parts/recording.txt", done);
    CHECK(same_file(path, BOOT_RECORDING, strlen(BOOT_RECORDING)));
    CHECK(same_file(done, "a replay", 8));
    snprintf(path, sizeof(path), "%s.parts/recording.txt", tried);
    CHECK(same_file(path, boot_cut, strlen(boot_cut)));
    CHECK(is_directory(empty));

    /* Packed as the recorder packs them, they are whole replays, ended where the kill left them; the newer recording
     * takes the name of the older file. The crlf one is not packed here, as a pack that failed (the recorder marks it),
     * nor the cut one, as a pack the game's close cut off (nothing marks it). */
    for (i = 0; i < salvaged_count && i < 6; i++)
        if (strcmp(salvaged_files[i], crlf) && strcmp(salvaged_files[i], cut))
            CHECK(!ReplayFile_PackStart(salvaged_files[i], salvaged_sizes[i], 2, why, sizeof(why)));
    ReplayFile_SalvageFailed(crlf);
    CHECK(ReplayFile_PackWait(NULL, 20000) == 1);
    take_all(&saved, &failed, why, sizeof(why));
    CHECK(saved == 4 && !failed);
    CHECK(exists(ended) && !exists(crlf) && !exists(cut));
    {
        unsigned char *bytes = entry(boot, "recording.txt", &length);
        CHECK(bytes && strstr((const char *)bytes, "H 2 1 2222222222222222\nE 2 1\n") && !strstr((const char *)bytes, "I 3 "));
        free(bytes);
        CHECK(!has_entry(boot, "start.state") && has_entry(here, "start.state"));
        bytes = entry(newer, "recording.txt", &length);
        CHECK(bytes && strstr((const char *)bytes, "H 2 1 2222222222222222\nE 2 1\n"));
        free(bytes);
    }
    snprintf(path, sizeof(path), "%s.parts", boot);
    CHECK(!exists(path));
    /* A second start: the crlf one, whose pack failed, is the sweep's; the cut one is handed over again, ended now, and
     * packs. */
    salvaged_count = 0;
    CHECK(ReplayFile_Salvage(kept, note_salvaged, &salvaged_count) == 1 && salvaged_count == 1);
    i = salvaged_index(cut);
    CHECK(i >= 0 && salvaged_ends[i]);
    snprintf(path, sizeof(path), "%s.parts/recording.txt", crlf);
    CHECK(exists(path));
    if (i >= 0) CHECK(!ReplayFile_PackStart(cut, salvaged_sizes[i], 2, why, sizeof(why)));
    CHECK(ReplayFile_PackWait(NULL, 20000) == 1);
    take_all(&saved, &failed, why, sizeof(why));
    CHECK(saved == 1 && !failed && exists(cut));
    /* A third finds nothing. */
    salvaged_count = 0;
    CHECK(ReplayFile_Salvage(kept, note_salvaged, &salvaged_count) == 0 && salvaged_count == 0);
    /* The sweep's rule is unchanged: what was not ended is fresh, and stays. */
    CHECK(ReplayFile_RemoveLeftovers(kept, 3600) == 0);
    snprintf(path, sizeof(path), "%s.parts/recording.txt", stateless);
    CHECK(exists(path));
    Mods_ImportRemoveTree(replays);
    CHECK(!Paths_MakeDirs(replays));
}

int main(int argc, char **argv)
{
    char progress[1200], user[1100];
    size_t i;
    CHECK(scratch_dir(root, sizeof(root), "memories-replay-pack"));
    snprintf(user, sizeof(user), "%s/user", root);
    CHECK(!setenv("MEMORIES_USER_DIR", user, 1));
    snprintf(progress, sizeof(progress), "%s/saves", user);
    CHECK(!Paths_MakeDirs(progress));
    snprintf(progress, sizeof(progress), "%s/saves/slot01.sav", user);
    write_file(progress, "slot one", 8);
    snprintf(progress, sizeof(progress), "%s/memcard1.mcd", user);
    write_file(progress, "memory card", 11);
    if (argc > 1 && !strcmp(argv[1], "exit")) return exit_case();
    for (i = 0; i < sizeof(state_bytes); i++) state_bytes[i] = (unsigned char)((i * 2654435761u) >> 13);
    whole_and_at_once();
    replaces_an_old_file_and_boot_has_no_state();
    a_long_header_is_kept_whole();
    mod_data_is_packed_and_unpacked();
    a_recording_from_boot_keeps_what_the_mod_found();
    a_stranger_cannot_make_the_file_write_elsewhere();
    a_zip_of_raw_bytes_cannot_make_the_file_write_elsewhere();
    a_file_the_mod_did_not_find_is_a_change_when_it_exists();
    the_question_names_what_is_missing();
    a_folder_that_cannot_be_emptied_stops_the_play();
    failures_leave_no_file();
    several_at_once_up_to_the_slots();
    other_spellings_of_a_file();
    leftovers_go_and_nothing_else();
    notices_queue_and_failures_stay();
    markers_take_a_seek_line();
    a_recording_the_game_was_closed_in_is_ended_at_its_last_frame();
    if (failures) {
        fprintf(stderr, "replay_pack_test: %d checks failed\n", failures);
        return 1;
    }
    printf("replay_pack_test: passed\n");
    return 0;
}
