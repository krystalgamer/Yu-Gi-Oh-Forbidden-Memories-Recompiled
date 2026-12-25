#ifndef MEMORIES_PC_CARDS_ON_SCREEN_H
#define MEMORIES_PC_CARDS_ON_SCREEN_H
/* The card the player is looking at now, for the in-game editor (Game > Editor...): it opens on
 * that card instead of card 1 (notes/in-game-editor.md).
 * The disc card id (1 to CARD_COUNT, and a mod's card by its base: Cards_BaseId) of the card on
 * screen, or 0 for none: the card viewer's card, the Library's card, Build Deck's or the duel's
 * card under its cursor, the card won on the results screen, or the Password screen's card. */
int Cards_OnScreen(void);
/* The real card id (1..gCard_nCount, or above CARD_COUNT for a mod's card) of the card on
 * screen, or 0 for none: the card's own id before disc_card maps it to its base. */
int Cards_OnScreenId(void);
/* The duelist the player is looking at now, for the in-game editor's Duelists screen, or 0 for none: the Free
 * Duel screen's duelist under its cursor once the screen is up, or the opponent of a duel against the CPU. 0
 * too whenever a card is on screen, which the editor opens on instead (Cards_OnScreen, Cards_OnScreenId). */
int Cards_OnScreenDuelist(void);
/* The campaign map's place under the cursor (0 to 15), or -1 for none. */
int Cards_OnScreenPlace(void);
/* The same of the big card at x, y of the game's picture (0 to 319 across the 4:3 picture, 0 to 239 down, as
 * host->pointer gives them): the card viewer's or the Library's, once it is in its place and until it closes, or a
 * card of the player's hand or of the field in a duel; 0 for none there, or one the player may not know. */
int Cards_OnScreenAt(int x, int y);
/* The card that was clicked, which Cards_OnScreen answers until it is set to 0 again: a click on a card of the hand is
 * seldom on the one under the game's cursor. Set around the editor's opening only (sdl.c card_click). */
void Cards_SetClicked(int card);
/* The numbers a screen already drawn keeps of its cards, for a Save that changes the tables under it: call Hold
 * before Cards_Refresh, which rewrites them, and Refresh after it. In a duel, a card of the hand or of the field whose
 * base numbers are the printed ones is given the card's new printed attack and defense and keeps the bonuses the duel
 * gave it (its stat, defense and terrain modifiers); a card an effect gave other base numbers stays as it is. The big
 * card (gCardPreview_Resources) is given its card's new printed attack, defense, level and attribute icon where it
 * showed the printed ones; a copy a duel boosted is left as the duel has it. Build Deck's rows take the new attack and
 * defense of every card the tables have. Nothing is sorted again: a row keeps its place. */
void Cards_OnScreenHold(void);
void Cards_OnScreenRefresh(void);
/* Campaign map live refresh: Map_Refresh() asks Cards_OnScreenPoll() to reload the open map's location table once the
 * map is up and still. */
void Map_Refresh(void);
/* The rest of what a screen already drawn shows of its cards, their names, texts and pictures, which only the game can
 * draw again: Cards_OnScreenRefresh asks for it, and this does it in the game's own frames, the way the screen first
 * did. The big card's record is read from the disc again, which puts its plate and pictures back as they are now; the
 * card viewer's and the Library's text boxes, Build Deck's rows and the duel's panel are set
 * again, all their letters at once. Does nothing when nothing asked. Called once a frame, from Main_Loop. */
void Cards_OnScreenPoll(void);
/* Whether the duel (its 3D battle too) is the screen up, rather than the Library, Build Deck or a menu: then a card of the hand or of the
 * field whose base numbers are the printed ones takes the new printed numbers and keeps its bonuses, and one an effect
 * gave other base numbers stays as it is; outside a duel there are no such cards and Cards_OnScreenRefresh writes none. */
int Cards_InDuel(void);
#endif
