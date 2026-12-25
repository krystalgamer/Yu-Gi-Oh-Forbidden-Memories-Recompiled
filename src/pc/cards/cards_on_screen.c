/* The card the player is looking at now (cards_on_screen.h): where the in-game editor opens.
 *
 * Each screen is read where it keeps the card it shows, not from a copy that may be stale:
 *  - the card viewer, whichever screen opened it, publishes its card in gDuel_wViewerCardID
 *    (duel_card_viewer.h);
 *  - the Library's card view has it in its motion state's selected_card_id, its grid under
 *    the cursor (Library_GetGridCursorCardId), and only for a card the player has seen;
 *  - Build Deck, and the pre-duel chest that reuses it (gMain_bModeRunnerStep == 0x80), keep
 *    the row under the cursor in the active pane's list;
 *  - the duel's own cursors: the hand's slot or the field cell, through the same tables
 *    DuelScene_UpdateHandActions and DuelField_RefreshCursorCardInfo read;
 *  - the duel's 3D battle: the monster that attacks;
 *  - the results screen's first page, SPOILS, once the duel is over: the card won;
 *  - the Password screen, the card its password gave, once it has turned in.
 * A card a mod added is given by the disc card it is a copy of, Cards_BaseId. */
#include "cards_on_screen.h"
#include "cards.h"
#include "disc_card.h"
#include "pc/sdk/disc.h"
#include "disc_map.h"
#include "stars.h"
#include "types.h"
#include "game/ai_script.h"
#include "game/build_deck.h"
#include "game/campaign_flags.h"
#include "game/card_preview.h"
#include "game/card_constants.h"
#include "game/duel_card.h"
#include "game/duel_card_viewer.h"
#include "game/duel_card_layout.h"
#include "game/duel_effect_object_pool.h"
#include "game/duel_effect_states.h"
#include "game/duel_effect_text.h"
#include "game/file_transfer.h"
#include "game/duel_grid.h"
#include "game/duel_scene.h"
#include "game/library.h"
#include "game/library_graphics.h"
#include "game/main_mode_state.h"
#include "game/main_modes.h"
#include "game/model.h"
#include "overlays/free_duel/free_duel.h"
#include "overlays/overworld/live_state.h"
#include "overlays/overworld/location_table.h"
#include "overlays/password/module_state.h"
#include "pc/free_duel/duelists.h"
#include <string.h>

/* The overlay's own (src/overlays/overworld/set_location.c). */
void CampaignMap_SetCameraFromLocation(s32 location);
void CampaignMap_RebuildLocationObjects(s32 location);
void Password_AskAgain(void); /* overlays/password/shop.c */

static int refresh_map;

/* A card id as the disc knows it (1 to CARD_COUNT), or 0. */
static int disc_card(int id)
{
    if (id < CARD_ID_FIRST) return 0;   /* no card: Cards_BaseId is asked only of one */
    if (id > CARD_COUNT) id = Cards_BaseId(id);
    return id >= CARD_ID_FIRST && id <= CARD_COUNT ? id : 0;
}

/* Whether a card record of `side` is the local player's: against the CPU the human is side
 * 0 (gDuel_bOpponentID is then not negative, as Duel_MarkCreatedCardKnown takes it); with
 * two players both sides are someone's, and this screen's is the side whose turn it is. */
static int players_side(int side)
{
    return gDuel_bOpponentID >= 0 ? side == 0 : side == gDuel_bActiveSide;
}

/* A card id as this run knows it (1 to gCard_nCount), or 0. */
static int own_card(int id)
{
    return id >= CARD_ID_FIRST && id <= gCard_nCount ? id : 0;
}

/* A card record's card id as this run knows it: occupied and, face-down, only of the
 * player's own side; 0 when the player cannot know it. The caller maps it through
 * disc_card where it needs the disc's base instead (Cards_OnScreen does). */
static int record_card(int index)
{
    DuelCardRecord *record;
    u16 flags;
    if (index < 0 || index >= DUEL_CARD_RECORD_COUNT) return 0;
    record = &gDuel_aCardRecords[index];
    flags = record->status.f.flags;
    if (!(flags & DUEL_CARD_FLAG_OCCUPIED)) return 0;
    if ((flags & DUEL_CARD_FLAG_FACE_DOWN) && !players_side(index / DUEL_CARD_SIDE_RECORD_COUNT))
        return 0;
    return own_card(record->card_id);
}

static int library_card(void)
{
    LibraryState *state = &gLibrary_State;
    int id;
    if ((state->motion.state & 0xF) == 2) return own_card((u16)state->motion.selected_card_id);
    id = Library_GetGridCursorCardId(state);
    if (!(Library_GetCardFlags(state, id) & LIBRARY_CARD_FLAG_KNOWN)) return 0;
    return own_card(id);
}

static int build_deck_card(void)
{
    if (!gBuildDeck_pState) return 0;
    return own_card(BuildDeck_GetActiveCardID(&gBuildDeck_pState->lists[gBuildDeck_pState->pane_index]));
}

/* The Password screen's card while it is still: in state 2 the box asks for the exchange, in 3 the price is paid. It
 * turns in before and out after, and the states from 5 on are the pack shop's. */
#define PASSWORD_ASKS 2
#define PASSWORD_PAYS 3
static int password_card(void)
{
    const int state = gPassword_wShopState & 0x1F;
    if (!(gMain_bActiveModeState & MAIN_MODE_STATE_STARTED)) return 0;
    if (state != PASSWORD_ASKS && state != PASSWORD_PAYS) return 0;
    return own_card(gPassword_wCardId);
}

/* The side of the duel a selection record is in, from the record itself: the cursor may
 * outlive the turn it was made on, so gDuel_bActiveSide is not asked. */
static int cursor_side(const DuelSelectionRecord *cursor)
{
    const DuelSelectionRecord *first = &gDuel_abSelectionSides[0].records[0];
    const DuelSelectionRecord *last = first + DUEL_SIDE_COUNT * DUEL_SELECTION_RECORDS_PER_SIDE;
    if (cursor < first || cursor >= last) return gDuel_bActiveSide;
    return (int)(cursor - first) / DUEL_SELECTION_RECORDS_PER_SIDE;
}

/* The duel's cursor: record 0 is the hand's, records 2 and 3 the field's, 1 the pick
 * cursor's (duel_scene.h, duel_scene.c), which shows no card of its own. */
static int duel_card(void)
{
    DuelSelectionRecord *cursor = gDuel_pActiveSelectionRecord;
    int side, index;
    if (!cursor) return 0;
    side = cursor_side(cursor);
    if (cursor->record_index == 0) {
        if ((s8)cursor->hand_cursor_slot < 0 || (s8)cursor->hand_cursor_slot >= HAND_SIZE) return 0;
        return record_card(gDuel_abHandCardRecordIndices[(s8)cursor->hand_cursor_slot + side * HAND_SIZE]);
    }
    if (cursor->record_index != 2 && cursor->record_index != 3) return 0;
    if (cursor->row < 0 || cursor->col < 0 ||
        cursor->row * DUEL_FIELD_ROW_SIZE + cursor->col >= DUEL_FIELD_SIDE_GRID_SLOT_COUNT) return 0;
    index = cursor->row * DUEL_FIELD_ROW_SIZE + cursor->col + side * DUEL_FIELD_SIDE_GRID_SLOT_COUNT;
    return record_card(gDuel_abFieldGridCardRecordIndices.flat[index]);
}

/* The 3D battle's attacker. Its scene keeps the two models and not the cards, so it is the attacking side's monster on
 * the field that has the first model. Exodia's scene has no attacker. */
static int battle_card(void)
{
    const DuelCardRecord *monster = &gDuel_aCardRecords[gDuel_bActiveSide * DUEL_CARD_SIDE_RECORD_COUNT + HAND_SIZE];
    const int model = (int)gMain_aAnimatedBattleModels[0].model_id;
    if (model == MODEL_SPECIAL_BATTLE_ID) return 0;
    for (int i = 0; i < DUEL_FIELD_ROW_SIZE; i++) {
        if (!(monster[i].status.f.flags & DUEL_CARD_FLAG_OCCUPIED) || Cards_ModelId(monster[i].card_id) != model) continue;
        return own_card(monster[i].card_id);
    }
    return 0;
}

/* The duel's phases (DUEL_SCENE_PHASE_MASK) from the result's animation on: the duel is over, and its cursor stays on
 * a card that is not on screen any more. */
#define DUEL_OVER_PHASE 12
#define RESULTS_PHASE 13
#define RESULTS_LEAVING 0x4000 /* confirmed: the screen fades out */

/* Whether the results screen is up: only once it has begun does gDuel_pResultDisplayState point at its record. */
static int results_up(void)
{
    const int flags = DUEL_SCENE_FLAG_INITIALIZED | RESULTS_LEAVING | DUEL_SCENE_PHASE_MASK;
    return Cards_InDuel() && (gDuel_wSceneStateFlags & flags) == (DUEL_SCENE_FLAG_INITIALIZED | RESULTS_PHASE);
}

/* The card won, on the page that names it (SPOILS). DuelScene_UpdateResultRewards writes dropped_card_id only when the
 * player beat the CPU: otherwise it holds old bytes. */
static int won_card(void)
{
    if (!results_up() || gDuel_pResultDisplayState->page_index != 0) return 0;
    if (gDuel_bSide0ControllerSelector[0] >= 0 || gDuel_bOpponentID < 0 || gDuel_bWinnerSide) return 0;
    return own_card(gDuel_pResultDisplayState->dropped_card_id);
}

static int clicked;
void Cards_SetClicked(int card) { clicked = card; }

/* The card on screen by its own id: a mod's card above CARD_COUNT, a disc card up to it, 0 for none. */
int Cards_OnScreenId(void)
{
    int mode, effect = gDuel_bEffectState & DUEL_EFFECT_STATE_INDEX_MASK;
    if (clicked) return clicked;
    /* The byte holds the effect's id in its low bits and flags above them (0x80 while
     * it is up), so the id is what is compared. */
    if (effect == DUEL_EFFECT_STATE_CARD_VIEWER) return own_card((u16)gDuel_wViewerCardID);
    mode = gMain_bActiveModeState & MAIN_MODE_STATE_MODE_MASK;
    if (mode == MAIN_MODE_LIBRARY) return library_card();
    if (mode == MAIN_MODE_BUILD_DECK) return build_deck_card();
    if (mode == MAIN_MODE_PASSWORD) return password_card();
    if (mode == MAIN_MODE_ANIMATED_BATTLE) return battle_card();
    if (mode == MAIN_MODE_DUEL) {
        if (gMain_bModeRunnerStep == 0x80) return build_deck_card();
        /* No card on the results' other pages, so the editor opens on the opponent there (Cards_OnScreenDuelist). */
        if ((gDuel_wSceneStateFlags & DUEL_SCENE_PHASE_MASK) >= DUEL_OVER_PHASE) return won_card();
        if (effect == 0) return duel_card();
    }
    return 0;
}

int Cards_OnScreen(void)
{
    return disc_card(Cards_OnScreenId());
}

/* The duelist the player is looking at now, as the game numbers one: 1 up for an opponent, 0 for none. A card on
 * screen wins: the editor opens on it instead. */
int Cards_OnScreenDuelist(void)
{
    int mode, row, column, cell, duelist;
    if (Cards_OnScreen() || Cards_OnScreenId()) return 0;
    mode = gMain_bActiveModeState & MAIN_MODE_STATE_MODE_MASK;
    if (mode == MAIN_MODE_FREE_DUEL) {
        /* As the progress view reads the grid: only once the screen is up, and a cell stands for a duelist the
         * player may duel (a page past the first has somebody in cell 0). */
        if (!(gMain_bActiveModeState & MAIN_MODE_STATE_STARTED)) return 0;
        column = gFreeDuel_bCursorColumn;
        row = gFreeDuel_bCursorRow;
        if (column < 0 || column >= FREE_DUEL_GRID_COLUMN_COUNT || row < 0 || row >= FREE_DUEL_GRID_ROW_COUNT) return 0;
        cell = row * FREE_DUEL_GRID_COLUMN_COUNT + column;
        duelist = Duelists_AtCell(cell);
        if (duelist < FREE_DUEL_STORY_OPPONENT_FIRST_INDEX || !Duelists_Available(duelist)) return 0;
        return duelist;
    }
    if (!Cards_InDuel()) return 0;
    /* Against the CPU the opponent is the AI's; with two players gDuel_bOpponentID is negative. */
    return gDuel_bOpponentID > 0 ? (int)gDuel_bOpponentID : 0;
}

int Cards_OnScreenPlace(void)
{
    if ((gMain_bActiveModeState & MAIN_MODE_STATE_MODE_MASK) != MAIN_MODE_CAMPAIGN_MAP) return -1;
    if (!(gMain_bActiveModeState & MAIN_MODE_STATE_STARTED)) return -1;
    return gCampaignMap_Location < 16 ? (int)gCampaignMap_Location : -1;
}

/* --- the numbers a screen keeps of its cards --------------------------- */

int Cards_InDuel(void)
{
    /* As Cards_OnScreen tells the duel from the chest that reuses Build Deck: the mode, and a runner step that
     * is not that chest's. The duel's own cards, which Cards_OnScreenHold marks, are rewritten only there. Its 3D
     * battle is the duel too: the cards stay, and what is to be drawn again waits for the field to be back. */
    const int mode = gMain_bActiveModeState & MAIN_MODE_STATE_MODE_MASK;
    if (mode == MAIN_MODE_ANIMATED_BATTLE) return 1;
    if (mode != MAIN_MODE_DUEL) return 0;
    return gMain_bModeRunnerStep != 0x80;
}

/* The big card's records (gCardPreview_Resources): the card viewer's, the Library's, the duel's. */
#define PREVIEW_RECORDS 4

/* What Cards_OnScreenRefresh asked for and Cards_OnScreenPoll has not done yet: the card whose record is to be read
 * again, by its place (0: none), and the texts. */
static s16 read_again[PREVIEW_RECORDS];
static u8 write_texts, write_panel, write_thumbnails;
static u8 thumbnail_again[COMBINED_DECK_SIZE]; /* by gDuel_aDeckCardRecords */
#define BUILD_DECK_ROWS 8 /* a page of a list (build_deck.h) */

/* Which of them show their card's PRINTED numbers, before the tables changed: a record a duel boosted holds
 * numbers of its own, which a Save does not touch. */
static u8 preview_printed[PREVIEW_RECORDS];

/* The attack and defense CardPreview_CreateResourceObjects works out for a card asked for the printed stats (a -1
 * override), in the same casts: the default stat path of card_preview.c, which is the one a card's record takes. */
static int printed_attack(int id)
{
    return (int)(STAT16)((gDuel_adwCardStats[id - 1] & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE);
}

static int printed_defense(int id)
{
    return (int)(STAT16)(((gDuel_adwCardStats[id - 1] >> CARD_STAT_DEFENSE_SHIFT) & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE);
}

/* The duel's own cards (gDuel_aCardRecords) whose attack and defense are their card's PRINTED numbers, before the
 * tables changed: one an effect gave other base numbers has its own, and a Save leaves it. */
static u8 record_printed[DUEL_CARD_RECORD_COUNT];

/* Whether the big card shows a monster's attack and defense: the type is the one card_preview.c picks the resource
 * by, and 0x14 to 0x17 (magic, trap, ritual, equip) are no monster's. */
static int preview_monster(int id)
{
    const int type = (int)((gDuel_adwCardStats[id - 1] >> CARD_STAT_TYPE_SHIFT) & CARD_STAT_TYPE_MASK);
    return type < CARD_TYPE_MAGIC || type > CARD_TYPE_EQUIP;
}

/* Marks the numbers a Save must leave alone, as a screen draws them now: the duel's own cards (only in a duel) and the
 * big card's records that show the printed numbers. A card of the hand or the field whose base numbers are the printed
 * ones is marked, and takes the new ones and keeps its bonuses; one an effect gave other base numbers is left. */
void Cards_OnScreenHold(void)
{
    for (int i = 0; i < DUEL_CARD_RECORD_COUNT; i++) {
        const DuelCardRecord *record = &gDuel_aCardRecords[i];
        const int id = record->card_id;
        record_printed[i] = 0;
        if (!Cards_InDuel() || !(record->status.f.flags & DUEL_CARD_FLAG_OCCUPIED)) continue;
        if (!Cards_Valid(id) || !preview_monster(id)) continue;
        /* A card the duel gave other base numbers is the duel's, not the card's: the Save leaves it. */
        if ((int)record->attack != printed_attack(id) || (int)record->defense != printed_defense(id)) continue;
        record_printed[i] = 1;
    }
    for (int i = 0; i < PREVIEW_RECORDS; i++) {
        const DuelEffectResourceRecord *entry = &gCardPreview_Resources[i];
        const int id = entry->card_id;
        preview_printed[i] = 0;
        if (!entry->primary_object || !Cards_Valid(id) || !preview_monster(id)) continue;
        /* A record the duel gave numbers of its own is the duel's, not the card's: the Save leaves it. */
        if ((int)entry->attack != printed_attack(id) || (int)entry->defense != printed_defense(id)) continue;
        preview_printed[i] = 1;
    }
}

/* Writes the tables' numbers into what the screen keeps of its cards: the duel's marked cards and the big card's
 * records take their card's new printed attack and defense, the big card also its level and attribute icon, and Build
 * Deck's rows the new attack and defense of every card the tables have. The bonuses a card of the duel already has, and
 * the numbers an effect gave it, stay; the big card's records in a duel may show base and bonuses, and stay as they are
 * handled. Nothing is sorted again: a row keeps its place. */
void Cards_OnScreenRefresh(void)
{
    for (int i = 0; i < PREVIEW_RECORDS; i++) {
        const DuelEffectResourceRecord *entry = &gCardPreview_Resources[i];
        read_again[i] = entry->primary_object && Cards_Valid(entry->card_id) ? entry->card_id : 0;
    }
    write_texts = write_panel = 1;
    for (int i = 0; i < COMBINED_DECK_SIZE; i++)
        if (Cards_PictureChanged((s16)gDuel_aDeckCardRecords[i].id)) thumbnail_again[i] = write_thumbnails = 1;
    for (int i = 0; i < PREVIEW_RECORDS; i++) {
        DuelEffectResourceRecord *entry = &gCardPreview_Resources[i];
        const int id = entry->card_id;
        if (!preview_printed[i]) continue;
        preview_printed[i] = 0;
        if (!entry->primary_object || !Cards_Valid(id)) continue;
        entry->attack = (STAT16)printed_attack(id);
        entry->defense = (STAT16)printed_defense(id);
        entry->level = (u8)(gDuel_abCardLevelAttr[id] & 0xF);
        entry->attribute_icon = (u8)Cards_Attribute(id);
    }
    /* The duel's own cards, before Build Deck's part: they are the hand's and the field's, and a Save leaves the duel
     * without it. Only the base numbers are the card's: its stat modifier, defense modifier and terrain modifier are
     * the duel's bonuses, and stay as they are. */
    for (int i = 0; i < DUEL_CARD_RECORD_COUNT; i++) {
        DuelCardRecord *record = &gDuel_aCardRecords[i];
        const int id = record->card_id;
        if (!record_printed[i]) continue;
        record_printed[i] = 0;
        if (!(record->status.f.flags & DUEL_CARD_FLAG_OCCUPIED) || !Cards_Valid(id)) continue;
        record->attack = (STAT16)printed_attack(id);
        record->defense = (STAT16)printed_defense(id);
    }
    if (!gBuildDeck_pState) return;
    /* Build Deck's two panes, as build_deck.c fills them: the chest's list and the deck's. A row keeps its place:
     * the screen's cursor is a row, and sorting the lists again here would move the card under it. */
    for (int pane = 0; pane < 2; pane++) {
        CardList *list = &gBuildDeck_pState->lists[pane];
        const int rows = list->row_count < 0 ? 0 : list->row_count > CARD_TABLE_ID_END ? CARD_TABLE_ID_END : list->row_count;
        for (int row = 0; row < rows; row++) {
            CardEntry *entry = &list->entries[row];
            const int id = entry->id;
            if (!Cards_Valid(id)) continue;
            entry->attack = (s16)((gDuel_adwCardStats[id - 1] & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE);
            entry->defense = (s16)(((gDuel_adwCardStats[id - 1] >> CARD_STAT_DEFENSE_SHIFT) & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE);
        }
    }
}

/* The viewer's state (gDuel_bEffectHandlerFlags): 0x20 once the card is in its place, 0x10 while it closes
 * (card_browse.c's VIEWER_SHOWN and VIEWER_CLOSING). */
#define VIEWER_SHOWN 0x20
#define VIEWER_CLOSING 0x10
#define VIEWER_SLOT 3 /* of gCardPreview_Resources (DuelEffect_UpdateCardViewerState) */
/* The big card's size in the picture (card_layout.c, CARD_LAYOUT_FRAME_MAX_W and _H). A mod's layout may draw a
 * smaller frame in it: the rest is still the card's place. */
#define BIG_CARD_W 140
#define BIG_CARD_H 196

/* The card viewer's card, while it is in its place. Open, and not asked for only or done: gDuel_pCardViewerCard is not
 * cleared when the viewer goes, so its object must be the one the viewer's resource slot has now. */
static const DisplayObject *viewer_object(void)
{
    const int state = DUEL_EFFECT_STATE_INDEX_MASK | DUEL_EFFECT_STATE_FLAG_INITIALIZED | DUEL_EFFECT_STATE_FLAG_COMPLETE;
    const DisplayObject *card = gDuel_pCardViewerCard;
    if ((gDuel_bEffectState & state) != (DUEL_EFFECT_STATE_CARD_VIEWER | DUEL_EFFECT_STATE_FLAG_INITIALIZED)) return 0;
    if ((gDuel_bEffectHandlerFlags & (VIEWER_SHOWN | VIEWER_CLOSING)) != VIEWER_SHOWN) return 0;
    return card == gCardPreview_Resources[VIEWER_SLOT].primary_object ? card : 0;
}

/* The Library's big card, while it is still: it grows and turns on its way in and out (Library_UpdateCardView), and
 * phase 5 is the one that waits for a button with the card in its place, at its whole size. */
#define LIBRARY_CARD_VIEW 2
#define LIBRARY_VIEW_BEGUN 0x80 /* Library_UpdateCardView's first frame sets it */
#define LIBRARY_CARD_STILL 5
#define LIBRARY_SLOT 0
static const DisplayObject *library_object(void)
{
    const LibraryMotionState *motion = &gLibrary_State.motion;
    const int mode = MAIN_MODE_STATE_MODE_MASK | MAIN_MODE_STATE_STARTED | MAIN_MODE_STATE_RUNTIME_RESET;
    /* The screen and its card view begun, not only asked for: a jump leaves the last visit's state, and its object's
     * place in the pool, as they were until the Library sets them again. */
    if ((gMain_bActiveModeState & mode) != (MAIN_MODE_LIBRARY | MAIN_MODE_STATE_STARTED | MAIN_MODE_STATE_RUNTIME_RESET))
        return 0;
    if ((motion->state & (LIBRARY_VIEW_BEGUN | 0xF)) != (LIBRARY_VIEW_BEGUN | LIBRARY_CARD_VIEW) || (motion->card_view_phase & 0x1F) != LIBRARY_CARD_STILL) return 0;
    return gCardPreview_Resources[LIBRARY_SLOT].primary_object;
}

/* Whether the duel is in a step that reads the pad and waits for the player: the duel running (not its chest before, its
 * way in or its fade after), no effect, dialog or camera move, and the scene in that step of that phase. The hand's is
 * step 1: in the phase's other steps and in the top-down view (0x4000) a panel lies over the hand, whose objects stay
 * as they were (DuelScene_UpdateHandActions). The field's is step 3, the free cursor: in the others a card is being
 * lifted or aimed (DuelScene_UpdateFieldActions). The selector is -1 for a side a person plays. */
#define HAND_PHASE 4
#define HAND_WAITS 1
#define FIELD_PHASE 5
#define FIELD_WAITS 3
#define TOP_DOWN_VIEW 0x4000
static int duel_waits(int phase, int step)
{
    const int mode = MAIN_MODE_STATE_MODE_MASK | MAIN_MODE_STATE_STARTED | MAIN_MODE_STATE_RUNTIME_RESET;
    return (gMain_bActiveModeState & mode) == (MAIN_MODE_DUEL | MAIN_MODE_STATE_STARTED | MAIN_MODE_STATE_RUNTIME_RESET) &&
           gMain_bModeRunnerStep == (MAIN_MODE_RUNNER_STEP_STARTED | 1) &&
           !(gDuel_bEffectState & DUEL_EFFECT_STATE_INDEX_MASK) &&
           !(gDuel_bEffectRequestStatus & DUEL_EFFECT_REQUEST_STATUS_BLOCKING) && !gDuel_bQuitDialogState &&
           !gDuel_wDisplayTransitionFlags &&
           (gDuel_wSceneStateFlags & (DUEL_SCENE_FLAG_INITIALIZED | TOP_DOWN_VIEW | DUEL_SCENE_PHASE_MASK)) ==
               (DUEL_SCENE_FLAG_INITIALIZED | phase) &&
           (gDuel_bSceneSubStep & (DUEL_SCENE_SUBSTEP_STARTED | 0xF)) == (DUEL_SCENE_SUBSTEP_STARTED | step) &&
           players_side(gDuel_bActiveSide) && gDuel_bSide0ControllerSelector[gDuel_bActiveSide] < 0;
}

/* A card of the hand lifted, waiting for the side it is put down on (DuelScene_UpdateHandActions, step 3), and neither
 * moving nor turning: the panel is still that card's. */
#define HAND_SIDE 3
#define HAND_SIDE_MOVES 0x70
static int lifted_waits(void)
{
    return duel_waits(HAND_PHASE, HAND_SIDE) && !(gDuel_bSceneSubStep & HAND_SIDE_MOVES);
}

/* The card of the player's hand at a place of the picture: each slot's flat card is drawn where its object is (14, 74,
 * 134... across, a picked one 4 higher), and the slots are the records' order. One that two players keep hidden from
 * each other is drawn as a numbered back, and stays secret. */
#define HAND_CARD_W 52
#define HAND_CARD_H 60
static int hand_card_at(int x, int y)
{
    int slot;
    if (!duel_waits(HAND_PHASE, HAND_WAITS)) return 0;
    for (slot = 0; slot < HAND_SIZE; slot++) {
        const DisplayObject *card = gDuelHand_aSlots[slot].object;
        const int index = gDuel_abHandCardRecordIndices[slot + gDuel_bActiveSide * HAND_SIZE];
        if (!card || (card->flags & DISPLAY_OBJECT_RENDERABLE_MASK) != DISPLAY_OBJECT_RENDERABLE_MASK) continue;
        if (x < card->xy.s.x || x >= card->xy.s.x + HAND_CARD_W || y < card->xy.s.y || y >= card->xy.s.y + HAND_CARD_H)
            continue;
        if (index >= DUEL_CARD_RECORD_COUNT || (gDuel_aCardRecords[index].status.f.flags & DUEL_CARD_FLAG_DISPLAY_MARKER))
            return 0;
        return record_card(index);
    }
    return 0;
}

/* The card of either side at a place of the field seen from above. Each is drawn flat, as big as the hand's, where its
 * record says (Duel_DrawProjectedFieldCardFrame writes it at every frame, also while the view slides from one side to
 * the other); one in defence is turned a quarter about its middle. The bar at the bottom is over the field. */
#define FIELD_DRAWN_FLAT 0x400
#define FIELD_BAR_Y 174
static int field_card_at(int x, int y)
{
    int index;
    if (y >= FIELD_BAR_Y || !duel_waits(FIELD_PHASE, FIELD_WAITS)) return 0;
    for (index = 0; index < DUEL_CARD_RECORD_COUNT; index++) {
        const DuelCardRecord *card = &gDuel_aCardRecords[index];
        const int flags = card->status.f.flags;
        const int turned = flags & DUEL_CARD_FLAG_DEFENSE_POSITION ? (HAND_CARD_H - HAND_CARD_W) / 2 : 0;
        if (index % DUEL_CARD_SIDE_RECORD_COUNT < HAND_SIZE || !card->object) continue; /* a side's first are its hand */
        if (!(flags & DUEL_CARD_FLAG_OCCUPIED) || !(flags & FIELD_DRAWN_FLAT)) continue;
        if (x < card->screen_x - turned || x >= card->screen_x + HAND_CARD_W + turned ||
            y < card->screen_y + turned || y >= card->screen_y + HAND_CARD_H - turned)
            continue;
        return flags & DUEL_CARD_FLAG_DISPLAY_MARKER ? 0 : record_card(index);
    }
    return 0;
}

int Cards_OnScreenAt(int x, int y)
{
    const DisplayObject *card = viewer_object();
    if (!card) card = library_object();
    if (!card) {
        const int hand = hand_card_at(x, y);
        return hand ? hand : field_card_at(x, y);
    }
    x -= card->xy.s.x;
    y -= card->xy.s.y;
    return x >= 0 && x < BIG_CARD_W && y >= 0 && y < BIG_CARD_H ? Cards_OnScreenId() : 0;
}

/* --- what only the game can draw again ----------------------------------- */

/* A text box of one card's, set again where it is, all its letters at once. The layout is the one the screens that
 * have it pick (card_browse.c show, Library_UpdateCardView): 3, or 4 for a card with no guardian star to name. */
static void set_box_again(DuelEffectChannel *box, int id)
{
    const int channel = box->channel_index, x = box->rect_x, y = box->rect_y, w = box->rect_width, h = box->rect_height;
    const int depth = box->depth_offset;
    if (!(box->status.f.flags & DUEL_EFFECT_CHANNEL_FLAG_ACTIVE) || !Cards_Valid(id)) return;
    TextBox_Destroy(box);
    gDuel_wSelectedCardID = (s16)id;
    box = TextBox_Create(channel, preview_monster(id) && !Stars_NoStarCard(id) ? 3 : 4, x, y, w, h);
    box->color_index = 0;
    box->glyph_delay = 1;
    box->depth_offset = (u8)depth;
    TextBox_BuildBlocking(box);
}

/* The rows of Build Deck's two panes, first: they leave gDuel_wSelectedCardID on their last one. */
static void set_texts_again(int mode)
{
    const s16 selected = gDuel_wSelectedCardID;
    const int build_deck = mode == MAIN_MODE_BUILD_DECK || (mode == MAIN_MODE_DUEL && gMain_bModeRunnerStep == 0x80);
    if (build_deck && gBuildDeck_pState) {
        CardList_CreateSlotTextBoxes(&gBuildDeck_pState->lists[0], BUILD_DECK_ROWS);
        CardList_CreateSlotTextBoxes(&gBuildDeck_pState->lists[1], BUILD_DECK_ROWS);
    }
    if (mode == MAIN_MODE_LIBRARY && (gMain_bActiveModeState & MAIN_MODE_STATE_STARTED)) {
        /* The card in the view is out of the grid (Library_UpdateCardView takes its flag), and the line under it says
         * its name all the same: it was set before. */
        const int view = (gLibrary_State.motion.state & 0xF) == LIBRARY_CARD_VIEW;
        const int out = view ? own_card((u16)gLibrary_State.motion.selected_card_id) : 0;
        const u8 flags = gLibrary_State.cards[out].flags;
        if (out) gLibrary_State.cards[out].flags |= LIBRARY_CARD_FLAG_KNOWN;
        Library_RefreshSelectedCardText(&gLibrary_State);
        if (out) gLibrary_State.cards[out].flags = flags;
        gDuel_wSelectedCardID = selected;
        if (view) set_box_again(&gText_aChannels[0], selected);
    }
    if ((gDuel_bEffectState & (DUEL_EFFECT_STATE_INDEX_MASK | DUEL_EFFECT_STATE_FLAG_INITIALIZED)) ==
            (DUEL_EFFECT_STATE_CARD_VIEWER | DUEL_EFFECT_STATE_FLAG_INITIALIZED) && gDuel_pCardViewerTextBox)
        set_box_again(gDuel_pCardViewerTextBox, (u16)gDuel_wViewerCardID);
    gDuel_wSelectedCardID = selected;
    /* The results' page as the game draws it when it is turned: SPOILS names the card won, Game > Card drops' pages
     * the others. */
    if (results_up()) Duel_ShowResultPage((s8)gDuel_pResultDisplayState->page_index);
    if (mode == MAIN_MODE_PASSWORD && password_card()) Password_AskAgain();
}

/* The big card's pictures and plate put in their place again, by the game's own end of its read
 * (CardPreview_HandleResourceTransfer), which takes the record from the transfer buffer: here from sectors of our own,
 * read at once. A request to the drive would do the same some frames later, and a card opened meanwhile would find the
 * drive taken, which the game does not look at (CardPreview_RequestResourceTransfer). */
static void read_card_again(int slot, int id)
{
    static u32 sectors[DISC_CARD_SECTORS * 2048 / sizeof(u32)];
    FileTransferDescriptor read = {0};
    u8 *buffer = gFile_TransferBufferBase;
    Cards_PrepareArt(id);
    if (!DiscCard_Sectors(Cards_BaseId(id), (unsigned char *)sectors)) return;
    read.callback_data = (void *G32)slot;
    gFile_TransferBufferBase = (u8 *)sectors;
    CardPreview_HandleResourceTransfer(&read, 1);
    gFile_TransferBufferBase = buffer;
}

/* The duel's small pictures: the two decks' blocks made again as Duel_PopulateCombinedDeckData makes them, and those of
 * the cards in the hands and on the field put in their place again, as Duel_SetupCardRecord does. */
static void write_thumbnails_again(void)
{
    static u32 sector[2048 / sizeof(u32)];
    for (int i = 0; i < COMBINED_DECK_SIZE; i++) {
        const DuelDeckCardRecord *card = &gDuel_aDeckCardRecords[i];
        const int id = (s16)card->id, block = card->data_block_index;
        if (!thumbnail_again[i]) continue;
        thumbnail_again[i] = 0;
        if (!Cards_Valid(id) || block >= COMBINED_DECK_SIZE) continue;
        if (!DiscCard_ThumbnailSector(Cards_BaseId(id), (unsigned char *)sector)) continue;
        memcpy(&gDuel_aCardThumbnailBlocks[block], sector, sizeof(gDuel_aCardThumbnailBlocks[block]));
        Cards_PatchThumbnail(id, (unsigned char *)&gDuel_aCardThumbnailBlocks[block]);
        for (int slot = 0; slot < DUEL_CARD_RECORD_COUNT; slot++) {
            const DuelCardRecord *record = &gDuel_aCardRecords[slot];
            if (!(record->status.f.flags & DUEL_CARD_FLAG_OCCUPIED) || record->data != card) continue;
            LoadImage(&gDuel_aCardUploadRects[slot * 2], gDuel_aCardThumbnailBlocks[block].words);
            LoadImage(&gDuel_aCardUploadRects[slot * 2 + 1], (u32 *)gDuel_aCardThumbnailBlocks[block].image.clut);
        }
    }
}

/* The disc's campaign map table of package `package` (0 before the coup, 1 after), 1 or 0: the file is looked up as
 * the game finds it, a mod may have moved it (disc_card.c DiscCard_Sectors does the same), and the table sits at
 * TABLE_OFFSET of the package's third sector. */
#define TABLE_OFFSET 0x1A8
static int read_map_table(int package, unsigned char *sector)
{
    int lba = -1;
    unsigned size = 0;
    if (Memories_DiscFileInfo(DISC_MAP_WA_PATH, &lba, &size) != 0 || lba < 0) return 0;
    return Memories_DiscReadSectors(lba + (package ? DISC_MAP_AFTER : DISC_MAP_BEFORE) + 2, 1, sector) == 1;
}

void Map_Refresh(void)
{
    refresh_map = 1;
}

void Cards_OnScreenPoll(void)
{
    const int mode = gMain_bActiveModeState & MAIN_MODE_STATE_MODE_MASK;
    /* Only while the campaign map is up and started, as Cards_OnScreenPlace asks it. */
    const int map_up = mode == MAIN_MODE_CAMPAIGN_MAP && (gMain_bActiveModeState & MAIN_MODE_STATE_STARTED);
    if (refresh_map) {
        if (!map_up) {
            refresh_map = 0;
            /* Still: gCampaignMap_MoveState says nothing here, it keeps the last move's length. */
        } else if (gCampaignMap_nTweenFramesLeft == 0 && gCampaignMap_bEnterSceneState == 0 &&
                   gCampaignMap_bTransitionFlags == 0) {
            unsigned char buf[2048];
            /* The package the overlay has: File_RequestEgyptOverworldPackage (frontend_package_stages.c) starts a
             * package length on once this flag is set, and no variable of the game keeps the choice. */
            const int package = Campaign_TestStoryFlag(CAMPAIGN_FLAG_TOURNAMENT_COMPLETE) != 0;
            refresh_map = 0;
            if (read_map_table(package, buf)) {
                memcpy(gCampaignMap_aLocationTable, buf + TABLE_OFFSET, sizeof(gCampaignMap_aLocationTable));
                CampaignMap_SetCameraFromLocation(gCampaignMap_Location);
                CampaignMap_RebuildLocationObjects(gCampaignMap_Location);
                if (gCampaignMap_pLocationMarker) {
                    const MapLocation *place = &gCampaignMap_aLocationTable[gCampaignMap_Location];
                    gCampaignMap_pLocationMarker->xy.s.x = (s16)place->marker_x;
                    gCampaignMap_pLocationMarker->xy.s.y = (s16)place->marker_y;
                }
            }
        }
    }
    if (write_texts) {
        write_texts = 0;
        set_texts_again(mode);
    }
    /* The duel's panel, once the duel waits for the player: with the viewer over it, when the viewer is gone. */
    if (write_panel) {
        DuelSelectionRecord *cursor = gDuel_pActiveSelectionRecord;
        if (!Cards_InDuel()) {
            write_panel = 0;
        } else if (cursor && (duel_waits(HAND_PHASE, HAND_WAITS) || lifted_waits())) {
            write_panel = 0;
            DuelField_CreateCardInfoTextBox(
                cursor, gDuel_abHandCardRecordIndices[(s8)cursor->hand_cursor_slot + gDuel_bActiveSide * HAND_SIZE]);
        } else if (cursor && duel_waits(FIELD_PHASE, FIELD_WAITS)) {
            write_panel = 0;
            DuelField_RefreshCursorCardInfo(cursor);
        }
    }
    /* The same wait: in between, a 3D battle or an effect has that part of VRAM. */
    if (write_thumbnails) {
        if (!Cards_InDuel()) {
            write_thumbnails = 0;
            memset(thumbnail_again, 0, sizeof(thumbnail_again));
        } else if (duel_waits(HAND_PHASE, HAND_WAITS) || duel_waits(FIELD_PHASE, FIELD_WAITS)) {
            write_thumbnails = 0;
            write_thumbnails_again();
        }
    }
    for (int i = 0; i < PREVIEW_RECORDS; i++) {
        const DuelEffectResourceRecord *entry = &gCardPreview_Resources[i];
        /* A card that is gone, or another by now, was read since. On the Password screen only the card its password
         * gave: a pack's cover may have the pack's own picture and plate on that record (Cards_OverrideArt), and shows
         * the change when it is next up. */
        const int asked = mode == MAIN_MODE_PASSWORD && i == 0 && entry->card_id == password_card();
        if (read_again[i] && entry->primary_object && entry->card_id == read_again[i] &&
            (mode == MAIN_MODE_LIBRARY || mode == MAIN_MODE_BUILD_DECK || mode == MAIN_MODE_DUEL || asked))
            read_card_again(i, read_again[i]);
        read_again[i] = 0;
    }
}
