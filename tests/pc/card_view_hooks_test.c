/* The card viewer and the Library run what the port does with a card's text (passwords.h, card_text.h) from the game's own
 * functions. The tables of handlers that the game calls them through are the retail image's in a translated build (Android
 * arm64, macOS), so a port function put in a table is never run there: on a phone a long text stood still. The units are
 * the game's (memories_link_game_units); what they call is a stand-in. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "types.h"
#include "game/duel_effect_states.h"
#include "game/main_mode_runners.h"
#include "game/main_modes.h"
#include "pc/cards/passwords.h"

static int viewer, library, screens, order;
void CardPassword_AfterViewer(void) { viewer++; }
void CardPassword_AfterLibrary(void) { assert(screens == 1); library++; }
void Library_UpdateScreen(void) { screens++; }
/* The viewer at rest asks for the buttons (card_browse.h), before the port looks at its text. */
int CardBrowse_Poll(void) { assert(!viewer); order++; return 1; }

int main(void)
{
    gDuel_bEffectHandlerFlags = 0x80 | 0x20;   /* open, the card turned up, nothing sliding */
    DuelEffect_UpdateCardViewerState();
    assert(order == 1 && viewer == 1);
    gMain_bActiveModeState = MAIN_MODE_LIBRARY | MAIN_MODE_STATE_STARTED;
    Main_RunLibraryMenu();
    assert(screens == 1 && library == 1 && viewer == 1);
    puts("the card views run the port's part of a card's text");
    return 0;
}
