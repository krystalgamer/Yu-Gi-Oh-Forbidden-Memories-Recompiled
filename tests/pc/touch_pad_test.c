/* The on-screen controller's logic (src/pc/platform/touch_pad.c): when it
 * shows, what a finger presses where, and that a tap shorter than a pump
 * still counts once; in the Game style (the default) and in Simple, and
 * that each button either lays out takes the touches on it. */
#include "pc/platform/touch_pad.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void centre(TouchButton button, int *x, int *y)
{
    int bx, by, bw, bh;
    assert(TouchPad_Rect(button, &bx, &by, &bw, &bh));
    *x = bx + bw / 2;
    *y = by + bh / 2;
}

static void take_all(void)
{
    TouchPad_TakeMenu();
    TouchPad_TakeStates();
    TouchPad_TakeSpeed();
    TouchPad_TakeCard();
}

/* Every button laid out takes the touches across what is drawn of it (a
 * grid inside its rectangle, a tenth in from each side): its bit, an
 * arrow's at least (between two arrows the D-pad presses both), or, for
 * one without a bit, held. The D-pad and the face buttons take nothing
 * beyond their reach. */
static void check_hits(const char *style, int window_w, int window_h, int top, float density)
{
    int b, i, j, cx, cy, reach;
    TouchPad_SetDensity(density);
    TouchPad_Layout(window_w, window_h, top);
    for (b = 0; b < TOUCH_BUTTONS; b++) {
        int bx, by, bw, bh;
        if (!TouchPad_Rect((TouchButton)b, &bx, &by, &bw, &bh)) continue;
        for (j = 1; j <= 9; j += 2) {
            for (i = 1; i <= 9; i += 2) {
                int x = bx + bw * i / 10, y = by + bh * j / 10, ok;
                uint16_t bits, bit = TouchPad_Bit((TouchButton)b);
                TouchPad_Finger(TOUCH_FINGER_DOWN, 20, x, y);
                bits = TouchPad_Update();
                if (b <= TOUCH_RIGHT) ok = (bits & bit) && (i != 5 || j != 5 || bits == bit);
                else if (bit) ok = bits == bit;
                else ok = !bits && TouchPad_Held((TouchButton)b);
                if (!ok) {
                    fprintf(stderr, "%s %dx%d top %d at %.2f dp: button %d (%d,%d %dx%d) at %d,%d pressed %04x\n",
                            style, window_w, window_h, top, density, b, bx, by, bw, bh, x, y, bits);
                    abort();
                }
                TouchPad_Finger(TOUCH_FINGER_UP, 20, x, y);
                TouchPad_Update();
                take_all();
            }
        }
    }
    reach = TouchPad_RingRadius(0);
    TouchPad_Centre(0, &cx, &cy);
    assert(TouchPad_Covers(cx + reach, cy) && !TouchPad_Covers(cx + reach + 2, cy));
    TouchPad_Centre(1, &cx, &cy);
    assert(TouchPad_Covers(cx - reach, cy) && !TouchPad_Covers(cx - reach - 2, cy));
}

/* --- the player's own layout (TouchPad_LayoutWord, the edit mode) ------ */

/* One screen's layout as it is now: every button's rectangle (four 0s for one
 * the style has not), then the unit and the D-pad's and the face buttons'
 * middles. */
static void layout_now(int *out)
{
    int b, x, y, w, h, at = 0;
    for (b = 0; b < TOUCH_BUTTONS; b++) {
        int ok = TouchPad_Rect((TouchButton)b, &x, &y, &w, &h);
        out[at++] = ok ? x : 0;
        out[at++] = ok ? y : 0;
        out[at++] = ok ? w : 0;
        out[at++] = ok ? h : 0;
    }
    out[at++] = TouchPad_Unit();
    TouchPad_Centre(0, &x, &y);
    out[at++] = x;
    out[at++] = y;
    TouchPad_Centre(1, &x, &y);
    out[at++] = x;
    out[at++] = y;
}
#define LAYOUT_LENGTH (TOUCH_BUTTONS * 4 + 5) /* a screen's layout_now */

static void clear_words(void)
{
    int style, portrait, b;
    for (style = 0; style < 2; style++)
        for (portrait = 0; portrait < 2; portrait++)
            for (b = 0; b < TOUCH_BUTTONS; b++) TouchPad_SetLayoutWord(style, portrait, (TouchButton)b, 0);
}

/* A screen's orientation, as the pad's layout keeps it apart: portrait when
 * it is taller than wide (a square is landscape, as the code has it). */
static int portrait_of(int w, int h) { return h > w; }

/* Every screen and style laid out with no word set, against the rectangles
 * HEAD's touch_pad.c gave for it (the numbers below are its program's
 * output), and the unit and the middles after them: with all words 0, not
 * one result differs from before the layout could be edited. */
static void test_untouched(void)
{
    static const struct {
        int w, h, top, rect[TOUCH_BUTTONS][4], unit, dpad_x, dpad_y, face_x, face_y;
    } screens[] = {
#include "touch_pad_recorded.inc"
    };
    int s, st, b, x, y, w, h, cx, cy;
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    TouchPad_SetDensity(0.0f);
    clear_words();
    for (s = 0; s < (int)(sizeof(screens) / sizeof(screens[0])); s++) {
        st = s >= (int)(sizeof(screens) / sizeof(screens[0])) / 2;
        TouchPad_SetStyle(st);
        TouchPad_Layout(screens[s].w, screens[s].h, screens[s].top);
        for (b = 0; b < TOUCH_BUTTONS; b++) {
            int ok = TouchPad_Rect((TouchButton)b, &x, &y, &w, &h);
            assert(ok == (screens[s].rect[b][2] != 0));
            if (!ok) continue;
            assert(x == screens[s].rect[b][0] && y == screens[s].rect[b][1] && w == screens[s].rect[b][2] &&
                   h == screens[s].rect[b][3]);
        }
        assert(TouchPad_Unit() == screens[s].unit);
        TouchPad_Centre(0, &cx, &cy);
        assert(cx == screens[s].dpad_x && cy == screens[s].dpad_y);
        TouchPad_Centre(1, &cx, &cy);
        assert(cx == screens[s].face_x && cy == screens[s].face_y);
    }
}

/* A word for every button: what is set is what is read, and an out of range
 * one reads as 0 (and is kept as 0). */
static void test_word_round_trip(void)
{
    int st, p, b;
    clear_words();
    for (st = 0; st < 2; st++) {
        for (p = 0; p < 2; p++) {
            for (b = 0; b < TOUCH_BUTTONS; b++) {
                int word = TOUCH_LAYOUT_WORD(100 + b, 200 + b, 100 + b);
                TouchPad_SetLayoutWord(st, p, (TouchButton)b, word);
                assert(TouchPad_LayoutWord(st, p, (TouchButton)b) == word);
            }
        }
    }
    /* Another style or orientation is another layout. */
    TouchPad_SetLayoutWord(0, 1, TOUCH_CROSS, TOUCH_LAYOUT_WORD(10, 20, 80));
    assert(TouchPad_LayoutWord(0, 1, TOUCH_CROSS) == TOUCH_LAYOUT_WORD(10, 20, 80));
    assert(TouchPad_LayoutWord(0, 0, TOUCH_CROSS) != TOUCH_LAYOUT_WORD(10, 20, 80));
    assert(TouchPad_LayoutWord(1, 1, TOUCH_CROSS) != TOUCH_LAYOUT_WORD(10, 20, 80));
    /* Out of range: 0 (a size under 50 or over 250, a field beyond its bits). */
    TouchPad_SetLayoutWord(0, 0, TOUCH_CROSS, -5);
    assert(TouchPad_LayoutWord(0, 0, TOUCH_CROSS) == 0);
    TouchPad_SetLayoutWord(0, 0, TOUCH_CROSS, TOUCH_LAYOUT_WORD(1000, 1000, 250) + (1 << 29));
    assert(TouchPad_LayoutWord(0, 0, TOUCH_CROSS) == 0);
    TouchPad_SetLayoutWord(0, 0, TOUCH_CROSS, TOUCH_LAYOUT_WORD(1000, 1000, 250) - (1 << 20)); /* 49% */
    assert(TouchPad_LayoutWord(0, 0, TOUCH_CROSS) == TOUCH_LAYOUT_WORD(1000, 1000, 250) - (1 << 20));
    TouchPad_SetLayoutWord(0, 0, TOUCH_CROSS, TOUCH_LAYOUT_WORD(1000, 1000, 250) + (1 << 20)); /* 251% */
    assert(TouchPad_LayoutWord(0, 0, TOUCH_CROSS) == 0);
    TouchPad_SetLayoutWord(0, 0, TOUCH_CROSS, TOUCH_LAYOUT_WORD(1000, 1000, 250)); /* the most */
    assert(TouchPad_LayoutWord(0, 0, TOUCH_CROSS) == TOUCH_LAYOUT_WORD(1000, 1000, 250));
    TouchPad_SetLayoutWord(0, 0, TOUCH_CROSS, TOUCH_LAYOUT_WORD(0, 0, 50)); /* the least */
    assert(TouchPad_LayoutWord(0, 0, TOUCH_CROSS) == TOUCH_LAYOUT_WORD(0, 0, 50));
    clear_words();
}

/* Words kept and read back (a settings file, a restart) a hundred times:
 * the layout is at the same place every time, no pixel lost. */
static void test_store_load_cycles(void)
{
    int words[2][2][TOUCH_BUTTONS], again[2][2][TOUCH_BUTTONS], cycle, st, p, b, first[LAYOUT_LENGTH], now[LAYOUT_LENGTH];
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    TouchPad_SetDensity(0.0f);
    TouchPad_SetStyle(TOUCH_STYLE_GAME);
    TouchPad_Layout(2280, 1080, 0);
    clear_words();
    TouchPad_SetLayoutWord(0, 0, TOUCH_UP, TOUCH_LAYOUT_WORD(200, 300, 120));
    TouchPad_SetLayoutWord(0, 0, TOUCH_CROSS, TOUCH_LAYOUT_WORD(700, 800, 80));
    TouchPad_SetLayoutWord(1, 1, TOUCH_START, TOUCH_LAYOUT_WORD(900, 900, 250));
    for (st = 0; st < 2; st++)
        for (p = 0; p < 2; p++)
            for (b = 0; b < TOUCH_BUTTONS; b++) words[st][p][b] = TouchPad_LayoutWord(st, p, (TouchButton)b);
    layout_now(first);
    for (cycle = 0; cycle < 100; cycle++) {
        clear_words();
        for (st = 0; st < 2; st++)
            for (p = 0; p < 2; p++)
                for (b = 0; b < TOUCH_BUTTONS; b++) TouchPad_SetLayoutWord(st, p, (TouchButton)b, words[st][p][b]);
        for (st = 0; st < 2; st++)
            for (p = 0; p < 2; p++)
                for (b = 0; b < TOUCH_BUTTONS; b++) again[st][p][b] = TouchPad_LayoutWord(st, p, (TouchButton)b);
        assert(!memcmp(words, again, sizeof(words)));
    }
    TouchPad_Layout(2280, 1080, 0);
    layout_now(now);
    assert(!memcmp(first, now, sizeof(first)));
    clear_words();
}

/* A word is for one style and one orientation: the same window, turned
 * over or in the other style, is untouched. */
static void test_orientation_apart(void)
{
    int now[LAYOUT_LENGTH], before[LAYOUT_LENGTH], portrait[LAYOUT_LENGTH];
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    TouchPad_SetDensity(0.0f);
    TouchPad_SetStyle(TOUCH_STYLE_GAME);
    clear_words();
    TouchPad_Layout(2280, 1080, 0);
    layout_now(before);
    TouchPad_Layout(1080, 2280, 0);
    layout_now(portrait);
    assert(!portrait_of(2280, 1080) && portrait_of(1080, 2280));
    TouchPad_SetLayoutWord(TOUCH_STYLE_GAME, 0, TOUCH_L1, TOUCH_LAYOUT_WORD(500, 500, 150));
    TouchPad_Layout(2280, 1080, 0);
    layout_now(now);
    assert(memcmp(now, before, sizeof(now)) != 0); /* the word moved it */
    assert(abs(now[TOUCH_L1 * 4] + now[TOUCH_L1 * 4 + 2] / 2 - 1140) <= 5); /* the button went to the middle */
    TouchPad_Layout(1080, 2280, 0);
    layout_now(now);
    assert(!memcmp(now, portrait, sizeof(now))); /* the other orientation: untouched */
    TouchPad_SetStyle(TOUCH_STYLE_SIMPLE);
    TouchPad_Layout(2280, 1080, 0);
    assert(TouchPad_Unit() > 0); /* the other style lays out as its own (its word is 0) */
    assert(TouchPad_LayoutWord(TOUCH_STYLE_GAME, 0, TOUCH_L1) != 0);
    TouchPad_SetStyle(TOUCH_STYLE_GAME);
    clear_words();
}


static void test_drag_and_clamp(void)
{
    int x, y, w, h, cx, cy, edge, ux, uy;
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    TouchPad_SetDensity(0.0f);
    TouchPad_SetStyle(TOUCH_STYLE_GAME);
    TouchPad_Layout(1280, 720, 0);
    clear_words();
    assert(TouchPad_EditBegin() && TouchPad_Editing() && !TouchPad_EditBegin());
    /* The D-pad is one piece: a finger on Up drags the four arrows together. */
    TouchPad_Rect(TOUCH_UP, &x, &y, &w, &h);
    cx = x + w / 2;
    cy = y + h / 2;
    TouchPad_Centre(0, &ux, &uy);
    assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 1, cx, cy));
    TouchPad_Finger(TOUCH_FINGER_MOVE, 1, cx + 100, cy - 60);
    TouchPad_Finger(TOUCH_FINGER_UP, 1, cx + 100, cy - 60);
    TouchPad_Centre(0, &x, &y);
    assert(x >= ux + 90 && x <= ux + 110 && y >= uy - 70 && y <= uy - 50);
    assert(TouchPad_Covers(cx + 100, cy - 60)); /* the arrows went with it */
    /* The edit is not the pad's: no press comes of it. */
    assert(TouchPad_Update() == 0);
    /* At the four edges: the piece stays whole in the window. */
    for (edge = 0; edge < 4; edge++) {
        int b;
        TouchPad_Rect(TOUCH_CROSS, &x, &y, &w, &h);
        assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 2, x + w / 2, y + h / 2));
        TouchPad_Finger(TOUCH_FINGER_MOVE, 2, edge == 0 || edge == 2 ? -500 : 5000, edge < 2 ? -500 : 5000);
        TouchPad_Finger(TOUCH_FINGER_UP, 2, edge == 0 || edge == 2 ? -500 : 5000, edge < 2 ? -500 : 5000);
        for (b = 0; b < TOUCH_BUTTONS; b++) {
            if (!TouchPad_Rect((TouchButton)b, &x, &y, &w, &h)) continue;
            assert(x >= 0 && y >= 0 && x + w <= 1280 && y + h <= 720);
        }
    }
    TouchPad_EditEnd(0);
    assert(!TouchPad_Editing());
}

/* The - and + controls stop at 50% and 250% of a button's own size, and
 * there is nothing to resize with none selected. */
static void test_resize_limits(void)
{
    int i, size, was, x, y, w, h;
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    TouchPad_SetDensity(0.0f);
    TouchPad_SetStyle(TOUCH_STYLE_SIMPLE);
    TouchPad_Layout(1280, 720, 0);
    clear_words();
    TouchPad_EditBegin();
    assert(!TouchPad_EditSelected(TOUCH_CROSS) && !TouchPad_EditPress(TOUCH_EDIT_LARGER) &&
           !TouchPad_EditPress(TOUCH_EDIT_SMALLER));
    TouchPad_Rect(TOUCH_CROSS, &x, &y, &w, &h);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 3, x + w / 2, y + h / 2);
    TouchPad_Finger(TOUCH_FINGER_UP, 3, x + w / 2, y + h / 2);
    assert(TouchPad_EditSelected(TOUCH_CROSS) && TouchPad_EditSelected(TOUCH_SQUARE) && !TouchPad_EditSelected(TOUCH_UP));
    for (i = 0; i < 100 && TouchPad_EditPress(TOUCH_EDIT_LARGER); i++) {}
    assert(i > 0 && !TouchPad_EditPress(TOUCH_EDIT_LARGER));
    TouchPad_Rect(TOUCH_CROSS, &x, &y, &w, &h);
    size = w;
    for (i = 0; i < 100 && TouchPad_EditPress(TOUCH_EDIT_SMALLER); i++) {}
    TouchPad_Rect(TOUCH_CROSS, &x, &y, &w, &h);
    was = w;
    assert(i > 0 && was < size && !TouchPad_EditPress(TOUCH_EDIT_SMALLER));
    /* The least: a finger's, half the button the style's own size is. */
    assert(was >= TouchPad_Unit() / 2 && was <= TouchPad_Unit());
    TouchPad_EditEnd(0);
    clear_words();
}

/* A pinch: two fingers, one on the selected piece, wider apart makes it
 * larger and closer together smaller; Cancel puts it all back as EditBegin
 * found it, of every style and orientation; Reset only this one's. */
static void test_pinch_cancel_reset(void)
{
    int x, y, w, h, cx, cy, size;
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    TouchPad_SetDensity(0.0f);
    TouchPad_SetStyle(TOUCH_STYLE_GAME);
    TouchPad_Layout(1280, 720, 0);
    clear_words();
    /* Another style and orientation's word is kept by Cancel too. */
    TouchPad_SetLayoutWord(TOUCH_STYLE_SIMPLE, 1, TOUCH_L1, TOUCH_LAYOUT_WORD(500, 500, 100));
    TouchPad_EditBegin();
    TouchPad_Rect(TOUCH_SQUARE, &x, &y, &w, &h);
    cx = x + w / 2;
    cy = y + h / 2;
    TouchPad_Finger(TOUCH_FINGER_DOWN, 4, cx, cy);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 5, cx + 40, cy);
    TouchPad_Finger(TOUCH_FINGER_MOVE, 5, cx + 120, cy);
    TouchPad_Rect(TOUCH_SQUARE, &x, &y, &w, &h);
    size = w;
    TouchPad_Finger(TOUCH_FINGER_MOVE, 5, cx + 10, cy);
    TouchPad_Rect(TOUCH_SQUARE, &x, &y, &w, &h);
    assert(w < size);
    TouchPad_Finger(TOUCH_FINGER_UP, 4, cx, cy);
    TouchPad_Finger(TOUCH_FINGER_UP, 5, cx + 10, cy);
    assert(TouchPad_EditEnd(0));
    assert(TouchPad_LayoutWord(TOUCH_STYLE_GAME, 0, TOUCH_UP) == 0);
    assert(TouchPad_LayoutWord(TOUCH_STYLE_SIMPLE, 1, TOUCH_L1) == TOUCH_LAYOUT_WORD(500, 500, 100));
    /* Reset zeroes this style and orientation only. */
    TouchPad_EditBegin();
    TouchPad_Finger(TOUCH_FINGER_DOWN, 6, cx, cy);
    TouchPad_Finger(TOUCH_FINGER_UP, 6, cx, cy);
    assert(TouchPad_EditPress(TOUCH_EDIT_RESET));
    assert(TouchPad_LayoutWord(TOUCH_STYLE_GAME, 0, TOUCH_TRIANGLE) == 0);
    assert(TouchPad_LayoutWord(TOUCH_STYLE_SIMPLE, 1, TOUCH_L1) != 0);
    TouchPad_EditEnd(1);
    assert(TouchPad_TakeKept() && !TouchPad_TakeKept());
    clear_words();
}

/* Drags and pinches a player makes: the size goes by the fingers' distance
 * from where they landed, not step upon step; a finger left down after a
 * pinch, or a second one on another button, moves nothing by itself; and a
 * piece made larger at the edge stays there, whole. */
static void test_hands(void)
{
    int st, i, x, y, w, h, bx, by, was;
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    TouchPad_SetDensity(0.0f);
    TouchPad_SetStyle(TOUCH_STYLE_GAME);
    TouchPad_Layout(2280, 1080, 0);
    clear_words();
    TouchPad_EditBegin();
    centre(TOUCH_L1, &x, &y);
    TouchPad_Rect(TOUCH_L1, &bx, &by, &was, &h);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 1, x, y);
    TouchPad_Finger(TOUCH_FINGER_MOVE, 1, 1140, 540);
    centre(TOUCH_L1, &x, &y);
    assert(abs(x - 1140) <= 2 && abs(y - 540) <= 2);
    /* The second finger, on R1: L1 stays the one held. */
    centre(TOUCH_R1, &bx, &by);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 2, 1340, 540);
    for (i = 1; i <= 100; i++) TouchPad_Finger(TOUCH_FINGER_MOVE, 2, 1340 + i, 540);
    TouchPad_Rect(TOUCH_L1, &x, &y, &w, &h);
    assert(abs(w - was * 3 / 2) <= 3); /* 200 to 300 apart: half as large again */
    TouchPad_Finger(TOUCH_FINGER_UP, 2, 1440, 540);
    TouchPad_Finger(TOUCH_FINGER_MOVE, 1, 1141, 540);
    TouchPad_Rect(TOUCH_L1, &x, &y, &i, &h);
    assert(i == w && abs(x + w / 2 - 1141) <= 3);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 2, bx, by);
    TouchPad_Finger(TOUCH_FINGER_UP, 2, bx, by);
    TouchPad_Finger(TOUCH_FINGER_MOVE, 1, 1142, 540);
    centre(TOUCH_R1, &x, &y);
    assert(x == bx && y == by && TouchPad_EditSelected(TOUCH_L1));
    /* To the corner, then as large as it gets: whole, and still there. */
    TouchPad_Finger(TOUCH_FINGER_MOVE, 1, 5000, 5000);
    TouchPad_Finger(TOUCH_FINGER_UP, 1, 5000, 5000);
    for (i = 0; i < 30; i++) TouchPad_EditPress(TOUCH_EDIT_LARGER);
    TouchPad_Rect(TOUCH_L1, &x, &y, &w, &h);
    assert(w >= was * 2 && x + w == 2280 && y + h == 1080);
    /* The D-pad is taken by its middle, where no arrow is. */
    TouchPad_Centre(0, &x, &y);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 3, x, y);
    assert(TouchPad_EditSelected(TOUCH_UP) && TouchPad_EditSelected(TOUCH_LEFT));
    TouchPad_Finger(TOUCH_FINGER_UP, 3, x, y);
    for (i = 0; i < 10; i++) TouchPad_EditPress(TOUCH_EDIT_LARGER);
    TouchPad_EditEnd(1);
    assert(TouchPad_TakeKept());
    /* Twice as large, the arrows' far ends press too. */
    TouchPad_Rect(TOUCH_LEFT, &x, &y, &w, &h);
    assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 4, x + 4, y + h / 2));
    assert(TouchPad_Update() == TouchPad_Bit(TOUCH_LEFT));
    TouchPad_Finger(TOUCH_FINGER_UP, 4, x + 4, y + h / 2);
    /* A button put inside the D-pad's reach is still that button. */
    TouchPad_Centre(0, &x, &y);
    TouchPad_SetLayoutWord(TOUCH_STYLE_GAME, 0, TOUCH_L2,
                           TOUCH_LAYOUT_WORD((x * 1000 + 1140) / 2280, (y * 1000 + 540) / 1080, 100));
    assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 5, x, y) && TouchPad_Update() == TouchPad_Bit(TOUCH_L2));
    TouchPad_Finger(TOUCH_FINGER_UP, 5, x, y);
    TouchPad_Update();
    clear_words();
    /* The edit's row: inside the window, and over no button of either style,
     * however the phone is held. */
    for (st = 0; st < 4; st++) {
        int c, b, cx, cy, cw, ch;
        TouchPad_SetStyle(st & 1);
        TouchPad_Layout(st & 2 ? 1080 : 2280, st & 2 ? 2280 : 1080, 0);
        TouchPad_EditBegin();
        for (c = 0; c < TOUCH_EDIT_CONTROLS; c++) {
            assert(TouchPad_EditControlRect((TouchEditControl)c, &cx, &cy, &cw, &ch));
            assert(cx >= 0 && cy >= 0 && cx + cw <= (st & 2 ? 1080 : 2280) && cy + ch <= (st & 2 ? 2280 : 1080));
            for (b = 0; b < TOUCH_BUTTONS; b++)
                if (TouchPad_Rect((TouchButton)b, &x, &y, &w, &h))
                    assert(x >= cx + cw || y >= cy + ch || cx >= x + w || cy >= y + h);
        }
        TouchPad_EditEnd(0);
    }
    /* The D-pad as large as a window lets it be, and no jump home past that. */
    TouchPad_SetStyle(TOUCH_STYLE_GAME);
    TouchPad_SetDensity(2.5f);
    TouchPad_Layout(1280, 720, 0);
    TouchPad_EditBegin();
    TouchPad_Centre(0, &x, &y);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 6, x, y);
    for (i = was = 0; i < 20; i++) {
        TouchPad_EditPress(TOUCH_EDIT_LARGER);
        TouchPad_Rect(TOUCH_UP, &x, &y, &w, &h);
        assert(w >= was);
        was = w;
    }
    /* Reset with the finger still on it: the next move starts from there. */
    TouchPad_Finger(TOUCH_FINGER_MOVE, 6, 900, 300);
    TouchPad_EditPress(TOUCH_EDIT_RESET);
    TouchPad_Centre(0, &bx, &by);
    TouchPad_Finger(TOUCH_FINGER_MOVE, 6, 901, 300);
    TouchPad_Centre(0, &x, &y);
    assert(abs(x - bx) <= 3 && abs(y - by) <= 3);
    TouchPad_EditEnd(0);
    TouchPad_SetDensity(0.0f);
    /* Both columns in the middle: no room between them is claimed. */
    TouchPad_SetStyle(TOUCH_STYLE_GAME);
    TouchPad_Layout(2280, 1080, 0);
    TouchPad_SetLayoutWord(TOUCH_STYLE_GAME, 0, TOUCH_UP, TOUCH_LAYOUT_WORD(500, 500, 100));
    assert(!TouchPad_FreeSpan(&x, &y));
    clear_words();
}

/* Garbled words: a bit over the fields, a size under or over, a negative
 * one: each reads as 0 or a whole word, and every button is always whole
 * in the window, with a size a finger can hit. */
static void test_garbled(void)
{
    static const int garbled[] = {-1, 1 << 30, 0x7FFFFFFF, 1, TOUCH_LAYOUT_WORD(1000, 1000, 250),
                                  TOUCH_LAYOUT_WORD(500, 500, 200) + (1 << 29)};
    int g, st, b, x, y, w, h;
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    TouchPad_SetDensity(0.0f);
    for (st = 0; st < 2; st++) {
        TouchPad_SetStyle(st);
        for (g = 0; g < (int)(sizeof(garbled) / sizeof(garbled[0])); g++) {
            for (b = 0; b < TOUCH_BUTTONS; b++) TouchPad_SetLayoutWord(st, g % 2, (TouchButton)b, garbled[g]);
            TouchPad_Layout(1024, 768, 0);
            for (b = 0; b < TOUCH_BUTTONS; b++) {
                if (!TouchPad_Rect((TouchButton)b, &x, &y, &w, &h)) continue;
                assert(x >= 0 && y >= 0 && x + w <= 1024 && y + h <= 768 && w > 0 && h > 0);
            }
        }
    }
    clear_words();
}

/* A finger held when the edit begins leaves no button held, and no button
 * is reported held while it lasts: its touches are the edit's. */
static void test_held_let_go(void)
{
    int x, y;
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    TouchPad_SetDensity(0.0f);
    TouchPad_SetStyle(TOUCH_STYLE_GAME);
    TouchPad_Layout(1280, 720, 0);
    clear_words();
    centre(TOUCH_CROSS, &x, &y);
    assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 7, x, y) && TouchPad_Held(TOUCH_CROSS));
    assert(TouchPad_Update() == TouchPad_Bit(TOUCH_CROSS));
    assert(TouchPad_EditBegin());
    assert(!TouchPad_Held(TOUCH_CROSS) && TouchPad_Update() == 0);
    /* The finger down is the edit's now: a move is not the pad's press. */
    TouchPad_Finger(TOUCH_FINGER_MOVE, 7, x + 10, y);
    assert(TouchPad_Update() == 0 && !TouchPad_Held(TOUCH_CROSS));
    TouchPad_EditEnd(0);
    assert(TouchPad_Update() == 0 && !TouchPad_Held(TOUCH_CROSS));
}

/* The EDIT button (TOUCH_CARD): with SetCardButton(0) the whole screen's layout
 * is exactly as before and CARD is not shown; with 1 it is shown, whole inside
 * the window and clear of every other button, and its own tap takes only it,
 * once; off again, nothing has moved by a pixel. */
static void test_card_button(void)
{
    static const int sizes[][2] = {{1600, 720}, {720, 1600}, {480, 320}};
    int st, k, b, x, y, w, h, before[LAYOUT_LENGTH], now[LAYOUT_LENGTH];
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    TouchPad_SetDensity(0.0f);
    clear_words();
    for (st = 0; st < 2; st++) {
        TouchPad_SetStyle(st);
        for (k = 0; k < (int)(sizeof(sizes) / sizeof(sizes[0])); k++) {
            TouchPad_Layout(sizes[k][0], sizes[k][1], 0);
            assert(!TouchPad_SetCardButton(0)); /* off to begin with: nothing changes */
            layout_now(before);
            assert(!TouchPad_Rect(TOUCH_CARD, &x, &y, &w, &h));
            assert(TouchPad_SetCardButton(1)); /* now shown */
            assert(TouchPad_Rect(TOUCH_CARD, &x, &y, &w, &h) && w > 0 && h > 0 &&
                   x >= 0 && y >= 0 && x + w <= sizes[k][0] && y + h <= sizes[k][1]);
            for (b = 0; b < TOUCH_BUTTONS; b++) {
                int bx, by, bw, bh;
                if (b == TOUCH_CARD) continue;
                if (!TouchPad_Rect((TouchButton)b, &bx, &by, &bw, &bh)) continue;
                assert(x >= bx + bw || y >= by + bh || bx >= x + w || by >= y + h);
            }
            /* Its middle's tap is CARD's alone, once. */
            centre(TOUCH_CARD, &x, &y);
            assert(TouchPad_Covers(x, y));
            assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 17, x, y) && TouchPad_Held(TOUCH_CARD));
            assert(TouchPad_Update() == 0 && !TouchPad_TakeMenu() && !TouchPad_TakeStates() && !TouchPad_TakeSpeed());
            TouchPad_Finger(TOUCH_FINGER_UP, 17, x, y);
            TouchPad_Update();
            assert(TouchPad_TakeCard() && !TouchPad_TakeCard() &&
                   !TouchPad_TakeMenu() && !TouchPad_TakeStates() && !TouchPad_TakeSpeed());
            /* Off again: the whole layout is exactly as before, CARD gone. */
            assert(TouchPad_SetCardButton(0));
            assert(!TouchPad_Rect(TOUCH_CARD, &x, &y, &w, &h));
            layout_now(now);
            assert(!memcmp(before, now, sizeof(before)));
        }
    }
    /* A layout made before the button: the pieces moved stay where they were put, and EDIT moves by its own word. */
    for (st = 0; st < 2; st++) {
        int cx, cy;
        TouchPad_SetStyle(st);
        TouchPad_Layout(1600, 720, 0);
        TouchPad_SetLayoutWord(st, 0, TOUCH_MENU, TOUCH_LAYOUT_WORD(500, 500, 150));
        TouchPad_SetLayoutWord(st, 0, TOUCH_UP, TOUCH_LAYOUT_WORD(300, 600, 100));
        layout_now(before);
        assert(TouchPad_SetCardButton(1));
        layout_now(now);
        for (b = 0; b < TOUCH_BUTTONS; b++) {
            int was[4], is[4];
            if (b == TOUCH_CARD || (st == TOUCH_STYLE_SIMPLE && (b == TOUCH_STATES || b == TOUCH_SPEED))) continue; /* the row is centred again */
            TouchPad_SetCardButton(0);
            if (!TouchPad_Rect((TouchButton)b, &was[0], &was[1], &was[2], &was[3])) memset(was, 0, sizeof(was));
            TouchPad_SetCardButton(1);
            if (!TouchPad_Rect((TouchButton)b, &is[0], &is[1], &is[2], &is[3])) memset(is, 0, sizeof(is));
            assert(!memcmp(was, is, sizeof(was)));
        }
        TouchPad_SetLayoutWord(st, 0, TOUCH_CARD, TOUCH_LAYOUT_WORD(700, 800, 100));
        centre(TOUCH_CARD, &cx, &cy);
        assert(cx >= 1110 && cx <= 1130 && cy >= 566 && cy <= 586);
        assert(TouchPad_SetCardButton(0));
        clear_words();
    }
    assert(!TouchPad_SetCardButton(0)); /* leave it as it was */
}

int main(void)
{
    int x, y, ux, uy, dx, dy;
    /* Automatic: hidden, and nothing is the pad's, until a touch. */
    TouchPad_SetMode(TOUCH_PAD_AUTO);
    TouchPad_Layout(2280, 1080, 0);
    assert(TouchPad_Style() == TOUCH_STYLE_GAME);
    assert(!TouchPad_Shown() && !TouchPad_Covers(100, 600) &&
           !TouchPad_Rect(TOUCH_CROSS, &x, &y, &x, &y) && !TouchPad_Rect(TOUCH_CARD, &x, &y, &x, &y));
    assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 1, 100, 600) && TouchPad_Shown());
    assert(TouchPad_Update() == 0); /* the touch that showed it pressed nothing */
    TouchPad_Finger(TOUCH_FINGER_UP, 1, 100, 600);

    /* A D-pad arrow, held across updates and let go. */
    centre(TOUCH_UP, &ux, &uy);
    assert(TouchPad_Covers(ux, uy) && !TouchPad_Covers(1140, 540));
    assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 2, ux, uy));
    assert(TouchPad_Update() == TouchPad_Bit(TOUCH_UP) && TouchPad_Update() == TouchPad_Bit(TOUCH_UP));
    assert(TouchPad_Held(TOUCH_UP) && TouchPad_TakePresses() == TouchPad_Bit(TOUCH_UP) && !TouchPad_TakePresses());
    /* Sliding to the right arrow's side of the middle turns it into Right. */
    centre(TOUCH_RIGHT, &x, &y);
    TouchPad_Finger(TOUCH_FINGER_MOVE, 2, x, y);
    assert(TouchPad_Update() == TouchPad_Bit(TOUCH_RIGHT));
    /* Between Up and Right: both. */
    centre(TOUCH_DOWN, &dx, &dy);
    TouchPad_Finger(TOUCH_FINGER_MOVE, 2, x, uy);
    assert(TouchPad_Update() == (TouchPad_Bit(TOUCH_UP) | TouchPad_Bit(TOUCH_RIGHT)));
    TouchPad_Finger(TOUCH_FINGER_UP, 2, x, uy);
    assert(TouchPad_Update() == 0);

    /* A tap down and up between two updates is seen by one of them. */
    centre(TOUCH_CROSS, &x, &y);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 3, x, y);
    TouchPad_Finger(TOUCH_FINGER_UP, 3, x, y);
    assert(TouchPad_Update() == TouchPad_Bit(TOUCH_CROSS) && TouchPad_Update() == 0);
    /* A touch the system cancels lets go, as a lift does. */
    TouchPad_Finger(TOUCH_FINGER_DOWN, 3, x, y);
    assert(TouchPad_Update() == TouchPad_Bit(TOUCH_CROSS));
    assert(TouchPad_Finger(TOUCH_FINGER_CANCEL, 3, x, y) && TouchPad_Update() == 0);

    /* Two fingers: the D-pad and a face button together; a face finger
     * slides to the nearest button. */
    TouchPad_Finger(TOUCH_FINGER_DOWN, 4, dx, dy);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 5, x, y);
    assert(TouchPad_Update() == (TouchPad_Bit(TOUCH_DOWN) | TouchPad_Bit(TOUCH_CROSS)));
    centre(TOUCH_CIRCLE, &x, &y);
    TouchPad_Finger(TOUCH_FINGER_MOVE, 5, x, y);
    assert(TouchPad_Update() == (TouchPad_Bit(TOUCH_DOWN) | TouchPad_Bit(TOUCH_CIRCLE)));
    TouchPad_Finger(TOUCH_FINGER_UP, 4, dx, dy);
    TouchPad_Finger(TOUCH_FINGER_UP, 5, x, y);
    TouchPad_Update();

    /* The small buttons, each its own bit; one the finger slides off lets go. */
    centre(TOUCH_START, &x, &y);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 6, x, y);
    assert(TouchPad_Update() == 0x0008);
    TouchPad_Finger(TOUCH_FINGER_MOVE, 6, 1140, 540);
    assert(TouchPad_Update() == 0);
    TouchPad_Finger(TOUCH_FINGER_UP, 6, 1140, 540);
    centre(TOUCH_L1, &x, &y);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 7, x, y);
    assert(TouchPad_Update() == 0x0400);

    /* A key hides it again, and lets go of what it held. */
    assert(TouchPad_OtherInput() && !TouchPad_Shown() && !TouchPad_Covers(x, y));
    assert(TouchPad_Update() == 0);
    TouchPad_Finger(TOUCH_FINGER_UP, 7, x, y);

    /* Show keeps it without a touch; Hide never takes one. */
    assert(TouchPad_SetMode(TOUCH_PAD_SHOW) && TouchPad_Shown() && !TouchPad_OtherInput() && TouchPad_Shown());
    assert(TouchPad_SetMode(TOUCH_PAD_HIDE) && !TouchPad_Shown());
    assert(!TouchPad_Finger(TOUCH_FINGER_DOWN, 8, 100, 600) && !TouchPad_Shown() && TouchPad_Update() == 0);

    /* MENU: tapped once, it presses no pad button; it sits clear of the
     * D-pad (a touch on it is not an arrow) and is a button tall. The Game
     * style has no STATES, SPEED or top row. */
    assert(TouchPad_SetMode(TOUCH_PAD_SHOW) && TouchPad_Shown());
    centre(TOUCH_MENU, &x, &y);
    assert(TouchPad_Covers(x, y) && !TouchPad_TakeMenu());
    assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 9, x, y) && TouchPad_Held(TOUCH_MENU));
    assert(TouchPad_Update() == 0 && TouchPad_TakeMenu() && !TouchPad_TakeMenu());
    {
        int mx, my, mw, mh, ax, ay, aw, ah;
        TouchPad_Rect(TOUCH_MENU, &mx, &my, &mw, &mh);
        TouchPad_Rect(TOUCH_UP, &ax, &ay, &aw, &ah);
        assert(my + mh <= ay);
        assert(TouchPad_Covers(x, my - (1080 * 13 / 100 - mh) / 2 + 2)); /* the taller hit box */
        assert(!TouchPad_Rect(TOUCH_STATES, &ax, &ay, &aw, &ah) && !TouchPad_Rect(TOUCH_SPEED, &ax, &ay, &aw, &ah));
        assert(!TouchPad_TopRowBottom());
    }

    /* Blocked (a menu is up): nothing drawn, no touch taken, held let go. */
    centre(TOUCH_CROSS, &x, &y);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 10, x, y);
    assert(TouchPad_Update() == TouchPad_Bit(TOUCH_CROSS));
    assert(TouchPad_Block(1) && !TouchPad_Shown() && !TouchPad_Covers(x, y) && !TouchPad_Held(TOUCH_MENU));
    assert(TouchPad_Update() == 0 && !TouchPad_Finger(TOUCH_FINGER_DOWN, 11, x, y) && !TouchPad_Block(1));
    assert(TouchPad_Block(0) && TouchPad_Shown() && TouchPad_Covers(x, y));
    TouchPad_Finger(TOUCH_FINGER_UP, 9, x, y);
    TouchPad_Finger(TOUCH_FINGER_UP, 10, x, y);

    /* The free span: between the columns, the picture's middle in it. */
    {
        int left, right;
        assert(TouchPad_FreeSpan(&left, &right) && left < 1140 && right > 1140 && left > 0 && right < 2280);
        assert(!TouchPad_Covers(left, 540) && !TouchPad_Covers(right - 1, 540));
        /* With the density: a thumb is 48 dp at least and 80 dp at most. */
        TouchPad_Layout(2560, 1600, 0);
        assert(TouchPad_SetDensity(2.0f));
        centre(TOUCH_CROSS, &x, &y);
        TouchPad_Rect(TOUCH_CROSS, &dx, &dy, &ux, &uy);
        assert(ux == 160 && uy == 160);
        TouchPad_Layout(1280, 720, 0);
        TouchPad_Rect(TOUCH_CROSS, &dx, &dy, &ux, &uy);
        assert(ux == 96);
    }

    /* The Game style's buttons each take the touches on them, where its
     * buttons do not overlap (a shorter window, or a bar above the pad at
     * 2400 x 1080 and 440 dpi, brings SELECT and START into the D-pad's and
     * the face buttons' reach, as it always has). */
    check_hits("game", 2280, 1080, 0, 0.0f);
    check_hits("game", 1920, 1080, 0, 0.0f);
    check_hits("game", 2560, 1600, 0, 2.0f);
    check_hits("game", 1280, 720, 0, 2.0f);
    check_hits("game", 2400, 1080, 0, 2.75f);

    /* Simple: changing the style lays the pad out again and lets go of what
     * it held. */
    TouchPad_SetDensity(0.0f);
    TouchPad_Layout(2280, 1080, 0);
    centre(TOUCH_CROSS, &x, &y);
    TouchPad_Finger(TOUCH_FINGER_DOWN, 12, x, y);
    assert(TouchPad_Update() == TouchPad_Bit(TOUCH_CROSS));
    assert(TouchPad_SetStyle(TOUCH_STYLE_SIMPLE) && !TouchPad_SetStyle(TOUCH_STYLE_SIMPLE));
    assert(TouchPad_Style() == TOUCH_STYLE_SIMPLE && TouchPad_Update() == 0 && !TouchPad_Held(TOUCH_CROSS));
    TouchPad_Finger(TOUCH_FINGER_UP, 12, x, y);

    /* The top row: each tapped once presses no pad button, and only its own
     * Take sees it, once the finger lifts on it; the row sits in the middle
     * of the top edge, between the columns and above the rings, and is a
     * button tall to tap. */
    {
        static const TouchButton row[] = {TOUCH_MENU, TOUCH_STATES, TOUCH_SPEED};
        int k, mx, my, mw, mh, lx, ly, lw, lh, rx, ry, rw, rh, cx, cy;
        for (k = 0; k < 3; k++) {
            centre(row[k], &x, &y);
            assert(TouchPad_Covers(x, y) && !TouchPad_TakeMenu() && !TouchPad_TakeStates() && !TouchPad_TakeSpeed());
            assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 13, x, y) && TouchPad_Held(row[k]));
            assert(TouchPad_Update() == 0);
            assert(!TouchPad_TakeMenu() && !TouchPad_TakeStates() && !TouchPad_TakeSpeed());
            assert(TouchPad_Finger(TOUCH_FINGER_UP, 13, x, y) && !TouchPad_Held(row[k]));
            assert(TouchPad_TakeMenu() == (k == 0) && TouchPad_TakeStates() == (k == 1) &&
                   TouchPad_TakeSpeed() == (k == 2));
            assert(!TouchPad_TakeMenu() && !TouchPad_TakeStates() && !TouchPad_TakeSpeed());
            /* Brushed: lifted off the button, or slid onto it from the
             * picture (a finger that is not the pad's), it does nothing;
             * nor does a touch on it the system cancels. */
            TouchPad_Finger(TOUCH_FINGER_DOWN, 13, x, y);
            TouchPad_Finger(TOUCH_FINGER_MOVE, 13, 1140, 540);
            assert(!TouchPad_Held(row[k]));
            TouchPad_Finger(TOUCH_FINGER_UP, 13, 1140, 540);
            assert(!TouchPad_Finger(TOUCH_FINGER_DOWN, 14, 1140, 540));
            TouchPad_Finger(TOUCH_FINGER_MOVE, 14, x, y);
            TouchPad_Finger(TOUCH_FINGER_UP, 14, x, y);
            assert(TouchPad_Finger(TOUCH_FINGER_DOWN, 15, x, y) && TouchPad_Held(row[k]));
            assert(TouchPad_Finger(TOUCH_FINGER_CANCEL, 15, x, y) && !TouchPad_Held(row[k]));
            assert(!TouchPad_Finger(TOUCH_FINGER_UP, 15, x, y)); /* gone: a later lift is no one's */
            assert(!TouchPad_TakeMenu() && !TouchPad_TakeStates() && !TouchPad_TakeSpeed());
            TouchPad_Rect(row[k], &mx, &my, &mw, &mh);
            TouchPad_Rect(TOUCH_L2, &lx, &ly, &lw, &lh);
            TouchPad_Rect(TOUCH_R2, &rx, &ry, &rw, &rh);
            TouchPad_Centre(0, &cx, &cy);
            assert(mx > lx + lw && mx + mw < rx && my + mh < cy - TouchPad_RingRadius(0));
            assert(TouchPad_Covers(x, my + mh + 2)); /* the taller hit box */
            assert(TouchPad_TopRowBottom() > my + mh);
        }
        /* The columns: L2, L1 and SELECT down the left, clear of the D-pad's
         * ring; a touch between two takes the nearer. */
        TouchPad_Rect(TOUCH_L1, &mx, &my, &mw, &mh);
        TouchPad_Rect(TOUCH_SELECT, &rx, &ry, &rw, &rh);
        assert(lx == mx && mx == rx && ly + lh < my && my + mh < ry && ry + rh < cy - TouchPad_RingRadius(0));
        TouchPad_Finger(TOUCH_FINGER_DOWN, 13, lx + lw / 2, ly + lh + (my - ly - lh) / 2 + 3);
        assert(TouchPad_Update() == TouchPad_Bit(TOUCH_L1));
        TouchPad_Finger(TOUCH_FINGER_UP, 13, lx + lw / 2, my - 3);
        TouchPad_Update();
    }

    /* Simple's free span: between the rings and the columns. */
    {
        int left, right;
        assert(TouchPad_FreeSpan(&left, &right) && left < 1140 && right > 1140 && left > 0 && right < 2280);
        assert(!TouchPad_Covers(left, 540) && !TouchPad_Covers(right - 1, 540));
    }

    /* Simple's buttons each take the touches on them, and its rings only
     * those inside them, down to short windows (1280 x 720 and 1024 x 768 at
     * 440 dpi, under 307 dp tall). */
    check_hits("simple", 2280, 1080, 0, 0.0f);
    check_hits("simple", 1920, 1080, 0, 0.0f);
    check_hits("simple", 2560, 1600, 0, 2.0f);
    check_hits("simple", 1280, 720, 0, 2.75f);
    check_hits("simple", 1024, 768, 0, 2.75f);
    check_hits("simple", 2400, 1080, 72, 2.75f);
    check_hits("simple", 800, 480, 0, 1.5f);
    check_hits("simple", 1280, 400, 0, 3.0f);

    /* So short a window that 48 dp would put the columns into the ring: the
     * buttons get smaller instead. */
    {
        int left, right;
        TouchPad_Layout(1280, 400, 0);
        TouchPad_SetDensity(3.0f);
        TouchPad_Rect(TOUCH_SELECT, &dx, &dy, &ux, &uy);
        TouchPad_Centre(0, &x, &y);
        assert(TouchPad_Unit() < 64 && dy + uy < y - TouchPad_RingRadius(0));
        assert(!TouchPad_SetMode(TOUCH_PAD_HIDE) || !TouchPad_FreeSpan(&left, &right));
        assert(!TouchPad_TopRowBottom());
    }

    /* The player's own layout (Edit touch layout): untouched it is exactly
     * the layout before it could be edited, and a word holds a button where
     * it was put, through a drag, a pinch, a resize, a restart. */
    TouchPad_SetMode(TOUCH_PAD_SHOW);
    test_untouched();
    test_word_round_trip();
    test_store_load_cycles();
    test_orientation_apart();
    test_drag_and_clamp();
    test_resize_limits();
    test_pinch_cancel_reset();
    test_hands();
    test_garbled();
    test_held_let_go();
    test_card_button();
    puts("touch pad: showing, D-pad angles, face buttons, taps, fingers, hiding, MENU, blocking, density, "
         "both styles' hits, Simple's top row and columns, and the layout's words (untouched, round trip, "
         "store and load, drag, clamp, resize, pinch, cancel, reset, garbled, the EDIT button (off, on, tap) passed");
    return 0;
}
