/* The input recorder and player (recorder.h). */
#include "pc/compat/fs.h"
#include "recorder.h"
#include "replay_file.h"
#ifdef __ANDROID__
#include "replay_list.h" /* replays/received/'s sweep at startup */
#endif
#include "replay_seek.h"
#include "replay_remote.h"
#include "control.h"
#include "control_protocol.h"
#include "notice_queue.h"
#include "pc/debug/log.h"
#include "pc/debug/monitor.h"
#include "pc/guest/state.h"
#include "pc/mods/import.h"
#include "pc/mods/events.h"   /* Mods_VisitState: the code mods a load gives back nothing of (D5) */
#include "pc/mods/mods.h"
#include "pc/platform/paths.h"
#include "pc/platform/platform.h"
#include "pc/platform/settings.h"
#include "pc/saves/deck_menu.h"
#include "pc/sdk/display.h"
#include "pc/text/language.h"
#include "pc/tower/tower.h"
#include "pc/compat/signal.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

typedef struct {
    uint32_t index;
    uint16_t bits[2], fixed[2];
    uint8_t pad2;
} PadEvent;

#define PENDING_MAX 1024 /* changes between two safe points; a frame has a few VBlanks */

extern unsigned char gMain_bActiveModeState; /* main_mode_state.h: the active mode and its flags; 0 until the game leaves the logos */

static enum { WAITING, RUNNING } phase;
static int recording, playing, started;
static unsigned start_vblank;        /* the VBlank count the indices count from */
static unsigned start_frame;         /* and the presented frame the frames count from (a state does not carry it) */
static int at_exit;
/* The player's format (replay_file.h): a recording started at run time, or
 * a .yfmreplay playing. Pads only: a host action or a client's command
 * ends it (Recorder_HostAction). */
static int player_record, player_play;
static char zip_path[600];           /* recording: the .yfmreplay it becomes ("" for a plain one) */
static volatile int start_asked;     /* Game > Record replay: at the next point */
static NoticeQueue notices; /* the game's thread only */
static FILE *out;
static char out_path[600];
static unsigned states_every, last_state;
/* Recording: changes noted at the VBlank, written at the next safe point. */
static PadEvent pending[PENDING_MAX], last_written;
static volatile unsigned pending_count, dropped;
static int have_last;
/* Playing: the file's changes, in order. */
static PadEvent *script;
static size_t script_count, script_at;
static unsigned play_end;
static int play_has_end;
static unsigned play_end_frame;
static int clock_written;
/* The safe point Recorder_Point last passed, where a client's commands are taken. */
static unsigned point_index, point_frame;
/* Playing: the C lines, in order. */
typedef struct {
    unsigned index, frame;
    char *line;
} Command;
static Command *commands;
static size_t command_count, command_at;
/* Recorder_Prepare's results, for Recorder_Init: the markers it took and a plain recording MEMORIES_PLAY names. */
static int prepared;
static int boot_taken = REPLAY_MARKER_NONE, next_taken = REPLAY_MARKER_NONE;
/* Recorder_ModsRefusedInPlace: a mod went off in place with its cards left in, so no recording of this session could be
 * played back (its mod list would leave out cards the game holds). Every start is refused until the game restarts. */
static int mods_off_in_place;
#define MODS_OFF_IN_PLACE_WHY "A mod was refused for lack of memory as the game started and its cards stayed in: " \
    "a recording of this session could not be played back. Restart the game first."
static char boot_file[1024], next_file[1024];
static long long next_seek = -1;    /* next.txt's `seek <frame>`: the play restarted for a jump before its first checkpoint */
static char *plain_play;
static char replay_progress[1200];  /* a player's replay's scratch progress: made the game's by Recorder_Init */
static char play_recording[1200];   /* ...and its recording.txt, which the out-of-step check reads a second time */
static volatile uint16_t played_fixed[2]; /* ...and the part of them the Japanese buttons leave alone */
static volatile uint16_t played[2]; /* the bits given at the last VBlank, played or recorded */
static char play_state[1200];       /* ...a play from here: its start.state, which is the first checkpoint (ReplaySeek_AddStart) */
static int play_ended;              /* ...its end came: playing is 0, the checkpoints are kept, and a seek back plays it again */
static char stopped_by[160];        /* ...what stopped it before its end (a host action, a start state that did not load): no seek */
static int end_pauses;              /* MEMORIES_REPLAY_END_PAUSE (tests): its end pauses as in a window, headless or with a client */

/* Host actions a replay holds (notes/replays.md, "Host actions"): F6 and Game > Deck slots (`A <index> <frame>
 * deck-slots`) and a change of a game or picture setting (`P <index> <frame> key=value`). While recording they
 * wait for the next Recorder_Point, where the line is written and the action done; a play does them at the same
 * point, from the file. The game's thread alone asks for them (the menu, the host actions and the frame hook all
 * run in the game's own waits), so no lock is needed. */
typedef struct {
    unsigned index, frame;
    int kind;          /* ACTION_DECK_SLOTS or ACTION_SET */
    SettingId id;
    int value;
} Action;
enum { ACTION_DECK_SLOTS, ACTION_SET };
#define HELD_MAX 32 /* settings changed between two safe points: more than that is applied at once, which ends the recording */
static Action *actions;                  /* playing: the file's, in order */
static size_t action_count, action_at, action_room;
static unsigned actions_ignored;         /* lines of the file that are none of these (an unknown one, or a setting a replay does not carry) */
static struct { SettingId id; int value; } held[HELD_MAX]; /* recording: the settings asked for since the last point */
static int held_count;
static int deck_asked;                   /* recording: the deck slots asked for since the last point */
static int applying_held;                /* the recorder is applying a setting itself: its observer stays out of it */

/* Nothing held: what Recorder_Pads and the deck slot screen read before a recording's first VBlank. */
static void clear_played(void)
{
    played[0] = played[1] = played_fixed[0] = played_fixed[1] = 0;
}

/* A code mod's mod-data/ in the replay (notes/replays.md, "A mod's data"; replay_file.h). Recording: what each mod's
 * folder held, written into the working folder when the recording begins, and `F mod-data:` says what became of each.
 * Playing: that line's mods, unpacked one at a time as each mod's code is about to start (Mods_ReplayDataHook). */
static char *data_line;             /* recording: the words of `F mod-data:` (heap), written with the header */
static double data_ms;              /* ...and how long the copy took, for the line that says the recording began */
static double snapshot_ms;          /* ...from boot, what reading each mod's folder as its code started took (it is in data_ms) */
static int data_snapshots;          /* a recording from boot is coming: each mod's folder is kept as its code starts */
static char play_zip[1200];         /* playing: the .yfmreplay the data is unpacked from */
typedef struct {
    char id[64];
    ReplayDataResult expected, found;
    int wanted;                     /* the file has files for it and it is one of the replay's mods: unpacked when it starts */
    int unpacked, refused;
} DataEntry;
#define DATA_ENTRIES 256   /* MODS_MAX */
static DataEntry data_entries[DATA_ENTRIES];
static int data_count;
static unsigned long long data_bytes_left = REPLAY_DATA_BYTES;
static unsigned data_files_left = REPLAY_DATA_FILES_ALL;

static void begin(void)
{
    started = 1;
    phase = RUNNING;
    start_vblank = Platform_VBlankCount();
    start_frame = Memories_PresentedFrames();
}

static size_t command_room;

static void add_command(unsigned index, unsigned frame, const char *text)
{
    size_t length = strcspn(text, "\r\n");
    char *copy = malloc(length + 1);
    if (!copy) return;
    if (command_count == command_room) {
        Command *grown;
        size_t room = command_room ? command_room * 2 : 64;
        grown = realloc(commands, room * sizeof(*commands));
        if (!grown) {
            free(copy);
            return;
        }
        commands = grown;
        command_room = room;
    }
    memcpy(copy, text, length);
    copy[length] = '\0';
    commands[command_count].index = index;
    commands[command_count].frame = frame;
    commands[command_count++].line = copy;
}

/* What read_script took, given back: a file refused is no script. */
static void drop_script(void)
{
    size_t i;
    for (i = 0; i < command_count; i++) free(commands[i].line);
    free(commands);
    free(script);
    free(actions);
    commands = NULL;
    script = NULL;
    actions = NULL;
    script_count = command_count = command_room = 0;
    action_count = action_at = action_room = 0;
    actions_ignored = 0;
    command_at = script_at = 0;
    play_has_end = 0;
}

/* An `A` or `P` line of the file (read_script): kept when it is one a replay carries, else counted and left out:
 * a stranger's file is no one to set a host setting, the language, or anything but the deck slots. */
static void add_action(unsigned index, unsigned frame, int letter, const char *text)
{
    Action action;
    char word[96];
    size_t length = strcspn(text, "\r\n");
    memset(&action, 0, sizeof(action));
    action.index = index;
    action.frame = frame;
    if (length >= sizeof(word)) length = sizeof(word) - 1;
    memcpy(word, text, length);
    word[length] = '\0';
    if (letter == 'A' && !strcmp(word, "deck-slots")) {
        action.kind = ACTION_DECK_SLOTS;
    } else if (letter == 'P') {
        char *equals = strchr(word, '=');
        int id;
        if (!equals || !equals[1]) {
            actions_ignored++;
            return;
        }
        *equals = '\0';
        id = Settings_IdForKey(word);
        if (id < 0 || !Settings_InReplay((SettingId)id) || id == SET_LANGUAGE) {
            actions_ignored++;
            return;
        }
        action.kind = ACTION_SET;
        action.id = (SettingId)id;
        action.value = (int)strtol(equals + 1, NULL, 10);
    } else {
        actions_ignored++;
        return;
    }
    if (action_count == action_room) {
        Action *grown;
        size_t room = action_room ? action_room * 2 : 64;
        grown = realloc(actions, room * sizeof(*actions));
        if (!grown) return;
        actions = grown;
        action_room = room;
    }
    actions[action_count++] = action;
}

static void read_script(const char *path)
{
    FILE *file = fopen(path, "r");
    /* A C line holds a poke of up to CONTROL_DATA_MAX bytes in hex. */
    static char line[CONTROL_LINE_MAX + 64];
    size_t room = 0;
    if (!file) {
        fprintf(stderr, "memories-pc: replay: cannot read %s; the pads stay idle\n", path);
        return;
    }
    while (fgets(line, sizeof(line), file)) {
        unsigned index, b1, f1, b2, f2, c2, frame;
        int at = 0;
        if (sscanf(line, "C %u %u %n", &index, &frame, &at) == 2 && at) {
            add_command(index, frame, line + at);
        } else if ((line[0] == 'A' || line[0] == 'P') && line[1] == ' ' &&
                   sscanf(line + 2, "%u %u %n", &index, &frame, &at) == 2 && at) {
            add_action(index, frame, line[0], line + 2 + at);
        } else if (sscanf(line, "I %u %x %x %x %x %u", &index, &b1, &f1, &b2, &f2, &c2) == 6) {
            if (script_count == room) {
                PadEvent *grown;
                room = room ? room * 2 : 1024;
                grown = realloc(script, room * sizeof(*script));
                if (!grown) break;
                script = grown;
            }
            script[script_count].index = index;
            script[script_count].bits[0] = (uint16_t)b1;
            script[script_count].fixed[0] = (uint16_t)f1;
            script[script_count].bits[1] = (uint16_t)b2;
            script[script_count].fixed[1] = (uint16_t)f2;
            script[script_count].pad2 = (uint8_t)(c2 != 0);
            script_count++;
        } else if (sscanf(line, "E %u %u", &index, &frame) == 2) {
            play_end = index;
            play_end_frame = frame;
            play_has_end = 1;
        }
    }
    fclose(file);
    fprintf(stderr, "memories-pc: replay: %lu pad changes and %lu client commands from %s%s\n",
            (unsigned long)script_count, (unsigned long)command_count, path, play_has_end ? "" : " (no end: it runs on)");
    if (action_count || actions_ignored)
        fprintf(stderr, "memories-pc: replay: %lu host actions (the deck slots, game settings) in the file%s\n",
                (unsigned long)action_count, actions_ignored ? ", and some it does not carry were left out" : "");
}

/* How long the mod lines took to make, for the line that says a recording began (record_from_boot,
 * Recorder_Start). They come from what the mods hold in memory (manager.c, Mods_ReplayHash): no file is read. */
static double mod_facts_ms;

/* Which mods the recording was made with, and how they were set (replays.md, "Mods"): `F mod-set:` the active
 * mods in the order they were put in place, each as <id>=<hash>/<kind>/<version> (kind code, data or look: a
 * look-only mod is listed, not compared on a play from boot); `F data-signatures:` what the mods changed in
 * common (cards, packs, the disc); `F mod-settings:` their load order and options as they are applied;
 * `F mod-signature:` what a start state checks. `F mods:` above stays as it was, for older readers. */
static void write_mod_facts(void)
{
    struct timespec began, ended;
    char *set, *options, *pictures;
    size_t set_need, options_need, pictures_need;
    clock_gettime(CLOCK_MONOTONIC, &began);
    set_need = Mods_ReplaySetLine(NULL, 0) + 1;
    options_need = Mods_ReplaySettingsLine(NULL, 0) + 1;
    pictures_need = Mods_ReplayPicturesLine(NULL, 0) + 1;
    set = malloc(set_need);
    options = malloc(options_need);
    pictures = malloc(pictures_need);
    if (set) {
        Mods_ReplaySetLine(set, set_need);
        fprintf(out, "F mod-set: %s\n", set[0] ? set : "none");
    }
    /* Which of them paint over the game's pictures (a texture pack, named images): the frame hashes of a play
     * without them are not the recording's, and the play has to know it for a mod it does not have. Only when
     * there is one: a recording without a pack is the file it was before the line. */
    if (pictures) {
        Mods_ReplayPicturesLine(pictures, pictures_need);
        if (pictures[0]) fprintf(out, "F mod-pictures: %s\n", pictures);
    }
    fprintf(out, "F data-signatures: cards=%08x packs=%08x disc=%08x\n", Mods_CardSignature(), Mods_PackSignature(),
            Mods_DiscSignature());
    if (options) {
        Mods_ReplaySettingsLine(options, options_need);
        if (options[0]) fprintf(out, "F mod-settings: %s\n", options);
    }
    fprintf(out, "F mod-signature: %08x\n", Mods_Signature());
    if (data_line && data_line[0]) fprintf(out, "F mod-data: %s\n", data_line);
    free(set);
    free(options);
    free(pictures);
    clock_gettime(CLOCK_MONOTONIC, &ended);
    mod_facts_ms = (double)(ended.tv_sec - began.tv_sec) * 1000.0 + (double)(ended.tv_nsec - began.tv_nsec) / 1e6;
}

/* What the run was made with: the facts every crash report starts with
 * (monitor.h) that decide what a replay sees, as "F key: value" lines. */
static void write_facts(void)
{
    static const char *const keys[] = {"build: ", "os: "};
    static char facts[MONITOR_FACTS_SIZE];
    char *line, *next, *settings, *mods;
    size_t i, need = Settings_Line(NULL, 0) + 1, mods_need = Mods_EnabledLine(NULL, 0) + 1;
    int wrote_settings = 0, wrote_mods = 0;
    /* The settings and the mods come from their own sources, in buffers as long as the lines, and not through
     * the facts' block, so that a recording holds every key and every mod (the block holds only 4096 bytes for
     * everything, and cuts the last fact when it is full). If memory runs out, the block's own copy is written. */
    settings = malloc(need);
    mods = malloc(mods_need);
    if (settings) Settings_Line(settings, need);
    if (mods) Mods_EnabledLine(mods, mods_need);
    Monitor_Facts(facts, sizeof(facts));
    for (line = facts; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = '\0';
        if (!strncmp(line, "settings: ", 10)) {
            if (settings) fprintf(out, "F settings: %s\n", settings);
            else fprintf(out, "F %s\n", line);
            wrote_settings = 1;
            continue;
        }
        if (!strncmp(line, "mods: ", 6)) {
            if (mods) fprintf(out, "F mods: %s\n", mods[0] ? mods : "none");
            else fprintf(out, "F %s\n", line);
            wrote_mods = 1;
            continue;
        }
        for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
            if (!strncmp(line, keys[i], strlen(keys[i]))) fprintf(out, "F %s\n", line);
        }
    }
    if (settings && !wrote_settings) fprintf(out, "F settings: %s\n", settings);
    if (mods && !wrote_mods) fprintf(out, "F mods: %s\n", mods[0] ? mods : "none");
    free(settings);
    free(mods);
    write_mod_facts();
}

static void finish(void)
{
    if (!out) return;
    fprintf(out, "E %u %u\n", started ? Platform_VBlankCount() - start_vblank : 0,
            started ? Memories_PresentedFrames() - start_frame : 0);
    fclose(out);
    out = NULL;
}

/* A notice for the player, queued behind the ones not shown yet (notice_queue.h):
 * one that is a failure is never taken by a later one. */
static void notify(const char *title, const char *format, const char *a, const char *b)
{
    char text[700];
    snprintf(text, sizeof(text), format, a ? a : "", b ? b : "");
    fprintf(stderr, "memories-pc: replay: %s: %s\n", title, text);
    if (NoticeQueue_Push(&notices, title, text, strcmp(title, "Replay saved") != 0))
        fprintf(stderr, "memories-pc: replay: too many notices are waiting: the oldest was dropped\n");
}

/* How a pack ended, told to the player: "Replay saved" (unless `quiet`: the
 * caller said something already, as Recorder_HostAction does) or why not.
 * The game's thread only: notify's buffers are not thread-safe, which is why
 * the pack's own thread never calls it (replay_file.h). */
#define PACK_SALVAGED 2       /* `quiet` of a recording the game was closed in (ReplayFile_Salvage) */
#define PACK_SALVAGED_ENDED 3 /* ...of one it was closed in while it was packed: told as saved */

static void report_pack(const char *file, int failed, const char *why, int quiet)
{
    if (failed) {
        notify("Replay not saved", "The recording could not be packed into %s: %s", file, why);
        /* A salvage's pack that failed is not tried at every start: its folder is the sweep's. */
        if (quiet == PACK_SALVAGED || quiet == PACK_SALVAGED_ENDED) ReplayFile_SalvageFailed(file);
    } else if (quiet == PACK_SALVAGED) {
#ifdef __ANDROID__ /* the only system that salvages (recorder_init) */
        /* The file's name: a phone's notice has no room for the path, which the log keeps. File > My replays lists it. */
        const char *slash = strrchr(file, '/');
        fprintf(stderr, "memories-pc: replay: recovered %s\n", file);
        notify("Replay recovered", "The game was closed while it recorded; the replay was saved up to there, as %s.",
               slash ? slash + 1 : file, NULL);
#else
        /* The sentence alone: a phone's notice has no room for the path, which the log keeps. */
        fprintf(stderr, "memories-pc: replay: recovered %s\n", file);
        notify("Replay recovered", "The game was closed while it recorded; the replay was saved up to there.", NULL, NULL);
#endif
    }
    else if (!quiet || quiet == PACK_SALVAGED_ENDED) notify("Replay saved", "%s%s", file, NULL);
    else fprintf(stderr, "memories-pc: replay: saved %s\n", file);
}

/* The packs that ended since the last call, each told once. */
static void packs_ended(void)
{
    char file[1100], why[400];
    int quiet, got;
    while ((got = ReplayFile_PackTake(file, sizeof(file), &quiet, why, sizeof(why))) != 0)
        report_pack(file, got < 0, why, quiet);
}

/* How old a ".partial" or ".parts" must be (by its newest file) to be called a leftover at startup: long
 * enough that no game still recording or packing is taken for dead, a recording that its game has
 * paused for ten minutes included, short enough that a crash's leftovers (about 8 MB each) go at a start
 * an hour later. */
#define LEFTOVER_SECONDS 3600

#define PACK_WAIT_MS 30000 /* about 150 ms on a disk that answers; a stuck one does not hold the exit for ever */

/* The wait's bound: MEMORIES_REPLAY_PACK_WAIT_MS (a test's knob: a pack that is held for longer than it
 * is the one that never ends), else PACK_WAIT_MS. */
static unsigned pack_wait_ms(void)
{
    const char *text = getenv("MEMORIES_REPLAY_PACK_WAIT_MS");
    unsigned long ms = text && *text ? strtoul(text, NULL, 10) : 0;
    return ms ? (unsigned)ms : PACK_WAIT_MS;
}

/* MEMORIES_REPLAY_PACK_HOLD_MS (tests): every pack's thread sleeps this long before it starts reading, so that
 * "a recording to the name of a pack that runs", "a quit while one runs" and "a wait that runs out" do not
 * depend on how fast the zip is made. The time a pack takes is counted from after it. */
static unsigned pack_hold_ms;

static void hold_pack(const char *file)
{
    struct timespec span;
    (void)file;
    span.tv_sec = pack_hold_ms / 1000;
    span.tv_nsec = (long)(pack_hold_ms % 1000) * 1000000L;
    nanosleep(&span, NULL);
}

#ifdef __ANDROID__
/* A recording the game was closed in, ended at its last frame (ReplayFile_Salvage): packed as a stopped one is, and
 * told as recovered when its pack ends (report_pack). One that had its end (closed while it was packed) is told as saved. */
static void salvaged(const char *file, unsigned long long recording_size, int had_end, void *context)
{
    char why[400];
    const int quiet = had_end ? PACK_SALVAGED_ENDED : PACK_SALVAGED;
    (void)context;
    if (!ReplayFile_PackStart(file, recording_size, quiet, why, sizeof(why))) return;
    fprintf(stderr, "memories-pc: replay: %s Packing %s on the game's thread.\n", why, file);
    report_pack(file, ReplayFile_Finish(file, why, sizeof(why)) != 0, why, quiet);
}
#endif

int Recorder_FinishPacking(void)
{
    unsigned wait = pack_wait_ms();
    int done = ReplayFile_PackWait(NULL, wait);
    if (!done) fprintf(stderr, "memories-pc: replay: a replay is still being packed after %u ms; going on without it\n", wait);
    packs_ended();
    return done;
}

static void flush_held(unsigned index, unsigned frame, int write);

/* The E line and, for a player's recording, the start of its .yfmreplay's
 * packing: the game's thread closes the recording, notes how long it is and
 * hands the folder to a thread of its own (replay_file.h), which writes the
 * zip while the game goes on; packs_ended tells how it went. Only when no
 * thread can be had, or `here` (the game is already ending, inside exit():
 * a thread started there gains nothing), is it packed here, as it always was.
 * 0, or -1 with a notice when that failed. */
static int end_recording(int quiet, int here)
{
    char why[400];
    int failed = 0;
    if (out && !here) flush_held(0, 0, 0);   /* what was asked for before the end is done: the player asked */
    finish();
    recording = 0;
    started = 0;
    clear_played();
    if (zip_path[0]) {
        struct stat info;
        unsigned long long size = !stat(out_path, &info) ? (unsigned long long)info.st_size : 0;
        if (here || ReplayFile_PackStart(zip_path, size, quiet, why, sizeof(why))) {
            if (!here) fprintf(stderr, "memories-pc: replay: %s Packing %s on the game's thread.\n", why, zip_path);
            failed = ReplayFile_Finish(zip_path, why, sizeof(why)) != 0;
            report_pack(zip_path, failed, why, quiet);
        }
        zip_path[0] = '\0';
    }
    return failed;
}

static int stop_recording(int quiet);

/* Closing the game: a recording is ended, and the packs under way are waited
 * for (bounded), so that the file is whole when the process is gone. */
static void at_exit_end(void)
{
    if (recording) end_recording(1, 1);
    Recorder_FinishPacking();
}

static int mod_index(const char *id)
{
    int i;
    for (i = 0; i < Mods_Count(); i++)
        if (!strcmp(Mods_Id(i), id)) return i;
    return -1;
}

static void drop_data_line(void)
{
    free(data_line);
    data_line = NULL;
}

/* The mods' own folders into the working folder of a recording that has just begun (replay_file.h): every active code mod's,
 * unless its manifest says "replay_data": false. From boot, what each folder held as the mod's code started (the snapshots
 * data_hook took); from here, what is in it now, unless a file is newer than the mod's last open of one. The words for
 * `F mod-data:` are kept for write_header. */
static void copy_mod_data(const char *file, int from_boot)
{
    struct timespec began, ended;
    ReplayDataMod *mods;
    ReplayDataResult *results;
    ReplayDataRead *reads;
    int count = Mods_Count(), n = 0, i, copied;
    unsigned room = 0, used = 0, which;
    size_t need;
    drop_data_line();
    data_ms = 0;
    clock_gettime(CLOCK_MONOTONIC, &began);
    for (i = 0; i < count; i++) room += Mods_ReplayDataReadCount(i);
    mods = calloc((size_t)count + 1, sizeof(*mods));
    results = calloc((size_t)count + 1, sizeof(*results));
    reads = calloc((size_t)room + 1, sizeof(*reads));
    if (mods && results && reads) {
        for (i = 0; i < count; i++) {
            if (!Mods_Active(i) || !Mods_HasCode(i)) continue;
            mods[n].id = Mods_Id(i);
            mods[n].opt_out = Mods_ReplayDataOptOut(i);
            mods[n].reads = reads + used;
            for (which = 0; which < Mods_ReplayDataReadCount(i); which++) {
                const ModsDataRead *read = Mods_ReplayDataReadAt(i, which);
                reads[used].name = read->name;
                reads[used].modified = read->modified;
                reads[used].size = read->size;
                used++;
                mods[n].read_count++;
            }
            mods[n].read_overflow = Mods_ReplayDataReadOverflow(i);
            n++;
        }
        copied = ReplayFile_AddModData(file, mods, results, n, from_boot);
        need = ReplayFile_ModDataLine(NULL, 0, mods, results, n);
        if (need && (data_line = malloc(need + 1)) != NULL) ReplayFile_ModDataLine(data_line, need + 1, mods, results, n);
        for (i = 0; i < n; i++) {
            if (results[i].status == REPLAY_DATA_COPIED)
                fprintf(stderr, "memories-pc: record: the data of %s is in the replay: %u files, %llu bytes%s\n", mods[i].id,
                        results[i].files, results[i].bytes, results[i].left_out ? " (some of its folder was not plain files: left out)" : "");
            else if (results[i].status)
                fprintf(stderr, "memories-pc: record: the data of %s is not in the replay: %s\n", mods[i].id,
                        results[i].status == REPLAY_DATA_BIG ? "it is over the replay's caps" :
                        results[i].status == REPLAY_DATA_OPTOUT ? "its manifest says \"replay_data\": false" :
                        results[i].status == REPLAY_DATA_CHANGED ? "a file the mod read has been changed since" :
                        "it could not be copied");
        }
        (void)copied;
    }
    free(mods);
    free(results);
    free(reads);
    if (from_boot) ReplayFile_DropModDataSnapshots();
    clock_gettime(CLOCK_MONOTONIC, &ended);
    data_ms = (double)(ended.tv_sec - began.tv_sec) * 1000.0 + (double)(ended.tv_nsec - began.tv_nsec) / 1e6;
    if (from_boot) data_ms += snapshot_ms;
}

/* Mods_ReplayDataHook: a mod's code is about to start. A recording from boot keeps what its folder holds now; a play
 * puts the replay's files there (unpack_mod_data). */
static void unpack_mod_data(const char *id);

static void data_hook(const char *id, int opt_out)
{
    if (data_snapshots) {
        struct timespec began, ended;
        clock_gettime(CLOCK_MONOTONIC, &began);
        ReplayFile_SnapshotModData(id, opt_out);
        clock_gettime(CLOCK_MONOTONIC, &ended);
        snapshot_ms += (double)(ended.tv_sec - began.tv_sec) * 1000.0 + (double)(ended.tv_nsec - began.tv_nsec) / 1e6;
    }
    if (data_count) unpack_mod_data(id);
}

/* The header: what made it, and where it starts. */
static void write_header(const char *state)
{
    fprintf(out, "yfm-recording 1\nbuild %08x\n", (unsigned)Memories_StateBuildId());
    if (state && *state) fprintf(out, "start state %s\n", state);
    else fprintf(out, "start boot\n");
    write_facts();
    drop_data_line();
    fflush(out);
    if (!at_exit) {
        at_exit = 1;
        atexit(at_exit_end);
    }
}

/* A recording's next line, whole, whatever its length (a settings line grows with the settings), in *line, a
 * heap buffer of *capacity bytes. 1 for a line, 0 at the end of the file or for one a header cannot have (a
 * megabyte long), -1 when memory ran out. */
static int header_line(FILE *file, char **line, size_t *capacity)
{
    size_t length = 0;
    for (;;) {
        if (*capacity - length < 4096) {
            char *grown;
            if (*capacity >= (1u << 20)) return 0;
            grown = realloc(*line, *capacity * 2);
            if (!grown) return -1;
            *line = grown;
            *capacity *= 2;
        }
        if (!fgets(*line + length, (int)(*capacity - length), file)) {
            if (!length) return 0;
            break;
        }
        length += strlen(*line + length);
        /* A NUL in the line ends strlen early (the next read then starts over where it stopped, which is
         * progress: fgets always takes at least a character), and a length of 0 is no place to look behind. */
        if (length && (*line)[length - 1] == '\n') break;
    }
    (*line)[strcspn(*line, "\r\n")] = '\0';
    return 1;
}

/* What a recording's header says that a play must know before the game starts: its format, its clock and its
 * game settings. The header is the file's first lines: the F facts, and the clock's, written with the first
 * point, ahead of the first pad change. */
typedef struct {
    int format;
    int real_clock;
    int from_here;     /* "start state": a play from a start state, not from boot */
    unsigned build;    /* the build that made it (0 when the file says none) */
    char *settings;    /* "key=value ..." or NULL */
    char *mods;        /* F mods: the ids the player had on (a file without F mod-set), or NULL */
    char *mod_set;     /* F mod-set: "<id>=<hash>/<kind>/<version> ...", or NULL */
    char *mod_settings; /* F mod-settings: "mod.<id>.<key>=<value> ...", or NULL */
    char *mod_pictures; /* F mod-pictures: the ids of the mods that paint over the game's pictures, or NULL */
    char *mod_data;     /* F mod-data: what the file holds of the mods' own folders, "<id>=<status>[/...] ...", or NULL */
} ReplayHeader;

static void free_header(ReplayHeader *header)
{
    free(header->settings);
    free(header->mods);
    free(header->mod_set);
    free(header->mod_settings);
    free(header->mod_pictures);
    free(header->mod_data);
    memset(header, 0, sizeof(*header));
}

/* A header line's text after `key`, kept; -1 when memory ran out. */
static int keep_text(char **where, const char *text)
{
    free(*where);
    return (*where = strdup(text)) ? 0 : -1;
}

static int read_header(const char *path, ReplayHeader *header)
{
    FILE *file = fopen(path, "r");
    size_t capacity = 8192;
    char *line = malloc(capacity);
    int more = line && file ? 1 : -1, lines = 0;
    memset(header, 0, sizeof(*header));
    header->format = 1;
    while (more > 0 && lines++ < 200 && (more = header_line(file, &line, &capacity)) > 0) {
        int format;
        unsigned build;
        if (sscanf(line, "yfm-recording %d", &format) == 1) {
            header->format = format;
        } else if (sscanf(line, "build %x", &build) == 1) {
            header->build = build;
        } else if (!strncmp(line, "start state", 11)) {
            header->from_here = 1;
        } else if (!strncmp(line, "F settings: ", 12)) {
            if (keep_text(&header->settings, line + 12)) more = -1;
        } else if (!strncmp(line, "F mods: ", 8)) {
            if (keep_text(&header->mods, line + 8)) more = -1;
        } else if (!strncmp(line, "F mod-set: ", 11)) {
            if (keep_text(&header->mod_set, line + 11)) more = -1;
        } else if (!strncmp(line, "F mod-settings: ", 16)) {
            if (keep_text(&header->mod_settings, line + 16)) more = -1;
        } else if (!strncmp(line, "F mod-pictures: ", 16)) {
            if (keep_text(&header->mod_pictures, line + 16)) more = -1;
        } else if (!strncmp(line, "F mod-data: ", 12)) {
            if (keep_text(&header->mod_data, line + 12)) more = -1;
        } else if (!strncmp(line, "F clock: ", 9)) {
            header->real_clock = !strcmp(line + 9, "real");
        } else if (strncmp(line, "build ", 6) && strncmp(line, "start ", 6) && strncmp(line, "F ", 2)) {
            break; /* the pads and the frames: the body */
        }
    }
    if (file) fclose(file);
    free(line);
    return more < 0 ? -1 : 0;
}

/* The replay's own mod-data/ is empty when a play starts: ReplayFile_Open removed the whole of replays/.playing
 * (and #544's sweep of leftovers only takes ".partial" files and ".parts" folders of replays/, never this one),
 * and what is there still, because a file could not be removed, is not used: the mods' data goes under a folder
 * of this start's own. `folder` is the replay's folder; it is left as it is, or made another one. */
static int fresh_mod_data(char *folder, size_t size)
{
    char data[1300];
    struct stat info;
    if (snprintf(data, sizeof(data), "%s/mod-data", folder) >= (int)sizeof(data)) return -1;
    if (!stat(data, &info)) Mods_ImportRemoveTree(data);
    if (!stat(data, &info)) {
        char other[1300];
        if (snprintf(other, sizeof(other), "%s/fresh-%lu", folder, (unsigned long)time(NULL)) >= (int)sizeof(other) ||
            strlen(other) >= size)
            return -1;
        fprintf(stderr, "memories-pc: replay: %s could not be emptied: the mods' data goes under %s\n", data, other);
        snprintf(folder, size, "%s", other);
    }
    return 0;
}

/* The replay's folder for the mods' data, from its recording's path (what ReplayFile_Open unpacked next to): emptied, and made
 * the redirect of the mods' open_data (Paths_SetModDataDir). 0, or -1 when a path does not fit, which refuses the play as a
 * folder that cannot be emptied does: a cut path would be another folder. */
static int set_mod_data_folder(const char *recording)
{
    char folder[1200];
    size_t length = strlen(recording);
    if (length >= sizeof(folder)) return -1;
    memcpy(folder, recording, length + 1);
    while (length && folder[length - 1] != '/' && folder[length - 1] != '\\') length--;
    if (!length) return 0;
    folder[length - 1] = '\0';
    if (fresh_mod_data(folder, sizeof(folder))) return -1;
    return Paths_SetModDataDir(folder);
}

/* A mod of the replay starts: its files are unpacked into the replay's own mod-data/ (paths.h, Paths_ModDataDir, which is
 * where its open_data looks and which is empty: fresh_mod_data), once, and only when the file says it has some. */
static void unpack_mod_data(const char *id)
{
    char root[1300], why[300];
    const char *where = Paths_ModDataDir();
    int i;
    for (i = 0; i < data_count; i++) {
        DataEntry *entry = &data_entries[i];
        if (strcmp(entry->id, id) || !entry->wanted || entry->unpacked) continue;
        entry->unpacked = 1;
        if (!where || snprintf(root, sizeof(root), "%s/mod-data", where) >= (int)sizeof(root)) {
            entry->refused = 1;
            fprintf(stderr, "memories-pc: replay: the data of %s is not unpacked: the replay has no folder for it\n", id);
        } else if (ReplayFile_UnpackModData(play_zip, root, id, &data_bytes_left, &data_files_left, &entry->found, why,
                                            sizeof(why))) {
            entry->refused = 1;
            fprintf(stderr, "memories-pc: replay: the data of %s is not unpacked: %s\n", id, why);
        } else {
            fprintf(stderr, "memories-pc: replay: the data of %s is the replay's: %u files, %llu bytes, in %s/%s\n", id,
                    entry->found.files, entry->found.bytes, root, id);
        }
        return;
    }
}

/* Whether `id` is one of the mods the file names (`F mod-set:` words, else the ids of `F mods:`). */
static int in_mod_set(const ReplayHeader *header, const char *id)
{
    const char *at = header->mod_set ? header->mod_set : header->mods;
    size_t length = strlen(id);
    while (at && *at) {
        size_t word = strcspn(at, " ");
        if (word >= length && !strncmp(at, id, length) && (header->mod_set ? at[length] == '=' : word == length)) return 1;
        at += word;
        while (*at == ' ') at++;
    }
    return 0;
}

/* `F mod-data:` of the file, kept for what a play does about each mod (unpack_mod_data, report_differences). */
static void read_data_entries(const ReplayHeader *header)
{
    char *copy, *word, *next;
    int seen;
    data_count = 0;
    if (!header->mod_data || !(copy = strdup(header->mod_data))) return;
    for (word = copy; word && *word && data_count < DATA_ENTRIES; word = next) {
        DataEntry *entry = &data_entries[data_count];
        next = strchr(word, ' ');
        if (next) *next++ = '\0';
        memset(entry, 0, sizeof(*entry));
        if (ReplayFile_ModDataWord(word, entry->id, sizeof(entry->id), &entry->expected)) continue;
        for (seen = 0; seen < data_count && strcmp(data_entries[seen].id, entry->id); seen++) {}
        if (seen < data_count) continue;   /* a repeated id: the first stands */
        entry->wanted = entry->expected.status == REPLAY_DATA_COPIED && entry->expected.files && in_mod_set(header, entry->id);
        data_count++;
    }
    free(copy);
}

/* The build that made the replay playing, for the differences told at the start (0: it says none). */
static unsigned replay_build;
/* The mods (and the data) of the replay, laid over the player's before the mods are read (mods.h,
 * Mods_ReplayBegin), and the replay's own folder for what its mods store (paths.h, Paths_SetModDataDir). A file
 * from before the mod lines names the mods the player had on (`F mods:`) and no more: no hash, no options. A
 * file with neither (older than the replays' mods) leaves the player's mods as they are. */
static void apply_replay_mods(ReplayHeader *header, const char *recording)
{
    char *word, *next;
    int count = 0, options = 0;
    (void)recording;   /* the mod-data folder was set before the settings were laid over (set_mod_data_folder) */
    if (!header->mod_set && !header->mods) return;
    read_data_entries(header);   /* before the words of the mod set are cut up below */
    if (data_count) Mods_ReplayDataHook(data_hook);
    Mods_ReplayBegin(header->from_here);
    if (header->mod_set) {
        for (word = header->mod_set; word && *word; word = next) {
            char *equals, *slash, *last, *code, version[64];
            char target[32] = "";
            unsigned hash, fingerprint = 0;
            next = strchr(word, ' ');
            if (next) *next++ = '\0';
            equals = strchr(word, '=');
            if (!equals) continue;
            *equals = '\0';
            if (sscanf(equals + 1, "%8x", &hash) != 1) continue;
            slash = strchr(equals + 1, '/');
            last = slash ? strchr(slash + 1, '/') : NULL;
            /* <hash>/<kind>/<version>[/<target>:<code fingerprint>] */
            if (last && (code = strchr(last + 1, '/')) != NULL) {
                char *colon;
                *code++ = '\0';
                if ((colon = strchr(code, ':')) != NULL && (size_t)(colon - code) < sizeof(target)) {
                    *colon = '\0';
                    snprintf(target, sizeof(target), "%s", code);
                    fingerprint = (unsigned)strtoul(colon + 1, NULL, 16);
                }
            }
            ReplayFile_UnescapeWord(version, sizeof(version), last ? last + 1 : "");
            if (!Mods_ReplayAdd(word, hash, 1, slash && !strncmp(slash + 1, "look/", 5), version, target, fingerprint)) count++;
        }
    } else {
        for (word = header->mods; word && *word; word = next) {
            next = strchr(word, ' ');
            if (next) *next++ = '\0';
            if (strcmp(word, "none") && !Mods_ReplayAdd(word, 0, 0, 0, "", NULL, 0)) count++;
        }
    }
    for (word = header->mod_pictures; word && *word; word = next) {
        next = strchr(word, ' ');
        if (next) *next++ = '\0';
        Mods_ReplayPictures(word);
    }
    for (word = header->mod_settings; word && *word; word = next) {
        char *equals;
        next = strchr(word, ' ');
        if (next) *next++ = '\0';
        equals = strchr(word, '=');
        if (!equals) continue;
        *equals = '\0';
        options += Mods_ReplaySetting(word, (int)strtol(equals + 1, NULL, 10));
    }
    fprintf(stderr, "memories-pc: replay: %d mods and %d of their settings follow the recording; the player's own "
                    "mods and settings.txt are left as they are\n", count, options);
}

/* The game's settings of a replay, laid over the player's for this run (settings.h, Settings_Override): every G
 * and P setting of the file's `F settings:` line. A key the line lacks (a file that predates a setting) stays
 * the player's. Its mods go the same way (apply_replay_mods). 0, or -1 with a notice when the file is no one to
 * play: made by a newer format, or on the real-time clock, where each VBlank came at its own moment. */
static int apply_replay_settings(const char *file, const char *recording)
{
    ReplayHeader header;
    char *word, *next;
    int count = 0;
    if (read_header(recording, &header)) {
        free_header(&header);
        notify("Replay not played", "%s could not be read: out of memory.", file, NULL);
        return -1;
    }
    if (header.format > 1) {
        free_header(&header);
        notify("Replay not played", "%s was made by a newer version of the game, which this one cannot play.", file,
               NULL);
        return -1;
    }
    if (header.real_clock) {
        free_header(&header);
        notify("Replay not played",
               "%s was recorded on the real-time clock, where each frame came at its own moment: it cannot be played "
               "back.", file, NULL);
        return -1;
    }
    /* Before anything is laid over the player's: a play whose mod-data folder cannot be had is not played. */
    if (set_mod_data_folder(recording)) {
        free_header(&header);
        notify("Replay not played", "%s could not be played: the path of the folder it is unpacked into is too long.", file, NULL);
        return -1;
    }
    for (word = header.settings; word && *word; word = next) {
        char *equals;
        int id;
        next = strchr(word, ' ');
        if (next) *next++ = '\0';
        equals = strchr(word, '=');
        if (!equals || !equals[1]) continue;
        *equals = '\0';
        id = Settings_IdForKey(word);
        if (id < 0 || !Settings_InReplay((SettingId)id)) continue;
        Settings_Override((SettingId)id, (int)strtol(equals + 1, NULL, 10));
        count++;
    }
    fprintf(stderr, "memories-pc: replay: %d game settings follow the recording; the player's settings.txt is left "
                    "as it is\n", count);
    replay_build = header.build;
    apply_replay_mods(&header, recording);
    free_header(&header);
    return 0;
}

/* What a notice adds once the replay no longer drives the game and the game goes on in this process: its state is
 * the replay's, so what is saved now goes to the replay's own copy of the saves, memory cards and mod data (the
 * progress folder and mod-data redirects stay, paths.h) and never to the player's own, and is lost when the game
 * restarts; and the mods the replay turned on or off stay that way until then (the Mods window says so). */
static const char *after_stop(void)
{
    static char text[300];
    if (!player_play) return "";
    snprintf(text, sizeof(text), " Anything saved now goes to the replay's own copy and is lost when the game restarts.%s",
             Mods_ReplayHeld() && Mods_ReplayChanged() ? " The mods it turned on or off stay that way until then." : "");
    return text;
}

/* The settings a replay laid over the player's go back to the player's when it stops driving the game and the
 * game goes on in this process (a host action ended it, its end came, or its start state did not load): the pads
 * are the player's again, and so is what the menu shows. A process that ends has nothing to put back. */
static void check_end(void);

static void release_settings(void)
{
    int count;
    check_end();
    if (player_play) Mods_ReplayOver();   /* the replay's mods stay until a restart, and the refusals say so */
    if (player_play)
        fprintf(stderr, "memories-pc: replay: saves go to %s and mod data to %s, never the player's own, until the game restarts\n",
                Paths_ProgressDir() ? Paths_ProgressDir() : "(none)", Paths_ModDataDir() ? Paths_ModDataDir() : "(none)");
    if (player_play && Mods_ReplayHeld() && Mods_ReplayChanged())
        fprintf(stderr, "memories-pc: replay: the replay's mods stay on until the game restarts (%d changed from the player's own)\n",
                Mods_ReplayChanged());
    if (player_play && (count = Settings_DropOverrides()) != 0) {
        Platform_ApplyDisplaySettings();
        fprintf(stderr, "memories-pc: replay: the replay is over: the player's own game settings are back (%d)\n", count);
    }
}

/* A game or picture setting that changes while a player's recording runs, any way but the one that is held until
 * the next safe point (hold_setting: the menu, a key, the game's own hook all end in Settings_Set), is not in the
 * file: the recording ends with a notice. That is what is left once a setting is held: the queue full, or a
 * path that does not ask. A play's settings are the replay's: one the file never named and the viewer changes
 * stops the play, the notice saying so (Settings_Set under an override tells no observer). What the recorder or
 * the play changes itself (applying_held) is in the file and is no host action. */
static void setting_changed(SettingId id, int value)
{
    char what[64];
    (void)value;
    /* A language chosen takes effect at the next launch: nothing in this run changes (menu.c, choose_language). */
    if (applying_held || !Settings_InReplay(id) || id == SET_LANGUAGE) return;
    if (!(recording && player_record) && !(playing && player_play)) return;
    snprintf(what, sizeof(what), "A game setting (%s)", Settings_Key(id));
    Recorder_HostAction(what);
}

/* Settings_Hold's answer (settings.h): while a recording runs, a change of a game or picture setting waits for the
 * next safe point (Recorder_Point), where it is written as a `P` line and made, so that the play makes it at the
 * same one. The VBlanks the menu's click falls among are not the game's: a setting read in run_vblank (the Japanese
 * buttons) would otherwise change a VBlank the play cannot name. One entry a setting: asked again before the
 * point, the last value stands. The language takes effect at the next launch and is not held. */
static int hold_setting(SettingId id, int value)
{
    int i;
    if (!recording || !out || playing || applying_held) return 0;
    if (!Settings_InReplay(id) || id == SET_LANGUAGE) return 0;
    for (i = 0; i < held_count; i++) {
        if (held[i].id == id) {
            held[i].value = value;
            return 1;
        }
    }
    if (Settings_Get(id) == value || held_count == HELD_MAX) return 0;
    held[held_count].id = id;
    held[held_count++].value = value;
    return 1;
}

/* F6 and Game > Deck slots (recorder.h): done at the next safe point of a recording, with its `A` line; ignored
 * by a play, whose pads and lines are the file's. */
void Recorder_DeckSlots(void)
{
    static int told;
    if (playing) {
        if (!told) {
            told = 1;
            fprintf(stderr, "memories-pc: replay: the deck slots asked for by the viewer are ignored while a replay plays\n");
        }
        return;
    }
    if (recording && out) deck_asked = 1;
    else DeckMenu_Request();
}

static void write_action(unsigned index, unsigned frame, int kind, SettingId id, int value)
{
    if (!out) return;
    if (kind == ACTION_DECK_SLOTS) fprintf(out, "A %u %u deck-slots\n", index, frame);
    else fprintf(out, "P %u %u %s=%d\n", index, frame, Settings_Key(id), value);
    fflush(out);
}

/* What a line of the file, or a held change, does: the deck slots are asked for (DeckMenu_Request), a setting
 * becomes `value`. A play lays it over the player's (Settings_Override: never the player's own, never saved), a
 * recording makes it the setting's (the save has had it since the click). The picture's aspect moves the window:
 * what the menu does after its click (Platform_ApplyDisplaySettings) waited for this too. */
static void apply_action(int kind, SettingId id, int value, int play)
{
    if (kind == ACTION_DECK_SLOTS) {
        DeckMenu_Request();
        return;
    }
    applying_held = 1;
    if (play) Settings_Override(id, value);
    else Settings_SetNow(id, value);
    applying_held = 0;
    if (id == SET_ASPECT) Platform_ApplyDisplaySettings();
}

/* The recording's turn: what was asked for since the last safe point is written (when `write`) and done. A setting
 * changed and changed back in between is neither. When a recording ends (`write` 0) what it held is made at
 * once: the player asked for it. */
static void flush_held(unsigned index, unsigned frame, int write)
{
    int i, count = held_count, deck = deck_asked;
    SettingId ids[HELD_MAX];
    int values[HELD_MAX];
    held_count = 0;
    deck_asked = 0;
    for (i = 0; i < count; i++) {
        ids[i] = held[i].id;
        values[i] = held[i].value;
    }
    for (i = 0; i < count; i++) {
        int changed = Settings_Get(ids[i]) != values[i];
        if (changed && write) write_action(index, frame, ACTION_SET, ids[i], values[i]);
        else if (changed) fprintf(stderr, "memories-pc: replay: %s=%d, asked for before the recording ended, is made at once\n",
                                  Settings_Key(ids[i]), values[i]);
        if (changed) apply_action(ACTION_SET, ids[i], values[i], 0);
        else Settings_SetNow(ids[i], values[i]); /* nothing to write or tell: the value was asked back, the hold is over */
    }
    if (deck) {
        if (write) write_action(index, frame, ACTION_DECK_SLOTS, 0, 0);
        apply_action(ACTION_DECK_SLOTS, 0, 0, 0);
    }
}

/* A play's turn: the file's lines of this point and of the ones it passed, in order (a play that took another
 * path says so, as the commands do). Written again when the play is recorded too, as the C lines are. */
static void run_actions(unsigned index, unsigned frame)
{
    while (playing && action_at < action_count &&
           (actions[action_at].index < index || (actions[action_at].index == index && actions[action_at].frame <= frame))) {
        const Action *action = &actions[action_at++];
        if (action->index != index || action->frame != frame) {
            fprintf(stderr, "memories-pc: replay: the host action of VBlank %u frame %u comes at VBlank %u frame %u\n",
                    action->index, action->frame, index, frame);
        }
        if (recording && out) write_action(action->index, action->frame, action->kind, action->id, action->value);
        apply_action(action->kind, action->id, action->value, 1);
    }
}

/* MEMORIES_REPLAY_SET_AT=<VBlank>:<key>=<value>[,<VBlank>:<key>=<value>...] (tests, up to four): the setting is set
 * through Settings_Set at the first safe point from that VBlank of the recording or the play, as the menu does
 * between two frames (a recording holds it for its next point, with a P line). A headless run has no menu. */
#define SET_AT_MAX 4
static struct { unsigned index; int id, value, done; } set_at[SET_AT_MAX];
static int set_at_count;
/* MEMORIES_REPLAY_SAVE_AT=<VBlank>[,<VBlank>...] (tests): the settings are saved at the first safe point from each
 * VBlank of the process (not of the recording: it works after a play has stopped too), as a moved window or the
 * menu does. A headless run saves nothing by itself, so "the play never wrote the viewer's settings.txt" would
 * else be true of any code. */
static unsigned save_at[4];
static int save_at_count, save_at_next;

/* MEMORIES_REPLAY_HOLD_AT=<frame>:<key>=<value>|record-stop|host-action[,...] (tests, up to four): from the first
 * presented frame that is that one, Recorder_Frame (libetc.c, ahead of the wait for the VBlank, where the menu is served
 * and the frame hook of MEMORIES_DECKS_AT runs) sets the setting through Settings_Set, stops the recording, or does what
 * a host action does to a replay (Recorder_HostAction: F7's load, a menu row that ends replays, the mods window, which a
 * headless game has no window for), as a click or a key between two safe points would: what a recording holds waits for
 * the VBlanks and for Recorder_Point. */
#define HOLD_AT_MAX 4
static struct { unsigned frame; int id, value, stop, done; } hold_at[HOLD_AT_MAX];
static int hold_at_count;

void Recorder_Frame(unsigned frame)
{
    int i;
    for (i = 0; i < hold_at_count; i++) {
        if (hold_at[i].done || frame < hold_at[i].frame) continue;
        hold_at[i].done = 1;
        if (hold_at[i].stop == 2) {
            fprintf(stderr, "memories-pc: replay: a host action at frame %u (MEMORIES_REPLAY_HOLD_AT)\n", frame);
            Recorder_HostAction("A test's host action (MEMORIES_REPLAY_HOLD_AT)");
        } else if (hold_at[i].stop) {
            fprintf(stderr, "memories-pc: replay: the recording is stopped at frame %u (MEMORIES_REPLAY_HOLD_AT)\n", frame);
            Recorder_Stop();
        } else if (hold_at[i].id >= 0) {
            fprintf(stderr, "memories-pc: replay: %s=%d asked at frame %u, recording index %u (MEMORIES_REPLAY_HOLD_AT)\n",
                    Settings_Key((SettingId)hold_at[i].id), hold_at[i].value, frame,
                    started ? Platform_VBlankCount() - start_vblank : 0u);
            Settings_Set((SettingId)hold_at[i].id, hold_at[i].value);
        }
    }
    /* MEMORIES_REPLAY_REMOTE_AT (replay_remote.h): its presses at frames of the play's own numbering, the next point's. */
    if (player_play && phase == RUNNING && started && frame >= start_frame) ReplayRemote_Frame(frame - start_frame);
}

static void set_at_parse(void)
{
    const char *text = getenv("MEMORIES_REPLAY_SET_AT");
    char key[64];
    while (text && *text && set_at_count < SET_AT_MAX) {
        int length = 0;
        unsigned index;
        int value;
        if (sscanf(text, "%u:%63[^=]=%d%n", &index, key, &value, &length) != 3) break;
        set_at[set_at_count].index = index;
        set_at[set_at_count].id = Settings_IdForKey(key);
        set_at[set_at_count].value = value;
        set_at_count++;
        text += length;
        if (*text == ',') text++;
        else break;
    }

    text = getenv("MEMORIES_REPLAY_HOLD_AT");
    while (text && *text && hold_at_count < HOLD_AT_MAX) {
        int length = 0, value;
        unsigned frame;
        if (sscanf(text, "%u:record-stop%n", &frame, &length) == 1 && length) {
            hold_at[hold_at_count].stop = 1;
        } else if (sscanf(text, "%u:host-action%n", &frame, &length) == 1 && length) {
            hold_at[hold_at_count].stop = 2;
        } else if (sscanf(text, "%u:%63[^=]=%d%n", &frame, key, &value, &length) == 3) {
            hold_at[hold_at_count].id = Settings_IdForKey(key);
            hold_at[hold_at_count].value = value;
        } else {
            break;
        }
        hold_at[hold_at_count++].frame = frame;
        text += length;
        if (*text == ',') text++;
        else break;
    }
    text = getenv("MEMORIES_REPLAY_SAVE_AT");
    while (text && *text && save_at_count < 4) {
        char *end;
        save_at[save_at_count++] = (unsigned)strtoul(text, &end, 10);
        text = *end == ',' ? end + 1 : NULL;
    }
}

/* A .yfmreplay to play (MEMORIES_PLAY, or the one File > Play replay...
 * left for this start): unpacked, its progress made the game's for this
 * run, its start state the one loaded at startup, its game settings laid
 * over the player's. 0 with the recording's path in `recording`, -1 when it
 * cannot be played (with a notice). */
static int open_player_replay(const char *file, char *recording, size_t size)
{
    static char state[1200];
    char why[400], *progress = replay_progress;
    if (ReplayFile_Open(file, recording, size, state, sizeof(state), progress, sizeof(replay_progress), why, sizeof(why))) {
        notify("Replay not played", "%s could not be read: %s", file, why);
        return -1;
    }
    read_script(recording);
    snprintf(play_recording, sizeof(play_recording), "%s", recording);
    snprintf(play_zip, sizeof(play_zip), "%s", file);
    /* Players' replays hold the pads only: a poke or a jump is the control
     * channel's, which a stranger's file has no business running. */
    if (command_count) {
        notify("Replay not played",
               "%s holds control commands (a poke or a jump), which a player's replay never has; it was not played.",
               file, NULL);
        drop_script();
        return -1;
    }
    if (apply_replay_settings(file, recording)) {
        drop_script();
        return -1;
    }
    if (state[0]) setenv("MEMORIES_LOAD_STATE", state, 1);
    else unsetenv("MEMORIES_LOAD_STATE");
    snprintf(play_state, sizeof(play_state), "%s", state);
    player_play = 1;
    fprintf(stderr, "memories-pc: replay: playing %s (the saves it writes go to %s)\n", file, progress);
    return 0;
}

/* A .yfmreplay to record from the game's first frame (Game > Record replay
 * from boot..., which restarted the game for it): the same working folder
 * and header as Recorder_Start's, with no start state, and the progress
 * copied before the game reads any of it. 0, or -1 with a notice. */
static int record_from_boot(const char *file)
{
    char recording_path[sizeof(out_path)], state[sizeof(out_path) + 16], why[300];
    if (strlen(file) >= sizeof(zip_path)) {
        notify("Recording not started", "The path is too long: %s", file, NULL);
        return -1;
    }
    /* `state` names where a start state would go; none is ever written. */
    if (ReplayFile_Begin(file, recording_path, sizeof(recording_path), state, sizeof(state), why, sizeof(why))) {
        ReplayFile_Abandon(file);
        notify("Recording not started", "%s", why, NULL);
        return -1;
    }
    copy_mod_data(file, 1);
    snprintf(out_path, sizeof(out_path), "%s", recording_path);
    if (!(out = fopen(recording_path, "w"))) {
        ReplayFile_Abandon(file);
        drop_data_line();
        notify("Recording not started", "Could not write %s.", recording_path, NULL);
        return -1;
    }
    write_header(NULL);
    snprintf(zip_path, sizeof(zip_path), "%s", file);
    recording = 1;
    player_record = 1;
    fprintf(stderr, "memories-pc: record: recording to %s from boot (the mods hashed in %.3f ms, their data copied in %.3f ms)\n",
            file, mod_facts_ms, data_ms);
    return 0;
}

static int replay_installed(const char *id)
{
    int i;
    for (i = 0; i < Mods_Count(); i++)
        if (!strcmp(Mods_Id(i), id)) return !Mods_Removed(i) && !Mods_Failed(i);   /* gone or not loading: not here */
    return 0;
}

int Recorder_PlayWarning(const char *file, char *text, size_t size)
{
    return ReplayFile_Warning(file, replay_installed, Language_Available, Language_Label, text, size);
}

void Recorder_Prepare(void)
{
    static char unpacked[1200];
    const char *play = getenv("MEMORIES_PLAY");
    if (prepared) return;
    prepared = 1;
    /* Both taken at every start, MEMORIES_PLAY or not, so a request that is
     * not honoured does not come back. One that was there and was refused
     * (too old: the restart took long, or never came; or it could not be
     * removed) is told to the player, who asked for something. Taken here,
     * in the game's own process (main.c calls this after the Windows
     * monitor's process has returned: the monitor never takes one). */
    boot_taken = ReplayFile_TakeNextRecord(boot_file, sizeof(boot_file));
    next_taken = ReplayFile_TakeNext(next_file, sizeof(next_file), &next_seek);
    if (next_taken == 0) {
        /* MEMORIES_PLAY wins. A restart for a jump (or to the start) of the play it names writes that very name, which
         * the restarted game still has in its environment: the jump is this play's. */
        if (play && *play && strcmp(play, next_file)) {
            fprintf(stderr, "memories-pc: replay: MEMORIES_PLAY is set: replays/next.txt is not played\n");
            next_seek = -1;
        } else {
            play = next_file;
        }
        if (next_seek >= 0)
            fprintf(stderr, "memories-pc: replay: replays/next.txt asks for frame %lld of the replay: a jump from boot\n", next_seek);
    } else if (next_taken == REPLAY_MARKER_DROPPED) {
        notify("Replay not played",
               "The request to play a replay (replays/next.txt) was too old to be honoured, or could not be removed. "
               "File > Play replay... asks again.", NULL, NULL);
    }
    if (boot_taken == REPLAY_MARKER_DROPPED) {
        notify("Recording not started",
               "The request to record from boot (replays/next-record.txt) was too old to be honoured, or could not "
               "be removed: the game took too long to restart, or did not restart. Game > Record replay from boot... "
               "asks again.", NULL, NULL);
    }
    /* A recording from boot is coming: the folder of each code mod is kept as its code starts (data_hook), which is the
     * folder the recording's mods read. */
    if (boot_taken == 0 && !(play && *play)) {
        data_snapshots = 1;
        Mods_ReplayDataHook(data_hook);
    }
    if (play && *play && ReplayFile_Is(play)) {
        /* Read now, before the settings are loaded and the mods and the text are built: the replay's game
         * settings go over the player's (settings.h, Settings_Override), the language included. */
        if (!open_player_replay(play, unpacked, sizeof(unpacked))) playing = 1;
    } else if (play && *play) {
        plain_play = strdup(play);
    }
}

/* The first way this game differs from the replay playing (the mods, the build), kept for the notice a start state
 * that does not load gets. */
static char differs_first[300];
static char differs_raw[300];      /* the same without its full stop, for the out-of-step notice */

static char differs_data[208];     /* what is not as recorded in the mods' own folders, for the out-of-step notice */

/* The mods' own data that this play does not have as the recording did: left out of the file (too big, the mod's choice,
 * changed after it read it), or not what was unpacked. Only for the mods that are on here. One line. */
static int data_differences(void)
{
    char list[sizeof(differs_data)];
    size_t used = 0;
    int i, more = 0;
    list[0] = '\0';
    for (i = 0; i < data_count; i++) {
        const DataEntry *entry = &data_entries[i];
        char buffer[80];
        const char *why = NULL;
        int index = mod_index(entry->id);
        if (index < 0 || !Mods_Active(index)) continue;
        switch (entry->expected.status) {
        case REPLAY_DATA_BIG: why = "too big to be in the replay"; break;
        case REPLAY_DATA_OPTOUT: why = "the mod keeps it out of replays"; break;
        case REPLAY_DATA_CHANGED: why = "it was changed after the mod read it"; break;
        case REPLAY_DATA_FAILED: why = "it could not be copied"; break;
        case REPLAY_DATA_COPIED:
            if (entry->wanted && (!entry->unpacked || entry->refused || entry->found.hash != entry->expected.hash ||
                                  entry->found.files != entry->expected.files))
                why = "its files are not the recorded ones";
            else if (entry->expected.left_out) {
                snprintf(buffer, sizeof(buffer), "%u things in its folder were left out", entry->expected.left_out);
                why = buffer;
            }
            break;
        default: break;
        }
        if (why) {
            char item[160];
            size_t length = (size_t)snprintf(item, sizeof(item), "%s%s (%s)", used ? ", " : "", entry->id, why);
            /* Whole items only, with room for ", and 999 more": nothing is cut in the middle of one */
            if (length >= sizeof(item) || used + length + 16 > sizeof(list)) more++;
            else {
                memcpy(list + used, item, length + 1);
                used += length;
            }
        }
    }
    if (more && used + 16 <= sizeof(list)) snprintf(list + used, sizeof(list) - used, ", and %d more", more > 999 ? 999 : more);
    if (!list[0]) return 0;
    snprintf(differs_data, sizeof(differs_data), "%s", list);
    fprintf(stderr, "memories-pc: replay: differs: mod-data: %s\n", differs_data);
    return 1;
}

/* Once the mods are loaded: how this game differs from what the replay was made with, one stderr line each
 * ("replay: differs: ..."), and nothing else is said or refused (notes/replays.md, "Mods"): most differences
 * never show on screen. MEMORIES_REPLAY_STRICT=1 is a gate for scripts: any difference refuses, exit status 3. */
static void report_differences(void)
{
    char lines[2048], *line, *next;
    int count = Mods_ReplayDifferences(lines, sizeof(lines)), shown = 0;
    const char *strict = getenv("MEMORIES_REPLAY_STRICT");
    for (line = count ? lines : NULL; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = '\0';
        fprintf(stderr, "memories-pc: replay: differs: %s\n", line);
        if (!differs_first[0]) snprintf(differs_first, sizeof(differs_first), "%s.", line);
        if (!differs_raw[0]) snprintf(differs_raw, sizeof(differs_raw), "%s", line);
        shown++;
    }
    if (count > shown) fprintf(stderr, "memories-pc: replay: differs: %d more mods\n", count - shown);
    count += data_differences();
    if (replay_build && replay_build != (unsigned)Memories_StateBuildId()) {
        fprintf(stderr, "memories-pc: replay: differs: build: recorded %08x, here %08x\n", replay_build,
                (unsigned)Memories_StateBuildId());
        count++;
    }
    if (count && strict && *strict && strcmp(strict, "0")) {
        fprintf(stderr, "memories-pc: replay: refused: it differs from this game in %d ways (MEMORIES_REPLAY_STRICT)\n",
                count);
        fflush(stderr);
        /* A refusal it chose and said why: for the crash monitor not a crash, and on Windows not abort()'s 3. */
        Monitor_Shared()->exiting = 1;
        Monitor_Shared()->error_shown = 1;
        exit(3);
    }
}

/* The out-of-step check (notes/replays.md, "Out of step"): a player's replay in play compares the hash of VRAM at each
 * safe point with the recording's `H` line of that point, which a second read cursor on recording.txt hands over
 * one at a time (a long recording has millions of them: none is kept). replay.py's rules: only the points that have
 * an `H` line (a thinned file skips), the frame at the recording's last VBlank by its frame alone (the play
 * reaches it a VBlank later), and nothing is compared after the first difference. What the player is told is told
 * once: a notice, a red mark over the picture for the rest of the play (hud.c), a line in the log. */
static struct {
    int valid;
    unsigned index, frame;
    unsigned long long hash;
} expected;
static FILE *check_file;
/* The cursor's line. Static, not malloc'd: on arm64 every block this unit mallocs is in every save state (the arm64
 * heap rule, replay_seek.h), and a seek's load would give the block back to a heap that never had it or had it smaller.
 * No H line is near this long; a longer line (a C line's poke is the longest a file has) is read to its end, cut. */
#define CHECK_LINE_MAX (1u << 17)
static char check_line[CHECK_LINE_MAX];
static int check_wanted;           /* the check began (check_begin opened the cursor): a seek back from the end opens it again */
static int check_on;               /* comparing the hashes of this play (and until its first difference) */
static int check_begun;            /* a point of the play was reached: the check has something to say */
static int check_ran;              /* ...it began, so the end says how it went */
static unsigned check_every = 1;   /* MEMORIES_REPLAY_CHECK_EVERY */
static unsigned check_count, check_skipped;
static int parted;
static unsigned parted_frame;
static double hash_ms;
static unsigned hash_count;

/* D7, what a jump is checked against (notes/replays.md, "Jumping in a replay"). Statics: a load does not roll them back.
 *  - The high-water mark: the highest frame the play has matched. Every frame at or below it was reached once and was as
 *    recorded, so a part there after a jump is the jump's (what the load did not restore: a code mod's state, D5).
 *  - Above it the play is on ground it never matched: an ordinary part, which the notice says came after a jump. */
static int mark_valid;
static unsigned mark_frame;
static int jumped;                  /* a seek moved this play: a load, a run, or the restart this process is */
static int jump_loaded;             /* ...the last one loaded the checkpoint at jump_from (the start state: jump_start) */
static unsigned jump_from;
static int jump_start;
/* Why the jumps of this play cannot be verified (the check is off: MEMORIES_REPLAY_CHECK_EVERY=0, pictures that are not the
 * recording's, unordered or no H lines): said once, at the first jump. */
static char unverified[160];
static int unverified_told;

/* VRAM's hash with what it cost: a recording pays it at every point, so does a play that is checked (the
 * settle of the deferred raster is in it). Made once for a point that is recorded and checked both. */
static unsigned long long timed_hash(void)
{
    struct timespec began, ended;
    unsigned long long hash;
    clock_gettime(CLOCK_MONOTONIC, &began);
    hash = Memories_VramHash();
    clock_gettime(CLOCK_MONOTONIC, &ended);
    hash_ms += (double)(ended.tv_sec - began.tv_sec) * 1000.0 + (double)(ended.tv_nsec - began.tv_nsec) / 1e6;
    hash_count++;
    return hash;
}

/* The recording's next `H` line into `expected`: 0 at the end of the file. */
static unsigned check_lines;       /* lines of recording.txt the cursor has read */

/* The cursor's next line into check_line, its end of line dropped: 1, or 0 at the end of the file. */
static int check_read_line(void)
{
    size_t length;
    if (!check_file || !fgets(check_line, (int)sizeof(check_line), check_file)) return 0;
    length = strlen(check_line);
    if (length && check_line[length - 1] != '\n') {
        int c;
        while ((c = fgetc(check_file)) != EOF && c != '\n') {}
    }
    check_line[strcspn(check_line, "\r\n")] = '\0';
    return 1;
}

static int check_unordered;       /* the file's H lines are not in order: the check stopped */
static unsigned last_index, last_frame;
static int check_have_last;
static int malformed_told;

/* The cursor goes one way, so the file's H lines must come in order, each point after the one before (the game writes
 * them so: every point has its own VBlank). replay.py puts them in a table and does not care; here a line that is not
 * after the one before it (out of order, or the same point twice: a file edited by hand or made by another tool) stops
 * the check with a line in the log and no notice: it cannot say the play parted from such a file. A line that starts
 * `H ` and is no hash is skipped, and told once. */
static int read_expected(void)
{
    unsigned index, frame;
    unsigned long long hash;
    expected.valid = 0;
    while (check_read_line()) {
        check_lines++;
        if (check_line[0] != 'H' || check_line[1] != ' ') continue;
        if (sscanf(check_line + 2, "%u %u %llx", &index, &frame, &hash) != 3) {
            if (!malformed_told) {
                malformed_told = 1;
                fprintf(stderr, "memories-pc: replay: line %u of the recording starts with H and is no frame hash: skipped "
                                "(told once)\n", check_lines);
            }
            continue;
        }
        if (check_have_last && !(index > last_index || (index == last_index && frame > last_frame))) {
            fprintf(stderr, "memories-pc: replay: the recording's H lines are not in order (VBlank %u frame %u, line %u, comes "
                            "after VBlank %u frame %u): the frame hashes are not compared from here\n", index, frame, check_lines,
                    last_index, last_frame);
            check_unordered = 1;
            check_on = 0;
            snprintf(unverified, sizeof(unverified), "the recording's H lines are not in order");
            return 0;
        }
        check_have_last = 1;
        last_index = index;
        last_frame = frame;
        expected.valid = 1;
        expected.index = index;
        expected.frame = frame;
        expected.hash = hash;
        return 1;
    }
    return 0;
}

/* Whether this play is checked, and the cursor opened (Recorder_Init, once the mods are loaded and the differences
 * told). A texture pack or named images that are not the recording's move the hash of every frame they paint over
 * (VRAM is hashed whole, and the game reads what is drawn back into its own RAM: Mods_LookOnly): that difference
 * was told at the start, so the hashes are not compared. The RAM checkpoints that replay.py compares instead are
 * not in a .yfmreplay (a recording's states are not packed), so such a play is not checked at all, and says so. */
static void check_begin(void)
{
    char pictures[300];
    const char *every = getenv("MEMORIES_REPLAY_CHECK_EVERY");
    if (every && *every) {
        char *end;
        unsigned long wanted = strtoul(every, &end, 10);
        if (*end || *every == '-' || *every == '+' || wanted > 1000000ul)
            fprintf(stderr, "memories-pc: replay: MEMORIES_REPLAY_CHECK_EVERY=%.20s is not a number (0 to 1000000): every frame is "
                            "compared\n", every);
        else check_every = (unsigned)wanted;
    }
    if (!check_every) {
        fprintf(stderr, "memories-pc: replay: the frame hashes are not compared (MEMORIES_REPLAY_CHECK_EVERY=0)\n");
        snprintf(unverified, sizeof(unverified), "MEMORIES_REPLAY_CHECK_EVERY=0");
        return;
    }
    if (Mods_ReplayPicturesDiffer(pictures, sizeof(pictures))) {
        fprintf(stderr, "memories-pc: replay: the frame hashes are not compared: this game's texture packs or images are not the "
                        "recording's (%s), which moves the hash of every frame they paint over, as told above; the replay holds "
                        "no RAM checkpoints to compare instead\n", pictures);
        snprintf(unverified, sizeof(unverified), "this game's texture packs or images are not the recording's");
        return;
    }
    /* Binary: a checkpoint keeps this cursor's ftell for a seek to come back to, and the Windows C runtime's ftell on a
     * text stream counts a CR for every LF, which a file written on Linux or Android does not have. header_line drops the
     * CR of a CRLF file itself. */
    check_file = fopen(play_recording, "rb");
    if (!check_file) {
        fprintf(stderr, "memories-pc: replay: the frame hashes are not compared: %s could not be read again\n", play_recording);
        snprintf(unverified, sizeof(unverified), "the recording could not be read again");
        return;
    }
    if (!read_expected() && !check_unordered) snprintf(unverified, sizeof(unverified), "the recording has no H line");
    check_on = check_ran = check_wanted = 1;
    fprintf(stderr, "memories-pc: replay: the frame hashes are compared with the recording's");
    if (check_every > 1) fprintf(stderr, " (every %u-th frame: MEMORIES_REPLAY_CHECK_EVERY)", check_every);
    fprintf(stderr, "\n");
}

/* The player is told, once, that the play parts from the recording: why, when it is known (the build, the mods). */
/* One reason added to the notice's, whole or in a shorter form: what does not fit is never cut in the middle of a word. */
static void add_reason(char *reasons, size_t size, const char *whole, const char *shorter)
{
    size_t used = strlen(reasons);
    const char *join = used ? ", and " : ", ";
    if (used + strlen(join) + strlen(whole) < size) snprintf(reasons + used, size - used, "%s%s", join, whole);
    else if (used + strlen(join) + strlen(shorter) < size) snprintf(reasons + used, size - used, "%s%s", join, shorter);
}

static unsigned char mod_has_state[256];   /* MODS_MAX */
static void note_mod_state(int owner, void *data, size_t size, unsigned version, void *context)
{
    (void)data, (void)size, (void)version, (void)context;
    if (owner >= 0 && owner < (int)sizeof(mod_has_state)) mod_has_state[owner] = 1;
}

/* D5's reason: the ids of the active code mods that registered no state (register_state), which a load gives back nothing
 * of, in `out` ("a, b"; what does not fit is left out with "..."). How many. */
static int stateless_code_mods(char *out, size_t size)
{
    int i, count = 0;
    size_t used = 0;
    out[0] = '\0';
    memset(mod_has_state, 0, sizeof(mod_has_state));
    Mods_VisitState(note_mod_state, NULL);
    for (i = 0; i < Mods_Count(); i++) {
        const char *id = Mods_Id(i);
        if (!Mods_Active(i) || !Mods_HasCode(i) || (i < (int)sizeof(mod_has_state) && mod_has_state[i]) || !id) continue;
        if (used + strlen(id) + 7 < size) used += (size_t)snprintf(out + used, size - used, "%s%s", count ? ", " : "", id);
        else if (used + 5 < size && !strstr(out, "...")) used += (size_t)snprintf(out + used, size - used, ", ...");
        count++;
    }
    return count;
}

/* A part after a jump, in the log: at or below the mark the jump caused it, and the log names the checkpoint loaded. */
static void part_after_jump(unsigned frame)
{
    char mods[200], from[64];
    if (!jumped) return;
    if (jump_start) snprintf(from, sizeof(from), "the start state");
    else if (jump_loaded) snprintf(from, sizeof(from), "the checkpoint at frame %u", jump_from);
    else snprintf(from, sizeof(from), "no checkpoint (a run, or the restart)");
    if (mark_valid && frame <= mark_frame) {
        fprintf(stderr, "memories-pc: replay: seek: the play parted at frame %u, at or below the highest frame it had matched (%u): "
                        "the jump caused it (it loaded %s)", frame, mark_frame, from);
        if (stateless_code_mods(mods, sizeof(mods))) fprintf(stderr, "; code mods with no state a load gives back: %s", mods);
        fprintf(stderr, "\n");
    } else {
        fprintf(stderr, "memories-pc: replay: seek: the play parted at frame %u, past the highest frame it had matched (%s%u), "
                        "after a jump (it loaded %s)\n", frame, mark_valid ? "" : "none: ", mark_valid ? mark_frame : 0u, from);
    }
}

static void tell_parted(unsigned frame)
{
    /* The notice is at most 700 bytes (notice_queue.h): its two sentences take 115 of them. */
    char text[700], reasons[576], whole[400];
    static int told;
    /* Once per process: a seek back before the part clears it and checks again (Recorder_Seek), and a play that parts
     * there again is the same play, already told. The log says each part. */
    part_after_jump(frame);
    if (told) return;
    told = 1;
    if (jumped && mark_valid && frame <= mark_frame) {
        /* D5: a part the jump caused. The reason is the code mods a load cannot restore, when there are some. */
        char mods[200];
        if (stateless_code_mods(mods, sizeof(mods)))
            snprintf(text, sizeof(text), "From frame %u the game no longer matches the recording, after a jump: a mod (%s) keeps "
                     "something a jump cannot restore. Play the replay again from its start to see it exactly.", frame, mods);
        else
            snprintf(text, sizeof(text), "From frame %u the game no longer matches the recording, after a jump, which did not "
                     "resume it exactly. Play the replay again from its start to see it exactly.", frame);
        notify("Replay out of step", "%s", text, NULL);
        return;
    }
    reasons[0] = '\0';
    if (jumped) add_reason(reasons, sizeof(reasons), "after a jump", "after a jump");
    if (replay_build && replay_build != (unsigned)Memories_StateBuildId())
        add_reason(reasons, sizeof(reasons), "made with another version of the game", "made with another version of the game");
    if (differs_raw[0]) {
        snprintf(whole, sizeof(whole), "this game's mods are not the recording's (%s)", differs_raw);
        add_reason(reasons, sizeof(reasons), whole, "this game's mods are not the recording's (see the log)");
    }
    if (differs_data[0]) {
        snprintf(whole, sizeof(whole), "the data of its mods is not all in the replay (%s)", differs_data);
        add_reason(reasons, sizeof(reasons), whole, "the data of its mods is not all in the replay (see the log)");
    }
    snprintf(text, sizeof(text), "From frame %u the game no longer matches the recording%s. It keeps playing, but may not "
             "show what was recorded.", frame, reasons);
    notify("Replay out of step", "%s", text, NULL);
}

static void check_point(unsigned index, unsigned frame, unsigned long long *hash, int *hashed)
{
    int here, last;
    unsigned long long got;
    check_begun = 1;
    if (!check_on || !expected.valid) return;
    here = expected.index == index && expected.frame == frame;
    last = play_has_end && expected.index == play_end && expected.frame == frame;
    if (!here && !last) {
        /* A point the file has no line for (thinned) comes before it. One it has and the play went past never came:
         * replay.py's "the run ended or took another path". */
        if (expected.index < index || (expected.index == index && expected.frame < frame)) {
            /* No hash to give for "got": the play has no point with that frame (it took another path, or ended). */
            fprintf(stderr, "memories-pc: replay: out of step at VBlank %u frame %u: recorded %016llx, got nothing: the play "
                            "has no such frame (it took another path)\n", expected.index, expected.frame, expected.hash);
            parted = 1;
            parted_frame = expected.frame;
            check_on = 0;
            tell_parted(expected.frame);
        }
        return;
    }
    if (check_every > 1 && expected.frame % check_every) {
        check_skipped++;
        read_expected();
        return;
    }
    if (!*hashed) {
        *hash = timed_hash();
        *hashed = 1;
    }
    got = *hash;
    check_count++;
    if (got != expected.hash) {
        fprintf(stderr, "memories-pc: replay: out of step at VBlank %u frame %u: recorded %016llx, got %016llx\n", index, frame,
                expected.hash, got);
        parted = 1;
        parted_frame = frame;
        check_on = 0;
        tell_parted(frame);
        return;
    }
    if (!mark_valid || frame > mark_frame) {
        mark_valid = 1;
        mark_frame = frame;
    }
    read_expected();
}

/* The play is over (its end, a host action, a start state that did not load): how the check went, once. */
static void check_end(void)
{
    if (!check_ran) return;
    check_ran = 0;
    check_on = 0;
    if (check_file) fclose(check_file);
    check_file = NULL;
    if (!check_begun) {
        fprintf(stderr, "memories-pc: replay: the frame hashes were not compared: no frame of the replay was played\n");
        return;
    }
    if (parted) fprintf(stderr, "memories-pc: replay: %u frames checked: first difference at frame %u\n", check_count, parted_frame);
    else if (check_unordered)
        fprintf(stderr, "memories-pc: replay: %u frames checked: stopped, the recording's H lines are not in order\n", check_count);
    else if (!check_count)
        fprintf(stderr, "memories-pc: replay: 0 frames checked: no frame had a hash to compare (the recording has no H line "
                        "for a point played, or MEMORIES_REPLAY_CHECK_EVERY left them all out)\n");
    else fprintf(stderr, "memories-pc: replay: %u frames checked: all as recorded\n", check_count);
    fprintf(stderr, "memories-pc: replay: the check cost %.3f ms a frame on average (%u hashes made%s)\n",
            hash_count ? hash_ms / hash_count : 0.0, hash_count, check_skipped ? "; the others skipped" : "");
    if (check_skipped) fprintf(stderr, "memories-pc: replay: %u frames with a hash were skipped (MEMORIES_REPLAY_CHECK_EVERY=%u)\n",
                               check_skipped, check_every);
}

/* hud.c's mark and the control channel's `info` (recorder.h): where the play stands against the recording. */
int Recorder_ReplayState(unsigned *frame)
{
    if (!playing) return 0;
    if (parted) {
        if (frame) *frame = parted_frame;
        return 2;
    }
    return 1;
}

/* A player's play takes a checkpoint every MEMORIES_REPLAY_CHECKPOINT_EVERY VBlanks (replay_seek.h; off unless
 * set: a seek, which will use them, is not in yet): the game's whole state kept in memory, with what this file's
 * statics were then, so that a later load of one can put the play back where it was (notes/replays.md, "Jumping in
 * a replay"). Nothing here changes what the play does: the serializer holds the SPU and tells the mods' SAVE
 * event, which is why a play with checkpoints and no seek must still end "all as recorded". */
static MemoriesStateImage checkpoint_state;   /* each is serialized here, then cut into pages: the buffer is the state's, a static of this unit */
static int checkpoints_from_state;            /* the play began at a start state: no logos to wait out */
static int checkpoint_mode_seen;              /* from boot: the game left the logos and the movie (the mode byte is not 0) */
static int checkpoints_cannot;                /* the state could not be saved CHECKPOINT_TRIES times in a row: none this play */
static int checkpoint_failures;               /* saves that failed in a row */
#define CHECKPOINT_TRIES 3
static int checkpoints_exit_hooked;
static int settings_told;
static int start_tried;                       /* a play from here: its start state was read into the store (checkpoint_start) */
/* The play's files (D4, replay_folders.h): its progress and its mods' data, listed at each checkpoint and put back by a seek
 * that loads one. Listings are replay_folders.c's blocks, pointed at from statics only (the arm64 heap rule). */
static ReplayFolders *start_files;            /* a play from here: its folders as the play began, before the game wrote any */
static ReplayFolders *seek_files_before;      /* the folders as a seek found them: put back when its load is refused */

/* The play's own folders, never the viewer's: the progress Recorder_Init made the game's (replays/.playing/progress) and the
 * mods' data under the replay's folder (Paths_ModDataDir/mod-data). NULL for one the play has not. */
static void play_roots(const char *roots[REPLAY_FOLDERS_ROOTS])
{
    static char data[1300];
    const char *where = Paths_ModDataDir();
    roots[0] = player_play && replay_progress[0] ? replay_progress : NULL;
    roots[1] = player_play && where && snprintf(data, sizeof(data), "%s/mod-data", where) < (int)sizeof(data) ? data : NULL;
}

/* The play's folders now: a new listing, or the newest checkpoint's when nothing changed. `us` gets what it took. */
static ReplayFolders *list_play_files(unsigned *us)
{
    const char *roots[REPLAY_FOLDERS_ROOTS];
    const ReplayCheckpoint *newest = ReplaySeek_Count() ? ReplaySeek_At(ReplaySeek_Count() - 1) : NULL;
    play_roots(roots);
    return ReplayFolders_Take(roots, newest ? newest->files : NULL, us);
}

static unsigned elapsed_us(const struct timespec *from, const struct timespec *to)
{
    const long long us = (long long)(to->tv_sec - from->tv_sec) * 1000000ll + (to->tv_nsec - from->tv_nsec) / 1000;
    return us < 0 ? 0u : us > 0xFFFFFFFFll ? 0xFFFFFFFFu : (unsigned)us;
}

/* What a seek would put back, as it is now (replay_seek.h, ReplayCursors). */
static void fill_cursors(ReplayCursors *cursors)
{
    int id, i;
    memset(cursors, 0, sizeof(*cursors));
    cursors->script_at = script_at;
    cursors->played[0] = played[0];
    cursors->played[1] = played[1];
    cursors->played_fixed[0] = played_fixed[0];
    cursors->played_fixed[1] = played_fixed[1];
    cursors->action_at = action_at;
    for (id = 0; id < SET_COUNT; id++) {
        if (!Settings_Overridden((SettingId)id)) continue;
        if (cursors->setting_count == REPLAY_SEEK_SETTINGS) {
            if (!settings_told) fprintf(stderr, "memories-pc: replay: more than %d settings are laid over the player's: the checkpoints keep the first\n", REPLAY_SEEK_SETTINGS);
            settings_told = 1;
            break;
        }
        cursors->settings[cursors->setting_count].id = id;
        cursors->settings[cursors->setting_count++].value = Settings_Get((SettingId)id);
    }
    for (i = 0; i < set_at_count; i++) cursors->set_done |= (unsigned)(set_at[i].done != 0) << i;
    for (i = 0; i < hold_at_count; i++) cursors->hold_done |= (unsigned)(hold_at[i].done != 0) << i;
    cursors->save_at_next = (unsigned)save_at_next;
    cursors->point_index = point_index;
    cursors->point_frame = point_frame;
    cursors->check_offset = check_file ? ftell(check_file) : -1l;
    cursors->check_lines = check_lines;
    cursors->expected_valid = expected.valid;
    cursors->expected_index = expected.index;
    cursors->expected_frame = expected.frame;
    cursors->expected_hash = expected.hash;
    cursors->check_on = check_on;
    cursors->check_begun = check_begun;
    cursors->have_last = check_have_last;
    cursors->last_index = last_index;
    cursors->last_frame = last_frame;
    cursors->unordered = check_unordered;
    cursors->malformed_told = malformed_told;
    cursors->check_count = check_count;
    cursors->check_skipped = check_skipped;
    cursors->parted = parted;
    cursors->parted_frame = parted_frame;
    cursors->memcard_announced = LibMcrd_Announced();
}

/* The end of a point of a player's play (Recorder_Point): a checkpoint when one is due and the game is where one
 * can be taken. What is left for the next point (the point's turn is not counted until a checkpoint is kept or
 * left out for want of memory):
 *  - this VSync was called from native code (-2: a state means nothing there);
 *  - an STR movie streams (LibDs_MovieStreaming: its frames are in the libds chunk, but a state taken during the
 *    opening movie did not resume pixel for pixel);
 *  - the deck slot list is up (a screen of the host's, whose state is only partly in a state), or asked for and not
 *    open yet (an A line's request: a state does not keep it, so a load of one taken then would never open it);
 *  - a play from boot is still in the logos and the movie (the mode byte is 0), which no resume was tried in. A
 *    play that began at a start state has none of that to wait out.
 * A play that has parted keeps taking them: a checkpoint is this play's state, matching the file or not. */
static void take_checkpoint(unsigned index, unsigned frame)
{
    ReplayCheckpointInfo info;
    ReplayCursors cursors;
    ReplayFolders *files;
    struct timespec began, serialized;
    size_t unique_before;
    unsigned files_us = 0;
    int result, error;
    if (checkpoints_cannot || !ReplaySeek_Due(index) || LibDs_MovieStreaming() || DeckMenu_HoldsPads() || DeckMenu_Pending()) return;
    if (!checkpoints_from_state && !checkpoint_mode_seen) {
        if (!gMain_bActiveModeState) return;
        checkpoint_mode_seen = 1;
    }
    clock_gettime(CLOCK_MONOTONIC, &began);
    errno = 0;
    result = Memories_StateSaveToMemory(&checkpoint_state);
    error = errno;
    if (result == -2) return;
    clock_gettime(CLOCK_MONOTONIC, &serialized);
    memset(&info, 0, sizeof(info));
    info.index = index;
    info.frame = frame;
    info.presented = Memories_PresentedFrames();
    info.mode = gMain_bActiveModeState;
    info.time_us = elapsed_us(&began, &serialized);
    if (result) {
        /* Left out, and the next is due `every` VBlanks on. A save that keeps failing (a build whose state cannot be
         * saved, such as macOS arm64 without the translated backend, or memory that does not come back) turns them off
         * for the play after a few, said once, rather than a line at every interval. errno says why, when the backend
         * set it: only a hint, since a failed sink can leave an older one. */
        char why[160];
        snprintf(why, sizeof(why), "the state could not be serialized (%s)", error ? strerror(error) : "no reason given");
        ReplaySeek_LeftOut(&info, why);
        if (++checkpoint_failures >= CHECKPOINT_TRIES) {
            checkpoints_cannot = 1;
            fprintf(stderr, "memories-pc: replay: no more checkpoints this play: the state could not be saved %d times in a row\n",
                    CHECKPOINT_TRIES);
        }
        return;
    }
    checkpoint_failures = 0;
    fill_cursors(&cursors);
    unique_before = ReplaySeek_UniqueBytes();
    files = list_play_files(&files_us);
    info.time_us += files_us;
    if (ReplaySeek_Add(checkpoint_state.data, checkpoint_state.size, &info, &cursors, files)) return;
    LOG(LOG_STATE, "replay checkpoint %llu: VBlank %u frame %u mode %02x, %llu bytes unique in all (%+lld), %u us on the game's thread "
        "(the play's files: %u, %llu bytes, listed in %u us)", (unsigned long long)ReplaySeek_Count(), index, frame, info.mode,
        (unsigned long long)ReplaySeek_UniqueBytes(), (long long)ReplaySeek_UniqueBytes() - (long long)unique_before,
        ReplaySeek_At(ReplaySeek_Count() - 1)->info.time_us, ReplayFolders_Files(files),
        (unsigned long long)ReplayFolders_Size(files), files_us);
}

/* The play stops: what the checkpoints came to is said once, and `release` frees them with the buffer they were
 * serialized in. The end keeps them (a seek back from there plays again); a host action that ended the play, a restart
 * of the game and its exit free them. A play that starts again starts a new store. */
static void checkpoints_stop(int release)
{
    ReplaySeek_Report();
    if (!release) return;
    ReplaySeek_Free();
    ReplayFolders_Release(start_files);
    ReplayFolders_Release(seek_files_before);
    start_files = seek_files_before = NULL;
    Memories_StateImageFree(&checkpoint_state);
    checkpoint_mode_seen = checkpoints_cannot = checkpoint_failures = start_tried = 0;
}

/* A play from here: its start state is the first checkpoint, read into the store at the play's first point (once: a
 * seek that loads it comes back through here). What the recorder is then (no pad given, no line run, the check's
 * cursor on the first H line) is its record, since the state resumes before that point. Traced as the others are. */
static void checkpoint_start(void)
{
    ReplayCheckpointInfo info;
    ReplayCursors cursors;
    ReplayFolders *files;
    size_t unique_before;
    if (start_tried || !checkpoints_from_state || !play_state[0] || !ReplaySeek_Every()) return;
    start_tried = 1;
    memset(&info, 0, sizeof(info));
    info.presented = Memories_PresentedFrames();
    info.mode = gMain_bActiveModeState;
    fill_cursors(&cursors);
    unique_before = ReplaySeek_UniqueBytes();
    /* Its files are the folders as the play began (Recorder_Init), before the game could write any. */
    files = start_files;
    start_files = NULL;
    if (ReplaySeek_AddStart(play_state, &info, &cursors, files)) return;
    LOG(LOG_STATE, "replay checkpoint %llu: VBlank %u frame %u mode %02x, %llu bytes unique in all (%+lld), %u us on the game's "
        "thread (the start state; the play's files: %u, %llu bytes)", (unsigned long long)ReplaySeek_Count(), 0u, 0u, info.mode,
        (unsigned long long)ReplaySeek_UniqueBytes(), (long long)ReplaySeek_UniqueBytes() - (long long)unique_before,
        ReplaySeek_At(ReplaySeek_Count() - 1)->info.time_us, ReplayFolders_Files(files), (unsigned long long)ReplayFolders_Size(files));
}

/* The seek (recorder.h, Recorder_Seek; notes/replays.md, "Jumping in a replay"). Everything it keeps is in statics: the
 * load does not return (the game resumes in the checkpoint's VSync caller, and what the recorder must be then is set
 * before it), and on arm64 a block this unit mallocs is in every state. */
static struct {
    int active;                     /* running to the target */
    int landed;                     /* landed (1) or cut short (-1), not yet said to the channel (Recorder_SeekLanded) */
    char cut_by[160];               /* what cut it short: a host action ended the play while it ran (seek_cut) */
    unsigned target, from_frame;    /* where it goes, and the frame of the point it was asked at */
    int rate;                       /* the clock rate it was asked at: it lands at it, paused when 0 */
    int loaded;                     /* it loaded seek_from */
    unsigned assemble_us;           /* what putting the checkpoint's pages together took */
    struct timespec began;
    unsigned landed_frame, landed_index;
    int restarted;                  /* this process was restarted for it (a target before the first checkpoint, D6) */
    unsigned files_failed;          /* the play's files a load could not put back (D4): said in the landing's reply */
    int remote;                     /* the replay remote asked it (replay_remote.h): a press during it may move its target */
} seek;
static int seek_by_remote;          /* Recorder_SeekByRemote: the next Recorder_Seek is the remote's */
static unsigned restart_target;     /* a jump before the first checkpoint of a play from boot: the frame the restart is for */
/* A restart for a jump that failed (Recorder_SeekRestart): its client, told `ok restart` already, connects again and finds
 * this game; its `seek` to the same frame is refused with this, not restarted (and failed) again. */
static char restart_failed[200];
static unsigned restart_failed_target;
static int before_restart_ran;      /* Recorder_BeforeRestart freed the checkpoints and closed the check */
static ReplayCheckpoint seek_from;  /* the checkpoint loaded, copied: the store's list moves once the game runs on (Add) */
static ReplayCursors seek_undo;     /* the recorder as it was when asked, for a load that is refused */

static void put_files_said(const char *what, const ReplayFoldersPut *put)
{
    fprintf(stderr, "memories-pc: replay: seek: the play's files are put back %s: %u written, %u removed", what, put->written,
            put->removed);
    if (put->failed)
        fprintf(stderr, ", %u could not be (%s): the jump goes on, and the play may part where the game reads one", put->failed,
                put->first_failure);
    fprintf(stderr, " (%.2f ms)\n", put->us / 1000.0);
}

/* D4: the play's files as the checkpoint `seek_from` had them, put back before its load (which does not return, and the game
 * runs between its resume and the next point), with what libmcrd keeps of the cards then. What they are now is listed first,
 * for a load that is refused (seek_files_undo). A file that cannot be put back is left as it is: the jump goes on, and the log
 * and the landing's reply say how many. */
static void seek_put_files(void)
{
    const char *roots[REPLAY_FOLDERS_ROOTS];
    ReplayFoldersPut put;
    char what[64];
    seek.files_failed = 0;
    ReplayFolders_Release(seek_files_before);
    seek_files_before = NULL;
    if (!seek_from.files) {
        fprintf(stderr, "memories-pc: replay: seek: the checkpoint at frame %u has no listing of the play's files (it could not be "
                        "made): they are left as they are\n", seek_from.info.frame);
        return;
    }
    play_roots(roots);
    seek_files_before = list_play_files(NULL);
    if (!seek_files_before) {
        /* No listing of them now (out of memory): a refused load could not put them back, so they are not touched. */
        seek.files_failed = ReplayFolders_Files(seek_from.files);
        if (!seek.files_failed) seek.files_failed = 1;   /* what is there now and was not then is left too: never "none" */
        fprintf(stderr, "memories-pc: replay: seek: the play's files could not be listed before the jump: they are left as "
                        "they are, not as the checkpoint at frame %u had them\n", seek_from.info.frame);
        return;
    }
    ReplayFolders_Restore(seek_from.files, roots, &put);
    LibMcrd_ProgressChanged(seek_from.cursors.memcard_announced);
    seek.files_failed = put.failed;
    snprintf(what, sizeof(what), "as the checkpoint at frame %u had them", seek_from.info.frame);
    put_files_said(what, &put);
}

/* A load that was refused: the files as the seek found them, and the cards' acknowledgment. */
static void seek_files_undo(void)
{
    const char *roots[REPLAY_FOLDERS_ROOTS];
    ReplayFoldersPut put;
    if (!seek_files_before) return;
    play_roots(roots);
    ReplayFolders_Restore(seek_files_before, roots, &put);
    LibMcrd_ProgressChanged(seek_undo.memcard_announced);
    put_files_said("as they were before the jump, whose load was refused", &put);
    ReplayFolders_Release(seek_files_before);
    seek_files_before = NULL;
    seek.files_failed = 0;
}

/* The settings the replay lays over the viewer's, as a record has them: the ones it does not hold go back to the
 * viewer's (all are dropped and the record's laid again), the others take its values, through Settings_Override, which
 * tells the observers (the sound's volumes, the picture's scale); the aspect moves the window as apply_action has it.
 * The recorder's own observer stays out of it (applying_held). After the end, where release_settings dropped them, this
 * lays them again. */
static void restore_settings(const ReplayCursors *cursors)
{
    unsigned char has[SET_COUNT];
    int value[SET_COUNT], id, differs = 0, aspect = Settings_Get(SET_ASPECT);
    unsigned i;
    memset(has, 0, sizeof(has));
    memset(value, 0, sizeof(value));
    for (i = 0; i < cursors->setting_count && i < REPLAY_SEEK_SETTINGS; i++) {
        id = cursors->settings[i].id;
        if (id < 0 || id >= SET_COUNT) continue;
        has[id] = 1;
        value[id] = cursors->settings[i].value;
    }
    for (id = 0; id < SET_COUNT; id++) differs |= Settings_Overridden((SettingId)id) && !has[id];
    applying_held = 1;
    if (differs) Settings_DropOverrides();
    for (id = 0; id < SET_COUNT; id++) {
        if (has[id]) Settings_Override((SettingId)id, value[id]);
    }
    applying_held = 0;
    if (Settings_Get(SET_ASPECT) != aspect) Platform_ApplyDisplaySettings();
}

/* fill_cursors' inverse: the recorder's statics as `cursors` has them. The check's cursor is opened again when the end
 * closed it, and put where the record says (an exact byte offset: the file is read in binary). */
static void restore_cursors(const ReplayCursors *cursors)
{
    int i;
    script_at = cursors->script_at;
    played[0] = cursors->played[0];
    played[1] = cursors->played[1];
    played_fixed[0] = cursors->played_fixed[0];
    played_fixed[1] = cursors->played_fixed[1];
    action_at = cursors->action_at;
    restore_settings(cursors);
    for (i = 0; i < set_at_count; i++) set_at[i].done = (int)(cursors->set_done >> i & 1u);
    for (i = 0; i < hold_at_count; i++) hold_at[i].done = (int)(cursors->hold_done >> i & 1u);
    save_at_next = (int)cursors->save_at_next;
    point_index = cursors->point_index;
    point_frame = cursors->point_frame;
    if (cursors->check_offset < 0) {
        if (check_file) fclose(check_file);
        check_file = NULL;
    } else {
        if (!check_file && check_wanted) check_file = fopen(play_recording, "rb");
        if (check_file && fseek(check_file, cursors->check_offset, SEEK_SET)) {
            fprintf(stderr, "memories-pc: replay: seek: the recording could not be read from byte %ld: the frame hashes are not "
                            "compared from here\n", cursors->check_offset);
            fclose(check_file);
            check_file = NULL;
        }
    }
    check_ran = check_file != NULL;
    check_lines = cursors->check_lines;
    expected.valid = cursors->expected_valid;
    expected.index = cursors->expected_index;
    expected.frame = cursors->expected_frame;
    expected.hash = cursors->expected_hash;
    check_on = cursors->check_on && check_file;
    check_begun = cursors->check_begun;
    check_have_last = cursors->have_last;
    last_index = cursors->last_index;
    last_frame = cursors->last_frame;
    check_unordered = cursors->unordered;
    malformed_told = cursors->malformed_told;
    check_count = cursors->check_count;
    check_skipped = cursors->check_skipped;
    parted = cursors->parted;
    parted_frame = cursors->parted_frame;
}

static double ms_since(const struct timespec *from)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - from->tv_sec) * 1000.0 + (double)(now.tv_nsec - from->tv_nsec) / 1e6;
}

/* The run to the target (D6): uncapped, the device given no frames (it fades out what it has), checkpoints taken and
 * the H check on as in any play. */
static void seek_run(void)
{
    seek.active = 1;
    Platform_SetFastForward(1);
    Platform_SetClockRate(-1);
}

/* At the target, or the end: the viewer's rate back (paused if it was), the device fed again (it primes and fades
 * in), the pacer's grid from now (Platform_SetFastForward). A load restarted a replacement song already (both state
 * backends' apply: AudioReplace_StateLoaded); a run from here kept the one that
 * played on with the game. */
static void seek_land(unsigned index, unsigned frame)
{
    const int paused = seek.rate == 0;
    seek.active = 0;
    seek.landed = 1;
    seek.landed_frame = frame;
    seek.landed_index = index;
    Platform_SetClockRate(seek.rate);
    Platform_SetFastForward(0);
    ReplayFolders_Release(seek_files_before);   /* the load is in: the files as they were before it are not wanted */
    seek_files_before = NULL;
    if (seek.restarted) {
        fprintf(stderr, "memories-pc: replay: seek: landed at frame %u VBlank %u in %.1f ms: the play restarted from boot for it, "
                        "then ran %u frames%s%s\n", frame, index, ms_since(&seek.began), frame,
                paused ? "; paused, as it was" : "", playing ? "" : "; the replay is at its end");
    } else if (seek.loaded) {
        unsigned checks_us = 0, apply_us = 0;
        Memories_StateLastTimes(NULL, &checks_us, &apply_us);
        fprintf(stderr, "memories-pc: replay: seek: landed at frame %u VBlank %u in %.1f ms: loaded the checkpoint at frame %u%s "
                        "(assembled in %.2f ms, its checks %.2f ms, applied in %.2f ms), then ran %u frames%s%s\n", frame, index,
                ms_since(&seek.began), seek_from.info.frame, seek_from.info.start ? " (the start state)" : "",
                seek.assemble_us / 1000.0, checks_us / 1000.0, apply_us / 1000.0, frame - seek_from.info.frame,
                paused ? "; paused, as it was" : "", playing ? "" : "; the replay is at its end");
    } else {
        fprintf(stderr, "memories-pc: replay: seek: landed at frame %u VBlank %u in %.1f ms: ran %u frames from frame %u, no load%s%s\n",
                frame, index, ms_since(&seek.began), frame - seek.from_frame, seek.from_frame,
                paused ? "; paused, as it was" : "", playing ? "" : "; the replay is at its end");
    }
}

/* A host action ended the play while a seek ran to its target (F7's load, a menu row that ends replays, the mods
 * window): Recorder_Point returns before its landing test from now on, so the seek ends here, where the play
 * stopped: the viewer's rate back, the device fed again, and the channel told it was cut short. */
static void seek_cut(const char *what)
{
    seek.active = 0;
    seek.landed = -1;
    seek.landed_frame = point_frame;
    seek.landed_index = point_index;
    snprintf(seek.cut_by, sizeof(seek.cut_by), "%s", what);
    Platform_SetClockRate(seek.rate);
    Platform_SetFastForward(0);
    ReplayFolders_Release(seek_files_before);
    seek_files_before = NULL;
    fprintf(stderr, "memories-pc: replay: seek to frame %u cut short at frame %u VBlank %u: %s ended the replay\n", seek.target,
            point_frame, point_index, what);
}

/* Load checkpoint `slot`: the recorder's statics are set to its record first (the load does not return), with the play
 * on again when it had ended. Returns only when the load was refused: the statics as they were, -1 with why. */
static int seek_load(size_t slot, char *why, size_t why_size)
{
    const ReplayCheckpoint *checkpoint = ReplaySeek_At(slot);
    const uint8_t *data = NULL;
    MemoriesStateImage image;
    const int was_playing = playing, was_ended = play_ended, was_phase = (int)phase;
    const int was_jumped = jumped, was_loaded = jump_loaded, was_start = jump_start;
    const unsigned was_start_frame = start_frame, was_from = jump_from;
    int result;
    /* Asked before anything is touched: the load below would refuse here, after the play's files had been put back. */
    if (!Memories_StateAtBoundary()) {
        snprintf(why, why_size, "not at a state point (this VSync was called from native code); step and try again");
        fprintf(stderr, "memories-pc: replay: seek: the checkpoint was not loaded: %s\n", why);
        return -3;
    }
    seek_from = *checkpoint;
    memset(&image, 0, sizeof(image));
    if (ReplaySeek_Image(slot, &data, &image.size, &seek.assemble_us)) {
        snprintf(why, why_size, "the checkpoint at frame %u could not be put together: out of memory", seek_from.info.frame);
        return -1;
    }
    image.data = (uint8_t *)data;
    image.capacity = image.size;
    /* The I lines' cursor, found again (D3): the first pad change after the checkpoint's VBlank. The record holds the
     * cursor the play had; the two are the same, and a difference is said (and the record's kept). The start state
     * resumes before the play's first point, where nothing was given yet. */
    if (seek_from.info.start) {
        seek_from.cursors.script_at = 0;
        memset(seek_from.cursors.played, 0, sizeof(seek_from.cursors.played));
        memset(seek_from.cursors.played_fixed, 0, sizeof(seek_from.cursors.played_fixed));
    } else {
        const size_t at = ReplaySeek_FirstAfter(script, script_count, sizeof(*script), seek_from.info.index);
        if (at != seek_from.cursors.script_at) {
            fprintf(stderr, "memories-pc: replay: seek: the I lines' cursor of the checkpoint at VBlank %u is %lu, a search finds %lu: "
                            "the checkpoint's is kept\n", seek_from.info.index, (unsigned long)seek_from.cursors.script_at,
                    (unsigned long)at);
        } else if (at) {
            seek_from.cursors.played[0] = script[at - 1].bits[0];
            seek_from.cursors.played[1] = script[at - 1].bits[1];
            seek_from.cursors.played_fixed[0] = script[at - 1].fixed[0];
            seek_from.cursors.played_fixed[1] = script[at - 1].fixed[1];
        }
    }
    fill_cursors(&seek_undo);
    fprintf(stderr, "memories-pc: replay: seek to frame %u from frame %u: loads the checkpoint at frame %u VBlank %u%s\n", seek.target,
            seek.from_frame, seek_from.info.frame, seek_from.info.index, seek_from.info.start ? " (the start state)" : "");
    seek_put_files();
    seek.loaded = 1;
    jumped = jump_loaded = 1;
    jump_from = seek_from.info.frame;
    jump_start = seek_from.info.start;
    seek_run();
    playing = 1;
    if (play_ended) Mods_ReplayPlaysAgain();
    play_ended = 0;
    restore_cursors(&seek_from.cursors);
    if (seek_from.info.start) {
        /* As the play's start: no pad until its first point, which begins the counts again (begin) where they began. */
        phase = WAITING;
        clear_played();
    } else {
        /* The presented count is the process's: the next point's frame is the checkpoint's numbering. */
        start_frame = Memories_PresentedFrames() - seek_from.info.frame;
    }
    result = Memories_StateLoadFromMemory(&image, why, why_size);   /* returns only when refused */
    seek.active = seek.loaded = 0;
    Platform_SetClockRate(seek.rate);
    Platform_SetFastForward(0);
    seek_files_undo();
    restore_cursors(&seek_undo);
    playing = was_playing;
    play_ended = was_ended;
    phase = was_phase ? RUNNING : WAITING;
    start_frame = was_start_frame;
    jumped = was_jumped;
    jump_loaded = was_loaded;
    jump_start = was_start;
    jump_from = was_from;
    if (!playing) {
        /* The end had laid the settings off and closed the check: so they stay. */
        if (Settings_DropOverrides()) Platform_ApplyDisplaySettings();
        Mods_ReplayOver();
    }
    if (result == -2) snprintf(why, why_size, "not at a state point (this VSync was called from native code); step and try again");
    fprintf(stderr, "memories-pc: replay: seek: the checkpoint was not loaded: %s\n", why);
    return result == -2 ? -3 : -1;
}

static void checkpoints_at_exit(void) { checkpoints_stop(1); }

/* The first jump's reason, said once (D7). */
static void tell_unverified(void)
{
    if (!unverified[0] || unverified_told) return;
    unverified_told = 1;
    fprintf(stderr, "memories-pc: replay: seek: the jumps are not verified (%s)\n", unverified);
}

/* This process is the restart of a jump before the first checkpoint of a play from boot (D6, next.txt's `seek` line): the
 * play runs uncapped from its first frame to the target and lands there as any jump does. A client that followed the
 * restart (notes/agent-control.md, `seek`) asks the same `seek F` again and is answered where it lands. */
#ifndef __ANDROID__ /* no jumps there yet (Recorder_Init) */
static void seek_after_restart(unsigned target)
{
    /* As Recorder_Seek has it, so the client's `seek F` once more is this jump's (a next.txt written by hand may say more). */
    if (play_has_end && target > play_end_frame) target = play_end_frame;
    if (target == UINT_MAX) target = UINT_MAX - 1u;
    memset(&seek, 0, sizeof(seek));
    clock_gettime(CLOCK_MONOTONIC, &seek.began);
    seek.target = target;
    seek.from_frame = 0;
    seek.rate = Platform_ClockRate();
    seek.restarted = 1;
    jumped = 1;
    fprintf(stderr, "memories-pc: replay: seek to frame %u: the play restarted from boot for it (before its first checkpoint), "
                    "runs on\n", target);
    tell_unverified();
    seek_run();
}
#endif

void Recorder_Init(void)
{
    const char *record = getenv("MEMORIES_RECORD");
    const char *state, *every = getenv("MEMORIES_RECORD_STATES");
    const char *hold = getenv("MEMORIES_REPLAY_PACK_HOLD_MS");
    int boot_asked;
    Recorder_Prepare(); /* for a start that did not (main.c does it, before the window) */
    boot_asked = !boot_taken;
    Settings_Observe(setting_changed);
    Settings_Hold(hold_setting);
    set_at_parse();
    {
        const char *pause = getenv("MEMORIES_REPLAY_END_PAUSE");
        end_pauses = pause && *pause && strcmp(pause, "0");
    }
    if (hold && *hold && (pack_hold_ms = (unsigned)strtoul(hold, NULL, 10)) != 0) ReplayFile_SetPackHook(hold_pack);
#ifdef __ANDROID__
    /* A recording the app was killed in (in the background, most likely), ended at its last frame and packed, before the
     * sweep below would take its folder for a leftover. Only here: the app runs one game process (SDLActivity is
     * singleInstance; Restart and OpenWith run no game), so a recording with no E line is no other game's under way, as it
     * may be on a desktop, where two games can share the folder. */
    ReplayFile_Salvage(boot_asked ? boot_file : NULL, salvaged, NULL);
    {
        /* The copies taken in to be played (replay_list.h): the newest few stay, and the one this start plays. */
        const char *play = getenv("MEMORIES_PLAY");
        ReplayList_SweepReceived(next_taken == 0 ? next_file : NULL, play && *play ? play : NULL);
    }
#endif
    /* What an earlier game left in replays/ (a pack cut off by a kill or a crash): not the file this start
     * records to from its first frame, which has its own folder made below, and not what is fresh (a
     * game that shares the folder). The marker was taken by Recorder_Prepare: its name is still here. */
    ReplayFile_RemoveLeftovers(boot_asked ? boot_file : NULL, LEFTOVER_SECONDS);
    /* Not in Recorder_Prepare: the start still migrates the player's older saves (Paths_MigrateLegacySaves, in
     * Platform_Open), which are the player's, not the replay's. */
    if (player_play) Paths_SetProgressDir(replay_progress);
    if (plain_play) {
        playing = 1;
        read_script(plain_play);
    }
    state = getenv("MEMORIES_LOAD_STATE");
    /* The text is built by now (main.c): a replay in a language this game has no text for plays in English (US)
     * (language.c says so in the log only), and parts from its recording where the text shows. Told once, and
     * played on. A replay from a start state is refused by the state's own language check instead. */
    if (player_play && !(state && *state) && Settings_Get(SET_LANGUAGE) != Language_Current()) {
        notify("Replay language not installed",
               "This replay was recorded in %s, which is not installed here: it may not play as it was recorded.",
               Language_Label(Settings_Get(SET_LANGUAGE)), NULL);
    }
    if (player_play) {
        report_differences();
        check_begin();
        ReplaySeek_Configure(getenv("MEMORIES_REPLAY_CHECKPOINT_EVERY"), getenv("MEMORIES_REPLAY_CHECKPOINT_MB"));
        checkpoints_from_state = state && *state;
        if (ReplaySeek_Every() && !checkpoints_exit_hooked) {
            checkpoints_exit_hooked = 1;
            atexit(checkpoints_at_exit);
        }
        /* D4: a play from here keeps its folders as it begins, before the game can write any, for its start state's
         * checkpoint (checkpoint_start). The mods' data is unpacked by now (each as its mod's code started). */
        if (ReplaySeek_Every() && checkpoints_from_state && !start_files) start_files = list_play_files(NULL);
    }
    if (record && *record && mods_off_in_place) {
        fprintf(stderr, "memories-pc: record: not recording %s: a mod went off in place as the game started\n", record);
    } else if (record && *record) {
        snprintf(out_path, sizeof(out_path), "%s", record);
        out = fopen(record, "w");
        if (!out) {
            fprintf(stderr, "memories-pc: record: cannot write %s\n", record);
        } else {
            recording = 1;
            drop_data_line();   /* a plain recording copies nothing: its mods' data is the machine's */
            write_header(state);
        }
    }
    if (boot_asked) {
        if ((record && *record) || playing || (state && *state)) {
            notify("Recording not started",
                   "The marker replays/next-record.txt asked for a recording from boot, but this start was already "
                   "to record or play something else (MEMORIES_RECORD, MEMORIES_PLAY, MEMORIES_LOAD_STATE or "
                   "the marker replays/next.txt).", NULL, NULL);
        } else {
            record_from_boot(boot_file);
        }
    }
    if (data_snapshots) {
        data_snapshots = 0;
        ReplayFile_DropModDataSnapshots();
    }
    states_every = every ? (unsigned)strtoul(every, NULL, 10) : 0;
    if (!recording && !playing) {
        if (next_seek >= 0) fprintf(stderr, "memories-pc: replay: the jump replays/next.txt asked for is not taken: nothing plays\n");
        next_seek = -1;
        return;
    }
    /* Only the virtual clock replays, with the sound mixed as it steps. */
    Platform_SetVirtualClock(1);
    Platform_SetSteppedAudio(1);
    /* From boot the indices are the VBlank count; from a state they start
     * once the state is in (Recorder_Point). */
    if (state && *state) phase = WAITING;
    else begin();
    if (next_seek >= 0) {
#ifdef __ANDROID__
        /* Nothing there writes the line (Recorder_SeekRestart refuses); one written by hand is not taken either. */
        fprintf(stderr, "memories-pc: replay: the jump replays/next.txt asked for is not taken: jumping in a replay is not "
                        "on Android yet; the replay plays from its start\n");
#else
        if (player_play && playing && !recording && !(state && *state)) seek_after_restart((unsigned)next_seek);
        else fprintf(stderr, "memories-pc: replay: the jump replays/next.txt asked for is not taken: it is for a player's replay "
                             "from boot, played and not recorded\n");
#endif
        next_seek = -1;
    }
}

void Recorder_Pads(uint16_t bits[2], uint16_t fixed[2], int *pad2_connected)
{
    unsigned index;
    if (player_play && !playing) {
        /* After the end (or a stop) the pads are the viewer's again, but not the buttons the replay remote took while they
         * stay held: a Start that unpaused the end, a Cross that stepped it, an arrow that jumped (replay_remote.h). */
        const uint16_t taken = ReplayRemote_GameMask();
        bits[0] = (uint16_t)(bits[0] & ~taken);
        fixed[0] = (uint16_t)(fixed[0] & ~taken);
    }
    if (!recording && !playing) return;
    if (phase != RUNNING) {
        /* Until the start state is in: the same nothing, recording or playing. */
        bits[0] = bits[1] = fixed[0] = fixed[1] = 0, *pad2_connected = 0;
        clear_played();
        return;
    }
    index = Platform_VBlankCount() - start_vblank;
    if (playing) {
        while (script_at < script_count && script[script_at].index <= index) script_at++;
        if (script_at) {
            const PadEvent *event = &script[script_at - 1];
            bits[0] = event->bits[0];
            bits[1] = event->bits[1];
            fixed[0] = event->fixed[0];
            fixed[1] = event->fixed[1];
            *pad2_connected = event->pad2;
        } else {
            bits[0] = bits[1] = fixed[0] = fixed[1] = 0;
            *pad2_connected = 0;
        }
    }
    /* A mod's host->pad reads these, recording or playing, so both see the
     * same bits (Recorder_HostPad). */
    played[0] = bits[0];
    played[1] = bits[1];
    played_fixed[0] = fixed[0];
    played_fixed[1] = fixed[1];
    if (recording) {
        PadEvent event;
        event.index = index;
        event.bits[0] = bits[0];
        event.bits[1] = bits[1];
        event.fixed[0] = fixed[0];
        event.fixed[1] = fixed[1];
        event.pad2 = (uint8_t)(*pad2_connected != 0);
        if (pending_count < PENDING_MAX) pending[pending_count++] = event;
        else dropped++;
    }
}

void Recorder_Command(const char *line)
{
    if (player_record || player_play) {
        Recorder_HostAction("A control client's command");
        return;
    }
    if (!recording || !out || phase != RUNNING) return;
    fprintf(out, "C %u %u %s\n", point_index, point_frame, line);
    fflush(out);
}
uint16_t Recorder_HostPad(int port, uint16_t live)
{
    return playing || (recording && phase == RUNNING) ? played[port & 1] : live;
}

int Recorder_DeckScreenPad(uint16_t *bits, uint16_t *fixed)
{
    if (!playing && !recording) return 0;
    /* Until the start state is in the game gets nothing (Recorder_Pads), so the screen gets nothing: and it
     * still does not read the keys. */
    if (phase != RUNNING) {
        *bits = *fixed = 0;
        return 1;
    }
    *bits = played[0];
    *fixed = played_fixed[0];
    return 1;
}

void Recorder_Point(unsigned frame)
{
    unsigned index, i;
    unsigned long long hash = 0;
    int hashed = 0;
    packs_ended();
    if (save_at_next < save_at_count && Platform_VBlankCount() >= save_at[save_at_next]) {
        save_at_next++;
        Settings_Save();
        fprintf(stderr, "memories-pc: replay: the settings were saved at VBlank %u (MEMORIES_REPLAY_SAVE_AT)\n", Platform_VBlankCount());
    }
    if (start_asked) {
        /* Game > Record replay, taken at this state point. Does not return
         * when it starts (the start state is loaded). */
        char file[600], why[300];
        start_asked = 0;
        if (ReplayFile_NewName(file, sizeof(file))) {
            notify("Recording not started", "No name could be made for the replay in %s.", Paths_UserDir(), NULL);
        } else if (Recorder_Start(file, why, sizeof(why))) {
            notify("Recording not started", "%s", why, NULL);
        }
    }
    if (!recording && !playing) return;
    if (phase == WAITING) {
        if (!Memories_StateStartupDone()) return;
        if (player_play && Memories_StateStartupFailed()) {
            /* Played on a game booting from scratch, the pads would mean nothing. */
            char more[700];
            playing = 0;
            snprintf(stopped_by, sizeof(stopped_by), "its start state did not load");
            release_settings();
            checkpoints_stop(1);
            snprintf(more, sizeof(more), "%s%s%s", differs_first[0] ? " This game differs from the recording: " : "", differs_first,
                     after_stop());
            notify("Replay not played",
                   "Its start state could not be loaded (made by another version of the game, or damaged): "
                   "the reason is in the log.%s", more, NULL);
            return;
        }
        begin();
        if (player_play && playing) checkpoint_start();
    }
    index = Platform_VBlankCount() - start_vblank;
    frame -= start_frame;
    for (i = 0; i < (unsigned)set_at_count; i++) {
        if (set_at[i].id >= 0 && !set_at[i].done && index >= set_at[i].index) {
            set_at[i].done = 1;
            Settings_Set((SettingId)set_at[i].id, set_at[i].value);
        }
    }
    if (recording && out) {
        /* The VBlank's buffer, taken whole: with MEMORIES_CLOCK=interrupt
         * the timer may append to it at any moment. */
        static PadEvent taken[PENDING_MAX];
        unsigned count;
        sigset_t set, previous;
        sigemptyset(&set);
        sigaddset(&set, SIGALRM);
        sigprocmask(SIG_BLOCK, &set, &previous);
        count = pending_count;
        memcpy(taken, pending, count * sizeof(*taken));
        pending_count = 0;
        sigprocmask(SIG_SETMASK, &previous, NULL);
        if (!clock_written) {
            /* Only the virtual clock replays: a run on the real-time clock
             * met each VBlank at its own moment (notes/agent-control.md). */
            clock_written = 1;
            fprintf(out, "F clock: %s\n", Platform_VirtualClock() ? "virtual" : "real");
            if (!Platform_VirtualClock()) {
                fprintf(stderr, "memories-pc: record: the real-time clock runs: this recording will not play back "
                                "(MEMORIES_DETERMINISTIC=1 makes one that does)\n");
            }
        }
        for (i = 0; i < count; i++) {
            const PadEvent *event = &taken[i];
            if (have_last && !memcmp(event->bits, last_written.bits, sizeof(event->bits)) &&
                !memcmp(event->fixed, last_written.fixed, sizeof(event->fixed)) && event->pad2 == last_written.pad2) {
                continue;
            }
            fprintf(out, "I %u %04x %04x %04x %04x %u\n", event->index, event->bits[0], event->fixed[0],
                    event->bits[1], event->fixed[1], event->pad2);
            last_written = *event;
            have_last = 1;
        }
        if (dropped) {
            fprintf(stderr, "memories-pc: record: %u VBlanks of input were dropped (too many between two frames)\n",
                    dropped);
            dropped = 0;
        }
        hash = timed_hash();
        hashed = 1;
        fprintf(out, "H %u %u %016llx\n", index, frame, hash);
        /* A .yfmreplay carries no checkpoint (its parts folder goes when it is packed). */
        if (states_every && !zip_path[0] && index - last_state >= states_every) {
            char path[700];
            snprintf(path, sizeof(path), "%s.%u.state", out_path, index);
            if (!Memories_StateSaveHere(path)) {
                fprintf(out, "S %u %u %s\n", index, frame, path);
                last_state = index;
            }
        }
        fflush(out);
    }
    /* The hash is compared before anything of this point is done, as it was recorded: the lines that follow take
     * effect after it. A player's play only; before the end test, whose last point is checked too. */
    if (playing && check_on) check_point(index, frame, &hash, &hashed);
    point_index = index;
    point_frame = frame;
    /* What was asked for since the last point (F6, a game setting) is written and done here, as a play does from
     * the file at the same place: after the hash, before the client's commands. */
    if (recording && out && !playing) flush_held(index, frame, 1);
    run_actions(index, frame);
    /* The client's commands taken at this point, or at one passed (a play
     * that took another path, which the check reports by its frames). */
    while (playing && command_at < command_count &&
           (commands[command_at].index < index ||
            (commands[command_at].index == index && commands[command_at].frame <= frame))) {
        Command *command = &commands[command_at++];
        if (command->index != index || command->frame != frame) {
            fprintf(stderr, "memories-pc: replay: the command of VBlank %u frame %u comes at VBlank %u frame %u\n",
                    command->index, command->frame, index, frame);
        }
        if (recording && out) {
            fprintf(out, "C %u %u %s\n", command->index, command->frame, command->line);
            fflush(out);
        }
        if (Control_Apply(command->line)) {
            fprintf(stderr, "memories-pc: replay: the game refused the command of VBlank %u: %.80s\n",
                    command->index, command->line);
        }
    }
    /* The end: its VBlank and its frame (a game closed between two VBlanks
     * presents twice in the last one). A player's replay in a window pauses
     * there, and offers the way back; any other play ends the game, as does
     * one with a control client (MEMORIES_CONTROL): a script that plays a
     * replay waits for the game to end, and a pause (which answers a client's
     * info and quit, control.c) is no end. A restart drops MEMORIES_CONTROL (Platform_RestartGame),
     * so File > Play replay... keeps its pause, unless a scripted check
     * puts the variable back through MEMORIES_RESTART_ENV: then it expects
     * a client and the play ends the game. The rule keys on the variable and
     * not on an attached client: the variable is there from the game's
     * start, and the game waits for the client at start
     * (MEMORIES_CONTROL_WAIT), so a client that is late, or has left, does
     * not turn the end into a pause that a script then waits on forever. */
    if (playing && play_has_end && (index > play_end || (index == play_end && frame >= play_end_frame))) {
        const char *control = getenv("MEMORIES_CONTROL");
        fprintf(stderr, "memories-pc: replay: the recording ends at VBlank %u; done\n", play_end);
        playing = 0;
        play_ended = 1;
        release_settings();
        checkpoints_stop(0);   /* kept: a seek back from the end plays again (freed at a host action, a restart, the exit) */
        if (player_play && (end_pauses || (!getenv("MEMORIES_HEADLESS") && !(control && *control)))) {
            Platform_SetClockRate(0);
            if (seek.active) seek.rate = 0;   /* a seek that ran into the end lands paused there */
            notify("Replay finished", "The replay is over. File > Stop replay goes back to the title.%s", after_stop(), NULL);
        } else {
            Platform_RequestQuit();
        }
    }
    /* After the end test, whose last point is no place for one; the state resumes in this VSync's caller, past
     * everything above, so a resumed point never runs its lines twice. */
    if (playing && player_play) take_checkpoint(index, frame);
    /* A seek lands at the first point at or after its target (or at the end), after all of the point's work: the client
     * is answered at Control_Point, right after, where the frame is the one the H line names. */
    if (seek.active && (frame >= seek.target || !playing)) seek_land(index, frame);
}

int Recorder_Seek(unsigned target, char *why, size_t why_size)
{
    size_t slot = 0;
    int source;
    const int by_remote = seek_by_remote;   /* this seek's only: taken whatever the answer */
    seek_by_remote = 0;
#ifdef __ANDROID__
    /* Replays record and play there, but do not jump yet: no checkpoint is taken by default and the remote and the strip
     * are off, and a jump is refused here even when MEMORIES_REPLAY_CHECKPOINT_EVERY turns the checkpoints on (to measure
     * them), before anything runs or loads. */
    (void)slot, (void)source, (void)by_remote;
    snprintf(why, why_size, "Jumping in a replay is not on Android yet.");
    return -1;
#endif
    if (!player_play) {
        snprintf(why, why_size, "no player's replay is playing (MEMORIES_PLAY of a .yfmreplay): there is nothing to jump in");
        return -1;
    }
    if (recording) {
        snprintf(why, why_size, "a replay that is also recorded cannot jump: the recording would have a hole (MEMORIES_RECORD, "
                                "replay.py --update)");
        return -1;
    }
    /* A restart for a jump that failed: the seek after it (the client that followed it, connected again to this game, asks
     * the same frame) is told why, once; any other seek just drops it. */
    if (restart_failed[0]) {
        const unsigned asked = play_has_end && target > play_end_frame ? play_end_frame : target;
        const int same = asked == restart_failed_target;
        if (same) snprintf(why, why_size, "the restart for the jump to frame %u failed: %s", asked, restart_failed);
        restart_failed[0] = '\0';
        if (same) {
            fprintf(stderr, "memories-pc: replay: seek to frame %u refused: %s\n", asked, why);
            return -1;
        }
    }
    if (stopped_by[0]) {
        snprintf(why, why_size, "this replay was stopped (%s): play it again to jump in it", stopped_by);
        return -1;
    }
    if (!ReplaySeek_Every()) {
        snprintf(why, why_size, "the checkpoints are off (MEMORIES_REPLAY_CHECKPOINT_EVERY=0): a jump needs them");
        return -1;
    }
    if ((!playing && !play_ended) || phase != RUNNING || !started) {
        snprintf(why, why_size, "the replay has not begun yet (its start state is not in): step and try again");
        return -3;
    }
    if (play_has_end && target > play_end_frame) target = play_end_frame;
    if (target == UINT_MAX) target = UINT_MAX - 1u;   /* a file with no end line: `target + 1` below must not wrap to 0 */
    /* The restart for a jump (seek_after_restart): the client that followed it asks the same target again, and is answered
     * where it lands; when it has landed already (no client held the game), there. */
    if (seek.restarted && target == seek.target &&
        (seek.active || (seek.landed > 0 && playing && point_frame == seek.landed_frame))) {   /* not when it ran on since */
        fprintf(stderr, "memories-pc: replay: seek to frame %u: the jump the restart began%s\n", target,
                seek.active ? ", running" : ", landed");
        return seek.active ? 1 : 0;
    }
    if (seek.active) {
        snprintf(why, why_size, "a jump is already running");
        return -1;
    }
    /* At the end the game is the viewer's and may have run on past the last point: nothing is "here", every target loads. */
    source = ReplaySeek_Source(target, playing ? point_frame : target + 1, point_index, &slot);
    if (source == REPLAY_SEEK_NONE) {
        const ReplayCheckpoint *first = ReplaySeek_At(0);
        if (!checkpoints_from_state) {
            /* D6: before the first checkpoint of a play from boot, the play restarts and runs there from its first frame
             * (Recorder_SeekRestart, once the caller has said so). */
            restart_target = target;
            fprintf(stderr, "memories-pc: replay: seek to frame %u from frame %u: before the first checkpoint (%s): the play "
                            "restarts from boot\n", target, point_frame, first ? "kept" : "none kept yet");
            tell_unverified();
            return 2;
        }
        if (first) {
            snprintf(why, why_size, "frame %u is before the first checkpoint (frame %u): the earliest frame a jump reaches is %u",
                     target, first->info.frame, first->info.frame + 1);
        } else {
            snprintf(why, why_size, "the start state is not kept as a checkpoint (it could not be read): a jump back cannot reach "
                                    "before the first one");
        }
        fprintf(stderr, "memories-pc: replay: seek to frame %u refused: %s\n", target, why);
        return -1;
    }
    tell_unverified();
    memset(&seek, 0, sizeof(seek));
    clock_gettime(CLOCK_MONOTONIC, &seek.began);
    seek.target = target;
    seek.from_frame = point_frame;
    seek.rate = Platform_ClockRate();
    seek.remote = by_remote;
    if (source == REPLAY_SEEK_HERE && target <= point_frame) {
        seek.landed = 1;
        seek.landed_frame = point_frame;
        seek.landed_index = point_index;
        fprintf(stderr, "memories-pc: replay: seek to frame %u: the play is there (frame %u)\n", target, point_frame);
        return 0;
    }
    if (source == REPLAY_SEEK_LOAD) return seek_load(slot, why, why_size);   /* does not return when it loads */
    fprintf(stderr, "memories-pc: replay: seek to frame %u from frame %u: runs on, no load\n", target, point_frame);
    jumped = 1;   /* a load before it is still the one a part below the mark came from: jump_loaded and its frame stay */
    seek_run();
    return 1;
}

unsigned Recorder_SeekRestartFrame(void) { return restart_target; }

#ifndef __ANDROID__
static int restart_failure(long long frame, const char *why)
{
    if (frame >= 0) {
        snprintf(restart_failed, sizeof(restart_failed), "%s", why);
        restart_failed_target = (unsigned)frame;
    }
    return -1;
}
#endif

int Recorder_SeekRestart(long long frame, unsigned control_port, char *why, size_t why_size)
{
#ifdef __ANDROID__
    (void)frame;
    (void)control_port;
    snprintf(why, why_size, "Jumping in a replay is not on Android yet.");
    return -1;
#else
    restart_failed[0] = '\0';
    before_restart_ran = 0;
    if (!player_play || !play_zip[0]) {
        snprintf(why, why_size, "no player's replay is playing: there is nothing to restart");
        return restart_failure(frame, why);
    }
    if (frame >= 0 ? ReplayFile_SetNextSeek(play_zip, (unsigned)frame) : ReplayFile_SetNext(play_zip)) {
        snprintf(why, why_size, "The replay could not be named for the restart in %s.", Paths_UserDir());
        return restart_failure(frame, why);
    }
    if (control_port) Platform_RestartKeepsControl(control_port);
    fprintf(stderr, "memories-pc: replay: the play restarts from boot%s\n", frame >= 0 ? " for a jump" : "");
    /* Does not return when the game restarts: the next start takes the marker (Recorder_Prepare). */
    if (Platform_RestartGame() >= 0) return 0;
    ReplayFile_DropNext();   /* taken back: no later start may play from it */
    snprintf(why, why_size, "The game could not restart itself.");
    /* When Recorder_BeforeRestart ran (the process could not start; not a failure before it, macOS's executable path), the
     * checkpoints are freed and the check closed: the play goes on, but as a stopped one. */
    if (before_restart_ran) {
        if (!stopped_by[0]) snprintf(stopped_by, sizeof(stopped_by), "its restart from boot failed");
        fprintf(stderr, "memories-pc: replay: the restart from boot failed: the play goes on with no checkpoints and no check\n");
    }
    return restart_failure(frame, why);
#endif
}

int Recorder_SeekRunning(void) { return seek.active; }

int Recorder_SeekLanded(unsigned *frame, unsigned *vblank, unsigned *files_failed, char *why, size_t why_size)
{
    const int landed = seek.landed;
    if (!landed) return 0;
    seek.landed = 0;
    if (frame) *frame = seek.landed_frame;
    if (vblank) *vblank = seek.landed_index;
    if (files_failed) *files_failed = seek.files_failed;
    if (landed < 0 && why && why_size) {
        snprintf(why, why_size, "the jump to frame %u was cut short at frame %u: %s ended the replay", seek.target,
                 seek.landed_frame, seek.cut_by);
    }
    return landed;
}

void Recorder_SeekByRemote(void) { seek_by_remote = 1; }

int Recorder_SeekRetarget(unsigned frame)
{
    if (!seek.active || seek.loaded || seek.restarted || !seek.remote) return 0;
    if (play_has_end && frame > play_end_frame) frame = play_end_frame;
    if (frame == UINT_MAX) frame = UINT_MAX - 1u;
    if (frame <= point_frame) return 0;
    fprintf(stderr, "memories-pc: replay: seek to frame %u: its target moves to frame %u (a press while it runs)\n", seek.target,
            frame);
    seek.target = frame;
    return 1;
}

int Recorder_SeekToggleLandPause(void)
{
    if (!seek.active) return 0;
    seek.rate = seek.rate == 0 ? Settings_Get(SET_SPEED) : 0;
    fprintf(stderr, "memories-pc: replay: seek to frame %u: it lands %s (Start while it runs)\n", seek.target,
            seek.rate == 0 ? "paused" : "playing");
    return 1;
}

void Recorder_Play(RecorderPlay *view)
{
    const ReplayCheckpoint *first = ReplaySeek_At(0);
    memset(view, 0, sizeof(*view));
    view->player = player_play;
    view->playing = player_play && playing;
    view->ended = player_play && play_ended && !playing;
    view->stopped = player_play && stopped_by[0];
    view->begun = player_play && phase == RUNNING && started;
    view->recorded = recording;
    view->from_state = checkpoints_from_state;
    view->jumps_off = !ReplaySeek_Every() || checkpoints_cannot;
    view->from_marker = next_taken == 0;
    view->index = point_index;
    view->frame = point_frame;
    view->has_end = play_has_end;
    view->end_index = play_end;
    view->end_frame = play_end_frame;
    view->seek_active = seek.active;
    view->seek_remote = seek.remote;
    view->seek_runs_on = seek.active && !seek.loaded && !seek.restarted;
    view->seek_target = seek.target;
    if (checkpoints_from_state && !(first && first->info.start)) {
        view->seek_floor = 1;
        view->floor_frame = first ? first->info.frame + 1 : point_frame;
    }
}

/* The play's clock (Recorder_PlayClock): read once, the whole recording's H lines, in order or not at all. */
static int clock_read;

const uint32_t (*Recorder_PlayClock(unsigned *count))[2]
{
    if (!clock_read && player_play && play_recording[0]) {
        FILE *file = fopen(play_recording, "rb");
        char line[256];
        unsigned index, frame, last_index_seen = 0, last_frame_seen = 0, lines = 0;
        int have = 0, bad = 0, at_start = 1, starts;
        struct timespec began;
        clock_read = 1;
        clock_gettime(CLOCK_MONOTONIC, &began);
        ReplaySeek_ClockFree();
        while (file && !bad && fgets(line, sizeof(line), file)) {
            starts = at_start;   /* a long line comes in pieces: only its first is read */
            at_start = strchr(line, '\n') != NULL;
            if (!starts || line[0] != 'H' || line[1] != ' ' || sscanf(line + 2, "%u %u", &index, &frame) != 2) continue;
            /* Both numbers grow, together (the check's own order test lets a frame go back while the VBlank goes on). */
            if (have && !((index > last_index_seen && frame >= last_frame_seen) ||
                          (index == last_index_seen && frame > last_frame_seen))) {
                fprintf(stderr, "memories-pc: replay: remote: the recording's H lines are not in order (VBlank %u frame %u after "
                                "VBlank %u frame %u): a jump takes a frame a VBlank\n", index, frame, last_index_seen,
                        last_frame_seen);
                bad = 1;
                break;
            }
            if (ReplaySeek_ClockAdd(index, frame)) {
                fprintf(stderr, "memories-pc: replay: remote: out of memory for the play's clock: a jump takes a frame a VBlank\n");
                bad = 1;
                break;
            }
            have = 1;
            last_index_seen = index;
            last_frame_seen = frame;
            lines++;
        }
        if (file) fclose(file);
        if (bad) ReplaySeek_ClockFree();
        else if (!lines)
            fprintf(stderr, "memories-pc: replay: remote: the recording has no H lines: a jump takes a frame a VBlank\n");
        else
            fprintf(stderr, "memories-pc: replay: remote: the play's clock is %u H lines, read in %.1f ms\n", lines,
                    ms_since(&began));
    }
    return ReplaySeek_Clock(count);
}

/* Recording from here: the virtual clock and the stepped mixer from this
 * VSync on, a start state taken here and loaded at once, so that the
 * recording begins as a play of it does: at the first VSync after a load,
 * with only what the state holds. `path` is a .yfmreplay, packed when the
 * recording stops (replay_file.h), or a plain recording, its start state
 * beside it as `path`.start.state. */
int Recorder_Start(const char *path, char *why, size_t why_size)
{
    char recording_path[sizeof(out_path)], state[sizeof(out_path) + 16];
    int packed = ReplayFile_Is(path);
    if (recording || playing || player_play) {
        snprintf(why, why_size, recording ? "Already recording." :
                 playing ? "A replay is playing." : "A replay was played: File > Stop replay goes back to the title first.");
        return -1;
    }
    if (mods_off_in_place) {
        snprintf(why, why_size, "%s", MODS_OFF_IN_PLACE_WHY);
        return -1;
    }
#ifdef MEMORIES_TRANSLATED
    {
        /* The start state holds each code mod's variables where this session's loads put them; a new process,
         * which loads the mods in their load order, would put them elsewhere and refuse it (issue #567). */
        char which[64];
        int as_at_start = Mods_CodeAsAtStart(which, sizeof(which));
        if (as_at_start < 0) {
            /* A restart does the same: only taking the mod out helps. */
            fprintf(stderr, "memories-pc: record: not recording from here: %s loaded its code and failed to start\n",
                    which);
            snprintf(why, why_size, "The code mod %s failed to start: a recording from here could not be played back. "
                     "Turn it off (or remove it) in the Mods window and restart the game to record from here.", which);
            return -1;
        }
        if (!as_at_start) {
            fprintf(stderr, "memories-pc: record: not recording from here: the code mods did not load as a start "
                    "loads them (%s)\n", which);
            snprintf(why, why_size, "A code mod was turned on or off without a restart (%s): a recording from here "
                     "could not be played back. Restart the game first.", which);
            return -1;
        }
    }
#endif
    if (strlen(path) >= sizeof(zip_path)) {
        snprintf(why, why_size, "The path is too long.");
        return -1;
    }
    /* The start state is a save: a tower whose mod turns save states off
     * refuses it (state.c's save does too, but says only "not saved"). Asked
     * first, so nothing is set up and the player is told why. */
    if (Tower_Guard(TOWER_GUARD_SAVE_STATE, 0, why, why_size)) return -1;
    if (packed) {
        if (ReplayFile_Begin(path, recording_path, sizeof(recording_path), state, sizeof(state), why, why_size)) {
            ReplayFile_Abandon(path); /* a copy that failed halfway left its folder */
            return -1;
        }
        copy_mod_data(path, 0);
    } else {
        snprintf(recording_path, sizeof(recording_path), "%s", path);
        snprintf(state, sizeof(state), "%s.start.state", path);
        drop_data_line();
    }
    snprintf(out_path, sizeof(out_path), "%s", recording_path);
    if (!(out = fopen(recording_path, "w"))) {
        snprintf(why, why_size, "Could not write %.200s.", recording_path);
        if (packed) ReplayFile_Abandon(path);
        drop_data_line();
        return -1;
    }
    Platform_SetSteppedAudio(1);
    Platform_SetVirtualClock(1);
    if (Memories_StateSaveHere(state)) {
        snprintf(why, why_size, "The start state was not saved (not at a state point: try again).");
        drop_data_line();
        fclose(out);
        out = NULL;
        remove(recording_path);
        Platform_SetVirtualClock(0);
        Platform_SetSteppedAudio(0);
        if (packed) ReplayFile_Abandon(path);
        return -1;
    }
    write_header(packed ? "start.state" : state);
    snprintf(zip_path, sizeof(zip_path), "%s", packed ? path : "");
    clear_played();
    recording = 1;
    player_record = 1;
    started = 0;
    phase = WAITING;
    have_last = 0;
    pending_count = dropped = 0;
    clock_written = 0;
    last_state = 0;
    fprintf(stderr, "memories-pc: record: recording to %s from a state taken at VBlank %u (the mods hashed in %.3f ms, their data "
                    "copied in %.3f ms)\n", path, Platform_VBlankCount(), mod_facts_ms, packed ? data_ms : 0.0);
    /* Returns only when the load was refused. */
    Memories_StateLoadHere(state, why, why_size);
    zip_path[0] = '\0';
    stop_recording(1);
    remove(recording_path);
    if (packed) ReplayFile_Abandon(path);
    return -1;
}

/* Ends a recording: 0 when it is on its way to a file (or needs none), -1
 * when it was not saved (with a notice). The time it takes the game's thread
 * is in the log: the pack itself is not part of it. */
static int stop_recording(int quiet)
{
    struct timespec began, ended;
    int failed;
    clock_gettime(CLOCK_MONOTONIC, &began);
    failed = end_recording(quiet, 0);
    clock_gettime(CLOCK_MONOTONIC, &ended);
    fprintf(stderr, "memories-pc: record: stopped, %.2f ms on the game's thread\n",
            (double)(ended.tv_sec - began.tv_sec) * 1000.0 + (double)(ended.tv_nsec - began.tv_nsec) / 1e6);
    player_record = 0;
    if (!playing) {
        Platform_SetVirtualClock(0);
        Platform_SetSteppedAudio(0);
    }
    return failed;
}

int Recorder_Stop(void)
{
    if (!recording) return -1;
    stop_recording(0); /* "Replay saved" comes when the pack is done (packs_ended) */
    return 0;
}

int Recorder_Recording(void) { return recording; }
int Recorder_PlayingReplay(void) { return player_play; }
int Recorder_RestartForMods(void)
{
    if (playing || plain_play || player_play) return -1;   /* the restart would come up without the play */
    if (boot_taken == 0) {
        /* Nothing of the recording is on the disk yet (Recorder_Init begins it, after the mods are
         * applied and the cards built): the marker goes back, and the restarted game records from its
         * first frame with the mod refused at the scan. */
        if (recording || ReplayFile_SetNextRecord(boot_file)) return -1;
        if (Platform_RestartGame() >= 0) return 0;
        ReplayFile_DropNextRecord(); /* as Recorder_BootRestart: no later start may record from it */
        return -1;
    }
    return Platform_RestartGame();
}

void Recorder_ModsRefusedInPlace(void)
{
    mods_off_in_place = 1; /* F8, Game > Record replay and MEMORIES_RECORD too, for the rest of this session */
    if (boot_taken != 0 || recording || playing || plain_play) return;
    boot_taken = REPLAY_MARKER_NONE; /* Recorder_Init records nothing, and keeps no name from the sweeps */
    notify("Recording not started",
           "A mod was refused for lack of memory as the game started, and the game could not restart without it: "
           "a recording made now could not be played back. The Mods window says which mod; Game > Record replay "
           "from boot... asks again.", NULL, NULL);
}
int Recorder_PadsInReplay(void) { return playing || recording; }

void Recorder_RequestStart(void)
{
    if (player_play) {
        notify("Recording not started", "A replay was played: File > Stop replay goes back to the title first.",
               NULL, NULL);
    } else if (mods_off_in_place && !recording && !playing) {
        notify("Recording not started", MODS_OFF_IN_PLACE_WHY, NULL, NULL);
    } else if (!recording && !playing) {
        start_asked = 1;
    }
}

int Recorder_BootRequest(const char *path, char *why, size_t why_size)
{
    char file[600];
    if (recording || playing || player_play) {
        snprintf(why, why_size, recording ? "Already recording." :
                 playing ? "A replay is playing." : "A replay was played: File > Stop replay goes back to the title first.");
        return -1;
    }
    if (path) {
        if (!ReplayFile_Is(path)) {
            snprintf(why, why_size, "A recording from boot is a .yfmreplay.");
            return -1;
        }
        if (strlen(path) >= sizeof(file)) {
            snprintf(why, why_size, "The path is too long.");
            return -1;
        }
        snprintf(file, sizeof(file), "%s", path);
    } else if (ReplayFile_NewName(file, sizeof(file))) {
        snprintf(why, why_size, "No name could be made for the replay in %s.", Paths_UserDir());
        return -1;
    }
    if (ReplayFile_SetNextRecord(file)) {
        snprintf(why, why_size, "The replay could not be named for the restart in %s.", Paths_UserDir());
        return -1;
    }
    return 0;
}

int Recorder_BootRestart(char *why, size_t why_size)
{
    /* Does not return when the game restarts: the next start takes the name
     * (Recorder_Init) and records from its first frame. */
    if (Platform_RestartGame() >= 0) return 0;
    ReplayFile_DropNextRecord(); /* the request is taken back: no later start may record from it */
    snprintf(why, why_size, "The game could not restart itself.");
    return -1;
}

void Recorder_HostAction(const char *what)
{
    if (seek.active) seek_cut(what);
    if (recording && player_record) {
        char saved[sizeof(zip_path)];
        snprintf(saved, sizeof(saved), "%s", zip_path);
        if (!stop_recording(1)) {
            notify("Recording stopped",
                   "%s is not part of a replay, so the recording ended just before it. The replay is being saved to %s", what,
                   saved);
        }
    } else if (playing && player_play) {
        playing = 0; /* the pads are the player's again, and the game settings */
        snprintf(stopped_by, sizeof(stopped_by), "%s", what);
        release_settings();
        checkpoints_stop(1);   /* the game no longer follows the file: nothing to jump back to */
        notify("Replay stopped", "%s ended the replay. File > Stop replay goes back to the title.%s", what, after_stop());
    } else if (play_ended && player_play && !stopped_by[0]) {
        /* After the end, kept for a seek back: the game is the viewer's now, and this is no replay's. */
        snprintf(stopped_by, sizeof(stopped_by), "%s", what);
        checkpoints_stop(1);
    }
}

void Recorder_BeforeRestart(void)
{
    before_restart_ran = 1;
    checkpoints_stop(1); /* the restart skips atexit: the summary is said here, and the store goes with the play */
    check_end(); /* the cursor on replays/.playing/recording.txt: the next play removes that folder, which Windows refuses while open */
    if (recording) Recorder_Stop();
    Recorder_FinishPacking(); /* the restart ends this process, threads and all */
}

void Recorder_Notify(const char *title, const char *text) { notify(title, "%s", text, NULL); }

int Recorder_TakeNotice(char *title, size_t title_size, char *text, size_t text_size)
{
    packs_ended();
    return NoticeQueue_Take(&notices, title, title_size, text, text_size);
}

int Recorder_NoticeWaiting(void)
{
    packs_ended();
    return notices.count != 0;
}