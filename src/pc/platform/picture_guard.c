#include "picture_guard.h"
#include <stddef.h>
#include <string.h>

#define WINDOW_US 2000000
#define FRAME_MOST 500000   /* a longer one is a stall, and no more than this of it is time */
#define BEHIND 20           /* a window is behind by a 20th of its time, 5 %: 17.5 ms for a frame of 16.7 */
#define WAITS 4000          /* us a late frame waited for the GPU, on average, that blame it: a Galaxy A22 waits 0.2 to 2.2 ms
                             * when it is in time or its CPU is late, and swaps for 5.5 to 25 when its GPU is. Of the late ones alone: a
                             * driver may let ten frames pass and then wait for them all */
#define SLOW_WINDOWS 10     /* of one mode, 20 seconds */
#define SLOW_COSTS 30       /* good windows a slow one takes back */

enum { ANIMATED_BATTLE = 1, DUEL = 3, CAMPAIGN_MAP = 5 };   /* game/main_modes.h */

const char *PictureGuard_Refuses(int mark, int tried_2x, int picture, int way)
{
    if (tried_2x) return "the last run ended in its first pictures";
    if (mark > 1) return "the last run ended while it drew with it";
    if (!picture) return "no picture pass";
    if (way < 0) return "the samples would not stay in the GPU's tiles";
    return NULL;
}

static void window_begin(PictureGuard *guard)
{
    guard->time_us = guard->due_us = guard->over_us = guard->waited_us = 0;
    guard->frames = guard->late = 0;
}

void PictureGuard_Begin(PictureGuard *guard, unsigned good)
{
    memset(guard, 0, sizeof(*guard));
    guard->good = good;
    guard->mode = -1;
    guard->settle_us = PICTURE_GUARD_SETTLE_START;
}

void PictureGuard_Leave(PictureGuard *guard, unsigned us)
{
    window_begin(guard);
    guard->window = PICTURE_GUARD_NO_WINDOW;
    if (guard->settle_us < us) guard->settle_us = us;
}

int PictureGuard_Frame(PictureGuard *guard, const PictureGuardFrame *frame)
{
    const long long due = (long long)(frame->vblanks ? frame->vblanks : 1) * PICTURE_GUARD_VBLANK;
    const long long took = frame->interval_us < FRAME_MOST ? frame->interval_us : FRAME_MOST;
    const int mode = frame->mode & 31, heavy = mode == ANIMATED_BATTLE || mode == DUEL || mode == CAMPAIGN_MAP;
    long long over = took - due;
    int *score = &guard->score[mode];
    guard->window = PICTURE_GUARD_NO_WINDOW;
    if (mode != guard->mode) {
        guard->mode = mode;
        PictureGuard_Leave(guard, PICTURE_GUARD_SETTLE_SCREEN);
    }
    if (guard->settle_us > 0) {
        guard->settle_us -= took;
        return PICTURE_GUARD_ON;
    }
    /* A frame counts for no more than twice its time: one that stalls is one late frame, however long. */
    if (over > due) over = due;
    guard->time_us += took;
    guard->due_us += due;
    guard->over_us += over;
    if (over * BEHIND >= due) {
        guard->waited_us += frame->waited_us < 2 * PICTURE_GUARD_VBLANK ? frame->waited_us : 2 * PICTURE_GUARD_VBLANK;
        guard->late++;
    }
    guard->frames++;
    if (guard->time_us < WINDOW_US) return PICTURE_GUARD_ON;
    guard->window_frames = guard->frames;
    guard->window_over = guard->over_us > 0 ? (unsigned)(guard->over_us * 1000 / guard->due_us) : 0;
    guard->window_late = guard->late;
    guard->window_waited = guard->late ? (unsigned)(guard->waited_us / guard->late) : 0;
    guard->window = guard->over_us * BEHIND < guard->due_us ? PICTURE_GUARD_GOOD
                    : guard->window_waited >= WAITS         ? PICTURE_GUARD_SLOW
                                                            : PICTURE_GUARD_CPU;
    window_begin(guard);
    if (guard->window == PICTURE_GUARD_SLOW) {
        guard->good = guard->good > SLOW_COSTS ? guard->good - SLOW_COSTS : 0;
        if (++*score >= SLOW_WINDOWS) return PICTURE_GUARD_OFF;
    } else if (guard->window == PICTURE_GUARD_GOOD) {
        if (*score) --*score;
        if (heavy && (mode == ANIMATED_BATTLE || guard->good < PICTURE_GUARD_PROOF - PICTURE_GUARD_PROOF_BATTLE)) guard->good++;
        if (guard->good >= PICTURE_GUARD_PROOF) return PICTURE_GUARD_PROVED;
    }
    return PICTURE_GUARD_ON;
}
