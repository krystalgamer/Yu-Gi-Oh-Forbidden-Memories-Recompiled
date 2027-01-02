#ifndef MEMORIES_PC_TEXT_DRAG_H
#define MEMORIES_PC_TEXT_DRAG_H
/* A long card text (pc/cards/card_text.h) dragged with a finger, or with the mouse's left button held: each line of height
 * it moves is one short press of Down (the text goes up) or Up, in the pad's own bits as the mouse wheel's are, so a
 * recording holds it as presses. No game types: sdl.c includes the system's own. All places are of the game's picture,
 * 320 by 240 with the wider frame's columns outside it. */

/* Each frame that the text takes buttons: its box, and how many lines there are above and below those on view. Not said
 * for TEXT_DRAG_FRESH frames, there is nothing to drag. */
#define TEXT_DRAG_FRESH 4
void TextDrag_Area(int x, int y, int w, int h, int line, int above, int below);
/* The button or the finger goes down: 1 when it is on the text and so the drag's, until it is lifted. */
int TextDrag_Press(int x, int y);
int TextDrag_On(void);
void TextDrag_Move(int y);
void TextDrag_Lift(void);
/* Once a presented frame: the pad's bits now. Lines still to turn go on after the lift. */
unsigned TextDrag_Bits(void);
#endif
