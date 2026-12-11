/* The replay remote's pure parts (replay_remote.h): the names MEMORIES_REPLAY_REMOTE_AT takes and its parse, the pad's edges
 * with the held arrows' repeat and Cross only while paused, where a jump goes (clamped), the play's clock from its H lines
 * (exact on an H line, linear between two, past the last), and the time as the strip writes it. */
#include "pc/debug/replay_remote.h"
#include "pc/debug/replay_strip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(condition)                                                                          \
    do {                                                                                          \
        if (!(condition)) {                                                                       \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);               \
            failures++;                                                                           \
        }                                                                                         \
    } while (0)

#define PRESS(kind) (1u << (kind))

static void names(void)
{
    CHECK(ReplayRemote_Kind("left", 4) == REPLAY_REMOTE_BACK);
    CHECK(ReplayRemote_Kind("RIGHT", 5) == REPLAY_REMOTE_FORWARD);
    CHECK(ReplayRemote_Kind("l1", 2) == REPLAY_REMOTE_BACK_LONG);
    CHECK(ReplayRemote_Kind("r1", 2) == REPLAY_REMOTE_FORWARD_LONG);
    CHECK(ReplayRemote_Kind("L2", 2) == REPLAY_REMOTE_TO_START);
    CHECK(ReplayRemote_Kind("start", 5) == REPLAY_REMOTE_PAUSE);
    CHECK(ReplayRemote_Kind("select", 6) == REPLAY_REMOTE_STRIP);
    CHECK(ReplayRemote_Kind("cross", 5) == REPLAY_REMOTE_STEP);
    CHECK(ReplayRemote_Kind("lefty", 5) == -1);
    CHECK(ReplayRemote_Kind("lef", 3) == -1);
    CHECK(ReplayRemote_Kind("r2", 2) == -1);   /* not the remote's: the game's own pads stay out of it */
    CHECK(!strcmp(ReplayRemote_ButtonName(REPLAY_REMOTE_TO_START), "L2"));
    CHECK(!strcmp(ReplayRemote_KindName(REPLAY_REMOTE_STEP), "cross"));
}

static void parse(void)
{
    ReplayRemoteAt at[4];
    CHECK(ReplayRemote_ParseAt("", at, 4) == 0);
    CHECK(ReplayRemote_ParseAt(NULL, at, 4) == 0);
    CHECK(ReplayRemote_ParseAt("3000:left", at, 4) == 1 && at[0].frame == 3000 && at[0].kind == REPLAY_REMOTE_BACK);
    CHECK(ReplayRemote_ParseAt("10:r1,10:right,20:l2", at, 4) == 3);
    CHECK(at[0].kind == REPLAY_REMOTE_FORWARD_LONG && at[1].frame == 10 && at[1].kind == REPLAY_REMOTE_FORWARD &&
          at[2].frame == 20 && at[2].kind == REPLAY_REMOTE_TO_START);
    CHECK(ReplayRemote_ParseAt("10:r1,", at, 4) == 1);              /* a trailing comma is nothing more */
    CHECK(ReplayRemote_ParseAt("10:r2", at, 4) == -1);
    CHECK(ReplayRemote_ParseAt("x:left", at, 4) == -1);
    CHECK(ReplayRemote_ParseAt("10left", at, 4) == -1);
    CHECK(ReplayRemote_ParseAt("-1:left", at, 4) == -1);
    CHECK(ReplayRemote_ParseAt("1:left,2:left,3:left,4:left,5:left", at, 4) == -1);   /* more than room */
}

static void edges(void)
{
    ReplayRemotePad pad;
    memset(&pad, 0, sizeof(pad));
    CHECK(ReplayRemote_Edges(&pad, 0, 0, 0) == 0);
    /* A press is the edge, not the hold. */
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 1000, 0) == PRESS(REPLAY_REMOTE_BACK));
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 1100, 0) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 1249, 0) == 0);
    /* Held: again 0.25 s after the press, then every 0.25 s. */
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 1250, 0) == PRESS(REPLAY_REMOTE_BACK));
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 1400, 0) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 1500, 0) == PRESS(REPLAY_REMOTE_BACK));
    CHECK(ReplayRemote_Edges(&pad, 0, 1600, 0) == 0);
    /* Right too; L1 and R1 do not repeat. */
    CHECK(ReplayRemote_Edges(&pad, 0x0020, 2000, 0) == PRESS(REPLAY_REMOTE_FORWARD));
    CHECK(ReplayRemote_Edges(&pad, 0x0020, 2250, 0) == PRESS(REPLAY_REMOTE_FORWARD));
    CHECK(ReplayRemote_Edges(&pad, 0x0400, 2300, 0) == PRESS(REPLAY_REMOTE_BACK_LONG));
    CHECK(ReplayRemote_Edges(&pad, 0x0400, 2900, 0) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0x0800, 3000, 0) == PRESS(REPLAY_REMOTE_FORWARD_LONG));
    CHECK(ReplayRemote_Edges(&pad, 0x0900, 3100, 0) == PRESS(REPLAY_REMOTE_TO_START));
    CHECK(ReplayRemote_Edges(&pad, 0x0009, 3200, 0) == (PRESS(REPLAY_REMOTE_PAUSE) | PRESS(REPLAY_REMOTE_STRIP)));
    /* Cross is one frame only while paused; running, it is nothing. */
    CHECK(ReplayRemote_Edges(&pad, 0x4000, 3300, 0) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0, 3400, 1) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0x4000, 3500, 1) == PRESS(REPLAY_REMOTE_STEP));
    /* Buttons not the remote's (Triangle, Square, Circle, R2, up, down) press nothing. */
    CHECK(ReplayRemote_Edges(&pad, 0xB250, 3600, 1) == 0);
    /* The remote takes the pad with Left held (it was the game's a moment ago, a pad never seen by the remote before): no
     * press, and no repeat however long it stays held, until it is let go and pressed again. */
    memset(&pad, 0, sizeof(pad));
    ReplayRemote_PadTaken(&pad, 0x0080);
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 5000, 0) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 9000, 0) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0, 9100, 0) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 9200, 0) == PRESS(REPLAY_REMOTE_BACK));
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 9450, 0) == PRESS(REPLAY_REMOTE_BACK));
    /* ...and a repeat stops at the release: held again later, it starts over from its press. */
    CHECK(ReplayRemote_Edges(&pad, 0, 9500, 0) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 20000, 0) == PRESS(REPLAY_REMOTE_BACK));
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 20100, 0) == 0);
    /* Each arrow on its own: Left held as the remote took the pad, then Right tapped while Left stays held: Right presses
     * once, and the stale Left never repeats. */
    memset(&pad, 0, sizeof(pad));
    ReplayRemote_PadTaken(&pad, 0x0080);
    CHECK(ReplayRemote_Edges(&pad, 0x00A0, 30000, 0) == PRESS(REPLAY_REMOTE_FORWARD));
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 30100, 0) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 30400, 0) == 0);
    CHECK(ReplayRemote_Edges(&pad, 0x0080, 31000, 0) == 0);
    /* The buttons a press takes from the game. */
    CHECK(ReplayRemote_Bits(PRESS(REPLAY_REMOTE_PAUSE) | PRESS(REPLAY_REMOTE_STEP)) == (0x0008 | 0x4000));
    CHECK(ReplayRemote_Bits(PRESS(REPLAY_REMOTE_BACK) | PRESS(REPLAY_REMOTE_FORWARD_LONG) | PRESS(REPLAY_REMOTE_TO_START)) ==
          (0x0080 | 0x0800 | 0x0100));
    CHECK(ReplayRemote_Bits(0) == 0);
}

static void goal(void)
{
    CHECK(ReplayRemote_Goal(3000, -600, 20000) == 2400);
    CHECK(ReplayRemote_Goal(300, -600, 20000) == 0);        /* not before the start */
    CHECK(ReplayRemote_Goal(19800, 600, 20000) == 20000);   /* Right clamps to the end */
    CHECK(ReplayRemote_Goal(19800, 3600, 20000) == 20000);
    CHECK(ReplayRemote_Goal(5, 3600, 0) == 0);
}

static void play_clock(void)
{
    /* A play at 60 frames a second, then a stretch at 30 (two VBlanks a frame), then 60 again. */
    static uint32_t pairs[300][2];
    unsigned count = 0, v = 0, f = 0, i;
    for (i = 0; i < 100; i++) { pairs[count][0] = v; pairs[count][1] = f; count++; v++; f++; }
    for (i = 0; i < 100; i++) { pairs[count][0] = v; pairs[count][1] = f; count++; v += 2; f++; }
    for (i = 0; i < 100; i++) { pairs[count][0] = v; pairs[count][1] = f; count++; v++; f++; }
    /* On an H line: its frame. */
    CHECK(ReplayRemote_FrameAt((const uint32_t (*)[2])pairs, count, 0) == 0);
    CHECK(ReplayRemote_FrameAt((const uint32_t (*)[2])pairs, count, 50) == 50);
    CHECK(ReplayRemote_FrameAt((const uint32_t (*)[2])pairs, count, 100) == 100);
    CHECK(ReplayRemote_FrameAt((const uint32_t (*)[2])pairs, count, 102) == 101);
    /* Between two (a VBlank with no frame of its own, at 30 a second): the next point's. */
    CHECK(ReplayRemote_FrameAt((const uint32_t (*)[2])pairs, count, 101) == 101);
    CHECK(ReplayRemote_FrameAt((const uint32_t (*)[2])pairs, count, 299) == 200);
    CHECK(ReplayRemote_FrameAt((const uint32_t (*)[2])pairs, count, 300) == 200);
    CHECK(ReplayRemote_FrameAt((const uint32_t (*)[2])pairs, count, 301) == 201);
    /* Past the last H line (VBlank 399, frame 299): a frame a VBlank. */
    CHECK(ReplayRemote_FrameAt((const uint32_t (*)[2])pairs, count, 399) == 299);
    CHECK(ReplayRemote_FrameAt((const uint32_t (*)[2])pairs, count, 409) == 309);
    /* No H lines: a frame a VBlank. */
    CHECK(ReplayRemote_FrameAt(NULL, 0, 1234) == 1234);
    /* The other way: the VBlank of the first H line at or after a frame. */
    CHECK(ReplayRemote_VBlankAt((const uint32_t (*)[2])pairs, count, 150) == 200);
    CHECK(ReplayRemote_VBlankAt((const uint32_t (*)[2])pairs, count, 250) == 350);
    CHECK(ReplayRemote_VBlankAt(NULL, 0, 77) == 77);
    /* Sparse pairs (a file that keeps some only): linear between them, rounded up to the next frame. */
    {
        static const uint32_t sparse[3][2] = {{0, 0}, {600, 300}, {1200, 900}};
        CHECK(ReplayRemote_FrameAt(sparse, 3, 300) == 150);
        CHECK(ReplayRemote_FrameAt(sparse, 3, 301) == 151);
        CHECK(ReplayRemote_FrameAt(sparse, 3, 900) == 600);
    }
    /* Pairs whose frame goes back while the VBlank goes on (the play's clock keeps none such; a hand-made list may): the later
     * pair's frame, never a wrapped difference. */
    {
        static const uint32_t back[3][2] = {{0, 0}, {600, 500}, {1200, 400}};
        CHECK(ReplayRemote_FrameAt(back, 3, 900) == 400);
        CHECK(ReplayRemote_FrameAt(back, 3, 300) == 250);
    }
}

static void clock_text(void)
{
    char text[16];
    ReplayRemote_Clock(0, text, sizeof(text));
    CHECK(!strcmp(text, "0:00"));
    ReplayRemote_Clock(59, text, sizeof(text));
    CHECK(!strcmp(text, "0:00"));
    ReplayRemote_Clock(60 * 83, text, sizeof(text));
    CHECK(!strcmp(text, "1:23"));
    ReplayRemote_Clock(60 * 3725, text, sizeof(text));
    CHECK(!strcmp(text, "1:02:05"));
}

static void strip_layout(void)
{
    /* 1:23 of 5:24: the text, the bar left of it, the played part a share of the bar. */
    ReplayRemoteStrip strip = {60 * 83, 60 * 324, -1, 0};
    ReplayStripLayout layout, again;
    unsigned hash;
    ReplayStrip_Layout(&strip, &layout);
    CHECK(!strcmp(layout.text, "1:23/5:24"));
    CHECK(layout.text_right == REPLAY_STRIP_INSIDE_RIGHT - REPLAY_STRIP_MARGIN && layout.text_middle == 19);
    CHECK(layout.bar_left == 22 && layout.bar_right == 298 - 9 * 8 - 8);
    CHECK(layout.bar_top == 16 && layout.bar_bottom == 22);
    CHECK(layout.played == 22 + 196 * 4980 / 19440);
    CHECK(layout.dim_left == layout.played && layout.dim_right == layout.played);   /* no jump: no dimmer part */
    hash = ReplayStrip_Hash(&layout);
    CHECK(hash != 0);
    /* A VBlank on, the same second and the same pixel: nothing to draw again. The next second: something. */
    strip.elapsed = 60 * 83 + 1;
    ReplayStrip_Layout(&strip, &again);
    CHECK(ReplayStrip_Hash(&again) == hash);
    strip.elapsed = 60 * 84;
    ReplayStrip_Layout(&strip, &again);
    CHECK(ReplayStrip_Hash(&again) != hash);
    /* A jump ahead: the dimmer part from here to there. */
    strip.elapsed = 60 * 83;
    strip.heading = 60 * 200;
    ReplayStrip_Layout(&strip, &layout);
    CHECK(layout.played == 22 + 196 * 4980 / 19440 && layout.dim_left == layout.played &&
          layout.dim_right == 22 + 196 * 12000 / 19440);
    CHECK(ReplayStrip_Hash(&layout) != hash);
    /* A jump behind: the bright part stops there, the dimmer one goes on to here. */
    strip.heading = 60 * 30;
    ReplayStrip_Layout(&strip, &layout);
    CHECK(layout.played == 22 + 196 * 1800 / 19440 && layout.dim_left == layout.played &&
          layout.dim_right == 22 + 196 * 4980 / 19440);
    /* Past the end (a play that ran on after it), and no end known: within the bar. */
    strip.heading = -1;
    strip.elapsed = 60 * 400;
    ReplayStrip_Layout(&strip, &layout);
    CHECK(layout.played == layout.bar_right);
    strip.total = 0;
    ReplayStrip_Layout(&strip, &layout);
    CHECK(layout.played == layout.bar_left && !strcmp(layout.text, "6:40/0:00"));
    /* An hour and more: the text is longer, the bar shorter, and still right of its left end. */
    strip.elapsed = 60 * 3725;
    strip.total = 60 * 4000;
    ReplayStrip_Layout(&strip, &layout);
    CHECK(!strcmp(layout.text, "1:02:05/1:06:40") && layout.bar_right == 298 - 15 * 8 - 8 && layout.bar_right > layout.bar_left);
}

int main(void)
{
    names();
    parse();
    edges();
    goal();
    play_clock();
    clock_text();
    strip_layout();
    if (failures) {
        fprintf(stderr, "replay_remote_test: %d failed\n", failures);
        return 1;
    }
    puts("replay_remote_test: passed");
    return 0;
}
