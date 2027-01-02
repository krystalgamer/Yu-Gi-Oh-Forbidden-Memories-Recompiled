/* A card text dragged line by line (text_drag.h). */
#include "text_drag.h"

#define UP 0x0010u
#define DOWN 0x0040u
#define PRESS_FRAMES 2   /* held, then as long let go: one press a game frame is sure to see */

static struct { int x, y, w, h, line, above, below, fresh; } area;
static int on;            /* the button or finger that went down on the text is down still */
static int line;          /* of the text at the press */
static int from;          /* the height at which no line is turned */
static int least, most;   /* lines there were above and below at the press */
static int wanted, turned; /* lines down since the press: as the finger stands, and as pressed so far */
static int frames;        /* of the press under way: first held, then let go */
static unsigned bit;

void TextDrag_Area(int x, int y, int w, int h, int height, int above, int below)
{
    area.x = x, area.y = y, area.w = w, area.h = h;
    area.line = height, area.above = above, area.below = below;
    area.fresh = TEXT_DRAG_FRESH;
}

int TextDrag_On(void) { return on; }

int TextDrag_Press(int x, int y)
{
    on = 0;
    if (!area.fresh || area.line <= 0 || x < area.x || x >= area.x + area.w || y < area.y || y >= area.y + area.h) return 0;
    wanted = turned = 0;   /* what the last drag left to turn is given up */
    on = 1;
    line = area.line;
    from = y;
    least = -area.above;
    most = area.below;
    return 1;
}

void TextDrag_Move(int y)
{
    if (!on) return;
    wanted = (from - y) / line;
    /* Past an end the text stays, and turns back as soon as the finger does. */
    if (wanted > most) wanted = most, from = y + most * line;
    if (wanted < least) wanted = least, from = y + least * line;
}

void TextDrag_Lift(void) { on = 0; }

unsigned TextDrag_Bits(void)
{
    if (area.fresh && --area.fresh == 0) {   /* the card was closed, or its text fits */
        on = frames = 0;
        wanted = turned = 0;
    }
    if (frames) frames--;
    else if (wanted != turned) {
        bit = wanted > turned ? DOWN : UP;
        turned += wanted > turned ? 1 : -1;
        frames = 2 * PRESS_FRAMES - 1;
    }
    return frames >= PRESS_FRAMES ? bit : 0;
}
