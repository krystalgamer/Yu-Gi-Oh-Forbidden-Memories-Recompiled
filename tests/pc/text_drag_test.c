/* A card text dragged (src/pc/platform/text_drag.c): a line of the text is one press, held two frames and let go two, down
 * as the finger goes up; never past the text's ends, and only from a press on the text while the text is there. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "pc/platform/text_drag.h"

static int top, lines = 20;   /* a text of 28 lines, 8 on view: the first one 0 to 20 */
static int there = 1, held;

/* A presented frame: the text takes a new press, and says where it is. */
static int frame(void)
{
    const unsigned bits = TextDrag_Bits();
    assert(bits == 0 || bits == 0x10 || bits == 0x40);
    if (bits && !held) {
        top += bits == 0x40 ? 1 : -1;
        assert(top >= 0 && top <= lines);   /* a press past an end would be the list's under the viewer */
    }
    held = bits != 0;
    if (there) TextDrag_Area(100, 30, 168, 192, 12, top, lines - top);
    return held;
}
static void run(int frames) { while (frames--) frame(); }

int main(void)
{
    int i, presses = 0;
    assert(!TextDrag_Press(150, 100));   /* no text yet */
    run(2);
    assert(!TextDrag_Press(99, 100) && !TextDrag_Press(268, 100) && !TextDrag_Press(150, 29) && !TextDrag_Press(150, 222));
    TextDrag_Move(0);
    run(20);
    assert(top == 0 && !TextDrag_On());

    /* Less than a line is none; a line is one press of two frames. */
    assert(TextDrag_Press(150, 200) && TextDrag_On());
    TextDrag_Move(189);
    run(8);
    assert(top == 0);
    TextDrag_Move(188);
    for (i = 0; i < 12; i++) presses += frame();
    assert(top == 1 && presses == 2);
    /* Three at once, and one back; the rest comes after the lift. */
    TextDrag_Move(152);
    run(16);
    assert(top == 4);
    TextDrag_Move(164);
    TextDrag_Lift();
    run(8);
    assert(top == 3 && !TextDrag_On());
    TextDrag_Move(20);
    run(8);
    assert(top == 3);

    /* To the ends and no further, and back at once. */
    assert(TextDrag_Press(150, 40));
    TextDrag_Move(239);
    run(200);
    assert(top == 0);
    TextDrag_Move(227);
    run(8);
    assert(top == 1);
    TextDrag_Move(-2000);
    run(200);
    assert(top == lines);
    TextDrag_Move(-1988);
    run(8);
    assert(top == lines - 1);

    /* The card is closed in the middle: nothing is left. */
    TextDrag_Move(-1000);
    there = 0;
    held = 0;
    for (i = 0; i < 40; i++) TextDrag_Bits();
    assert(!TextDrag_On() && !TextDrag_Bits() && !TextDrag_Press(150, 100));
    puts("a card text is dragged line by line");
    return 0;
}
