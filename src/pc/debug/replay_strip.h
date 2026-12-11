#ifndef MEMORIES_PC_DEBUG_REPLAY_STRIP_H
#define MEMORIES_PC_DEBUG_REPLAY_STRIP_H
/* The replay remote's timeline strip (replay_remote.h; hud.c draws it): its layout, pure, so a test can drive it.
 *
 * The strip is the campaign's text box (box_art.h) cut short: its top, one band of its middle, its bottom, the box
 * REPLAY_STRIP_W wide (the 2D's 320, centred in widescreen as the game's own boxes are) and REPLAY_STRIP_H tall, its foot
 * at the picture's. Inside it, the bar (the played part in a row of the font's yellow ramp, from `bar_left` to `played`;
 * the dimmer part from `dim_left` to `dim_right` is where a running jump heads, behind or ahead) and the time,
 * `<elapsed>/<total>` in the font's white digits, its right edge at `text_right`, centred on `text_middle`. All in game
 * picture pixels from the box's top left. */
#include "replay_remote.h"

enum {
    REPLAY_STRIP_W = 320, REPLAY_STRIP_H = 38,
    REPLAY_STRIP_INSIDE_LEFT = 16, REPLAY_STRIP_INSIDE_RIGHT = 304, REPLAY_STRIP_INSIDE_TOP = 12, REPLAY_STRIP_INSIDE_H = 14,
    REPLAY_STRIP_BAR_H = 6, REPLAY_STRIP_MARGIN = 6, REPLAY_STRIP_GAP = 8, REPLAY_STRIP_LETTER = 8
};

typedef struct {
    int bar_left, bar_right, bar_top, bar_bottom;
    int played, dim_left, dim_right;
    int text_right, text_middle;
    char text[40];
} ReplayStripLayout;

void ReplayStrip_Layout(const ReplayRemoteStrip *strip, ReplayStripLayout *layout);
/* What the layout draws, as a number: it changes when the time does (to the second) or a fill moves by a pixel of the 2D.
 * Never 0 (0 is "no strip" in Hud_OtherSignature). */
unsigned ReplayStrip_Hash(const ReplayStripLayout *layout);

#endif
