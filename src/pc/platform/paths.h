#ifndef MEMORIES_PC_PATHS_H
#define MEMORIES_PC_PATHS_H
/* Where the port's files live. Two roots:
 *
 *  - the program directory, which holds the executable and the mods shipped
 *    with the release; nothing is ever written there (outside user/ in
 *    portable mode, below);
 *  - the user directory, which holds everything the player owns: settings,
 *    controls, save slots, save states, screenshots, their own mods and
 *    whatever a mod stores. On Windows that is
 *    Documents\My Games\YFM Re-Decomp; elsewhere $XDG_DATA_HOME/YFM Re-Decomp
 *    (~/.local/share/YFM Re-Decomp). A file named portable.txt in the
 *    program directory makes it user/ there instead (portable mode).
 *    MEMORIES_USER_DIR names another and wins over both. When that folder
 *    has no saves but saves/ beside the game does (where the port keeps
 *    everything when it cannot make the folder), what is there is copied
 *    in, and used where it is only when it cannot be.
 *    A mods folder the player chose (mods-folder.txt, Mods_SetFolder in
 *    mods.h) is read but never written; what the game stores for mods is
 *    here: imports, the HD pack, mod-data/ and the settings.
 *
 * MEMORIES_PROGRAM_DIR names the program directory where there is no
 * executable to find it by (an Android app is the system's app_process;
 * android.c points it at the build's files it unpacks).
 */
#include <stddef.h>

const char *Paths_UserDir(void);
const char *Paths_ProgramDir(void);
/* Join a relative path onto a root, creating the directories above it in the
 * user root's case. Both return 0 on success, -1 if it would not fit. */
int Paths_User(char *out, size_t size, const char *relative);
/* The player's progress: the save slots (saves/), what they keep beside
 * them by token (cards/, packs/, duelists/, decks/, tower/) and the memory
 * card images (memcard1.mcd, memcard2.mcd). While a replay plays
 * (src/pc/debug/replay_file.h) Paths_User puts these under `directory`, a
 * scratch copy, so that nothing the replay saves reaches the player's own
 * (NULL or "" ends it); the MEMORIES_MEMCARD1/2 names are not used then.
 * Paths_ProgressName lists the names (NULL past the last). */
int Paths_IsProgress(const char *relative);
const char *Paths_ProgressName(int index);
void Paths_SetProgressDir(const char *directory);
const char *Paths_ProgressDir(void);
/* What a code mod stores: mod-data/<id>/ (Mods_OpenData, and whatever else a mod joins onto the user folder).
 * While a replay plays (src/pc/debug/replay_file.h) Paths_User puts mod-data/ under `directory`, the replay's own
 * folder, empty at the start: nothing the replay's mods write reaches the player's own, and a mod that reads its
 * files finds none (NULL or "" ends it). Set before the mods are loaded, which is when they read them. 0, or -1 when
 * the path is too long to leave room for a mod's file under it (nothing is set, nothing is cut). */
int Paths_SetModDataDir(const char *directory);
const char *Paths_ModDataDir(void);
int Paths_Program(char *out, size_t size, const char *relative);
/* Create a directory and every directory above it. 0 on success. */
int Paths_MakeDirs(const char *path);
/* A folder this process cannot write into (one a file manager, a backup tool
 * or another account made, so it is not the app's own) replaced by one it can,
 * without losing anything in it. Every file in `folder` that can be read is
 * copied, on the disk and with its date, into a new folder beside it; then the
 * old one is moved to `aside` ("<folder>.unwritable", or -2, -3 .. when taken;
 * never over anything, never deleted) and the new one given its name. Moving a
 * folder in a folder the process owns needs no right on the folder itself, so
 * this also works when the folder cannot be read at all (an owner's 0770 under
 * Android's FUSE): it is moved aside whole and the new one starts empty. What
 * cannot be copied (a file that cannot be read, a folder inside) stays in
 * `aside` and is named in the log; a copy the disk refuses (full, failing)
 * stops the renewal instead, so the new folder never misses a save. `folder`
 * is a folder, not a link and without a trailing separator. 0 when `folder`
 * is the new one; -1, with errno, when nothing was changed (or, when even
 * the move back failed, the copy is left as "<folder>.renewing"). */
int Paths_RenewFolder(const char *folder, char *aside, size_t aside_size);
/* A renewal cut short between its two moves (the app killed, the power cut)
 * leaves no `folder`, the old one at `aside` and a whole copy beside it as
 * "<folder>.renewing": that copy is put in place. Does nothing while `folder`
 * exists. 1 when it put the copy back, 0 when there was nothing to do, -1
 * when the move failed. */
int Paths_RenewFolderFinish(const char *folder);
/* Nonzero when a relative path stays inside its directory: not empty, not
 * absolute, no "." or ".." component, no backslashes or drive letters. What
 * a mod is allowed to name (Mods_OpenAsset, Mods_OpenData). */
int Paths_Contained(const char *relative);
/* Carry what older builds left in ./saves into the user directory. Copies a
 * file only when the destination is missing, so it is safe to call always. */
void Paths_MigrateLegacySaves(void);

/* Why writing `path` just failed, in words for the player:
 * "<path>: <reason>." The path is written as the system shows it (in full,
 * with backslashes, on Windows) and the reason is the operating system's own
 * (FormatMessage, in the user's language, on Windows; strerror elsewhere).
 * When Windows denied access inside Documents a short hint follows: an
 * antivirus's ransomware protection or Controlled folder access is what
 * usually does that. Call it straight after the failing call, before
 * anything else (removing the partial file) changes errno or the last error;
 * Paths_WriteBegin before the write's first call keeps an older failure from
 * being taken for this one. Returns `out`. */
void Paths_WriteBegin(void);
const char *Paths_WriteError(char *out, size_t size, const char *path);
/* The same without the path: "<reason>." and the hint, if any. */
const char *Paths_WriteReason(char *out, size_t size, const char *path);
/* A write under the user directory succeeded: said after one did (the
 * failures are known from Paths_WriteError and Paths_WriteReason). Leaves
 * errno and the last error as they were. */
void Paths_WriteDone(const char *path);
/* `watch` hears what writes under the user directory show: writable (1), or
 * not (0) with Paths_WriteReason's text, each time the last outcome changes.
 * Nothing is written to find out: the crash reports' "user dir" fact says
 * "not tried yet" until the game itself saves something (main.c). */
void Paths_WatchUserDir(void (*watch)(int writable, const char *why));

#endif
