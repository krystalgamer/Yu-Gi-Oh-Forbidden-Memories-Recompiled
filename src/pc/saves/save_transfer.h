#ifndef MEMORIES_PC_SAVES_SAVE_TRANSFER_H
#define MEMORIES_PC_SAVES_SAVE_TRANSFER_H
/* The player's whole progress as one file, and back (File > Export saves...
 * and Import saves...; notes/pc-build.md, "Moving your progress to another
 * phone or PC"). The progress is what paths.h lists (Paths_ProgressName: the
 * save slots and what they keep beside them, the memory card images) and
 * each mod's mod-data/<id>/ folder, which may hold progress of its own.
 *
 * The file is a .zip named .yfmsaves:
 *
 *     saves.txt            yfm-saves 1
 *                          mods <id> <id>...             the mods applied when it was made
 *                          file <sha256> <size> <name>   one for each entry below
 *     progress/<name>      as in the player's folder (saves/slot01.sav,
 *                          mod-data/<id>/<file>)
 *
 * It may come from anywhere, so all of it is checked before anything of the
 * player's is touched, and it is applied at the next start, never under the
 * running game, whose save is in memory and would be written over it:
 *
 *   Prepare   checks the file and unpacks it into imports/staged/;
 *   Commit    writes imports/pending.txt, the marker, once the player agreed
 *             (Cancel drops what was staged);
 *   Apply     at the start, before anything reads the progress: each name of
 *             the progress moves to backups/<stamp>/ and the staged one takes
 *             its place; the marker goes last.
 *
 * Apply only rolls forward. A name the marker lists that is staged no longer
 * is in place already; everything else in the player's folder is the old
 * progress. So a start cut short anywhere is finished by the next one, with
 * the whole old progress in the backup and never a mix of the two.
 *
 * Nothing here knows the game: tests/pc/save_transfer_test.c runs it on
 * made-up files. */
#include <stddef.h>

#define SAVE_TRANSFER_FORMAT 1
#define SAVE_TRANSFER_BYTES (64ul << 20)   /* the whole file, and unpacked */
#define SAVE_TRANSFER_ENTRIES 2000
#define SAVE_TRANSFER_ENTRY_MAX (16ul << 20)
#define SAVE_TRANSFER_KEPT 3               /* backups, and files in exports/, kept */

/* A new export's file name: saves-YYYYMMDD-HHMMSS.yfmsaves. */
void SaveTransfer_NewName(char *out, size_t size);

/* Writes the progress of the player's folder `user` into `file`. `mods`: the
 * applied mods' ids, a space apart. 1, with a note in `why` when files of a
 * mod were left out for their size or name ("" otherwise), or 0 with the reason and
 * no file. In `user`/exports/ the oldest exports past SAVE_TRANSFER_KEPT go;
 * a folder the player chose is left alone. */
int SaveTransfer_Export(const char *user, const char *file, const char *mods, char *why, size_t why_size);

/* Checks `file` and stages it. 1 with what it holds in `summary` ("2 saves
 * (YUGI, KAIBA)"), or 0 with the reason in `why`. `slot_check` is the slot
 * menu's own check of a save's state, for the names: a slot that is damaged
 * travels as it is, as the slot menu shows it. */
int SaveTransfer_Prepare(const char *user, const char *file, int (*slot_check)(unsigned char *state), char *summary,
                         size_t summary_size, char *why, size_t why_size);

/* The staged progress is applied at the next start: 1, or 0 with why. */
int SaveTransfer_Commit(const char *user, char *why, size_t why_size);

/* Drops what is staged, and the marker. */
void SaveTransfer_Cancel(const char *user);

/* The start's part: 1 applied, 0 nothing to do, -1 not done or not all of it
 * (TakeNotice says which). When the first move already fails nothing was
 * changed, and the import is dropped; later, the marker stays and the next
 * start goes on. */
int SaveTransfer_Apply(const char *user);

/* What Apply has to tell the player, once: 1 with the text, and in `mods` the
 * ids of the mods the file was made with ("" unless it was applied). */
int SaveTransfer_TakeNotice(char *text, size_t size, char *mods, size_t mods_size);

#ifdef SAVE_TRANSFER_TEST_HOOKS
/* Asked before each move: nonzero makes it fail with that errno, -1 stops
 * Apply there as if the process had died (it returns -2). */
extern int (*SaveTransfer_TestMove)(const char *from, const char *to);
#endif

#endif
