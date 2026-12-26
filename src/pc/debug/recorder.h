#ifndef MEMORIES_PC_DEBUG_RECORDER_H
#define MEMORIES_PC_DEBUG_RECORDER_H
/* The input recorder and player (notes/agent-control.md, step 3).
 *
 * MEMORIES_RECORD=<path> writes, as text, the pad bits the game is given at
 * every VBlank from every source (the keyboard, the controllers, the mouse,
 * MEMORIES_INPUT and a control client, already ORed), at the one point they
 * all pass (run_vblank, libetc.c), before the mods' INPUT hooks and View >
 * Japanese buttons, which act on them again when they are played back.
 * Lines, one kind a letter:
 *
 *     yfm-recording 1
 *     build <id>                      the build that made it
 *     F <key>: <value>                build, os, settings and mods, as the
 *                                     crash reports' facts give them
 *     start boot | start state <path> (MEMORIES_LOAD_STATE: the recording
 *                                     begins at the first safe point after
 *                                     the state is loaded)
 *     I <index> <p1> <f1> <p2> <f2> <c2>
 *                                     from VBlank <index> on (counted from
 *                                     the start) pad 1 and pad 2 hold these
 *                                     bits, of which f1/f2 are exempt from
 *                                     the Japanese buttons' exchange; c2 is
 *                                     1 when pad 2 is connected. Written only
 *                                     when something changed.
 *     H <index> <frame> <hash>        at every safe point (the end of a
 *                                     VSync(0)): the VBlank, the presented
 *                                     frame (counted from the start too: a
 *                                     state does not carry it) and
 *                                     Memories_VramHash
 *     S <index> <frame> <path>        a save state taken there, every
 *                                     MEMORIES_RECORD_STATES VBlanks
 *     C <index> <frame> <line>        a control client's `poke` or `jump`,
 *                                     taken at the safe point of that VBlank
 *                                     and frame (control.c): done again at
 *                                     the same point, after its H line, so a
 *                                     session that jumps to a screen or
 *                                     arranges a deck replays from the pads
 *                                     and these alone
 *     A <index> <frame> deck-slots    F6 or Game > Deck slots, asked for since the last safe point and done at
 *                                     this one (Recorder_DeckSlots)
 *     P <index> <frame> <key>=<value> a game or picture setting changed since the last safe point and made at this
 *                                     one (a play makes it the same way, over the player's: Settings_Override). Like
 *                                     the C lines, both are written again when a play is recorded too
 *     E <index> <frame>               the end
 *
 * MEMORIES_PLAY=<path> plays such a file back: the pads get its bits at
 * each VBlank instead of the live ones (which are ignored), from the same
 * start, does the C lines again at their points, and the game ends at its E
 * line. Recording while playing gives the lines to compare
 * (tools/pc/replay.py), C, A and P lines included. The other host actions (F5/F7, the menus) and the client's
 * `load` are not recorded.
 *
 * Either runs the game on the virtual clock with the stepped mixer
 * (platform.h, Platform_SetVirtualClock and Platform_SetSteppedAudio):
 * only those make a run that plays back, window and sound or not.
 *
 * The player's replays (notes/replays.md, replay_file.h): Game > Record
 * replay (or the client's `record PATH`) starts recording at a VSync, from
 * a start state taken there and loaded at once, and Stop ends it with its E
 * line (so does a restart, which skips atexit on Windows); a .yfmreplay
 * holds it with the player's progress. Game > Record replay from boot...
 * restarts the game and records from its first frame instead: the same
 * file with no start state. File > Play replay... restarts into
 * one, or MEMORIES_PLAY names it: its progress is a scratch copy, and a file
 * with a C line is refused. A play uses the recording's game settings, not the
 * player's (Recorder_Prepare), and gives them back when it stops driving the
 * game. The deck slots and a change of a game or picture setting (the cheats' included) are in the file (A and P
 * lines). A host action while either runs that is not (a state load, a one-shot cheat, Jump to, Reload settings,
 * a mod turned on or off, a client's command) ends it with a notice instead of being recorded or played.
 *
 * Unset, both cost one test per VBlank and one per frame. */
#include <stddef.h>
#include <stdint.h>

/* main(), before the window opens (before the settings are loaded, the mods applied and the text built): takes
 * the two markers a restart leaves (replays/next.txt, next-record.txt: both at every start, so the Windows
 * monitor, which returns before this, never takes one) and, for a .yfmreplay to play (MEMORIES_PLAY or the
 * marker), unpacks and reads it: its game settings are laid over the player's (settings.h, Settings_Override;
 * the language and the picture's included, the host's not), so the game starts as it was recorded. A file made
 * by a newer format, or on the real-time clock, is refused with a notice. Once; Recorder_Init calls it too. */
void Recorder_Prepare(void);
/* Mods_SetRestart's restart (main.c), after Recorder_Prepare: a mod refused for memory as it is applied
 * restarts the game once without it. Not a start that took a replay to play (the marker or MEMORIES_PLAY): the
 * restart would lose it, so -1 and the mod goes off in place. A start that took a recording from boot
 * (replays/next-record.txt) puts the marker back first, so the restarted game records from its first frame with
 * the mod left out at the scan. Does not return when the game restarts. */
int Recorder_RestartForMods(void);
/* main.c, once the cards are built, when Mods_RefusedInPlace says a mod went off in place: its cards may be in
 * the list while the recording's mods would not name it, so a recording from boot this start took is not made
 * (it could not be played back), with a notice. Nothing of it is on the disk yet. */
void Recorder_ModsRefusedInPlace(void);
/* ResetCallback: read MEMORIES_PLAY's file, open MEMORIES_RECORD's. */
void Recorder_Init(void);
/* run_vblank, before anything reads the pads: the bits from every source
 * and the Japanese-buttons-exempt part of them, by pad, and whether pad 2
 * is connected. Playing, they are replaced by the file's. Signal-safe. */
void Recorder_Pads(uint16_t bits[2], uint16_t fixed[2], int *pad2_connected);
/* Right after it, the same of the buttons that scripts keep from the game (yfm.input.take), by pad: recorded, or replaced by
 * the file's, as a script may have gone by what no recording holds, the keyboard or an open menu. */
void Recorder_PadsTaken(uint16_t taken[2]);
/* A mod's host->pad: while playing, the bits the last VBlank was given
 * (what the live pad read between two VBlanks when recorded); else `live`. */
uint16_t Recorder_HostPad(int port, uint16_t live);
/* The deck slot screen's pad (deck_menu.c), pad 1: while a recording or a
 * play runs, 1 with the bits and the Japanese-buttons-exempt part the last
 * VBlank was given by Recorder_Pads, which are what the I lines hold, so
 * the screen answers a recording's pads and not the viewer's keys; the
 * screen then ignores the pointer too. Nothing at all (0 bits) until the
 * start state is in, as the game gets. Otherwise 0, and the screen reads
 * the controller itself. */
int Recorder_DeckScreenPad(uint16_t *bits, uint16_t *fixed);
/* The end of VSync(0), with the presented frame count. A recording writes its H line here (a play of a player's
 * replay compares it with the file's: it parts from the recording with one notice, a mark over the picture and a
 * line in the log, and plays on; MEMORIES_REPLAY_CHECK_EVERY=N compares every N-th recorded frame only, 0 none), and
 * then the A and P lines of what was asked for since the last point and does it; a play does the file's. */
void Recorder_Point(unsigned frame);
/* Every presented frame, ahead of the wait for the VBlank (libetc.c): only the tests' MEMORIES_REPLAY_HOLD_AT, which
 * sets a game setting or stops the recording there, between two safe points, as the menu would. */
void Recorder_Frame(unsigned frame);
/* F6, Game > Deck slots, MEMORIES_DECKS_AT: the deck slots are opened (DeckMenu_Request), at the next Recorder_Point
 * while recording (the line is written there), at once when nothing runs, and not at all while a replay plays: the
 * viewer's keys are not the recording's. The one entry for all of them. */
void Recorder_DeckSlots(void);
/* Where a replay in play stands against its recording: 0 none, 1 playing, 2 parted (from `*frame`). hud.c's red
 * mark, and the control channel's `info`. */
int Recorder_ReplayState(unsigned *frame);
/* The control channel's `seek F` (notes/replays.md, "Jumping in a replay"), from Control_Point: a player's replay in
 * play jumps to frame F of its own numbering (the H lines'). -1 refused, with why; 0 it is there already (the point
 * just passed is at F, or past the end it is clamped to); 1 it runs to the target, and Recorder_SeekLanded says when
 * it is there; 2 F is before the first checkpoint of a play from boot: the play restarts for it (the caller says so,
 * then calls Recorder_SeekRestart with Recorder_SeekRestartFrame). Does not return when a checkpoint loads: the game
 * resumes in the checkpoint's VSync caller, with the recorder's statics and the play's files (D4) set before the load,
 * and lands at a later point. In the game a restart started, the same F is the jump the restart began: 1 while it runs,
 * 0 once it has landed. -3: not now (this VSync is not a state point, or the play has not begun): the same seek can be
 * asked at a later point. Main thread. */
int Recorder_Seek(unsigned frame, char *why, size_t why_size);
/* The replay remote (replay_remote.h) asks the next Recorder_Seek: the seek is marked the remote's (a press during it may
 * move its target: Recorder_SeekRetarget). */
void Recorder_SeekByRemote(void);
/* A running seek that runs on with no load (forward into ground not played yet, the remote's): its target moves to `frame`
 * when that is past the frame the play is at (clamped to the end). 1 moved, 0 not (no such seek, or `frame` is not past
 * here). */
int Recorder_SeekRetarget(unsigned frame);
/* Start pressed during a running seek: the rate it lands at flips between paused and the viewer's speed (the live clock is
 * the run's). 1 when a seek runs, else 0. */
int Recorder_SeekToggleLandPause(void);
/* What the remote needs of the play (one read, at a point or from the window). */
typedef struct {
    int player;          /* a player's replay was played in this game (MEMORIES_PLAY of a .yfmreplay, next.txt) */
    int playing;         /* it is playing now (not at its end, not stopped) */
    int ended;           /* at its end, the game the viewer's (kept for a seek back) */
    int stopped;         /* a host action, a start state that did not load or a failed restart stopped it: no jump */
    int begun;           /* its first point has passed (a play from here: its start state is in) */
    int recorded;        /* the play is also recorded (MEMORIES_RECORD): no jump */
    int from_state;      /* it began at a start state (no restart: the start state is the first checkpoint) */
    int jumps_off;       /* no checkpoints (MEMORIES_REPLAY_CHECKPOINT_EVERY=0, or none could be saved three times) */
    int from_marker;     /* this game took replays/next.txt (a restart: MEMORIES_REPLAY_REMOTE_AT is not pressed again) */
    unsigned index, frame;          /* the last point's VBlank and frame, in the play's numbering */
    int has_end;
    unsigned end_index, end_frame;  /* the file's end */
    int seek_active, seek_remote, seek_runs_on;  /* a seek runs; the remote asked it; with no load, from here forward */
    unsigned seek_target;           /* its target frame */
    int seek_floor;                 /* a play from here whose start state could not be kept: the earliest frame a jump reaches */
    unsigned floor_frame;
} RecorderPlay;
void Recorder_Play(RecorderPlay *play);
/* The play's clock (replay_seek.h, ReplaySeek_Clock): its recording's H lines read once, the first time it is asked, as
 * VBlank and frame pairs. NULL and 0 when it has none, or they are out of order (the remote then takes a frame a VBlank). */
const uint32_t (*Recorder_PlayClock(unsigned *count))[2];
/* A seek that ran (Recorder_Seek gave 1, or loaded): 1 once it has landed, with where in the replay's numbering (the
 * H lines' frame and VBlank) and how many of the play's files its load could not put back (D4: they were left as they
 * were, and the log names the first); -1 when a host action ended the play while it ran, with where it stopped and why;
 * 0 while it runs. Each landing is said once. */
int Recorder_SeekLanded(unsigned *frame, unsigned *vblank, unsigned *files_failed, char *why, size_t why_size);
/* Recorder_Seek gave 2: the frame it is for. */
unsigned Recorder_SeekRestartFrame(void);
/* The play restarts from boot (D6): replays/next.txt names its file, with `seek <frame>` when `frame` >= 0 (none is "to
 * the start"), and the game restarts as File > Play replay... has it (Platform_RestartGame); a nonzero `control_port`
 * keeps the control channel for the new game on that port (Platform_RestartKeepsControl), which a client asking the jump
 * follows. Does not return when the game restarts; -1 with why (the marker taken back) when it cannot, and the next
 * Recorder_Seek to the same frame is refused with that reason (a client that followed the restart finds this game). */
int Recorder_SeekRestart(long long frame, unsigned control_port, char *why, size_t why_size);
/* A seek runs to its target: the control channel reads nothing meanwhile, as during a step. */
int Recorder_SeekRunning(void);
/* A control client's poke or jump, done at the point Recorder_Point just
 * passed (control.c): kept as a C line. */
void Recorder_Command(const char *line);
/* At run time, from the end of a VSync(0) (a state point): start recording
 * to `path`, a .yfmreplay (packed at the stop) or a plain recording (its
 * start state beside it, `path`.start.state); or stop, which writes the E
 * line (-1 when none ran). Start does not return when it succeeds: the start
 * state is loaded at once and the game resumes in its VSync caller. -1 with
 * why. */
int Recorder_Start(const char *path, char *why, size_t why_size);
int Recorder_Stop(void);
/* A player's recording is packed into its .yfmreplay on a thread of its own
 * once it stops (replay_file.h): Recorder_Stop, F8 and a host action that ends
 * a recording return at once, and the notice ("Replay saved", or why not)
 * comes when the pack is done. This waits, bounded (30 s), for the packs under
 * way and tells how they ended. Stopping the game does it (atexit), and so does
 * anything that restarts it (Recorder_BeforeRestart); the control channel's
 * `record stop` does it before its "ok", so a client that gets the "ok" finds
 * the file whole. 1 when no pack runs now, 0 when the wait ran out (the pack
 * goes on: `record stop` then answers "err ... still being packed"). Main
 * thread. MEMORIES_REPLAY_PACK_WAIT_MS (ms) sets the bound and
 * MEMORIES_REPLAY_PACK_HOLD_MS holds each pack's thread that long before it
 * starts: for the tests. */
int Recorder_FinishPacking(void);
int Recorder_Recording(void);
/* Game > Record replay: a new .yfmreplay in the user folder's replays/,
 * started at the next state point. Main thread. */
void Recorder_RequestStart(void);
/* Game > Record replay from boot... and the client's `record_boot PATH`: the
 * game restarts and records from its first frame, so the .yfmreplay holds no
 * start state (the player's progress is still copied in). Request names the
 * file (PATH, a .yfmreplay, or NULL for a new one in the user folder's
 * replays/) and leaves it for the next start: 0, or -1 with why. Restart
 * then restarts the game (Platform_RestartGame); it returns only when that
 * failed, -1 with why, the request taken back (ReplayFile_DropNextRecord).
 * Under the Windows monitor the game ends before the restart is tried (the
 * monitor starts the new one), so Restart does not return even when it will
 * fail; the monitor takes the request back then (monitor.c, restart_failed).
 * Main thread. */
int Recorder_BootRequest(const char *path, char *why, size_t why_size);
int Recorder_BootRestart(char *why, size_t why_size);
/* A player's replay is playing (or has ended, the game paused). */
int Recorder_PlayingReplay(void);
/* Whether the state being loaded is a checkpoint of a jump inside the replay with no script's work under way as it was made; not
 * the start state. */
int Recorder_JumpLoads(void);
/* The game's pads are a recording's (a play of any kind, up to its end or a stop) or are recorded: what the port
 * does with them must not depend on anything the file does not hold (a notice shown, title_menu.c). */
int Recorder_PadsInReplay(void);
/* Something a replay cannot hold is about to happen (`what`, a phrase that
 * starts a sentence: "Load state"): a player's recording stops before it,
 * a player's replay stops playing; both with a notice. Main thread. */
void Recorder_HostAction(const char *what);
/* Platform_RestartGame, before it ends this process: a recording ends and
 * is saved, as atexit would have it. */
void Recorder_BeforeRestart(void);
/* File > Play replay...: whether the replay `file` was made with mods this game does not have (a look-only mod
 * does not count) or in a language it has no text for, and if so, the sentence for the question that is asked
 * before the game restarts into it, in `text`: 1, else 0 and `text` empty. Reads replay.json only (an older
 * file, or one that cannot be read, has nothing to say). Main thread. */
int Recorder_PlayWarning(const char *file, char *text, size_t size);
/* A notice for the player in the recorder's queue (the menu shows it, and the log has it as a line). */
void Recorder_Notify(const char *title, const char *text);
/* The notice the recorder has for the player, once: 1 with it, else 0. */
int Recorder_TakeNotice(char *title, size_t title_size, char *text, size_t text_size);
/* Whether one is waiting (a pack that ended is told first), for a window that repaints its menu only when asked:
 * the notice is taken where the menu is drawn, so the window asks for that (sdl.c). The game's thread only. */
int Recorder_NoticeWaiting(void);

#endif
