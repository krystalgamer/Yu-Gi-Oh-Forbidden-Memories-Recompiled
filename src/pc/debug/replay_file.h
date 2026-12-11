#ifndef MEMORIES_PC_DEBUG_REPLAY_FILE_H
#define MEMORIES_PC_DEBUG_REPLAY_FILE_H
/* A player's replay as one file (notes/replays.md): a .yfmreplay, the zip
 * tools/pc/replay.py reads, holding
 *
 *     replay.json      format 1, kind "recorded", the header (build, OS,
 *                      settings, mods, clock) and where it starts
 *     recording.txt    the recorder's lines (recorder.h), starting from
 *                      "start state start.state" (or "start boot"), with no
 *                      C line
 *     start.state      the save state the recording starts from; none in a
 *                      recording from boot (replay.json: "start": boot), so
 *                      that nothing of the game's RAM is in the file
 *     progress/...     the player's progress as it was when the recording
 *                      began: the save slots and what they keep beside them,
 *                      and the memory card images (paths.h, Paths_IsProgress)
 *     mod-data/<id>/...  what each code mod kept in its own folder, as the mod read it (below), when
 *                      the recording began: the ini a mod reads at start. A reader that does not know
 *                      the entries skips them; `F mod-data:` of recording.txt says what they are
 *
 * Recording, the parts are written into a folder beside the file,
 * "<file>.parts", and packed when the recording stops: on a thread of its own
 * (ReplayFile_PackStart), so that the game does not wait for the zip, and
 * into "<file>.partial", renamed to the file when it is whole. Playing, the file is
 * read with the hardened zip reader of Import mod... (src/pc/mods/import.c:
 * no name that leaves its folder, no link, sizes and CRCs checked) and
 * unpacked into the user directory's replays/.playing, whose progress/ the
 * game then uses as the player's (Paths_SetProgressDir): nothing a replay
 * saves reaches the player's own saves, and the mod-data entries under its
 * mod-data/, which the mods' open_data uses then (Paths_SetModDataDir). A stranger's start state is loaded
 * as a save state is, with the same checks (state.c). */
#include <stddef.h>

/* The working folder for a recording that becomes `file`: the paths of its
 * recording.txt and start.state (where a recording from here writes its
 * start state; one from boot never does), and the player's progress copied
 * in. 0, or -1 with why. */
int ReplayFile_Begin(const char *file, char *recording, size_t recording_size, char *state, size_t state_size,
                     char *why, size_t why_size);
/* Packs the working folder into `file` and removes it, here and now: 0, or
 * -1 with why (the folder is then kept, for the player to look at). `file`
 * appears only when it is whole. */
int ReplayFile_Finish(const char *file, char *why, size_t why_size);
/* The same on a thread of its own, the game going on. The folder is the
 * thread's from here on: nothing may write into it, and Begin and Abandon of
 * the same `file` leave it alone (Begin refuses) until the pack has ended.
 * `recording_size` is the length recording.txt had when it was stopped (0:
 * not checked): a recording that is another length when the thread reads it
 * is refused, not packed. `quiet` is for the caller's use at the end (the
 * recorder tells "Replay saved" unless it said something already). The thread
 * reads and writes files and nothing else: no guest memory, no clock, no
 * notice. 0 with the pack under way, or -1 with why when there was no thread
 * or no free slot (a few packs run at once): the caller then packs with
 * ReplayFile_Finish, and the pack's own folder is the only one it touched. */
int ReplayFile_PackStart(const char *file, unsigned long long recording_size, int quiet, char *why, size_t why_size);
/* How many packs run at once: one more is refused (the caller packs it itself). */
#define REPLAY_PACK_SLOTS 4
/* One pack that has ended, taken (the game's thread only: it is joined): 1
 * saved, -1 not saved with why (its folder kept), 0 none ended. */
int ReplayFile_PackTake(char *file, size_t file_size, int *quiet, char *why, size_t why_size);
/* How many packs run (of `file`, or any when NULL; one ended and not yet
 * taken is not running). A file is named by what it is, not by how it is
 * spelled: "replays\A.yfmreplay" and "C:/u/replays/a.yfmreplay" are one file
 * on Windows, "x/./a" and "x//a" and a link's two names everywhere. */
int ReplayFile_PackRunning(const char *file);
/* Waits for the packs of `file` (or any) to end, at most `timeout_ms`: 1 when
 * none runs now, 0 when the time is up. A pack that never ends leaves its
 * .partial and its folder, and never a half file under `file`. */
int ReplayFile_PackWait(const char *file, unsigned timeout_ms);
/* Tests: called by the pack's thread when it starts, before it reads anything. */
void ReplayFile_SetPackHook(void (*hook)(const char *file));
/* At startup: removes what a game that did not finish left in the user
 * directory's replays/: "<name>.yfmreplay.partial" files and
 * "<name>.yfmreplay.parts" folders (a pack cut off by a kill, a crash, an exit
 * that gave up waiting, or a restart that came first), and nothing else: never
 * a .yfmreplay, nothing outside replays/, no link and nothing that holds one
 * (nothing is followed), not those of `keep` (the .yfmreplay this start is
 * about to record, or NULL) nor of a pack of this process. Only what nothing
 * has touched for `min_age_seconds`, the newest time in the folder counting:
 * another game that shares the folder may be recording to one (its
 * recording.txt grows at every frame) or packing one (its .partial grows) right
 * now, and leaves it fresh. Returns how many it removed. */
int ReplayFile_RemoveLeftovers(const char *keep, unsigned min_age_seconds);
/* At startup on Android, before ReplayFile_RemoveLeftovers (notes/replays.md, "A recording the game was closed in"): a
 * "<name>.yfmreplay.parts" of the user directory's replays/ whose recording.txt has no E line is a recording the app was
 * killed in. It is ended at its last H line (what follows is cut: a line the kill tore, the inputs of a frame that never
 * came) with an E line at that line's VBlank and frame, and `salvaged` is called with "<name>.yfmreplay" and the
 * recording's new length, for the caller to pack (ReplayFile_PackStart). One that has its E line (stopped, and the app was
 * killed while it was packed) is handed over as it is, `had_end` 1. A folder whose salvage's pack failed at an earlier
 * start (marked by ReplayFile_SalvageFailed) is the sweep's, not tried at every start; one whose pack was cut off (the
 * game closed again) is tried again. Not that of `keep` (the .yfmreplay this start is about to record, or NULL), nor a
 * pack's of this process, nor a link, nor one whose path is longer than a pack takes, nor one with its E line whose
 * .yfmreplay is there already (packed, and the game went before the folder). One with no E line beside a .yfmreplay is a
 * newer recording to that name: once it is ended the older file is removed, so a pack of it that is cut off leaves an
 * ended folder with no file, packed at the next start. One with no readable recording, neither an H nor an E line, or
 * (from here) no start.state is left as it is, to the sweep. Only where one game process at a time uses the folder:
 * another game's recording under way has no E line either. Returns how many were handed over. */
int ReplayFile_Salvage(const char *keep,
                       void (*salvaged)(const char *file, unsigned long long recording_size, int had_end, void *context),
                       void *context);
/* The pack of what ReplayFile_Salvage handed over for `file` failed (its folder is kept): marked, so that the next
 * starts leave the folder to the sweep instead of failing at each one. */
void ReplayFile_SalvageFailed(const char *file);
/* Removes the working folder of a recording that did not start (not one a
 * pack is reading). */
void ReplayFile_Abandon(const char *file);
/* Unpacks `file` for playing: the paths of its recording and start state
 * (empty when it starts from boot) and of the progress folder to use.
 * 0, or -1 with why. */
int ReplayFile_Open(const char *file, char *recording, size_t recording_size, char *state, size_t state_size,
                    char *progress, size_t progress_size, char *why, size_t why_size);
/* A code mod's own folder, mod-data/<id>/, carried in the file (notes/replays.md, "A mod's data"): what a mod reads
 * when it starts (an ini of its own) is part of what the recording was made with. Each active code mod's plain files
 * are copied into the working folder when a recording begins (ReplayFile_AddModData, after ReplayFile_Begin), packed as
 * the entries "mod-data/<id>/<name>", and unpacked for a play one mod at a time, as the mod's code is about to start
 * (ReplayFile_UnpackModData). At most REPLAY_DATA_FILE_MAX bytes a file and REPLAY_DATA_BYTES in all, REPLAY_DATA_FILES a
 * mod and REPLAY_DATA_FILES_ALL in all; a mod's folder is copied whole or not at all, and one level deep (a folder inside
 * it, a link or a name some file system would not take are left out, and counted; a hidden file is a file). The recording says
 * what happened to each mod in its header, `F mod-data: <id>=<status>[/...] ...`:
 *
 *     copied/<files>/<bytes>/<hash>/<left out>   in the file; the hash is of the names and bytes, which a play
 *                                                checks against what it unpacked
 *     big/<files>/<bytes>                        over a cap: not in the file
 *     optout                                     the manifest says "replay_data": false: not in the file
 *     changed                                    a file the mod read has been modified, swapped or removed since: not in the file
 *     failed                                     could not be copied: not in the file
 *
 * Nothing here knows of the mods (mods.c, which the recorder asks): `reads` are the files the mod has read, each with the
 * modification time and size it had when the mod last opened it for reading (a file the mod opened for writing is its own and
 * is not listed; a file it looked for and did not find has size -1). A file in `reads` that is gone, or has another time or size
 * now, or one that was not there and is now, is one that changed after the mod read it:
 * the mod is `changed`, and none of its files are copied. A file the mod never read is copied as it is. `read_overflow`: the
 * mod read more files than the record holds, which is `changed` too. A file edited within the same second to the same size, and
 * an edit while the recording runs, are not seen (notes/replays.md). */
#define REPLAY_DATA_FILE_MAX (16ul << 20)
#define REPLAY_DATA_BYTES (16ul << 20)
#define REPLAY_DATA_FILES 64
#define REPLAY_DATA_FILES_ALL 256
#define REPLAY_DATA_NAME_MAX 100
enum { REPLAY_DATA_NONE, REPLAY_DATA_COPIED, REPLAY_DATA_BIG, REPLAY_DATA_OPTOUT, REPLAY_DATA_CHANGED, REPLAY_DATA_FAILED };
typedef struct {
    const char *name;
    long long modified, size;
} ReplayDataRead;
typedef struct {
    const char *id;
    int opt_out;
    const ReplayDataRead *reads;
    unsigned read_count;
    int read_overflow;
} ReplayDataMod;
typedef struct {
    int status;
    unsigned files, left_out;
    unsigned long long bytes;
    unsigned hash;
} ReplayDataResult;
/* A recording from boot reads the folder of each mod just before the mod's code starts (the recorder is called then by
 * mods.c): what the mod finds there, as the file keeps it, whatever the mod writes later. `opt_out` is the manifest's
 * "replay_data": false (nothing is read). Held in memory until ReplayFile_AddModData takes it, or dropped. */
void ReplayFile_SnapshotModData(const char *id, int opt_out);
void ReplayFile_DropModDataSnapshots(void);
/* Into the working folder of `file` (after ReplayFile_Begin): the data of `count` mods, in `results` what became of each.
 * `from_boot`: only what the snapshots hold (a mod without one has no data); else the user directory's mod-data/<id>/
 * as it is now, unless a file the mod read has changed since (`reads`: changed). Returns how many were copied. */
int ReplayFile_AddModData(const char *file, const ReplayDataMod *mods, ReplayDataResult *results, int count, int from_boot);
/* The words of `F mod-data:` for the mods that have a result (written like snprintf: the length they need without the
 * NUL), and one word read back into an id and what it says (0, or -1 when it is not one). */
size_t ReplayFile_ModDataLine(char *out, size_t size, const ReplayDataMod *mods, const ReplayDataResult *results, int count);
int ReplayFile_ModDataWord(const char *word, char *id, size_t id_size, ReplayDataResult *result);
const char *ReplayFile_ModDataStatus(int status);
/* The files of `id` in `file` unpacked into `folder`/<id>/ for a play: only entries named exactly
 * "mod-data/<id>/<plain name>" (never a path or a device name; a hidden file is a name like another; another spelling of a taken name is left
 * out). More files than REPLAY_DATA_FILES, a file over REPLAY_DATA_FILE_MAX, or more than what is left of `*bytes_left`
 * and `*files_left` (the whole replay's, which the caller keeps from one mod to the next) refuse all of that mod's: none
 * stay, -1 with why. `folder`/<id> must not exist. 0 with `found` made from what is on disk (status COPIED, its hash and
 * count; NONE when the file has nothing for the mod). */
int ReplayFile_UnpackModData(const char *file, const char *folder, const char *id, unsigned long long *bytes_left,
                             unsigned *files_left, ReplayDataResult *found, char *why, size_t why_size);
/* What a .yfmreplay says about the mods and the language it was made with, for the question before File > Play
 * replay... restarts the game: `mod` is called for each mod of its replay.json header (its id, and "hash/kind/version"
 * with the version %XX-escaped, or "" for a file that lists ids only), and *language is its language (-1 when
 * not told). Only replay.json is read. 0, or -1 when it cannot be read (an older file, or not a replay). */
int ReplayFile_Peek(const char *file, void (*mod)(const char *id, const char *detail, void *context), void *context,
                    int *language);
/* The bytes a "%XX" word stands for, a control character a '?' (what a file says is shown as one line). */
void ReplayFile_UnescapeWord(char *out, size_t size, const char *text);
/* The sentence File > Play replay...'s question adds when `file` was made with mods that count and are not
 * installed (`installed` says by id; a look-only mod's absence changes nothing), or in a language `available`
 * denies (`label` names it, "?" when it has no name): written in `text`, 1, else 0 and `text` empty. Reads
 * replay.json only (ReplayFile_Peek). */
int ReplayFile_Warning(const char *file, int (*installed)(const char *id), int (*available)(int language),
                       const char *(*label)(int language), char *text, size_t size);
/* Whether `path` names a .yfmreplay. */
int ReplayFile_Is(const char *path);
/* A new file's name in the user directory's replays/, by the time. */
int ReplayFile_NewName(char *path, size_t size);
/* File > Play replay... restarts the game into the replay: the file is
 * named in replays/next.txt with the time it was made, which the next start
 * takes and removes. A marker is an order only when it is fresh (under two
 * minutes old, a few seconds of a clock set back allowed) and could be
 * removed: the leftover of a restart that never came is dropped, with a line
 * on stderr, and not taken. The Take returns 0 with the file, REPLAY_MARKER_NONE
 * when there was no marker, or REPLAY_MARKER_DROPPED when there was one that
 * was not honoured (stale, unreadable, unremovable): the caller tells the
 * player, who asked for something that did not happen. */
#define REPLAY_MARKER_NONE (-1)
#define REPLAY_MARKER_DROPPED 1
int ReplayFile_SetNext(const char *file);
/* A jump to `frame` before the first checkpoint of a play from boot restarts the play (notes/replays.md, "Jumping in a
 * replay"): the marker gets a third line, `seek <frame>`. TakeNext gives it in *seek (-1 when the marker has two lines);
 * a third line that is not exactly `seek <decimal>` (under UINT_MAX), or a fourth, drops the marker as a stale one is.
 * next-record.txt has no third line: one there drops it. */
int ReplayFile_SetNextSeek(const char *file, unsigned frame);
int ReplayFile_TakeNext(char *file, size_t size, long long *seek);
/* Game > Record replay from boot...: the same, for the file the next start
 * records to from its first frame (replays/next-record.txt). */
int ReplayFile_SetNextRecord(const char *file);
int ReplayFile_TakeNextRecord(char *file, size_t size);
/* A restart that failed takes its marker back (its Set did not come true). */
void ReplayFile_DropNext(void);
void ReplayFile_DropNextRecord(void);
#endif
