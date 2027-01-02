/* Game > Cheats > Unlock all Free Duel CPU duelists (src/pc/debug/cheats.c): with a save in play it sets the Free Duel
 * flags of the story's 38 duelists and the one that opens those mods add (duelists.h), and no other; without a save
 * nothing. The unit is linked as it is, and only what this reaches of it is kept. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "types.h"
#include "game/mem_card.h"
#include "pc/debug/cheats.h"
#include "pc/free_duel/duelists.h"

static unsigned char flags[0x800];
static int set;

void Library_UpdateCardUsedFlag(s32 flag)
{
    assert(flag >= 0 && flag < (s32)sizeof(flags));
    flags[flag] = 1;
    set++;
}

/* Cheats_SaveLoaded looks at the running save's deck. */
SaveDataWorkspace gSaveData_Workspace = {0};

int main(void)
{
    int id;
    assert(!Cheats_UnlockAllFreeDuelists() && !set);
    gSaveData_Workspace.state.player_deck[0] = 1;
    assert(Cheats_UnlockAllFreeDuelists());
    for (id = 1; id < DUELISTS_RETAIL_COUNT - 1; id++) assert(flags[0x6E0 + id]);
    assert(DUELISTS_CHEAT_FLAG == 0x6E0 + DUELISTS_RETAIL_COUNT - 1 && flags[DUELISTS_CHEAT_FLAG]);
    assert(set == DUELISTS_RETAIL_COUNT - 1);
    puts("the unlock cheat opens the story's duelists and those of mods");
    return 0;
}
