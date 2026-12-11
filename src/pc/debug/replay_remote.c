/* The replay remote (replay_remote.h). */
#define _POSIX_C_SOURCE 200809L /* clock_gettime, under -std=c11 on glibc */
#include "replay_remote.h"
#include "replay_strip.h"
#ifndef MEMORIES_REPLAY_REMOTE_PURE
#include "pc/compat/fs.h"   /* getenv: UTF-8 on Windows (pc_utf8_paths) */
#include "recorder.h"
#include "control.h"
#include "pc/guest/state.h"
#include "pc/platform/platform.h"
#include "pc/platform/settings.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The pad's wire bits (controls.h, CTRL_DEST_*). */
enum {
    BIT_SELECT = 0x0001, BIT_START = 0x0008, BIT_RIGHT = 0x0020, BIT_LEFT = 0x0080, BIT_L2 = 0x0100, BIT_L1 = 0x0400,
    BIT_R1 = 0x0800, BIT_CROSS = 0x4000
};

static const struct { const char *key, *button; } names[REPLAY_REMOTE_KINDS] = {
    [REPLAY_REMOTE_BACK] = {"left", "Left"},          [REPLAY_REMOTE_FORWARD] = {"right", "Right"},
    [REPLAY_REMOTE_BACK_LONG] = {"l1", "L1"},         [REPLAY_REMOTE_FORWARD_LONG] = {"r1", "R1"},
    [REPLAY_REMOTE_TO_START] = {"l2", "L2"},          [REPLAY_REMOTE_PAUSE] = {"start", "Start"},
    [REPLAY_REMOTE_STRIP] = {"select", "Select"},     [REPLAY_REMOTE_STEP] = {"cross", "Cross"},
};

int ReplayRemote_Kind(const char *name, int length)
{
    int kind;
    for (kind = 0; kind < REPLAY_REMOTE_KINDS; kind++) {
        const char *key = names[kind].key;
        int i;
        if ((int)strlen(key) != length) continue;
        for (i = 0; i < length; i++) {
            char c = name[i];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c != key[i]) break;
        }
        if (i == length) return kind;
    }
    return -1;
}

const char *ReplayRemote_KindName(int kind) { return kind >= 0 && kind < REPLAY_REMOTE_KINDS ? names[kind].key : "?"; }
const char *ReplayRemote_ButtonName(int kind) { return kind >= 0 && kind < REPLAY_REMOTE_KINDS ? names[kind].button : "?"; }

int ReplayRemote_ParseAt(const char *text, ReplayRemoteAt *out, int max)
{
    int count = 0;
    if (!text) return 0;
    while (*text) {
        char *end;
        unsigned long frame;
        const char *name;
        int length = 0, kind;
        if (*text < '0' || *text > '9') return -1;
        frame = strtoul(text, &end, 10);
        if (*end != ':' || frame > 0xFFFFFFFEul) return -1;
        name = end + 1;
        while (name[length] && name[length] != ',') length++;
        kind = ReplayRemote_Kind(name, length);
        if (kind < 0 || count >= max) return -1;
        out[count].frame = (unsigned)frame;
        out[count].kind = kind;
        count++;
        text = name + length;
        if (*text == ',') text++;
    }
    return count;
}

unsigned ReplayRemote_Edges(ReplayRemotePad *pad, uint16_t bits, uint64_t now_ms, int paused)
{
    const uint16_t fresh = (uint16_t)(bits & ~pad->held);
    const uint16_t arrows = (uint16_t)(bits & (BIT_LEFT | BIT_RIGHT));
    unsigned presses = 0;
    if (fresh & BIT_LEFT) presses |= 1u << REPLAY_REMOTE_BACK;
    if (fresh & BIT_RIGHT) presses |= 1u << REPLAY_REMOTE_FORWARD;
    if (fresh & BIT_L1) presses |= 1u << REPLAY_REMOTE_BACK_LONG;
    if (fresh & BIT_R1) presses |= 1u << REPLAY_REMOTE_FORWARD_LONG;
    if (fresh & BIT_L2) presses |= 1u << REPLAY_REMOTE_TO_START;
    if (fresh & BIT_START) presses |= 1u << REPLAY_REMOTE_PAUSE;
    if (fresh & BIT_SELECT) presses |= 1u << REPLAY_REMOTE_STRIP;
    if ((fresh & BIT_CROSS) && paused) presses |= 1u << REPLAY_REMOTE_STEP;
    /* Held: again every REPEAT_MS, counted from the press (a fresh arrow starts the count over). Only an arrow pressed
     * while this pad was the remote's repeats, each on its own (ReplayRemote_PadTaken): one held as it came on never does,
     * whatever the other arrow does. */
    pad->repeat_armed = (uint16_t)((pad->repeat_armed | (fresh & arrows)) & arrows);
    if (fresh & arrows) {
        pad->repeat_due_ms = now_ms + REPLAY_REMOTE_REPEAT_MS;
    } else if ((arrows & pad->repeat_armed) && now_ms >= pad->repeat_due_ms) {
        if (arrows & pad->repeat_armed & BIT_LEFT) presses |= 1u << REPLAY_REMOTE_BACK;
        if (arrows & pad->repeat_armed & BIT_RIGHT) presses |= 1u << REPLAY_REMOTE_FORWARD;
        pad->repeat_due_ms = now_ms + REPLAY_REMOTE_REPEAT_MS;
    }
    pad->held = bits;
    return presses;
}

void ReplayRemote_PadTaken(ReplayRemotePad *pad, uint16_t bits)
{
    pad->held = bits;          /* what is held as the remote takes the pad is no press */
    pad->repeat_armed = 0;     /* ...nor a repeat */
}

uint16_t ReplayRemote_Bits(unsigned presses)
{
    static const uint16_t bit[REPLAY_REMOTE_KINDS] = {
        [REPLAY_REMOTE_BACK] = BIT_LEFT, [REPLAY_REMOTE_FORWARD] = BIT_RIGHT, [REPLAY_REMOTE_BACK_LONG] = BIT_L1,
        [REPLAY_REMOTE_FORWARD_LONG] = BIT_R1, [REPLAY_REMOTE_TO_START] = BIT_L2, [REPLAY_REMOTE_PAUSE] = BIT_START,
        [REPLAY_REMOTE_STRIP] = BIT_SELECT, [REPLAY_REMOTE_STEP] = BIT_CROSS};
    uint16_t bits = 0;
    int kind;
    for (kind = 0; kind < REPLAY_REMOTE_KINDS; kind++)
        if (presses >> kind & 1u) bits = (uint16_t)(bits | bit[kind]);
    return bits;
}

unsigned ReplayRemote_Goal(unsigned from, long long delta, unsigned end)
{
    long long goal = (long long)from + delta;
    if (goal < 0) goal = 0;
    if (goal > (long long)end) goal = end;
    return (unsigned)goal;
}

/* No end known (no E line, no H lines): no limit but the numbers' own; Recorder_Seek clamps to the end it finds. */
#define NO_END 0xFFFFFFFEu

/* The first pair whose column `column` is at or after `value` (count when none). */
static unsigned first_at(const uint32_t (*pairs)[2], unsigned count, int column, unsigned value)
{
    unsigned low = 0, high = count;
    while (low < high) {
        unsigned middle = low + (high - low) / 2;
        if (pairs[middle][column] < value) low = middle + 1;
        else high = middle;
    }
    return low;
}

/* `value` of column `from` to the other column, linear between the pairs around it (the H lines are every presented
 * frame, so that is exact but for a file that has left some out). */
static unsigned convert(const uint32_t (*pairs)[2], unsigned count, int from, unsigned value)
{
    const int to = !from;
    unsigned at;
    unsigned long long a0, a1, b0, b1;
    if (!count) return value;
    at = first_at(pairs, count, from, value);
    if (at == count) {
        const unsigned long long past = (unsigned long long)pairs[count - 1][to] + (value - pairs[count - 1][from]);
        return past > 0xFFFFFFFEull ? 0xFFFFFFFEu : (unsigned)past;
    }
    if (pairs[at][from] == value || at == 0) return pairs[at][to];
    a0 = pairs[at - 1][from];
    a1 = pairs[at][from];
    b0 = pairs[at - 1][to];
    b1 = pairs[at][to];
    /* Pairs that do not both grow (Recorder_PlayClock keeps none): the later one, not a wrapped difference. */
    if (b1 < b0 || a1 <= a0) return (unsigned)b1;
    /* Rounded up: the first point at or after it. */
    return (unsigned)(b0 + ((value - a0) * (b1 - b0) + (a1 - a0) - 1) / (a1 - a0));
}

unsigned ReplayRemote_FrameAt(const uint32_t (*pairs)[2], unsigned count, unsigned vblank)
{ return convert(pairs, count, 0, vblank); }

unsigned ReplayRemote_VBlankAt(const uint32_t (*pairs)[2], unsigned count, unsigned frame)
{ return convert(pairs, count, 1, frame); }

void ReplayRemote_Clock(unsigned vblanks, char *out, unsigned size)
{
    const unsigned seconds = vblanks / 60u;
    if (!size) return;
    if (seconds >= 3600u)
        snprintf(out, size, "%u:%02u:%02u", seconds / 3600u, seconds / 60u % 60u, seconds % 60u);
    else
        snprintf(out, size, "%u:%02u", seconds / 60u, seconds % 60u);
}

#ifndef MEMORIES_REPLAY_REMOTE_PURE

/* Everything the remote keeps: statics, as the recorder's (a jump's load does not return; on arm64 they are not in a state,
 * and on x86 a load restores the guest's memory, not these). */
static struct {
    int at_read;                         /* MEMORIES_REPLAY_REMOTE_AT was read */
    ReplayRemoteAt at[REPLAY_REMOTE_AT_MAX];
    int at_count, at_next;
    ReplayRemotePad pad;
    int pad_on;                          /* the remote had the pad at the last poll */
    /* The queue: one jump, the presses since it was asked added up. */
    int pending;                         /* 0 none; 1 to `goal`; 2 to the start */
    unsigned goal;                       /* VBlanks of the play */
    int pending_kind;                    /* the last press, for the log */
    unsigned queued_frame, presses;      /* where the first was pressed, and how many are in it */
    int waiting_told;
    /* Refusals told to the player once a play (each also logs a line every time). */
    int told_off, told_recorded, told_other;
    /* The strip. */
    int strip_mode;                      /* 0 by itself, 1 shown (Select), -1 hidden (Select) */
    uint64_t strip_until_ms;
    int seek_was_active;
    volatile uint16_t taken;             /* buttons the remote acted on and still held: not the game's (ReplayRemote_GameMask) */
} remote;

static uint64_t now_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}

static int headless(void)
{
    const char *value = getenv("MEMORIES_HEADLESS");
    return value && *value && strcmp(value, "0");
}

static int is_on(const RecorderPlay *play)
{
#ifdef __ANDROID__
    (void)play;
    return 0;   /* replays play there, but do not jump yet (Recorder_Seek): no remote */
#else
    /* At its end the game is the viewer's: the remote has the pad only while the game is paused there (the end's pause, or
     * a later one). Before the play's first point (a play from here whose start state is not in yet, or was just loaded
     * again by a jump to the start) presses are taken and wait for it (ReplayRemote_Point). */
    return play->player && !play->stopped && (play->playing || (play->ended && Platform_ClockRate() == 0));
#endif
}

int ReplayRemote_On(void)
{
    RecorderPlay play;
    Recorder_Play(&play);
    return is_on(&play);
}

/* The play's own clock: the H lines' pairs (Recorder_PlayClock), or a frame a VBlank. */
static unsigned frame_at(unsigned vblank)
{
    unsigned count;
    const uint32_t (*pairs)[2] = Recorder_PlayClock(&count);
    return ReplayRemote_FrameAt(pairs, count, vblank);
}

static unsigned vblank_at(unsigned frame)
{
    unsigned count;
    const uint32_t (*pairs)[2] = Recorder_PlayClock(&count);
    return ReplayRemote_VBlankAt(pairs, count, frame);
}

/* The play's end in VBlanks: its E line's, else its last H line's; `known` 0 when it has neither (the strip then counts to
 * here, and a jump forward is not held back: Recorder_Seek clamps it to the end it finds). */
static unsigned end_vblank(const RecorderPlay *play, int *known)
{
    unsigned count;
    const uint32_t (*pairs)[2];
    *known = 1;
    if (play->has_end) return play->end_index;
    pairs = Recorder_PlayClock(&count);
    if (count) return pairs[count - 1][0];
    *known = 0;
    return play->index;
}

static unsigned jump_end(const RecorderPlay *play)
{
    int known;
    const unsigned end = end_vblank(play, &known);
    return known ? end : NO_END;
}

/* For REPLAY_REMOTE_STRIP_MS from now. `unhide`: a press shows a strip Select hid; a jump that only runs does not. */
static void show_strip(int unhide)
{
    if (unhide && remote.strip_mode < 0) remote.strip_mode = 0;
    remote.strip_until_ms = now_ms() + REPLAY_REMOTE_STRIP_MS;
}

uint16_t ReplayRemote_GameMask(void) { return remote.taken; }

/* A refusal: one line each time, the notice once a play for each reason. */
static void refuse(int kind, int *told, const char *text)
{
    fprintf(stderr, "memories-pc: replay: remote: %s refused: %s\n", ReplayRemote_ButtonName(kind), text);
    if (*told) return;
    *told = 1;
    Recorder_Notify("Replay jump", text);
}

static const char OFF_TEXT[] = "Jumps are off in this play: it keeps no checkpoints (MEMORIES_REPLAY_CHECKPOINT_EVERY=0, or "
                               "the game could not save its state). The other buttons of the remote still work.";
static const char RECORDED_TEXT[] = "Jumps are off in this play: it is also being recorded (MEMORIES_RECORD), and a jump would "
                                    "leave a hole in that recording. The other buttons of the remote still work.";

static void queue_jump(int kind, const RecorderPlay *play)
{
    if (play->recorded) {
        refuse(kind, &remote.told_recorded, RECORDED_TEXT);
        return;
    }
    /* Off: no jump, but "to the start" of a play from boot is the restart, which needs no checkpoint. */
    if (play->jumps_off && !(kind == REPLAY_REMOTE_TO_START && !play->from_state)) {
        refuse(kind, &remote.told_off, OFF_TEXT);
        return;
    }
    if (!remote.pending) {
        remote.queued_frame = play->frame;
        remote.presses = 0;
        remote.waiting_told = 0;
    }
    remote.presses++;
    remote.pending_kind = kind;
    if (kind == REPLAY_REMOTE_TO_START) {
        remote.pending = 2;
        remote.goal = 0;
    } else {
        const long long step = kind == REPLAY_REMOTE_BACK ? -(long long)REPLAY_REMOTE_SHORT_VBLANKS
                             : kind == REPLAY_REMOTE_FORWARD ? (long long)REPLAY_REMOTE_SHORT_VBLANKS
                             : kind == REPLAY_REMOTE_BACK_LONG ? -(long long)REPLAY_REMOTE_LONG_VBLANKS
                             : (long long)REPLAY_REMOTE_LONG_VBLANKS;
        /* From what is asked already: the queue's goal, else the running jump's target, else here. */
        const unsigned from = remote.pending ? remote.goal : play->seek_active ? vblank_at(play->seek_target) : play->index;
        remote.goal = ReplayRemote_Goal(from, step, jump_end(play));
        remote.pending = 1;
    }
    fprintf(stderr, "memories-pc: replay: remote: %s at frame %u: %s VBlank %u (%u press%s queued)\n",
            ReplayRemote_ButtonName(kind), play->frame, remote.pending == 2 ? "to the start," : "to", remote.goal,
            remote.presses, remote.presses == 1 ? "" : "es");
    /* Paused (the game waits inside a frame, at no state point): one frame step brings the next point, where it is applied
     * (ReplayRemote_Point), and the jump lands paused. */
    if (Platform_ClockRate() == 0 && !play->seek_active && !headless()) Platform_StepFrame();
}

static void press(int kind, const char *source)
{
    RecorderPlay play;
    Recorder_Play(&play);
    if (!is_on(&play) || kind < 0 || kind >= REPLAY_REMOTE_KINDS) return;
    fprintf(stderr, "memories-pc: replay: remote: %s pressed (%s) at frame %u VBlank %u\n", ReplayRemote_ButtonName(kind), source,
            play.frame, play.index);
    switch (kind) {
    case REPLAY_REMOTE_PAUSE:
        /* As P; while a jump runs (the control channel's too), the rate it lands at (the live clock is the run's). */
        if (!Recorder_SeekToggleLandPause())
            Platform_SetClockRate(Platform_ClockRate() == 0 ? Settings_Get(SET_SPEED) : 0);
        /* A jump asked in the same moment (an arrow and Start together) is not left waiting for the pause to end. */
        if (remote.pending && Platform_ClockRate() == 0 && !play.seek_active && !headless()) Platform_StepFrame();
        show_strip(1);
        break;
    case REPLAY_REMOTE_STEP:
        /* As `.`: only a real pause holds the game (a headless one, or one a client holds, runs on). */
        if (Platform_ClockRate() == 0 && !headless()) Platform_StepFrame();
        break;
    case REPLAY_REMOTE_STRIP:
        remote.strip_mode = ReplayRemote_Strip(NULL) ? -1 : 1;
        break;
    default:
        queue_jump(kind, &play);
        show_strip(1);
        break;
    }
}

void ReplayRemote_Press(int kind, const char *source) { press(kind, source ? source : "the menu"); }

int ReplayRemote_Poll(int blocked)
{
#ifndef __ANDROID__
    static unsigned shown;   /* the strip's signature at the last poll */
    unsigned presses, now;
    uint16_t bits, held;
    int kind, on;
    if (headless()) return 0;   /* no devices, no window */
    on = !blocked && ReplayRemote_On();
    held = Platform_DevicePad();
    remote.taken &= held;       /* a button the remote took is the game's again once let go */
    bits = on ? held : 0;
    /* What was held as the remote came on is not a press (the pad was the game's a moment ago, or a menu's). */
    if (on && !remote.pad_on) ReplayRemote_PadTaken(&remote.pad, bits);
    remote.pad_on = on;
    presses = ReplayRemote_Edges(&remote.pad, bits, now_ms(), Platform_ClockRate() == 0);
    remote.taken |= ReplayRemote_Bits(presses);
    for (kind = 0; kind < REPLAY_REMOTE_KINDS; kind++)
        if (presses >> kind & 1u) press(kind, "the pad");
    /* A paused window repaints only when told: the strip shown, hidden or changed (a press here, a REMOTE_AT or menu
     * press, a pause, the 3 s running out) is a repaint. */
    now = ReplayRemote_StripSignature();
    if (now == shown) return 0;
    shown = now;
    return 1;
#else
    (void)blocked;
    return 0;
#endif
}

void ReplayRemote_Frame(unsigned frame)
{
    if (!remote.at_read) {
        const char *text = getenv("MEMORIES_REPLAY_REMOTE_AT");
        RecorderPlay play;
        remote.at_read = 1;
        if (!text || !*text) return;
        Recorder_Play(&play);
        if (play.from_marker) {
            /* A restart (the remote's own L2, or a jump before the first checkpoint): its presses were the first game's,
             * and an L2 among them would restart the play for ever. */
            fprintf(stderr, "memories-pc: replay: remote: MEMORIES_REPLAY_REMOTE_AT is not pressed in a game started by a "
                            "restart (replays/next.txt)\n");
            return;
        }
        remote.at_count = ReplayRemote_ParseAt(text, remote.at, REPLAY_REMOTE_AT_MAX);
        if (remote.at_count < 0) {
            remote.at_count = 0;
            fprintf(stderr, "memories-pc: replay: remote: MEMORIES_REPLAY_REMOTE_AT=%.80s is not <frame>:<button>[,...] (left, "
                            "right, l1, r1, l2, start, select, cross; up to %d): nothing is pressed\n", text,
                    REPLAY_REMOTE_AT_MAX);
        }
    }
    /* In order: each at the first frame at or after its own once the one before it has been pressed, at a later frame than
     * that one unless both name the same frame (then they are pressed together). */
    while (remote.at_next < remote.at_count && frame >= remote.at[remote.at_next].frame) {
        const ReplayRemoteAt *at = &remote.at[remote.at_next++];
        press(at->kind, "MEMORIES_REPLAY_REMOTE_AT");
        if (remote.at_next < remote.at_count && remote.at[remote.at_next].frame != at->frame) break;
    }
}

/* The play restarts from boot: `frame` its jump's target, -1 to the start. Does not return when it restarts. */
static void restart(long long frame, int kind)
{
    char why[300], text[400];
    if (frame >= 0)
        fprintf(stderr, "memories-pc: replay: remote: %s: frame %lld is before the first checkpoint: the play restarts from boot "
                        "for it\n", ReplayRemote_ButtonName(kind), frame);
    else
        fprintf(stderr, "memories-pc: replay: remote: %s: the play restarts from boot\n", ReplayRemote_ButtonName(kind));
    if (!Control_RestartPlay(frame, why, sizeof(why))) return;
    /* Recorder_SeekRestart gives the channel no reason for a restart to the start: the player is told here. A failure of
     * the process's start stopped the play (S2c): the remote is off from now on. */
    snprintf(text, sizeof(text), "The replay could not restart from its beginning: %s", why);
    fprintf(stderr, "memories-pc: replay: remote: %s refused: %s\n", ReplayRemote_ButtonName(kind), why);
    Recorder_Notify("Replay jump", text);
}

static void apply(const RecorderPlay *play)
{
    const int kind = remote.pending, button = remote.pending_kind;
    const unsigned goal = remote.goal;
    unsigned frame;
    char why[400];
    int result;
    /* Taken off the queue first: a jump that loads a checkpoint does not return. */
    remote.pending = 0;
    if (kind == 2 && !play->from_state) {
        restart(-1, button);
        return;
    }
    frame = kind == 2 ? 0 : frame_at(goal);
    /* A play from here whose start state could not be kept: the earliest frame a jump reaches (no refusal). */
    if (play->seek_floor && frame < play->floor_frame) frame = play->floor_frame;
    fprintf(stderr, "memories-pc: replay: remote: %s (queued at frame %u, %u press%s) applied at frame %u: a jump to frame %u "
                    "(VBlank %u)\n", ReplayRemote_ButtonName(button), remote.queued_frame, remote.presses,
            remote.presses == 1 ? "" : "es", play->frame, frame, goal);
    Recorder_SeekByRemote();
    result = Recorder_Seek(frame, why, sizeof(why));   /* does not return when it loads */
    switch (result) {
    case 0:
    case 1:
        break;
    case 2:
        restart((long long)Recorder_SeekRestartFrame(), button);
        break;
    case -3:
        /* Not now: back on the queue, for a later point. */
        remote.pending = kind;
        remote.goal = goal;
        fprintf(stderr, "memories-pc: replay: remote: %s waits: %s\n", ReplayRemote_ButtonName(button), why);
        break;
    default:
        refuse(button, &remote.told_other, why);
        break;
    }
}

/* MEMORIES_REPLAY_REMOTE_NOT_POINT=<first>-<last> (tests): the remote takes the points of those frames of the play as no state
 * points, as a VSync called from native code is (Memories_StateAtBoundary). The base game has none in its plays (its gaps
 * between state points are frames that take several VBlanks); a code mod's loop may. Only the remote's wait: the game, its
 * checkpoints and the check are left alone. */
static int not_a_point(unsigned frame)
{
    static int read;
    static unsigned first, last;
    if (!read) {
        const char *text = getenv("MEMORIES_REPLAY_REMOTE_NOT_POINT");
        read = 1;
        if (!text || sscanf(text, "%u-%u", &first, &last) != 2 || last < first) first = 1, last = 0;
    }
    return frame >= first && frame <= last;
}

void ReplayRemote_Point(void)
{
    RecorderPlay play;
    Recorder_Play(&play);
    if (!play.player) return;
    /* The strip stays while a jump runs and REPLAY_REMOTE_STRIP_MS after it lands (a client's jumps too). */
    if (play.seek_active || remote.seek_was_active) show_strip(0);
    remote.seek_was_active = play.seek_active;
    if (!remote.pending) return;
    if (!is_on(&play)) {
        fprintf(stderr, "memories-pc: replay: remote: the jump queued at frame %u is dropped: the remote is off (the replay "
                        "stopped)\n", remote.queued_frame);
        remote.pending = 0;
        return;
    }
    /* The play's first point has not passed yet (its start state is not in, or a jump to it was just loaded): then. A
     * real pause brings it no nearer: step towards it. */
    if (!play.begun) {
        if (Platform_ClockRate() == 0 && !headless()) Platform_StepFrame();
        return;
    }
    if (play.seek_active) {
        /* A press during a jump: a run on with no load (the remote's) moves its target; anything else waits for the
         * landing. Never cut short. */
        if (remote.pending == 1 && play.seek_remote && play.seek_runs_on && Recorder_SeekRetarget(frame_at(remote.goal)))
            remote.pending = 0;
        return;
    }
    if (!Memories_StateAtBoundary() || not_a_point(play.frame)) {
        /* Not a state point (this VSync was called from native code): the next one. A real pause brings none by itself. */
        if (!remote.waiting_told) {
            remote.waiting_told = 1;
            fprintf(stderr, "memories-pc: replay: remote: frame %u is not a state point: the jump waits for one\n", play.frame);
        }
        if (Platform_ClockRate() == 0 && !headless()) Platform_StepFrame();
        return;
    }
    apply(&play);
    /* Asked paused and not applied (it waits): step to the next point. */
    if (remote.pending && Platform_ClockRate() == 0 && !headless()) Platform_StepFrame();
}

int ReplayRemote_Strip(ReplayRemoteStrip *strip)
{
    RecorderPlay play;
    int shown;
    Recorder_Play(&play);
    if (!is_on(&play)) return 0;
    shown = remote.strip_mode > 0 ||
            (remote.strip_mode == 0 && (play.seek_active || remote.pending || Platform_ClockRate() == 0 ||
                                        now_ms() < remote.strip_until_ms));
    if (!shown) return 0;
    if (strip) {
        int known;
        strip->total = end_vblank(&play, &known);
        strip->elapsed = play.index < strip->total ? play.index : strip->total;
        strip->heading = play.seek_active ? (long long)vblank_at(play.seek_target)
                       : remote.pending == 1 ? (long long)remote.goal : remote.pending == 2 ? 0 : -1;
        if (strip->heading > (long long)strip->total) strip->heading = strip->total;
        strip->paused = Platform_ClockRate() == 0;
    }
    return 1;
}

unsigned ReplayRemote_StripSignature(void)
{
    ReplayRemoteStrip strip;
    ReplayStripLayout layout;
    if (!ReplayRemote_Strip(&strip)) return 0;
    /* What is drawn: the time to the second, and the fills to a pixel of the 2D (replay_strip.h). */
    ReplayStrip_Layout(&strip, &layout);
    return ReplayStrip_Hash(&layout);
}

#endif
