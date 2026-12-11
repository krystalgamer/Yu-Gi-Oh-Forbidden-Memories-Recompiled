#ifndef MEMORIES_PC_DEBUG_REPLAY_FOLDERS_H
#define MEMORIES_PC_DEBUG_REPLAY_FOLDERS_H
/* The files a player's replay in play writes, as they were at a checkpoint (notes/replays.md, "Jumping in a replay": the
 * play's files). A play writes its own folders, never the viewer's: the progress (replays/.playing/progress/: the memory
 * cards, the save slots and what is kept beside them) and the code mods' own data (.playing/mod-data/<id>/). A jump back
 * past a save must find them as they were, or a later load screen reads the future. So each checkpoint keeps a listing
 * of those folders, every file with its size, its hash (FNV-1a, 64 bits) and its bytes, and a jump that loads one puts
 * the folders back as its listing has them.
 *
 * A listing that equals the one before is that one (shared, counted once); a file that did not change keeps the bytes
 * the listing before kept (refcounted). What is kept is counted in the checkpoints' budget (ReplaySeek_UniqueBytes).
 *
 * Everything is allocated here: on arm64 this unit is a host-heap unit (HOST_HEAP_UNITS, tools/pc/build_arm64.py), as
 * replay_seek.c is, so that a load that goes back to a checkpoint does not roll the listings back with it. The walker
 * allocates nothing. Paths are UTF-8 (pc/compat/fs.h). The game's thread only, and none of it is lent to a mod. */
#include <stddef.h>

/* Every plain file and folder right in `directory` (no deeper), links and anything else left out, "." and ".." too; a
 * name that starts with a dot is a name like another (a mod's own folder keeps what it likes). `file` (or `folder`; either
 * may be NULL) gets the whole path and the name; a nonzero return stops the walk and is returned. 0 when the folder
 * cannot be opened. Allocates nothing. (#549's walker of a mod's data, replay_file.c, is this one.) */
typedef int (*ReplayFoldersVisit)(const char *path, const char *name, void *context);
int ReplayFolders_Each(const char *directory, ReplayFoldersVisit file, ReplayFoldersVisit folder, void *context);

/* The folders a listing covers, in a fixed order (an entry names its root by position): a root may be NULL or missing,
 * which lists nothing and puts nothing back. Files are taken four folders deep at most (the progress has one level of
 * folders, the mods' data one folder per mod). */
#define REPLAY_FOLDERS_ROOTS 2
#define REPLAY_FOLDERS_DEPTH 4

typedef struct ReplayFolders ReplayFolders;

/* The folders as they are now: a new listing, or `previous` itself (one more reference) when nothing changed. A file that
 * is as `previous` had it shares its bytes. A file that cannot be read is listed as there, with no bytes: it is never put
 * back nor removed (and said on stderr). NULL only when memory runs out (said on stderr). `us` (may be NULL) gets what it
 * took. Release each with ReplayFolders_Release. */
ReplayFolders *ReplayFolders_Take(const char *const roots[REPLAY_FOLDERS_ROOTS], const ReplayFolders *previous, unsigned *us);
void ReplayFolders_Keep(ReplayFolders *listing);
void ReplayFolders_Release(ReplayFolders *listing);

/* How a listing was put back. */
typedef struct ReplayFoldersPut {
    unsigned written;          /* files written back (changed, or gone) */
    unsigned removed;          /* files removed (not in the listing) */
    unsigned failed;           /* files that could not be put back: written or removed */
    unsigned us;               /* what it took */
    char first_failure[300];   /* the first of them, and why */
} ReplayFoldersPut;

/* Put the folders back as `listing` has them: a file it has that is missing or not the same (size and hash) is written
 * back, a file it does not have is removed; folders are left. A file that cannot be written or removed (Windows refuses
 * to remove a file another holds open, a folder in the way of a name) is counted and left as it is, and the others are
 * put back all the same. 0, or -1 when one could not be. */
int ReplayFolders_Restore(const ReplayFolders *listing, const char *const roots[REPLAY_FOLDERS_ROOTS], ReplayFoldersPut *put);

/* What a listing holds: files, and the bytes it keeps. Equal listings are the same object. */
unsigned ReplayFolders_Files(const ReplayFolders *listing);
size_t ReplayFolders_Size(const ReplayFolders *listing);
/* The bytes every listing alive keeps, each file's bytes counted once (what the budget counts). */
size_t ReplayFolders_Bytes(void);
#endif
