#ifndef MEMORIES_PC_DEBUG_REPLAY_LIST_H
#define MEMORIES_PC_DEBUG_REPLAY_LIST_H
/* The replays in the app's own folder, as Android's menus see them (notes/replays.md, "Android"): since Android 11 no
 * file manager and no system picker shows that folder, so the game lists, shares and takes in replays itself. Built on
 * Android only, and for its test (tests/pc/replay_list_test.c, MEMORIES_REPLAY_LIST_TEST), as report_folder.c is.
 *
 *   replays/<name>.yfmreplay            the player's own recordings (ReplayFile_NewName)
 *   replays/received/<name>.yfmreplay   documents copied in to be played: File > Play replay... (the system's
 *                                       picker), "Open with" from another app, or a replay that reached the Mods
 *                                       import. A copy, since the right to read a picked document does not outlast
 *                                       the app and a cloud drive may hand over a stream that cannot seek. The copy
 *                                       is written as <name>.yfmreplay.partial and renamed once whole.
 *
 * The lists are the caller's arrays and every buffer is on the stack or static; only ReplayList_FromBoot and
 * ReplayList_StartRefusal open the zip (Mods_ImportOpen), which allocates until they return (a block of
 * the guest heap on the translated arm64 build would be rolled back by a from-here play's start state). */
#include <stddef.h>

#define REPLAY_LIST_MAX 8                   /* File > My replays' rows: the newest replays of both folders */
#define REPLAY_RECEIVED_KEEP 8              /* replays/received/ keeps its newest few at each start */
#define REPLAY_RECEIVED_BYTES (64ul << 20)  /* a document larger than this is not copied in */

typedef struct {
    char path[1100];    /* the file */
    char name[200];     /* its name in its folder */
    long long modified; /* seconds since the epoch */
    long long size;
    int received;       /* in replays/received/ */
} ReplayListed;

/* The newest `max` replays of replays/ and replays/received/, newest first (by modification time, then name): how
 * many. Only whole files: never one a pack is writing or about to replace (a "<file>.parts" folder or a
 * "<file>.partial" beside it, or ReplayFile_PackRunning), a copy that is not finished (its name does not end in
 * .yfmreplay until it is), a hidden name, a link or anything that is not a plain file. */
int ReplayList_Take(ReplayListed *out, int max);
/* 1 when `file` records from boot (it holds no start.state), 0 from a moment saved during play, -1 when it cannot be
 * read as a zip. Reads the zip's directory only. */
int ReplayList_FromBoot(const char *file);
/* At startup: replays/received/ keeps its newest REPLAY_RECEIVED_KEEP replays and loses the rest, and every
 * "<name>.yfmreplay.partial" (a copy cut short). Never `keep` nor `keep_too` (the file this start plays, the one
 * replays/next.txt names; either may be NULL), never a link, nothing outside the folder; and replays/.peek-start.state,
 * which ReplayList_StartRefusal leaves when the app is closed while it reads. How many replays it removed. */
int ReplayList_SweepReceived(const char *keep, const char *keep_too);
/* A new name in replays/received/ for a document called `display` (its name as the sender gave it; NULL or "" when
 * none): its last path part, only letters, digits, spaces and . _ - ( ) kept (anything else becomes '_'), no leading
 * dot or space, at most 60 characters, ".yfmreplay" at its end (a ".zip" or ".yfmreplay" it had is dropped first), and
 * "-2", "-3"... before it while the name is taken (by a file or a copy under way). The folder is made. `partial` is
 * what the copy is written to first. 0, or -1 when no name fits. */
int ReplayList_ReceivedName(const char *display, char *path, size_t size, char *partial, size_t partial_size);
/* Whether a replay's start state can load here, read before a restart is asked for (a from-here replay's start is a
 * save state, which loads only in the kind of build that saved it): REPLAY_START_FINE (also for a replay from boot,
 * which has none), REPLAY_START_REFUSED with the sentence for the player in `why`, or REPLAY_START_UNREADABLE (not a
 * zip, or no state in it: `why` says so). This game is described by `translated` (the translated arm64 build:
 * its states hold "arm64-entry" and "arm64-regions"), `system` and `bits` (another build's: the state's "system" chunk
 * and the size of its "entry"), and `regions_format`, the translated build's MEMORIES_STATE_REGIONS_FORMAT: a state
 * whose last saved region has another identity was saved by a build whose allocations differ (#563 raised it to 3).
 * The state is unpacked into replays/ to be read, and removed. */
enum { REPLAY_START_FINE, REPLAY_START_REFUSED, REPLAY_START_UNREADABLE };
int ReplayList_StartRefusal(const char *file, int translated, const char *system, int bits, unsigned regions_format,
                            char *why, size_t why_size);
#endif
