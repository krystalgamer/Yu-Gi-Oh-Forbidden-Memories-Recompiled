/* The retail game-over return sequence, called only between mode runners. */
#include "pc/platform/title_jump.h"
#include "pc/platform/title_screen.h"
#include "pc/platform/platform.h"
#include "types.h"
#include "game/display_object_system.h"
#include "game/fade.h"
#include "game/file_transfer.h"
#include "game/duel_effect_text.h"
#include "game/main_modes.h"
#include "game/sound.h"
#include "game/duel_scene.h"
#include "pc/debug/cheats.h"
#include <stdio.h>

extern u8 D_8009B268, gMain_bActiveModeState, gMain_bRequestedMenuID;
extern int gMain_RecoveryJmpBuf[];
void Psx_longjmp(int *env, int value);
/* The debug menu's state (frontend_debug_state.h, frontend_debug_tables.h)
 * and the Free Duel return byte (free_duel.h), declared plainly here: this
 * unit is native, so the codegen spellings those headers select do not
 * matter. */
extern u8 gDebugMenu_bStep, gDebugMenu_bPage, gFreeDuel_bReturnFlags, gDuel_bPostDuelMainMode, gMain_bReturnMode;
extern s8 gDebugMenu_bCursor;
extern u16 gDuel_awPlayerDeck[];

/* The debug menu (mode 0) has run its first frame and runs no entry. */
int TitleJump_DebugMenuIdle(void)
{
    return gMain_bActiveModeState == (MAIN_MODE_DEBUG | 0xC0) && gDebugMenu_bStep == 0;
}

int TitleJump_InDebugMenu(void)
{
    return (gMain_bActiveModeState & 0x9F) == (MAIN_MODE_DEBUG | 0x80); /* Main_Loop runs it (0 alone: before Main_Loop) */
}

/* The debug menu's entry for each target (frontend_debug_tables.h: Detail is
 * the Library, 3D MAP the campaign map); -1 for those set up here instead. */
static int entry_of(int target)
{
    switch (target) {
    case JUMP_FREE_DUEL: return 8;
    case JUMP_BUILD_DECK: return 7;
    case JUMP_LIBRARY: return 3;
    case JUMP_PASSWORD: return 11;
    case JUMP_MAP: return 6;
    case JUMP_OPTIONS: return 16;
    default: return -1;
    }
}

/* From the idle debug menu, between two mode runners. An entry is taken as
 * the menu takes Cross on it: the cursor on it and its step asked for
 * (gDebugMenu_bStep = entry + 1), which the menu's next frame runs. A duel is armed
 * as the Free Duel screen arms one (screen_runtime.c), against `opponent`,
 * with the deck set first through MEMORIES_DEBUG_DECK's path; it comes back
 * to the Free Duel menu. The credits have no entry: their mode is set, as
 * MEMORIES_MODE_AT does. */
int TitleJump_EnterTarget(int target, int opponent, const char *deck)
{
    int entry = entry_of(target);
    if (deck && *deck && !Cheats_SetDeck(deck)) {
        fprintf(stderr, "memories-pc: jump: no card in the deck '%s'\n", deck);
        return -1;
    }
    fprintf(stderr, "memories-pc: jump: from the debug menu to %s\n", TitleJump_TargetName(target));
    if (entry >= 0) {
        gDebugMenu_bPage = 0;
        gDebugMenu_bCursor = (s8)entry;
        gDebugMenu_bStep = (u8)(entry + 1);
        return 0;
    }
    switch (target) {
    case JUMP_DUEL:
        if (!gDuel_awPlayerDeck[0]) {
            fprintf(stderr, "memories-pc: jump: the deck is empty (no save loaded); give one\n");
            return -1;
        }
        gFreeDuel_bReturnFlags = 0x80;
        Main_StartDuel(-1, opponent, 0x6000, 0x6000);
        gDuel_bPostDuelMainMode = MAIN_MODE_FREE_DUEL;
        gMain_bReturnMode = MAIN_MODE_DEBUG;
        return 0;
    case JUMP_CREDITS:
        gMain_bActiveModeState = MAIN_MODE_CREDITS;
        gMain_bReturnMode = MAIN_MODE_DEBUG;
        return 0;
    default:
        return 0; /* the debug menu itself */
    }
}

void TitleJump_Execute(void)
{
    /* The credits are the one mode retail never leaves but by a console
     * reset: their presentation takes over what only the boot sets up (the
     * music buffer, the resident VRAM palettes; platform/title_jump.c), so
     * leaving them is a reset here too. */
    if ((gMain_bActiveModeState & 0x1F) == MAIN_MODE_CREDITS) {
        fprintf(stderr, "memories-pc: leaving the credits; restarting the game\n");
        Platform_RestartGame();
        fprintf(stderr, "memories-pc: the restart failed; back to the title screen instead\n");
    }
    fprintf(stderr, "memories-pc: back to the title screen from mode %u\n", gMain_bActiveModeState & 0x1F);
    File_WaitForTransfers();
    SD_BGMFadeOut();
    Fade_WaitOut();
    DisplayObject_Reset();
    DuelEffect_ResetState();
    /* Out past MainMenu_DestroyFrontendMenu, if it is the title we leave. */
    TitleScreen_Closed();
    D_8009B268 = 1;
    gMain_bRequestedMenuID = 0;
    gMain_bActiveModeState = MAIN_MODE_MENU;
    Psx_longjmp(gMain_RecoveryJmpBuf, 1);
}
