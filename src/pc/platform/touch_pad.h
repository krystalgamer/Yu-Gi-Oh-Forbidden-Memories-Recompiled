#ifndef MEMORIES_PC_TOUCH_PAD_H
#define MEMORIES_PC_TOUCH_PAD_H
/* An on-screen controller for touch screens (phones, tablets, touch
 * laptops), in one of two styles (View > Touch controls > Style):
 *
 * Game, the default: a D-pad, the four face buttons, L1/L2/R1/R2, SELECT
 * and START at the sides of the window, and MENU (which opens the menu
 * bar's first menu) under L2/L1, drawn with the game's own button pictures
 * and font off the disc (touch_pad_art.c).
 *
 * Simple: laid out as a handheld's, L2, L1 and SELECT down the top left
 * corner and R2, R1 and START down the top right, the D-pad in the bottom
 * left corner and the four face buttons in the bottom right, each in a
 * ring, and a row of three in the middle of the top edge: MENU (the menu
 * bar's Game menu), STATES (its File menu: save and load a state, the state
 * slot) and SPEED (Game speed, one step of x1 to x4 a tap), each taking its
 * tap when the finger lifts on it. Drawn in grey frames and discs with
 * plain marks in them (touch_pad_simple_art.c).
 *
 * It feeds the first controller's bits beside the keyboard and the pads, as
 * the button it shows (Cross is Cross, whatever View > Japanese buttons
 * says), and a press shorter than a frame still counts once, as a key's does
 * (controls_runtime.c).
 *
 * View > Touch controls: Automatic shows it after the screen is touched and
 * hides it again when a key or a controller button is pressed; Show and
 * Hide keep it so. Hidden, it draws nothing and takes no touch, so the
 * window is what it is without it. Main thread only; the logic here has no
 * other dependency, so tests drive it directly. */
#include <stdint.h>

enum { TOUCH_PAD_AUTO, TOUCH_PAD_SHOW, TOUCH_PAD_HIDE };
enum { TOUCH_STYLE_GAME, TOUCH_STYLE_SIMPLE };
typedef enum {
    TOUCH_UP, TOUCH_DOWN, TOUCH_LEFT, TOUCH_RIGHT,
    TOUCH_TRIANGLE, TOUCH_CIRCLE, TOUCH_CROSS, TOUCH_SQUARE,
    TOUCH_L1, TOUCH_L2, TOUCH_R1, TOUCH_R2, TOUCH_SELECT, TOUCH_START,
    /* No pad bit, each tap taken by its TouchPad_Take*; STATES and SPEED
     * are Simple's only. */
    TOUCH_MENU, TOUCH_STATES, TOUCH_SPEED,
    /* CARD edits the card on the screen, only while TouchPad_SetCardButton
     * asks for it */
    TOUCH_CARD,
    TOUCH_BUTTONS
} TouchButton;
enum { TOUCH_FINGER_DOWN, TOUCH_FINGER_MOVE, TOUCH_FINGER_UP, TOUCH_FINGER_CANCEL };

/* The mode (TOUCH_PAD_*, the setting). 1 when what is shown changed. */
int TouchPad_SetMode(int mode);
/* The style (TOUCH_STYLE_*, the setting): lays the pad out again and lets
 * go of what it held. 1 when what is shown changed. */
int TouchPad_SetStyle(int style);
int TouchPad_Style(void);
/* The window's size, and where below its top the pad may start (the menu
 * bar's height when it shows one). 1 when the layout changed. */
int TouchPad_Layout(int window_w, int window_h, int top);
/* Window pixels per density-independent pixel (Android's dp; 0 when the
 * system does not say): with it, a button is a thumb's width on any screen,
 * 48 to 80 dp, rather than a share of the window. 1 when the layout
 * changed. */
int TouchPad_SetDensity(float pixels_per_dp);
/* While a menu or a notice is up the pad steps aside: it draws nothing and
 * takes no touch, so their rows and buttons are the finger's, and what it
 * held is let go. 1 when that changed what is shown. */
int TouchPad_Block(int blocked);
/* Whether the EDIT button shows (Game > Edit a card by clicking it). 1 when
 * what is shown changed. */
int TouchPad_SetCardButton(int on);
/* MENU, STATES, SPEED or CARD was tapped since the last call of its own. */
int TouchPad_TakeMenu(void);
int TouchPad_TakeStates(void);
int TouchPad_TakeSpeed(void);
int TouchPad_TakeCard(void);
/* The span across the window between the pad's left and right columns, for
 * what is drawn over the picture while the pad shows, and where below
 * Simple's top row that may start (0 with Game's, which has none). 0 while
 * hidden. */
int TouchPad_FreeSpan(int *left, int *right);
int TouchPad_TopRowBottom(void);
/* A finger in window coordinates. A finger that lands on the pad stays the
 * pad's until it lifts (sliding changes the direction or the button); one
 * that lands elsewhere is not the pad's at all. A cancelled one (the system
 * took the touch: a notification shade pulled down, a gesture) lets go as
 * a lift does but taps nothing. 1 when the pad's look changed (shown, or a
 * button pressed or let go). */
int TouchPad_Finger(int kind, uint64_t finger, int x, int y);
/* A key or a controller button was pressed: Automatic hides the pad. 1 when
 * that changed what is shown. */
int TouchPad_OtherInput(void);
int TouchPad_Shown(void);
/* The pad takes a touch at x, y (so a mouse event SDL made of it is not the
 * menu's). 0 while hidden. */
int TouchPad_Covers(int x, int y);
/* Once per pump: the PS1 pad bits held now, or pressed since the last call
 * and let go already. */
uint16_t TouchPad_Update(void);
/* Pad bits newly pressed since the last call (what answers a notice). */
uint16_t TouchPad_TakePresses(void);
/* For drawing: where a button is (0 when hidden, or not in this style) and
 * whether it is held. Simple's rings are centred on TouchPad_Centre (0 the
 * D-pad's, 1 the face buttons'); TouchPad_Unit is a button's width. */
int TouchPad_Rect(TouchButton button, int *x, int *y, int *w, int *h);
int TouchPad_Held(TouchButton button);
void TouchPad_Centre(int face, int *x, int *y);
int TouchPad_Unit(void);
/* How far from TouchPad_Centre the D-pad and the face buttons take a touch,
 * in window pixels: Simple's rings' radius (drawn at it), two buttons with
 * Game's, and of the size the player gave each. */
int TouchPad_RingRadius(int face);
/* The PS1 pad bit of a button. */
uint16_t TouchPad_Bit(TouchButton button);

/* The player's own layout (View > Touch controls > Edit touch layout): one
 * int for each button, style (TOUCH_STYLE_*) and orientation (1 when the
 * window is taller than wide, portrait; 0 landscape). 0 is untouched, the
 * style's own layout; else it is 1 + packed fields, cx and cy the middle of
 * the button in thousandths of the window's width and height and the size in
 * percent of the button's own (50 to 250):
 *
 *     word = 1 + cx + (cy << 10) + ((size - 50) << 20)
 *
 * A word out of range reads as 0. The D-pad is one piece, kept under
 * TOUCH_UP's word (its four arrows and the ring TouchPad_Centre and
 * TouchPad_RingRadius give), and the face buttons' under TOUCH_TRIANGLE's;
 * the others are each their own. */
/* The word of a place and size, as the layout packs it: cx and cy a share of
 * the window (0 to 1000) and size a percent of the button's own (50 to 250).
 * The code and its test build words with this, so they never disagree. */
#define TOUCH_LAYOUT_WORD(cx, cy, size) (1 + (cx) + ((cy) << 10) + (((size) - 50) << 20))
int TouchPad_LayoutWord(int style, int portrait, TouchButton button);
/* Sets a word (any value: one out of range is 0) and lays the pad out again. */
void TouchPad_SetLayoutWord(int style, int portrait, TouchButton button, int word);

/* Editing the layout: EditBegin lets go of every held button and finger;
 * while it lasts TouchPad_Finger is the edit's (a finger on a button selects
 * and drags it, two pinch the selected one, the controls below take a tap),
 * no button is reported held, and TouchPad_Covers covers the window. EditEnd
 * keeps the layout if keep, else puts back the words of every style and
 * orientation as they were at EditBegin, drops all fingers, and lays it out
 * again. */
int TouchPad_EditBegin(void);
int TouchPad_EditEnd(int keep);
int TouchPad_Editing(void);
/* The last edit ended with Done, once: the layout is the player's to keep. */
int TouchPad_TakeKept(void);
/* Whether a button is of the piece selected. */
int TouchPad_EditSelected(TouchButton button);
/* The edit's own controls, a row in the middle of the window, at the height
 * where it covers the least of the buttons:
 * Done, Cancel, Reset (this style and orientation's words to 0), - and + (the
 * selected piece a step smaller or larger). Rect 0 when no edit is on. */
typedef enum { TOUCH_EDIT_DONE, TOUCH_EDIT_CANCEL, TOUCH_EDIT_RESET, TOUCH_EDIT_SMALLER,
               TOUCH_EDIT_LARGER, TOUCH_EDIT_CONTROLS } TouchEditControl;
int TouchPad_EditControlRect(TouchEditControl control, int *x, int *y, int *w, int *h);
const char *TouchPad_EditControlName(TouchEditControl control);
/* Presses one, as a finger does: 1 when what is shown changed. */
int TouchPad_EditPress(TouchEditControl control);
/* The line to show under the controls, "Drag a button. Pinch or - + to
 * resize.": 1, and *hint, while an edit is on. */
int TouchPad_EditHint(const char **hint);

#endif
