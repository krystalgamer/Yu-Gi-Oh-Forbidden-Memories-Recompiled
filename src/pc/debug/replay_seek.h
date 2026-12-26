#ifndef MEMORIES_PC_DEBUG_REPLAY_SEEK_H
#define MEMORIES_PC_DEBUG_REPLAY_SEEK_H
/* The checkpoints of a player's replay in play (notes/replays.md, "Jumping in a replay"): save states kept in
 * memory every few seconds of game time, which the seek of a later change loads. This holds them: the store
 * (state_pages.h: the pages of one state shared with the next), a record of what the recorder was at for each, the
 * budget and the thinning. It knows nothing of the game: the recorder takes the state (Memories_StateSaveToMemory)
 * and hands the bytes over with the record (tests/pc/replay_seek_test.c).
 *
 * Everything it allocates is allocated here: on arm64 (Android, macOS) every block a src/pc unit mallocs is in a
 * save state unless the unit is in HOST_HEAP_UNITS (tools/pc/build_arm64.py), and a load that went back to a
 * checkpoint would otherwise roll the list of checkpoints back with it. The recorder keeps no pointer to a block
 * of this unit in a guest-heap block, only in statics; and none of this is lent to a mod.
 *
 * The game's thread only. */
#include <stddef.h>
#include <stdint.h>
#include "pc/guest/state_pages.h"
#include "replay_folders.h"

/* The game settings a replay lays over the viewer's (Settings_Override): about 16 of them. */
#define REPLAY_SEEK_SETTINGS 32

typedef struct ReplaySeekSetting {
    int id, value;
} ReplaySeekSetting;

/* What the recorder's own statics were when a checkpoint was taken: what a seek will put back (D3). Plain data,
 * no pointer. The values are the recorder's, named as it names them. */
typedef struct ReplayCursors {
    /* The I lines: the cursor in the file's pad changes, and the bits the last VBlank was given. */
    size_t script_at;
    uint16_t played[2], played_fixed[2];
    /* The A and P lines. */
    size_t action_at;
    /* The settings overlay: each G and P setting the replay holds, with the value it gave. */
    unsigned setting_count;
    ReplaySeekSetting settings[REPLAY_SEEK_SETTINGS];
    /* The test knobs' done flags (MEMORIES_REPLAY_SET_AT, HOLD_AT, SAVE_AT), by position in their tables. */
    unsigned set_done, hold_done, save_at_next;
    /* The safe point the recorder last passed (where a client's commands are taken). */
    unsigned point_index, point_frame;
    /* The out-of-step check: the second read cursor on recording.txt and what it holds. */
    long check_offset;                 /* ftell of the cursor (-1: none) */
    unsigned check_lines;
    int expected_valid;
    unsigned expected_index, expected_frame;
    unsigned long long expected_hash;
    int check_on, check_begun;
    int have_last;
    unsigned last_index, last_frame;
    int unordered, malformed_told;
    unsigned check_count, check_skipped;
    int parted;
    unsigned parted_frame;
    /* What libmcrd keeps of the cards outside a state (LibMcrd_Announced): given back with the play's files. */
    unsigned memcard_announced;
} ReplayCursors;

/* Where and when a checkpoint was taken. */
typedef struct ReplayCheckpointInfo {
    unsigned index;     /* the VBlank, counted from the start of the play (the I and H lines' index) */
    unsigned frame;     /* the presented frame in the replay's own numbering (the H lines' frame) */
    unsigned presented; /* Memories_PresentedFrames() then: the count is the process's, not the state's */
    unsigned mode;      /* the game's main mode byte then (a trace line says it) */
    unsigned time_us;   /* what the checkpoint took on the game's thread: the caller's part (the serializer) on the way in,
                         * with what Add itself took (the pages, the thinning) added to it */
    int start;          /* the start state of a play from here (ReplaySeek_AddStart): it resumes before the play's first
                         * point, whose frame is `frame` (0), not after it as a checkpoint taken at a point does */
    int works;          /* the scripts' works that were under way then (yfm.work): above 0 only where it waited long enough */
} ReplayCheckpointInfo;

typedef struct ReplayCheckpoint {
    ReplayCheckpointInfo info;
    StateImage *image;
    int bad;            /* never set (D7's bad checkpoint is not built): ReplaySeek_Pick still skips one */
    ReplayCursors cursors;
    ReplayFolders *files;   /* the play's progress and mod-data folders then (replay_folders.h); NULL: not listed */
} ReplayCheckpoint;

/* MEMORIES_REPLAY_CHECKPOINT_EVERY (VBlanks, 0 is off) and MEMORIES_REPLAY_CHECKPOINT_MB (the budget, counted in the
 * unique bytes of the pages, StatePages_UniqueBytes, and of the play's files the checkpoints keep, ReplayFolders_Bytes), as the strings of the environment (NULL or empty: the
 * default). A value that is no number says so on stderr and is the default (EVERY: off).
 * Defaults: EVERY is REPLAY_SEEK_EVERY_DEFAULT, 600 (10 s) on the Windows game (i686 and x64), the Linux game and
 * Android, 0 on macOS arm64 (a load there has not been run yet). The budget is 128 MiB where
 * a pointer is 32 bits (the address space also holds the picture's buffers), 256 MiB on a 64-bit desktop, 64 MiB on
 * Android. Safe to call again: it only sets the two numbers. */
#if defined(_WIN32) || defined(__linux__) || defined(__ANDROID__)
#define REPLAY_SEEK_EVERY_DEFAULT 600u
#else
#define REPLAY_SEEK_EVERY_DEFAULT 0u
#endif
void ReplaySeek_Configure(const char *every, const char *megabytes);
unsigned ReplaySeek_Every(void);
size_t ReplaySeek_Budget(void);

/* Whether the play is due a checkpoint at VBlank `index`: it is on, and none was taken or asked for yet, or
 * `every` VBlanks have passed since the last. A point that could not take one (not from game code, a movie
 * streaming) is not counted: the next is due again. After a seek went back (the VBlank count is behind the newest
 * checkpoint's), none is due until the play has passed the newest by `every` again: the list stays in the order of
 * its VBlanks, which the thinning and the seek's choice count on, and the ground in between has its checkpoints
 * already (a play that resumes from one reaches the same states again). */
int ReplaySeek_Due(unsigned index);
/* Whether one that is due at `index` waits, as `works` of the scripts' are under way (yfm.work): no state has them. For
 * REPLAY_SEEK_HOLDS intervals from the first point it waited at, and no longer; anew after one is taken or left out, after a
 * jump's load (ReplaySeek_Image) and in another play. */
#define REPLAY_SEEK_HOLDS 3u
int ReplaySeek_Held(unsigned index, int works);

/* The start state of a play from here (its start.state, unpacked) as the first checkpoint: read whole into the store
 * (counted in the budget, never thinned: the first stays), with `info->start` set. Its record is what the recorder
 * was before the play's first point. 0 kept, -1 (with a line on stderr) when the file cannot be read or kept. Due is
 * counted from it: the next checkpoint is `every` VBlanks after the play's first point. `files` is the play's folders as it
 * began (handed over as ReplaySeek_Add's; released when the file cannot be read). */
int ReplaySeek_AddStart(const char *path, const ReplayCheckpointInfo *info, const ReplayCursors *cursors, ReplayFolders *files);

/* The seek (notes/replays.md, "Jumping in a replay").
 *
 * FirstAfter: of `count` events of `stride` bytes, each starting with its VBlank as a uint32_t and sorted by it (the
 * I lines), the first whose VBlank is after `index`: where the I lines' cursor stands after the pads of VBlank
 * `index` were given. Binary search; `count` when none is. */
size_t ReplaySeek_FirstAfter(const void *events, size_t count, size_t stride, unsigned index);

/* Where a seek to frame `target` starts, from the point at frame `frame`, VBlank `index`, of a play that takes a
 * checkpoint every `every` VBlanks, with `count` checkpoints `list` (oldest first):
 *  - REPLAY_SEEK_HERE: no load. The target is here (land at once), or ahead and no checkpoint before it is at least one
 *    interval ahead of here: running on is as quick, and exact with any mod (D5);
 *  - REPLAY_SEEK_LOAD: load list[*slot], the newest one that resumes before the target: its frame is before it (a
 *    checkpoint resumes past its own point, so the first point after it is its frame's next; the start state resumes
 *    before the frame 0 point). Backward, or forward over a stretch already visited;
 *  - REPLAY_SEEK_NONE: the target is behind and no checkpoint resumes before it (a play from boot, before its first).
 * A checkpoint marked bad is never chosen. Pure: ReplaySeek_Source is the same over the store. */
enum { REPLAY_SEEK_NONE = -1, REPLAY_SEEK_HERE = 0, REPLAY_SEEK_LOAD = 1 };
int ReplaySeek_Pick(const ReplayCheckpoint *list, size_t count, unsigned every, unsigned target, unsigned frame,
                    unsigned index, size_t *slot);
int ReplaySeek_Source(unsigned target, unsigned frame, unsigned index, size_t *slot);

/* The image of checkpoint `slot`, put together whole into a buffer this unit keeps (state_pages.h,
 * StatePages_AssembleInto), for Memories_StateLoadFromMemory: *data and *size, valid until the next call or
 * ReplaySeek_Free. 0, or -1 when there is no such checkpoint or the buffer cannot grow. `assemble_us` (may be NULL)
 * gets what it took. */
int ReplaySeek_Image(size_t slot, const uint8_t **data, size_t *size, unsigned *assemble_us);

/* Keep the state `data` (`size` bytes; copied) with its record and the listing of the play's files `files` (one reference
 * handed over, released with the checkpoint, or at once when it is left out; may be NULL). Over the budget, every second checkpoint of the
 * older half is dropped, oldest first, until it holds; the first checkpoint and the newest are never dropped. When
 * the store cannot take it (memory) the older half is thinned the same way, to half what the store holds, and it
 * is tried once more; then the checkpoint is left out and the failure said on stderr. Never crashes. 0 kept, -1
 * left out (the next is due `every` VBlanks on). */
int ReplaySeek_Add(const uint8_t *data, size_t size, const ReplayCheckpointInfo *info, const ReplayCursors *cursors,
                   ReplayFolders *files);

/* A checkpoint that was due and could not be made at all (the serializer ran out of memory): counted and said on
 * stderr as one left out, and the next is due `every` VBlanks on. */
void ReplaySeek_LeftOut(const ReplayCheckpointInfo *info, const char *why);

/* What there is: how many are kept, the unique bytes of their pages and files (what the budget counts), the newest one's
 * frame (0 with none). */
size_t ReplaySeek_Count(void);
size_t ReplaySeek_UniqueBytes(void);
int ReplaySeek_Newest(unsigned *frame, unsigned *index);
/* The i-th kept checkpoint, oldest first (0 is the first, never dropped); NULL past the end. Valid until the next
 * Add or Free. For the seek. */
const ReplayCheckpoint *ReplaySeek_At(size_t i);
/* The numbers of this store: taken (kept or since thinned), thinned, left out. */
void ReplaySeek_Counts(unsigned *taken, unsigned *thinned, unsigned *skipped);
/* One line on stderr (once per store): how many were kept, thinned and left out, the unique bytes against the budget
 * and the time a checkpoint took (median, and the longest). Nothing when the checkpoints are off. */
void ReplaySeek_Report(void);
/* Everything: the checkpoints, their pages, the lists. The next Add starts a new store. */
void ReplaySeek_Free(void);

/* The thinning, apart from the store so that a test can drive it with sizes it makes up. `alive` has a flag for each
 * checkpoint, oldest first, 1 for the ones kept.
 *
 * ThinPass: the ones one pass drops, oldest first, into `victims` (room for `count`): of the kept ones the older
 * half (the first count / 2), every second one, starting with the second: the first is never dropped, the newest
 * ones stay dense. Returns how many. */
size_t ReplaySeek_ThinPass(const unsigned char *alive, size_t count, size_t *victims);

typedef struct ReplaySeekThinOps {
    size_t (*unique)(void *context);           /* the bytes the budget counts, now */
    void (*drop)(void *context, size_t slot);  /* the checkpoint of this slot is released */
} ReplaySeekThinOps;
/* Passes, each dropping its victims in order, until unique() <= budget. A pass that finds none (the older half has
 * no second one) drops the second kept checkpoint instead, while three or more are kept: the first and the newest
 * stay whatever the budget. Sets alive[slot] to 0 after each drop. Returns how many it dropped; always ends. */
size_t ReplaySeek_Thin(unsigned char *alive, size_t count, size_t budget, const ReplaySeekThinOps *ops, void *context);

/* The play's clock, for the replay remote (replay_remote.h): its H lines' VBlank and frame pairs, in the order of the
 * file, kept here (a host-heap unit on arm64, so a load does not roll the list back; it is not a checkpoint's and not in
 * the budget). ClockAdd appends one (-1 when memory runs out: the list is dropped); Clock gives the list and its count
 * (NULL and 0 with none); ClockFree drops it. Separate from ReplaySeek_Free: the end and a host action keep it. */
int ReplaySeek_ClockAdd(uint32_t vblank, uint32_t frame);
const uint32_t (*ReplaySeek_Clock(unsigned *count))[2];
void ReplaySeek_ClockFree(void);
#endif
