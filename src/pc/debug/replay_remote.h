#ifndef MEMORIES_PC_DEBUG_REPLAY_REMOTE_H
#define MEMORIES_PC_DEBUG_REPLAY_REMOTE_H
/* The replay remote (notes/replays.md, "Jumping in a replay", S3 of #523): while a player's replay plays, the viewer's own
 * pad drives the play instead of the game, which plays the recording's.
 *
 *   Left / Right   back / forward 10 s of game time (held: again every 0.25 s)
 *   L1 / R1        back / forward 60 s
 *   L2             to the start
 *   Start          pause / play (as P)
 *   Select         show / hide the timeline strip
 *   Cross          one frame, while paused (as .)
 *
 * The pad is the window's own devices only (the keyboard, controllers and the touch pad as ControlsRuntime reads them:
 * Platform_DevicePad), never MEMORIES_INPUT or a control client's `pad`, and nothing in a headless run. The tests press it
 * with MEMORIES_REPLAY_REMOTE_AT; File > Replay's rows press it from the menu. A press is queued and applied at the next
 * state point (ReplayRemote_Point, after Recorder_Point): a jump needs one. Presses during a running jump move its target
 * (a run forward with no load) or wait for its landing; they never cut it short, as a host action does. Everything it keeps
 * is in statics: a jump's load does not return, and a press waiting for the landing must outlive it. Off on Android until
 * replays come there (A1). */
#include <stdint.h>

/* What a press does. */
enum {
    REPLAY_REMOTE_BACK,           /* Left: 10 s back */
    REPLAY_REMOTE_FORWARD,        /* Right: 10 s forward */
    REPLAY_REMOTE_BACK_LONG,      /* L1: 60 s back */
    REPLAY_REMOTE_FORWARD_LONG,   /* R1: 60 s forward */
    REPLAY_REMOTE_TO_START,       /* L2 */
    REPLAY_REMOTE_PAUSE,          /* Start */
    REPLAY_REMOTE_STRIP,          /* Select */
    REPLAY_REMOTE_STEP,           /* Cross, while paused */
    REPLAY_REMOTE_KINDS
};

#define REPLAY_REMOTE_SHORT_VBLANKS 600u    /* 10 s of game time at 60 VBlanks a second */
#define REPLAY_REMOTE_LONG_VBLANKS 3600u    /* 60 s */
#define REPLAY_REMOTE_REPEAT_MS 250u        /* a held Left or Right presses again this often */
#define REPLAY_REMOTE_STRIP_MS 3000u        /* the strip stays this long after a press or a jump */
#define REPLAY_REMOTE_AT_MAX 16

/* --- Pure parts (pc_replay_remote_unit) ------------------------------------------------------------------------- */

/* A press's name in MEMORIES_REPLAY_REMOTE_AT (left, right, l1, r1, l2, start, select, cross), or -1. */
int ReplayRemote_Kind(const char *name, int length);
const char *ReplayRemote_KindName(int kind);
/* The button's name as the player knows it ("Left", "L1"...), for the log. */
const char *ReplayRemote_ButtonName(int kind);

typedef struct { unsigned frame; int kind; } ReplayRemoteAt;
/* MEMORIES_REPLAY_REMOTE_AT=<frame>:<button>[,<frame>:<button>...]: up to `max` entries into `out`, in the order given;
 * the count, or -1 when the text does not parse (nothing is taken then). */
int ReplayRemote_ParseAt(const char *text, ReplayRemoteAt *out, int max);

/* The pad's edges: which presses `bits` (the pad's wire bits, active high) makes against the bits of the last call, at
 * `now_ms`. Left and Right held press again every REPLAY_REMOTE_REPEAT_MS; Cross is a press only while `paused`. A bit
 * set per press kind (1 << REPLAY_REMOTE_...). */
typedef struct { uint16_t held; uint64_t repeat_due_ms; uint16_t repeat_armed; /* the arrows that may repeat */ } ReplayRemotePad;
unsigned ReplayRemote_Edges(ReplayRemotePad *pad, uint16_t bits, uint64_t now_ms, int paused);
/* The remote takes the pad (it was the game's, or a menu's, a moment ago): `bits` held now are no press, and a held arrow
 * does not repeat until it is pressed again. */
void ReplayRemote_PadTaken(ReplayRemotePad *pad, uint16_t bits);
/* The pad's wire bits of a set of presses (1 << REPLAY_REMOTE_...): the buttons the remote took, which the game must not
 * see while they stay held (ReplayRemote_GameMask). */
uint16_t ReplayRemote_Bits(unsigned presses);

/* The VBlank a jump goes to: `from` moved by `delta` VBlanks, kept within 0 and `end` (no end: `end` 0, only 0 holds). */
unsigned ReplayRemote_Goal(unsigned from, long long delta, unsigned end);

/* The H lines' record of a play: VBlank and frame pairs in the order of the file (the frames of a play only grow, and so
 * do its VBlanks). The frame at VBlank `vblank`: the first pair's at or after it, or, past the last, the last's plus
 * the VBlanks beyond it; 0 pairs: `vblank` itself. And its inverse: the VBlank of the first pair whose frame is at or
 * after `frame`. */
unsigned ReplayRemote_FrameAt(const uint32_t (*pairs)[2], unsigned count, unsigned vblank);
unsigned ReplayRemote_VBlankAt(const uint32_t (*pairs)[2], unsigned count, unsigned frame);

/* "m:ss" (or "h:mm:ss") of `vblanks` at 60 a second. */
void ReplayRemote_Clock(unsigned vblanks, char *out, unsigned size);


/* --- The game ---------------------------------------------------------------------------------------------------- */

/* The window's event pump, after the host actions: the devices' bits (Platform_DevicePad), unless `blocked` (a menu, a
 * notice or a panel is up: the pad is theirs). 1 when the strip changed since the last poll: the window repaints its
 * overlay (a paused one repaints only when told). */
int ReplayRemote_Poll(int blocked);
/* Recorder_Frame, at each presented frame of the play (its own numbering): MEMORIES_REPLAY_REMOTE_AT's presses. */
void ReplayRemote_Frame(unsigned frame);
/* At the end of VSync(0), after Recorder_Point (the state point): what is queued is applied, or waits for a later one. */
void ReplayRemote_Point(void);
/* A press from File > Replay (the same as the pad's). */
void ReplayRemote_Press(int kind, const char *source);
/* The remote works now: a player's replay plays (or rests paused at its end) and nothing stopped it. Not on Android. */
int ReplayRemote_On(void);
/* The pad bits the game must not see now: buttons the remote took (a press it acted on) and that are still held. At the
 * end of a play the game reads the viewer's pad again, and a Start that unpaused, a Cross that stepped or an arrow that
 * jumped would else reach it as the game's own press (Recorder_Pads clears them). 0 when there are none. */
uint16_t ReplayRemote_GameMask(void);

/* The timeline strip (hud.c draws it): 0 when it is not shown (it is for REPLAY_REMOTE_STRIP_MS after a press or a jump,
 * while a jump runs and while the play is paused, unless Select hid it; Select can also keep it). `elapsed` and `total`
 * are VBlanks of the play; `heading` where a running jump goes (VBlanks), or -1. */
typedef struct { unsigned elapsed, total; long long heading; int paused; } ReplayRemoteStrip;
int ReplayRemote_Strip(ReplayRemoteStrip *strip);
/* Changes whenever what the strip shows does (part of Hud_OtherSignature). */
unsigned ReplayRemote_StripSignature(void);

#endif
