/* The on-screen controller's layout, fingers and bits (touch_pad.h). */
#include "touch_pad.h"
#include <math.h>
#include <string.h>

#define FINGERS 10

typedef enum { ZONE_NONE, ZONE_DPAD, ZONE_FACE, ZONE_BUTTON } Zone;
typedef struct {
    int used;
    uint64_t id;
    Zone zone;
    TouchButton button; /* ZONE_BUTTON's */
    uint16_t bits;
    int x, y; /* where it is now */
} Finger;
/* A finger while the layout is edited: what it went down on, and where. */
typedef struct {
    int used, control, button; /* the edit's control, the button it drags: -1 none */
    uint64_t id;
    int x, y, grab_x, grab_y; /* where it is, and from it to the piece's middle */
} EditFinger;

/* PS1 pad bits, as Platform_Pad reports them. */
static const uint16_t bits_of[TOUCH_BUTTONS] = {
    [TOUCH_UP] = 0x0010, [TOUCH_RIGHT] = 0x0020, [TOUCH_DOWN] = 0x0040, [TOUCH_LEFT] = 0x0080,
    [TOUCH_TRIANGLE] = 0x1000, [TOUCH_CIRCLE] = 0x2000, [TOUCH_CROSS] = 0x4000, [TOUCH_SQUARE] = 0x8000,
    [TOUCH_L2] = 0x0100, [TOUCH_R2] = 0x0200, [TOUCH_L1] = 0x0400, [TOUCH_R1] = 0x0800,
    [TOUCH_SELECT] = 0x0001, [TOUCH_START] = 0x0008};

static int mode, style, touched, blocked, card_button, width, height, top;
static float density; /* window pixels per dp, 0 unknown (TouchPad_SetDensity) */
static int rects[TOUCH_BUTTONS][4]; /* all 0: not in this style */
/* A button's width, and how far from their middles the D-pad and the face
 * buttons take a touch; the percent of it each has in the player's layout. */
static int unit, reach, dpad_x, dpad_y, face_x, face_y, dpad_size, face_size;
static Finger fingers[FINGERS];
static uint16_t held, tapped, presses;
/* MENU, STATES, SPEED and CARD (TOUCH_MENU on): held now, and taps not yet taken. */
#define TOP_ROW(button) ((button) >= TOUCH_MENU)
static int row_down[TOUCH_BUTTONS], row_taps[TOUCH_BUTTONS];

/* The player's own layout (touch_pad.h, TouchPad_LayoutWord): one int for
 * each button, style and orientation, 0 untouched, else 1 + cx (10 bits),
 * cy (10 bits) and size (9 bits), cx and cy the middle in thousandths of the
 * window's width and height and size the percent of the button's own size.
 * The D-pad is one piece, kept under TOUCH_UP's word (its ring is centred on
 * the four arrows), and so is the face buttons' (under TOUCH_TRIANGLE's): the
 * art draws them round their middle, and a slide goes by the angle from it. */
#define LAYOUT_STYLES 2
#define LAYOUT_ORIENTATIONS 2
static int layout_words[LAYOUT_STYLES][LAYOUT_ORIENTATIONS][TOUCH_BUTTONS];
#define LAYOUT_COORD_BITS 10
#define LAYOUT_SIZE_BITS 9
#define LAYOUT_COORD_MAX ((1 << LAYOUT_COORD_BITS) - 1)
#define LAYOUT_SIZE_MIN 50
#define LAYOUT_SIZE_MAX 250

static int orientation(int w, int h) { return h > w; }
static int editing;
static void lay_out(void);
static void apply_layout(void);

/* A word's fields, or -1 each when it is out of range (0 is untouched). */
static void layout_fields(int word, int *cx, int *cy, int *size)
{
    *cx = *cy = *size = -1;
    if (word <= 0) return;
    {
        int fields = word - 1, most = (fields >> 2 * LAYOUT_COORD_BITS) + LAYOUT_SIZE_MIN;
        if (most < LAYOUT_SIZE_MIN || most > LAYOUT_SIZE_MAX) return;
        *cx = fields & LAYOUT_COORD_MAX;
        *cy = fields >> LAYOUT_COORD_BITS & LAYOUT_COORD_MAX;
        *size = most;
    }
}

static int layout_word(int cx, int cy, int size)
{
    if (size < LAYOUT_SIZE_MIN) size = LAYOUT_SIZE_MIN;
    if (size > LAYOUT_SIZE_MAX) size = LAYOUT_SIZE_MAX;
    return TOUCH_LAYOUT_WORD(cx < 0 ? 0 : cx > LAYOUT_COORD_MAX ? LAYOUT_COORD_MAX : cx,
                            cy < 0 ? 0 : cy > LAYOUT_COORD_MAX ? LAYOUT_COORD_MAX : cy, size);
}

int TouchPad_LayoutWord(int style, int portrait, TouchButton button)
{
    if (button >= TOUCH_BUTTONS || style < 0 || style >= LAYOUT_STYLES || portrait < 0 || portrait >= LAYOUT_ORIENTATIONS)
        return 0;
    return layout_words[style][portrait][button];
}

void TouchPad_SetLayoutWord(int style, int portrait, TouchButton button, int word)
{
    int cx, cy, size;
    if (button >= TOUCH_BUTTONS || style < 0 || style >= LAYOUT_STYLES || portrait < 0 || portrait >= LAYOUT_ORIENTATIONS)
        return;
    layout_fields(word, &cx, &cy, &size);
    layout_words[style][portrait][button] = cx < 0 ? 0 : layout_word(cx, cy, size);
    lay_out();
}

uint16_t TouchPad_Bit(TouchButton button) { return button < TOUCH_BUTTONS ? bits_of[button] : 0; }

int TouchPad_Shown(void)
{
    return width > 0 && height > 0 && !blocked && (mode == TOUCH_PAD_SHOW || (mode == TOUCH_PAD_AUTO && touched));
}

static void place(TouchButton button, int x, int y, int w, int h)
{
    rects[button][0] = x;
    rects[button][1] = y;
    rects[button][2] = w;
    rects[button][3] = h;
}

/* A button is about a thumb's width: 13% of the window's short side, and
 * where the density is known 48 to 80 dp of it (the smallest target a
 * finger hits, and no bigger than one, so a tablet's buttons stay at the
 * edges), but never above 16% of the short side. */
static int button_size(void)
{
    int shorter = width < height ? width : height, s = shorter * 13 / 100;
    if (density > 0) {
        int least = (int)(48 * density + 0.5f), most = (int)(80 * density + 0.5f);
        if (s < least) s = least;
        if (s > most) s = most;
        if (s > shorter * 16 / 100) s = shorter * 16 / 100;
    }
    return s;
}

/* Game: the D-pad and the face buttons sit in the middle of the left and
 * right sides (where the 4:3 picture leaves black bars on a phone), the
 * shoulders above them, SELECT and START below; MENU under L2/L1, and CARD
 * (the EDIT word) right of MENU on its row when SetCardButton asks for it;
 * the D-pad's reach (two buttons from its middle) starting below MENU's. */
static void lay_out_game(int s)
{
    int m = s * 35 / 100, bottom, menu_y;
    unit = s;
    reach = 2 * s;
    dpad_x = m + s * 3 / 2;
    face_x = width - m - s * 3 / 2;
    dpad_y = face_y = top + (height - top) * 56 / 100;
    menu_y = top + m / 2 + s + m / 2;
    if (dpad_y - 2 * s < menu_y + s) dpad_y = face_y = menu_y + 3 * s;
    place(TOUCH_MENU, m, menu_y + s / 4, s * 4 / 3, s / 2);
    if (card_button)
        place(TOUCH_CARD, m + s * 5 / 3, menu_y + s / 4, s * 4 / 3, s / 2);
    place(TOUCH_UP, dpad_x - s / 2, dpad_y - s * 3 / 2, s, s);
    place(TOUCH_DOWN, dpad_x - s / 2, dpad_y + s / 2, s, s);
    place(TOUCH_LEFT, dpad_x - s * 3 / 2, dpad_y - s / 2, s, s);
    place(TOUCH_RIGHT, dpad_x + s / 2, dpad_y - s / 2, s, s);
    place(TOUCH_TRIANGLE, face_x - s / 2, face_y - s * 3 / 2, s, s);
    place(TOUCH_CROSS, face_x - s / 2, face_y + s / 2, s, s);
    place(TOUCH_SQUARE, face_x - s * 3 / 2, face_y - s / 2, s, s);
    place(TOUCH_CIRCLE, face_x + s / 2, face_y - s / 2, s, s);
    place(TOUCH_L2, m, top + m / 2, s, s);
    place(TOUCH_L1, m + s * 23 / 20, top + m / 2, s, s);
    place(TOUCH_R1, width - m - s * 43 / 20, top + m / 2, s, s);
    place(TOUCH_R2, width - m - s, top + m / 2, s, s);
    bottom = height - m / 2;
    place(TOUCH_SELECT, dpad_x - s, bottom - s * 3 / 5, s * 2, s / 2);
    place(TOUCH_START, face_x - s * 4 / 5, bottom - s * 4 / 5, s * 8 / 5, s * 4 / 5);
}

/* Simple: laid out as a handheld's, the picture's middle left clear: L2, L1
 * and SELECT down the top left corner and R2, R1 and START down the top
 * right, each a frame 1.6 buttons wide; the D-pad in the bottom left corner
 * and the face buttons in the bottom right, each a ring 3.2 buttons across
 * (which is all it takes a touch in) with its buttons a button from its
 * middle; MENU, STATES and SPEED in a row in the middle of the top edge,
 * about half a button tall; and CARD (the EDIT word) with them, last, when
 * SetCardButton asks for it and the four fit between the columns, else on
 * a line of its own below the row. The buttons are never so big that the
 * columns reach the rings below them (6.4 buttons tall in all). */
#define COLUMN_W(s) ((s) * 8 / 5)
#define TALL_H(s) ((s) * 4 / 5)
#define SHORT_H(s) ((s) * 5 / 8)
#define GAP(s) ((s) * 22 / 100)
#define RING(s) ((s) * 8 / 5)
#define ROW_H(s) ((s) * 11 / 20)
static void lay_out_simple(int s)
{
    int m, y, row_x, row_w[3], i, card_w, four;
    if (s * 64 / 10 > height - top) s = (height - top) * 10 / 64;
    if (s < 1) s = 1;
    m = s * 35 / 100;
    unit = s;
    reach = RING(s);
    y = top + m / 2;
    place(TOUCH_L2, m, y, COLUMN_W(s), TALL_H(s));
    place(TOUCH_R2, width - m - COLUMN_W(s), y, COLUMN_W(s), TALL_H(s));
    y += TALL_H(s) + GAP(s);
    place(TOUCH_L1, m, y, COLUMN_W(s), TALL_H(s));
    place(TOUCH_R1, width - m - COLUMN_W(s), y, COLUMN_W(s), TALL_H(s));
    y += TALL_H(s) + GAP(s);
    place(TOUCH_SELECT, m, y, COLUMN_W(s), SHORT_H(s));
    place(TOUCH_START, width - m - COLUMN_W(s), y, COLUMN_W(s), SHORT_H(s));
    dpad_x = m + RING(s);
    face_x = width - m - RING(s);
    dpad_y = face_y = height - m / 2 - RING(s);
    place(TOUCH_UP, dpad_x - s / 2, dpad_y - s * 3 / 2, s, s);
    place(TOUCH_DOWN, dpad_x - s / 2, dpad_y + s / 2, s, s);
    place(TOUCH_LEFT, dpad_x - s * 3 / 2, dpad_y - s / 2, s, s);
    place(TOUCH_RIGHT, dpad_x + s / 2, dpad_y - s / 2, s, s);
    place(TOUCH_TRIANGLE, face_x - s / 2, face_y - s * 3 / 2, s, s);
    place(TOUCH_CROSS, face_x - s / 2, face_y + s / 2, s, s);
    place(TOUCH_SQUARE, face_x - s * 3 / 2, face_y - s / 2, s, s);
    place(TOUCH_CIRCLE, face_x + s / 2, face_y - s / 2, s, s);
    /* MENU and STATES hold an icon, SPEED an icon and "x4"; CARD a word. */
    row_w[0] = row_w[1] = s * 19 / 20;
    row_w[2] = s * 6 / 5;
    card_w = s * 19 / 20;
    four = row_w[0] + row_w[1] + row_w[2] + card_w + 3 * (s / 10);
    if (card_button && width / 2 + four / 2 <= width - m - COLUMN_W(s) - s / 5) {
        /* The four fit between the columns: one row, CARD last. */
        row_x = width / 2 - four / 2;
        for (i = 0; i < 3; i++) {
            place((TouchButton)(TOUCH_MENU + i), row_x, top, row_w[i], ROW_H(s));
            row_x += row_w[i] + s / 10;
        }
        place(TOUCH_CARD, row_x, top, card_w, ROW_H(s));
    } else {
        row_x = width / 2 - (row_w[0] + row_w[1] + row_w[2] + 2 * (s / 10)) / 2;
        for (i = 0; i < 3; i++) {
            place((TouchButton)(TOUCH_MENU + i), row_x, top, row_w[i], ROW_H(s));
            row_x += row_w[i] + s / 10;
        }
        if (card_button) /* too narrow for the four: CARD centred below the row */
            place(TOUCH_CARD, width / 2 - card_w / 2, top + ROW_H(s) + s / 2, card_w, ROW_H(s));
    }
}

static void lay_out(void)
{
    memset(rects, 0, sizeof(rects));
    if (style == TOUCH_STYLE_SIMPLE) lay_out_simple(button_size());
    else lay_out_game(button_size());
    apply_layout();
}

static void lay_out(void);

static TouchButton piece_of(TouchButton button);
static void piece_centre(TouchButton piece, int *x, int *y);

/* How far a piece moves for its middle to come to x, y, or as near as keeps
 * every button of it whole in the window below the bar. 0 when the piece is
 * larger than the window. */
static int piece_shift(TouchButton piece, int x, int y, int *dx, int *dy)
{
    int i, lowest = top > 0 ? top : 0, ox, oy, x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
    piece_centre(piece, &ox, &oy);
    for (i = 0; i < TOUCH_BUTTONS; i++) {
        const int *r = rects[i];
        if (piece_of((TouchButton)i) != piece || !r[2]) continue;
        if (r[0] < x0) x0 = r[0];
        if (r[1] < y0) y0 = r[1];
        if (r[0] + r[2] > x1) x1 = r[0] + r[2];
        if (r[1] + r[3] > y1) y1 = r[1] + r[3];
    }
    if (x1 < x0 || x1 - x0 > width || y1 - y0 > height - lowest) return 0;
    *dx = x - ox;
    *dy = y - oy;
    if (x1 + *dx > width) *dx = width - x1;
    if (x0 + *dx < 0) *dx = -x0;
    if (y1 + *dy > height) *dy = height - y1;
    if (y0 + *dy < lowest) *dy = lowest - y0;
    return 1;
}

/* The pieces the layout is edited as: the D-pad (its four arrows and its
 * ring, under TOUCH_UP's word), the face buttons' (under TOUCH_TRIANGLE's),
 * and every other button alone. */
static TouchButton piece_of(TouchButton button)
{
    if (button <= TOUCH_RIGHT) return TOUCH_UP;
    if (button >= TOUCH_TRIANGLE && button <= TOUCH_SQUARE) return TOUCH_TRIANGLE;
    return button;
}

/* The middle of a piece: the average of its buttons' middles, which is the
 * D-pad's and the face buttons' ring centres (the ring is drawn round them,
 * and a slide goes by the angle from them), or a lone button's own. */
static void piece_centre(TouchButton piece, int *x, int *y)
{
    int i, n = 0, sx = 0, sy = 0;
    for (i = 0; i < TOUCH_BUTTONS; i++) {
        if (piece_of((TouchButton)i) != piece || !rects[i][2]) continue;
        sx += rects[i][0] + rects[i][2] / 2;
        sy += rects[i][1] + rects[i][3] / 2;
        n++;
    }
    *x = n ? sx / n : 0;
    *y = n ? sy / n : 0;
}

/* A piece scaled about its middle by a percent: every button of it, but a
 * button at least a finger's across (half a button: its hit box is larger),
 * so a piece cannot shrink to nothing. */
static void scale_piece(TouchButton piece, int percent)
{
    int i, least = button_size() / 2, ox, oy;
    if (percent < LAYOUT_SIZE_MIN) percent = LAYOUT_SIZE_MIN;
    if (percent > LAYOUT_SIZE_MAX) percent = LAYOUT_SIZE_MAX;
    piece_centre(piece, &ox, &oy);
    for (i = 0; i < TOUCH_BUTTONS; i++) {
        int *r = rects[i];
        if (piece_of((TouchButton)i) != piece || !r[2]) continue;
        r[0] = ox + (r[0] - ox) * percent / 100;
        r[1] = oy + (r[1] - oy) * percent / 100;
        r[2] = r[2] * percent / 100 > least ? r[2] * percent / 100 : least;
        r[3] = r[3] * percent / 100 > least ? r[3] * percent / 100 : least;
    }
}

/* The player's layout put over the style's own (the one function that lays
 * the pad out): each piece with a word is scaled about its middle and moved
 * to the word's place, or as near as keeps it whole in the window (a word
 * made on another screen), and no larger than fits there. One without a word
 * is exactly as the style laid it. */
static void apply_layout(void)
{
    int portrait = orientation(width, height), b, i;
    dpad_size = face_size = 100;
    for (b = 0; b < TOUCH_BUTTONS; b++) {
        int cx, cy, size, dx, dy, fits, was[TOUCH_BUTTONS][4];
        if (piece_of((TouchButton)b) != (TouchButton)b || !rects[b][2]) continue;
        layout_fields(TouchPad_LayoutWord(style, portrait, (TouchButton)b), &cx, &cy, &size);
        if (cx < 0) continue;
        memcpy(was, rects, sizeof(was));
        for (;; size -= 10) {
            scale_piece((TouchButton)b, size);
            fits = piece_shift((TouchButton)b, (cx * width + 500) / 1000, (cy * height + 500) / 1000, &dx, &dy);
            if (fits || size <= LAYOUT_SIZE_MIN) break;
            memcpy(rects, was, sizeof(was));
        }
        if (!fits) {
            memcpy(rects, was, sizeof(was));
            continue;
        }
        for (i = 0; i < TOUCH_BUTTONS; i++) {
            if (piece_of((TouchButton)i) != (TouchButton)b || !rects[i][2]) continue;
            rects[i][0] += dx;
            rects[i][1] += dy;
        }
        if (b == TOUCH_UP) {
            piece_centre(TOUCH_UP, &dpad_x, &dpad_y);
            dpad_size = size;
        } else if (b == TOUCH_TRIANGLE) {
            piece_centre(TOUCH_TRIANGLE, &face_x, &face_y);
            face_size = size;
        }
    }
}

/* Whether the player made a layout for the style and the way the window is
 * held: what only such a layout needs is done for no other. */
static int laid_by_player(void)
{
    int i;
    for (i = 0; i < TOUCH_BUTTONS; i++)
        if (layout_words[style][orientation(width, height)][i]) return 1;
    return 0;
}

static void place_edit_row(void);
static void edit_regrip(void);

int TouchPad_SetDensity(float pixels_per_dp)
{
    if (pixels_per_dp == density) return 0;
    density = pixels_per_dp;
    lay_out();
    return TouchPad_Shown();
}

int TouchPad_Layout(int window_w, int window_h, int bar)
{
    if (window_w == width && window_h == height && bar == top) return 0;
    width = window_w;
    height = window_h;
    top = bar;
    lay_out();
    if (editing) place_edit_row();
    return TouchPad_Shown();
}

int TouchPad_Rect(TouchButton button, int *x, int *y, int *w, int *h)
{
    if (!TouchPad_Shown() || button >= TOUCH_BUTTONS || !rects[button][2]) return 0;
    *x = rects[button][0];
    *y = rects[button][1];
    *w = rects[button][2];
    *h = rects[button][3];
    return 1;
}

int TouchPad_Held(TouchButton button)
{
    if (button >= TOUCH_BUTTONS) return 0;
    if (TOP_ROW(button)) return row_down[button];
    return (held & bits_of[button]) != 0;
}

void TouchPad_Centre(int face, int *x, int *y)
{
    *x = face ? face_x : dpad_x;
    *y = face ? face_y : dpad_y;
}

int TouchPad_Unit(void) { return unit; }
int TouchPad_RingRadius(int face) { return reach * (face ? face_size : dpad_size) / 100; }
int TouchPad_Style(void) { return style; }

static long distance2(int x, int y, int cx, int cy) { return (long)(x - cx) * (x - cx) + (long)(y - cy) * (y - cy); }

/* A button's rectangle, a little larger to aim at; the short ones (SELECT,
 * START, MENU, Simple's top row) as tall as a button to tap. */
static int in_button(TouchButton button, int x, int y)
{
    int grow = unit * 15 / 100, top = rects[button][1], h = rects[button][3];
    if (h < unit) {
        top -= (unit - h) / 2;
        h = unit;
    }
    return x >= rects[button][0] - grow && y >= top - grow && x < rects[button][0] + rects[button][2] + grow &&
           y < top + h + grow;
}

/* The D-pad's and the face buttons' reach first, then a button: with Game's
 * the first whose larger rectangle takes the touch; with Simple's the one
 * of those whose middle is nearest (a column's stacked buttons reach into
 * each other's). */
static Zone zone_at(int x, int y, TouchButton *button)
{
    TouchButton b;
    long dpad = TouchPad_RingRadius(0), face = TouchPad_RingRadius(1), best = -1;
    /* A button the player put inside a reach is still that button. */
    for (b = TOUCH_L1; laid_by_player() && b < TOUCH_BUTTONS; b++) {
        const int *r = rects[b];
        long d = distance2(x, y, r[0] + r[2] / 2, r[1] + r[3] / 2);
        if (!r[2] || x < r[0] || y < r[1] || x >= r[0] + r[2] || y >= r[1] + r[3] || (best >= 0 && d >= best)) continue;
        *button = b;
        best = d;
    }
    if (best >= 0) return ZONE_BUTTON;
    if (distance2(x, y, dpad_x, dpad_y) <= dpad * dpad) return ZONE_DPAD;
    if (distance2(x, y, face_x, face_y) <= face * face) return ZONE_FACE;
    for (b = TOUCH_L1; b < TOUCH_BUTTONS; b++) {
        long d;
        if (!rects[b][2] || !in_button(b, x, y)) continue;
        if (style != TOUCH_STYLE_SIMPLE) {
            *button = b;
            return ZONE_BUTTON;
        }
        d = distance2(x, y, rects[b][0] + rects[b][2] / 2, rects[b][1] + rects[b][3] / 2);
        if (best < 0 || d < best) {
            best = d;
            *button = b;
        }
    }
    return best < 0 ? ZONE_NONE : ZONE_BUTTON;
}

/* What a finger of its zone presses at x, y. The D-pad goes by the angle
 * from its middle, so the diagonals between two arrows press both; the
 * face buttons by the nearest one. */
static uint16_t press_at(const Finger *finger, int x, int y)
{
    int dx = x - dpad_x, dy = y - dpad_y, i, nearest = -1;
    long best = 0;
    double length, c, s;
    static const TouchButton face[] = {TOUCH_TRIANGLE, TOUCH_CIRCLE, TOUCH_CROSS, TOUCH_SQUARE};
    uint16_t out = 0;
    switch (finger->zone) {
    case ZONE_DPAD:
        length = sqrt((double)dx * dx + (double)dy * dy);
        if (length < unit * 0.3 * dpad_size / 100) return 0; /* the middle presses nothing */
        c = dx / length;
        s = dy / length;
        if (c > 0.383) out |= bits_of[TOUCH_RIGHT]; /* 67.5 degrees each way */
        if (c < -0.383) out |= bits_of[TOUCH_LEFT];
        if (s > 0.383) out |= bits_of[TOUCH_DOWN];
        if (s < -0.383) out |= bits_of[TOUCH_UP];
        return out;
    case ZONE_FACE:
        best = (long)unit * 3 * face_size / 100;
        if (distance2(x, y, face_x, face_y) > best * best) return 0; /* slid well away */
        for (i = 0; i < 4; i++) {
            const int *r = rects[face[i]];
            long d = distance2(x, y, r[0] + r[2] / 2, r[1] + r[3] / 2);
            if (nearest < 0 || d < best) {
                nearest = i;
                best = d;
            }
        }
        return bits_of[face[nearest]];
    case ZONE_BUTTON:
        return in_button(finger->button, x, y) ? bits_of[finger->button] : 0;
    default:
        return 0;
    }
}

static int refresh(void)
{
    uint16_t now = 0;
    int i, down[TOUCH_BUTTONS] = {0}, changed = 0;
    for (i = 0; i < FINGERS; i++) {
        if (fingers[i].used) now |= fingers[i].bits;
        if (fingers[i].used && fingers[i].zone == ZONE_BUTTON && TOP_ROW(fingers[i].button))
            down[fingers[i].button] |= in_button(fingers[i].button, fingers[i].x, fingers[i].y);
    }
    presses |= now & ~held;
    tapped |= now & ~held;
    for (i = TOUCH_MENU; i < TOUCH_BUTTONS; i++) {
        changed |= down[i] != row_down[i];
        row_down[i] = down[i];
    }
    if (now == held && !changed) return 0;
    held = now;
    return 1;
}

static void release_all(void)
{
    memset(fingers, 0, sizeof(fingers));
    refresh();
}

int TouchPad_SetMode(int wanted)
{
    int was = TouchPad_Shown();
    if (wanted == mode) return 0;
    mode = wanted;
    if (!TouchPad_Shown()) release_all();
    return was != TouchPad_Shown();
}

int TouchPad_SetStyle(int wanted)
{
    wanted = wanted == TOUCH_STYLE_SIMPLE ? TOUCH_STYLE_SIMPLE : TOUCH_STYLE_GAME;
    if (wanted == style) return 0;
    style = wanted;
    release_all(); /* its fingers were on the other layout */
    memset(row_taps, 0, sizeof(row_taps));
    lay_out();
    return TouchPad_Shown();
}

int TouchPad_Block(int wanted)
{
    int was = TouchPad_Shown();
    wanted = !!wanted;
    if (wanted == blocked) return 0;
    blocked = wanted;
    if (blocked) release_all();
    return was != TouchPad_Shown();
}

/* Whether the EDIT button shows (Game > Edit a card by clicking it). 1 when
 * what is shown changed. */
int TouchPad_SetCardButton(int wanted)
{
    wanted = !!wanted;
    if (wanted == card_button) return 0;
    card_button = wanted;
    release_all();
    row_taps[TOUCH_CARD] = 0;
    lay_out();
    return TouchPad_Shown();
}

static int take(TouchButton button)
{
    int taps = row_taps[button];
    row_taps[button] = 0;
    return taps != 0;
}

int TouchPad_TakeMenu(void) { return take(TOUCH_MENU); }
int TouchPad_TakeStates(void) { return take(TOUCH_STATES); }
int TouchPad_TakeSpeed(void) { return take(TOUCH_SPEED); }
int TouchPad_TakeCard(void) { return take(TOUCH_CARD); }

/* The inner edges of the D-pad's and the face buttons' reach and of the
 * buttons at the sides; Simple's top row, in the middle, is left to
 * TouchPad_TopRowBottom. None (0) when the player's own layout leaves less
 * than a third of the window between them: what is drawn there goes over it. */
int TouchPad_FreeSpan(int *left, int *right)
{
    int i, grow = unit * 15 / 100;
    if (!TouchPad_Shown()) return 0;
    *left = dpad_x + TouchPad_RingRadius(0); /* zone_at */
    *right = face_x - TouchPad_RingRadius(1);
    for (i = 0; i < TOUCH_BUTTONS; i++) {
        const int *r = rects[i];
        if (!r[2] || (style == TOUCH_STYLE_SIMPLE && TOP_ROW(i))) continue;
        if (r[0] + r[2] / 2 < width / 2) {
            if (r[0] + r[2] + grow > *left) *left = r[0] + r[2] + grow;
        } else if (r[0] - grow < *right) {
            *right = r[0] - grow;
        }
    }
    return !laid_by_player() || *right - *left >= width / 3;
}

int TouchPad_TopRowBottom(void)
{
    int grow = unit * 15 / 100, h = rects[TOUCH_MENU][3], bottom;
    if (!TouchPad_Shown() || style != TOUCH_STYLE_SIMPLE) return 0;
    if (laid_by_player() && rects[TOUCH_MENU][1] > top + (height - top) / 4) return 0; /* the player took it off the top */
    bottom = rects[TOUCH_MENU][1] + h + (h < unit ? (unit - h) / 2 : 0) + grow; /* in_button's reach */
    /* CARD on a line below the row reaches further down. */
    if (rects[TOUCH_CARD][2] && rects[TOUCH_CARD][1] > rects[TOUCH_MENU][1]) {
        int ch = rects[TOUCH_CARD][3], card = rects[TOUCH_CARD][1] + ch + (ch < unit ? (unit - ch) / 2 : 0) + grow;
        if (card > bottom) bottom = card;
    }
    return bottom;
}

int TouchPad_OtherInput(void)
{
    if (mode != TOUCH_PAD_AUTO || !touched) return 0;
    touched = 0;
    release_all();
    return 1;
}

int TouchPad_Covers(int x, int y)
{
    TouchButton button;
    if (editing) return TouchPad_Shown(); /* every touch in the window is the edit's */
    return TouchPad_Shown() && zone_at(x, y, &button) != ZONE_NONE;
}

/* --- editing the layout ----------------------------------------------- */

/* The edit's own: the button selected (a piece's first button), whether the
 * last edit kept the layout, the words as EditBegin found them (Cancel puts
 * them back), the edit's fingers, and the pinch's base (the two fingers'
 * distance and the piece's size then). */
static int edit_selected = -1, edit_kept;
static int edit_begin_words[LAYOUT_STYLES][LAYOUT_ORIENTATIONS][TOUCH_BUTTONS];
static EditFinger edit_fingers[FINGERS];
static int pinch_distance = -1, pinch_size, edit_row_y;

int TouchPad_Editing(void) { return editing; }

int TouchPad_EditBegin(void)
{
    if (editing) return 0;
    release_all(); /* nothing the pad held is pressed by the edit */
    memset(edit_fingers, 0, sizeof(edit_fingers));
    memcpy(edit_begin_words, layout_words, sizeof(layout_words));
    editing = 1;
    edit_selected = -1;
    edit_kept = 0;
    pinch_distance = -1;
    place_edit_row();
    return 1;
}

int TouchPad_EditEnd(int keep)
{
    if (!editing) return 0;
    if (!keep) memcpy(layout_words, edit_begin_words, sizeof(layout_words));
    editing = 0;
    edit_kept = keep != 0;
    edit_selected = -1;
    pinch_distance = -1;
    memset(edit_fingers, 0, sizeof(edit_fingers));
    lay_out();
    return 1;
}

int TouchPad_TakeKept(void)
{
    int kept = edit_kept;
    edit_kept = 0;
    return kept;
}

int TouchPad_EditSelected(TouchButton button)
{
    return editing && edit_selected >= 0 && button < TOUCH_BUTTONS && (int)piece_of(button) == edit_selected;
}

/* The controls' row and the hint under it go where they cover the least of
 * the buttons as the edit finds them, the highest such place: one under the
 * row could not be taken hold of. */
static void place_edit_row(void)
{
    int s = button_size(), x, y, w, h, i, right, tall, step = s / 4 > 0 ? s / 4 : 1;
    long best = -1;
    edit_row_y = top + s / 2;
    TouchPad_EditControlRect(TOUCH_EDIT_LARGER, &x, &y, &w, &h);
    right = x + w;
    TouchPad_EditControlRect(TOUCH_EDIT_DONE, &x, &y, &w, &h);
    tall = h * 9 / 4;
    for (y = top + s / 2; y + tall <= height; y += step) {
        long covered = 0;
        for (i = 0; i < TOUCH_BUTTONS; i++) {
            const int *r = rects[i];
            int x0 = r[0] > x ? r[0] : x, x1 = r[0] + r[2] < right ? r[0] + r[2] : right;
            int y0 = r[1] > y ? r[1] : y, y1 = r[1] + r[3] < y + tall ? r[1] + r[3] : y + tall;
            if (r[2] && x1 > x0 && y1 > y0) covered += (long)(x1 - x0) * (y1 - y0);
        }
        if (best >= 0 && covered >= best) continue;
        best = covered;
        edit_row_y = y;
    }
    if (best < 0) edit_row_y = height > tall ? height - tall : 0; /* a window hardly taller than the row */
}

int TouchPad_EditControlRect(TouchEditControl control, int *x, int *y, int *w, int *h)
{
    int s = button_size(), gap = s / 5, total, left;
    if (!editing || control < 0 || control >= TOUCH_EDIT_CONTROLS) return 0;
    *w = s * 21 / 20 > 1 ? s * 21 / 20 : 1;
    *h = s * 3 / 5 > 1 ? s * 3 / 5 : 1;
    total = TOUCH_EDIT_CONTROLS * *w + (TOUCH_EDIT_CONTROLS - 1) * gap;
    left = width / 2 - total / 2;
    *x = left + (int)control * (*w + gap);
    *y = edit_row_y;
    return 1;
}

static const char *const edit_names[TOUCH_EDIT_CONTROLS] = {"Done", "Cancel", "Reset", "-", "+"};

const char *TouchPad_EditControlName(TouchEditControl control)
{
    return control >= 0 && control < TOUCH_EDIT_CONTROLS ? edit_names[control] : "";
}

int TouchPad_EditHint(const char **hint)
{
    static const char text[] = "Drag a button. Pinch or - + to resize.";
    *hint = text;
    return editing;
}

/* The selected piece's place and size as its word says them, or as the layout
 * has them when it is untouched: the middle in thousandths, the size in
 * percent. 0 when nothing is selected. */
static int edit_piece(int *cx, int *cy, int *size)
{
    TouchButton piece;
    if (edit_selected < 0) return 0;
    piece = piece_of((TouchButton)edit_selected);
    layout_fields(TouchPad_LayoutWord(style, orientation(width, height), piece), cx, cy, size);
    if (*cx < 0) {
        piece_centre(piece, cx, cy);
        *cx = width > 0 ? (*cx * 1000 + width / 2) / width : 0;
        *cy = height > 0 ? (*cy * 1000 + height / 2) / height : 0;
        *size = 100;
    }
    return 1;
}

static void edit_set_piece(int cx, int cy, int size)
{
    if (edit_selected < 0) return;
    TouchPad_SetLayoutWord(style, orientation(width, height), piece_of((TouchButton)edit_selected),
                           layout_word(cx, cy, size));
}

/* A step of the - and + controls: a tenth of the piece's own size, within
 * 50% and 250% of it. */
static int edit_resize(int larger)
{
    int cx, cy, size, was;
    if (!edit_piece(&cx, &cy, &was)) return 0;
    size = was + (larger ? 10 : -10);
    if (size < LAYOUT_SIZE_MIN) size = LAYOUT_SIZE_MIN;
    if (size > LAYOUT_SIZE_MAX) size = LAYOUT_SIZE_MAX;
    if (size == was) return 0;
    edit_set_piece(cx, cy, size);
    return 1;
}

int TouchPad_EditPress(TouchEditControl control)
{
    if (!editing) return 0;
    switch (control) {
    case TOUCH_EDIT_DONE: return TouchPad_EditEnd(1);
    case TOUCH_EDIT_CANCEL: return TouchPad_EditEnd(0);
    case TOUCH_EDIT_RESET: /* this style and orientation's, as before any edit */
        memset(layout_words[style][orientation(width, height)], 0, sizeof(layout_words[0][0]));
        lay_out();
        edit_regrip();
        return 1;
    case TOUCH_EDIT_SMALLER:
    case TOUCH_EDIT_LARGER:
        if (!edit_resize(control == TOUCH_EDIT_LARGER)) return 0;
        edit_regrip(); /* a finger may be on a piece as a key asks for this */
        return 1;
    default: break;
    }
    return 0;
}

/* The control at x, y (-1 none): the whole row takes the touches first, so no
 * button under it can take them. */
static int edit_control_at(int x, int y)
{
    int i, cx, cy, cw, ch;
    for (i = 0; i < TOUCH_EDIT_CONTROLS; i++) {
        if (!TouchPad_EditControlRect((TouchEditControl)i, &cx, &cy, &cw, &ch)) continue;
        if (x >= cx && y >= cy && x < cx + cw && y < cy + ch) return i;
    }
    return -1;
}

/* The button whose hit box takes x, y, the nearest of them, else the D-pad or
 * the face buttons by their reach (their middle is no button's), or -1. */
static int edit_button_at(int x, int y)
{
    int i, found = -1;
    long best = 0, dpad = TouchPad_RingRadius(0), face = TouchPad_RingRadius(1);
    for (i = 0; i < TOUCH_BUTTONS; i++) {
        const int *r = rects[i];
        long d = distance2(x, y, r[0] + r[2] / 2, r[1] + r[3] / 2);
        if (!r[2] || !in_button((TouchButton)i, x, y) || (found >= 0 && d >= best)) continue;
        found = i;
        best = d;
    }
    if (found >= 0) return found;
    if (distance2(x, y, dpad_x, dpad_y) <= dpad * dpad) return TOUCH_UP;
    return distance2(x, y, face_x, face_y) <= face * face ? TOUCH_TRIANGLE : -1;
}

/* The distance between the first two fingers that are not on a control, -1
 * with fewer than two. */
static int pinch_span(void)
{
    int i;
    const EditFinger *a = NULL;
    for (i = 0; i < FINGERS; i++) {
        const EditFinger *b = &edit_fingers[i];
        if (!b->used || b->control >= 0) continue;
        if (a) return (int)sqrt((double)(a->x - b->x) * (a->x - b->x) + (double)(a->y - b->y) * (a->y - b->y));
        a = b;
    }
    return -1;
}

/* A finger landed, lifted or pressed a control: the pinch, if two are down,
 * and the drag of each go on from where the pieces and the fingers are now. */
static void edit_regrip(void)
{
    int i, cx, cy;
    pinch_distance = -1;
    if (edit_piece(&cx, &cy, &pinch_size)) pinch_distance = pinch_span();
    if (pinch_distance == 0) pinch_distance = 1;
    for (i = 0; i < FINGERS; i++) {
        EditFinger *finger = &edit_fingers[i];
        if (!finger->used || finger->button < 0) continue;
        piece_centre(piece_of((TouchButton)finger->button), &cx, &cy);
        finger->grab_x = cx - finger->x;
        finger->grab_y = cy - finger->y;
    }
}

/* Two fingers: the selected piece's size grows with their distance, from what
 * it was when they landed. */
static int edit_pinch(void)
{
    int cx, cy, now, size, distance = pinch_span();
    if (distance < 0 || pinch_distance < 0 || !edit_piece(&cx, &cy, &now)) return 0;
    size = (int)((long long)pinch_size * distance / pinch_distance);
    if (size < LAYOUT_SIZE_MIN) size = LAYOUT_SIZE_MIN;
    if (size > LAYOUT_SIZE_MAX) size = LAYOUT_SIZE_MAX;
    if (size == now) return 0;
    edit_set_piece(cx, cy, size);
    return 1;
}

/* A piece dragged by a finger: its middle follows the finger, as far as the
 * piece stays whole in the window. */
static int edit_drag(const EditFinger *finger)
{
    TouchButton piece;
    int cx, cy, size, dx, dy, x, y, word;
    if (finger->button < 0 || width <= 0 || height <= 0) return 0;
    piece = piece_of((TouchButton)finger->button);
    edit_selected = piece;
    if (!edit_piece(&cx, &cy, &size) ||
        !piece_shift(piece, finger->x + finger->grab_x, finger->y + finger->grab_y, &dx, &dy))
        return 0;
    piece_centre(piece, &x, &y);
    word = layout_word(((x + dx) * 1000 + width / 2) / width, ((y + dy) * 1000 + height / 2) / height, size);
    if ((!dx && !dy) || word == TouchPad_LayoutWord(style, orientation(width, height), piece)) return 0;
    TouchPad_SetLayoutWord(style, orientation(width, height), piece, word);
    return 1;
}

/* A finger in the edit: a drag of the button it landed on, a pinch of the
 * selected one with two, and the edit's controls pressed as the finger lifts
 * on them. 1 when what is shown changed. */
static int edit_finger(int kind, uint64_t id, int x, int y)
{
    int i, slot = -1, control, holding = 0;
    EditFinger *finger;
    for (i = 0; i < FINGERS; i++) {
        if (!edit_fingers[i].used) continue;
        if (edit_fingers[i].id == id) slot = i;
        else if (edit_fingers[i].button >= 0) holding = 1;
    }
    if (kind == TOUCH_FINGER_DOWN) {
        if (slot >= 0) return 0;
        for (i = 0; i < FINGERS && slot < 0; i++) if (!edit_fingers[i].used) slot = i;
        if (slot < 0) return 0;
        finger = &edit_fingers[slot];
        finger->used = 1;
        finger->id = id;
        finger->x = x;
        finger->y = y;
        finger->control = edit_control_at(x, y);
        /* The second finger of a pinch takes hold of no button it lands on. */
        finger->button = finger->control >= 0 || holding ? -1 : edit_button_at(x, y);
        if (finger->button >= 0) edit_selected = piece_of((TouchButton)finger->button);
        edit_regrip();
        return 1;
    }
    if (slot < 0) return 0;
    finger = &edit_fingers[slot];
    finger->x = x;
    finger->y = y;
    if (kind == TOUCH_FINGER_MOVE) return pinch_span() >= 0 ? edit_pinch() : edit_drag(finger);
    control = kind == TOUCH_FINGER_UP && finger->control >= 0 && edit_control_at(x, y) == finger->control
                  ? finger->control : -1;
    memset(finger, 0, sizeof(*finger));
    i = control >= 0 ? TouchPad_EditPress((TouchEditControl)control) : 0;
    edit_regrip();
    return i;
}

int TouchPad_Finger(int kind, uint64_t id, int x, int y)
{
    Finger *finger = NULL;
    int i;
    for (i = 0; i < FINGERS; i++) {
        if (fingers[i].used && fingers[i].id == id) finger = &fingers[i];
    }
    if (editing) return edit_finger(kind, id, x, y); /* the fingers are the edit's, not the pad's */
    if (kind == TOUCH_FINGER_DOWN) {
        TouchButton button = TOUCH_UP;
        Zone zone;
        if (mode == TOUCH_PAD_HIDE || blocked) return 0;
        if (!TouchPad_Shown()) {
            touched = 1; /* the first touch shows the pad; it presses nothing */
            return 1;
        }
        zone = zone_at(x, y, &button);
        if (zone == ZONE_NONE || finger) return 0;
        for (i = 0; i < FINGERS && !finger; i++) {
            if (!fingers[i].used) finger = &fingers[i];
        }
        if (!finger) return 0;
        finger->used = 1;
        finger->id = id;
        finger->zone = zone;
        finger->button = button;
        finger->x = x;
        finger->y = y;
        finger->bits = press_at(finger, x, y);
        /* Game's MENU opens on the touch, as it always did. */
        if (zone == ZONE_BUTTON && TOP_ROW(button) && style != TOUCH_STYLE_SIMPLE) row_taps[button]++;
        return refresh();
    }
    if (!finger) return 0;
    if (kind == TOUCH_FINGER_MOVE) {
        finger->x = x;
        finger->y = y;
        finger->bits = press_at(finger, x, y);

    } else {
        /* Simple's top row takes a tap as the finger lifts on the button it
         * landed on, so one brushing SPEED changes nothing; a touch the
         * system cancelled taps nothing. */
        if (kind == TOUCH_FINGER_UP && style == TOUCH_STYLE_SIMPLE && finger->zone == ZONE_BUTTON &&
            TOP_ROW(finger->button) && in_button(finger->button, x, y))
            row_taps[finger->button]++;
        memset(finger, 0, sizeof(*finger));
    }
    return refresh();
}

uint16_t TouchPad_Update(void)
{
    uint16_t out = held | tapped;
    tapped = 0;
    return out;
}

uint16_t TouchPad_TakePresses(void)
{
    uint16_t out = presses;
    presses = 0;
    return out;
}
