#ifndef MEMORIES_PC_CARD_TEXT_H
#define MEMORIES_PC_CARD_TEXT_H
/* A card's text longer than the card view's eight lines, or than the letters its box has room for, is turned a line at a
 * time: Up and Down (so the D-pad on the screen and the mouse wheel too), L1 and R1 a page. A finger
 * or the held mouse drags it, by presses of Up and Down (pc/platform/text_drag.h). The arrow of the picture a
 * dialogue waits with stands on the panel's stone while there is more: under the text, and over it, turned.
 *
 * Every view of a card's text has it: the viewer of the duel, Build Deck, the chest and Trade, and the Library's card page.
 * A text that fits is not touched: the same box from the same letters, no arrow, no button taken.
 *
 * What is on view is kept in the arrows, objects of the game's, so a save state has it and nothing here could contradict
 * one. */
#include "types.h"
struct DuelEffectChannel;

/* Text_ExpandSelectedCardInfo's card text for `box`: `text` itself, or the lines of it on view. */
u8 *CardText_Page(const struct DuelEffectChannel *box, u8 *text);

/* Once a frame, for the box of `card` on view: the arrows, once all its letters are in. */
void CardText_Update(struct DuelEffectChannel *box, int card);

/* The buttons, while the card is at rest; a text that is still being typed is there at once when it is turned. 1 when the box took one: the list under a viewer does not. */
int CardText_Scroll(struct DuelEffectChannel *box, int card, unsigned pressed, unsigned repeat);

/* The box made again in place, on its channel, where it is, as it was set up and with the lines it shows, from string `id`,
 * built at once as the viewer builds it. Its fields read the card from gDuel_wSelectedCardID. Returns 0 if the letters
 * filled the channel's slice of the entries (DuelEffect_AppendEntry leaves the rest out). */
int CardText_Remake(struct DuelEffectChannel *box, int id, int card);
#endif
