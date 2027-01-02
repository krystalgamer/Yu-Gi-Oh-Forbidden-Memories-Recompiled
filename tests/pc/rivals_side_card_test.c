/* A card of one side's deck on the other side (a mod gives it away, or takes
 * one over) stays that card when the game sets it up again: as the board is
 * made again after a 3D battle (DuelScene_UpdateResume), before and after a
 * battle (DuelScene_UpdateBattle), in a move (DuelScene_UpdateCardMove), as a
 * ritual's monster comes (DuelEffect_ApplyRitual), as a hand is laid out at a
 * turn's start (DuelScene_UpdateDrawPhase), as the computer changes a card of
 * its hand for one of its deck (Duel_ApplyAiHandSelection), and as a fusion is
 * finished (DuelScene_UpdateCardPlacement). A plain number below 40 on side 1
 * is counted from side 1's own deck all the same, in the hand and on the field:
 * the draw and mods count so. The functions are the game's own (duel_scene.c,
 * linked with the game build's flags by CMakeLists.txt's
 * memories_link_game_units; what this file defines stands in for the unit's
 * own). Compile as 32-bit for the game's layouts. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "types.h"
#include "game/ai.h"
#include "game/card_preview.h"
#include "game/display_object_work_slots.h"
#include "game/duel_card.h"
#include "game/duel_card_staging.h"
#include "game/duel_grid.h"
#include "game/duel_scene.h"
#include "game/fade.h"
#include "game/file_transfer.h"
#include "game/ai_script.h"
#include "game/main_mode_runners.h"
#include "game/main_modes.h"
#include "game/scratchpad.h"
#include "pc/cards/monster_effects_duel.h"
#ifdef _WIN32
__declspec(dllimport) void *__stdcall VirtualAlloc(void *, size_t, unsigned long, unsigned long); /* windows.h has a RECT too */
#else
#include <sys/mman.h>
#endif

/* One block, as the game has it: the board's 30 records, the 80 deck records
 * and, 0x31E0 bytes from those, the computer's table of cards (it reaches the
 * deck records from there). */
#define AI_CARDS 0x80
static union {
    DuelCardStagingBuffer buffer;
    u8 bytes[0x4B9FC + 0x31E0 + AI_CARDS * sizeof(AiActiveCard)];
} block __attribute__((used)) = {{{0}}};
#ifdef _WIN32
#define U "_"
#else
#define U ""
#endif
#define INSIDE(name, at) __asm__(".globl " U #name "\n.set " U #name ", " U "block + " #at)
INSIDE(gDuel_abCardStagingBuffer, 0);
INSIDE(gDuel_aCardRecords, 0x4B6B4);
INSIDE(gDuel_aFieldCardRecords, 0x4B740);   /* record 5 */
INSIDE(gDuel_aDeckCardRecords, 0x4B9FC);
INSIDE(gDuel_aActiveCards, 0x4EBDC);
DuelCardThumbnailBlock gDuel_aCardThumbnailBlocks[COMBINED_DECK_SIZE] = {{{{0}}}};
/* The palettes' own label, 0x500 bytes into the first picture. */
__asm__(".globl " U "gDuel_CardThumbnailClutBase\n.set " U "gDuel_CardThumbnailClutBase, " U "gDuel_aCardThumbnailBlocks + 0x500");
RECT gDuel_aCardUploadRects[2 * DUEL_CARD_RECORD_COUNT] = {{0}};
s32 gDuel_adwCardStats[0x400] = {0};
AiSelection gAi_Selection = {{0}};
FadeTransitionState gFade_State = {0};
volatile u32 gFile_dwTransferState = 0;
u32 gFile_dwCancelRequestState = 0;
u16 gDuel_wBgmId = 0;
s8 gDuel_bSide0ControllerSelector[DUEL_SIDE_COUNT] = {0};
AnimatedBattleModelProperties gMain_aAnimatedBattleModels[2] = {{0}};
u8 gMain_bReturnMode = 0, gMain_bActiveModeState = 0, gDuel_bResumeFromAnimatedBattle = 0;
u16 gDuel_wAnimatedBattleBgmCommand = 0;

static DisplayObject panel, hand_objects[DUEL_CARD_RECORD_COUNT], field_objects[DUEL_CARD_RECORD_COUNT], preview;
static u16 pixels[DUEL_CARD_RECORD_COUNT], palette[DUEL_CARD_RECORD_COUNT]; /* what was uploaded for each record */

int LoadImage(RECT *rect, u32 *from)
{
    int at = (int)(rect - gDuel_aCardUploadRects);
    assert(at >= 0 && at < 2 * DUEL_CARD_RECORD_COUNT);
    if (at & 1) palette[at / 2] = *(u16 *)from;
    else pixels[at / 2] = *(u16 *)from;
    return 0;
}
int Cards_Type(int id) { (void)id; return 0; }
s32 Duel_GetTerrainBoost(s32 type) { (void)type; return 0; }
void Mods_TurnBegan(int side) { (void)side; }
void SD_SEPlayFull(u32 id) { (void)id; }
void SD_BGMPlay(u32 id) { (void)id; }
void ViewState_ApplyOrbit(void) {}
void Fade_StartIn(void) {}
void Fade_StartInKeepOverlay(void) {}
void Duel_ApplyCardObjectFlags(DisplayObject *object) { (void)object; }
void Duel_UpdateDrawCardSlide(DisplayObject *object) { (void)object; }
void *DisplayObject_FindAllocatedByTag(s32 value) { (void)value; return NULL; }
void DisplayObject_ReleaseIfPresent(DisplayObject *object) { (void)object; }
void DisplayObject_StartAlphaTransition(DisplayObject *object, u8 a, s16 b, s16 c) { (void)object; (void)a; (void)b; (void)c; }
int FusionAnim_Fast(void) { return 0; }
s32 Duel_CalcCardStats(DuelCardRecord *card) { (void)card; return 0; }
DisplayObject *CardPreview_CreateResourceObjects(s32 a, s32 b, s32 c) { (void)a; (void)b; (void)c; return &preview; }
void DuelCard_RemoveFromField(DuelCardRecord *card) { card->status.f.flags = 0; }
DisplayObject *Duel_CreateHandCardDisplayObject(DuelCardRecord *card, s32 x, s32 y)
{
    DisplayObject *object = &hand_objects[card - gDuel_aCardRecords];
    (void)x; (void)y;
    object->kind_index.card_record_index = (u8)(card - gDuel_aCardRecords);
    return object;
}
void DuelEffect_ReleaseResourceObjects(s32 slot) { (void)slot; }
void DisplayObject_SavePosition(DisplayObject *object) { (void)object; }
s32 Duel_CompareBattleStrength(DisplayObject *left, DisplayObject *right) { (void)left; (void)right; return 0; }
int MonsterEffects_BattleAbortMask(void) { return 0; }
void MonsterEffects_Placed(int record, int equip) { (void)record; (void)equip; }
int AttackAnim_Survivor(int record) { (void)record; return 0; }
void AttackAnim_ReleaseKept(void) {}
void AttackAnim_HideGhosts(void) {}
int AttackAnim_Returning(void) { return 0; }
int AttackAnim_FadeStep(int step) { return step; }
int Stars_CardSingle(int id) { (void)id; return 0; }
int Cards_ModelId(int id) { return id; }
void SD_BGMPreload(s32 id) { (void)id; }
s32 SD_IsBgmFadeActive(void) { return 0; }
void Model_SetPresentationBgmCommand(s32 value) { (void)value; }
void Widget_SlideSine(DisplayObject *object, s32 x, s32 y, s32 phase) { (void)object; (void)x; (void)y; (void)phase; }
static int made_id;
DisplayObject *Duel_CreateFieldCardObject(s32 id, s32 x, s32 y)
{
    (void)x; (void)y;
    made_id = id;
    return &field_objects[0];
}

static int id_of(int number) { return 100 + number; }

static void begin(void)
{
    int i;
    memset(&block, 0, sizeof(block));
    memset(gDuel_aSideStates, 0, 2 * sizeof(DuelSideState));
    for (i = 0; i < COMBINED_DECK_SIZE; i++) {
        DuelDeckCardRecord *card = &gDuel_aDeckCardRecords[i];
        card->id = (s16)id_of(i);
        card->deck_index = (s8)i;
        card->data_block_index = (u8)(COMBINED_DECK_SIZE - 1 - i);
        *(u16 *)gDuel_aCardThumbnailBlocks[COMBINED_DECK_SIZE - 1 - i].image.pixels = (u16)id_of(i);
        gDuel_aCardThumbnailBlocks[COMBINED_DECK_SIZE - 1 - i].image.clut[0] = (u16)(id_of(i) ^ 0x5555);
    }
    for (i = 0; i < DUEL_SIDE_COUNT; i++) memset(gDuel_aSideStates[i].hand, -1, HAND_SIZE);
    gDuel_pLifePointsPanel = &panel;
}

/* The record holds the card of this number, by its id, its deck card and its picture. */
static void holds(int record, int number)
{
    const DuelCardRecord *card = &gDuel_aCardRecords[record];
    const DuelDeckCardRecord *deck_card = &gDuel_aDeckCardRecords[number];
    assert(card->data == deck_card && card->card_id == deck_card->id);
    assert(pixels[record] == id_of(number) && palette[record] == (u16)(id_of(number) ^ 0x5555));
}

static void put(int record, int number)
{
    DuelCardRecord *card = &gDuel_aCardRecords[record];
    card->data = &gDuel_aDeckCardRecords[number];
    card->card_id = card->data->id;
    card->status.f.flags = DUEL_CARD_FLAG_OCCUPIED;
}

/* Each side of the board has a card of each deck, the lowest and the highest
 * numbers among them. */
static void board_made_again(void)
{
    static const int zones[][2] = {{5, 0}, {9, 39}, {10, 40}, {14, 79}, {20, 0}, {21, 39}, {24, 40}, {25, 7}, {29, 79}};
    unsigned i;
    begin();
    for (i = 0; i < sizeof(zones) / sizeof(*zones); i++) {
        put(zones[i][0], zones[i][1]);
        gDuel_aCardRecords[zones[i][0]].stat_modifier = (s16)(i * 100);
    }
    memset(pixels, 0, sizeof(pixels));
    gDuel_bActiveSide = 0;
    gDuel_pActiveSideState = &gDuel_aSideStates[0];
    gDuel_wSceneStateFlags = 1;
    DuelScene_UpdateResume();
    for (i = 0; i < sizeof(zones) / sizeof(*zones); i++) {
        holds(zones[i][0], zones[i][1]);
        assert(gDuel_aCardRecords[zones[i][0]].stat_modifier == (s16)(i * 100));
    }
}

/* A plain number, as a draw's or a mod's: below 40 on side 1 it is side 1's own, in the hand and on the field. */
static void plain_numbers(void)
{
    begin();
    Duel_SetupCardRecord(15, 12);
    holds(15, 52);
    Duel_SetupCardRecord(20, 12);
    holds(20, 52);
    Duel_SetupFieldCardFromDeck(22, 12);
    holds(22, 52);
    assert(made_id == id_of(52));
    Duel_SetupFieldCardFromDeck(0x80 | 7, 0);
    holds(22, 40);
    Duel_SetupFieldCardFromDeck(22, 52);
    holds(22, 52);
    Duel_SetupFieldCardFromDeck(7, 12);
    holds(7, 12);
    Duel_SetupFieldCardFromDeck(7, 52);
    holds(7, 52);
    /* And one that says it is of both decks. */
    Duel_SetupFieldCardFromDeck(22, DUEL_HELD_DECK_NUMBER(22, 12));
    holds(22, 12);
    Duel_SetupCardRecord(0x80 | 2, DUEL_HELD_DECK_NUMBER(0x80 | 2, 39));
    holds(17, 39);
    Duel_SetupFieldCardFromDeck(22, 12 | DUEL_DECK_NUMBER_OF_BOTH);
    holds(22, 12);
    Duel_SetupFieldCardFromDeck(7, 12 | DUEL_DECK_NUMBER_OF_BOTH);
    holds(7, 12);
}

/* What stands for a card of the board in a battle, a move and a ritual. */
static DisplayObject *stand_in(int slot, int record, int number)
{
    static DisplayObject objects[2];
    memset(&objects[slot], 0, sizeof(objects[slot]));
    objects[slot].kind_index.card_record_index = (u8)record;
    objects[slot].kind_arg.deck_index = (u8)number;
    gDisplayObject_apWorkSlots.slots[slot] = &objects[slot];
    return &objects[slot];
}

/* Both fighters are set up before the 3D battle, and after one without it. */
static void battle(int step, int attacker, int attacker_number, int target, int target_number)
{
    begin();
    memset(&gDisplayObject_apWorkSlots, 0, sizeof(gDisplayObject_apWorkSlots));
    stand_in(0, attacker, attacker_number);
    stand_in(1, target, target_number);
    gDisplayObject_apWorkSlots.slots[2] = gDisplayObject_apWorkSlots.slots[3] = &preview;
    gDuel_pTerrainIcon = &panel;
    gDuel_wSceneStateFlags = DUEL_SCENE_FLAG_INITIALIZED | 9;
    gDuel_bSceneSubStep = step == 5 ? DUEL_SCENE_SUBSTEP_STARTED | 5 : step;
    DuelScene_UpdateBattle();
    holds(attacker, attacker_number);
    holds(target, target_number);
}

static void move(int record, int number, int to)
{
    begin();
    memset(&gDisplayObject_apWorkSlots, 0, sizeof(gDisplayObject_apWorkSlots));
    put(record, number);
    stand_in(0, record, number)->field_60.phase = 1;
    gDuel_bCardMoveSlot = (u8)to;
    gDuel_wSceneStateFlags = DUEL_SCENE_FLAG_INITIALIZED | 8;
    gDuel_bSceneSubStep = DUEL_SCENE_SUBSTEP_STARTED | 4;
    DuelScene_UpdateCardMove();
    holds(to, number);
}

static void ritual(int record, int number)
{
    const int result = 901;
    begin();
    put(record, number);
    gDuel_bActiveSide = record >= DUEL_CARD_SIDE_RECORD_COUNT;
    gDuel_bSide0ControllerSelector[gDuel_bActiveSide] = 1;
    gDuel_aDeckCardRecords[number].id = result;
    gDuel_bCardMoveSlot = (u8)record;
    gDuel_wCardEffectFlags = DUEL_CARD_EFFECT_FLAG_INITIALIZED;
    gDuel_wTrapPresentationMode = DUEL_TRAP_PRESENTATION_STARTED | 3;
    DuelEffect_ApplyRitual();
    assert(gDuel_wTrapPresentationMode == 5);
    assert(gDuel_aCardRecords[record].data == &gDuel_aDeckCardRecords[number]);
    assert(gDuel_aCardRecords[record].card_id == result && pixels[record] == id_of(number));
}

/* A hand with a card of each deck is laid out, then filled from the side's own deck. */
static void hand_and_draw(int side, int from_0, int from_1, int cursor)
{
    DuelSideState *state = &gDuel_aSideStates[side];
    const int first = side * DUEL_CARD_SIDE_RECORD_COUNT;
    int i, frames = 0;
    begin();
    gDuel_bActiveSide = (u8)side;
    state->hand[1] = (s8)from_0;
    state->hand[4] = (s8)from_1;
    state->deck_draw_cursor = (s8)cursor;
    gDuel_wDisplayTransitionFlags = 0;
    gDuel_wSceneStateFlags = 2;
    DuelScene_UpdateDrawPhase();
    gDuel_wDisplayTransitionFlags = 0;
    DuelScene_UpdateDrawPhase();
    assert(gDuel_wSceneStateFlags == 3 && gDuel_bPendingDrawCount == 3);
    while (gDuel_bPendingDrawCount > 0) {
        DuelScene_UpdateDrawResolution();
        assert(++frames < 1000);
    }
    holds(first, from_0);
    holds(first + 1, from_1);
    for (i = 2; i < HAND_SIZE; i++) {
        holds(first + i, side * DECK_SIZE + cursor + i - 2);
        assert(state->hand[i] == side * DECK_SIZE + cursor + i - 2);
    }
    assert(state->hand[0] == from_0 && state->hand[1] == from_1);
}

/* The computer's hand change: the two deck cards trade places, and the hand's place has the new one. */
static void hand_change(int held)
{
    DuelSideState *state = &gDuel_aSideStates[1];
    DuelCardRecord *card = &gDuel_aCardRecords[DUEL_CARD_SIDE_RECORD_COUNT + 2];
    static DisplayObject spawned;
    begin();
    gDuel_bActiveSide = 1;
    gDuel_pActiveSideState = state;
    state->hand[2] = (s8)held;
    put(DUEL_CARD_SIDE_RECORD_COUNT + 2, held);
    gDuelHand_aSlots[2].object = (void *)&spawned;
    memset(&gAi_Selection, 0, sizeof(gAi_Selection));
    gAi_Selection.bytes[0] = 0x40;
    gDuel_aActiveCards[0x40].deck_index = 66;
    Duel_ApplyAiHandSelection();
    assert(gAi_Selection.bytes[0] == 2 + 0xB && state->hand[2] == held);
    assert(gDuel_aDeckCardRecords[held].id == id_of(66) && gDuel_aDeckCardRecords[66].id == id_of(held));
    assert(card->data == &gDuel_aDeckCardRecords[held] && card->card_id == id_of(66));
    assert(pixels[DUEL_CARD_SIDE_RECORD_COUNT + 2] == id_of(66));
}

/* A fusion's last step: the first card's deck record and picture have become the result's. */
static void fusion(int record, int number)
{
    static DisplayObject first;
    const int result = 900;
    begin();
    put(record, number);
    gDuel_aCardRecords[record].status.f.flags = 0;   /* after the chain's first fusion it is off the board */
    gDuel_bActiveSide = record >= DUEL_CARD_SIDE_RECORD_COUNT;
    gDuel_pActiveSideState = &gDuel_aSideStates[gDuel_bActiveSide];
    first.kind_index.card_record_index = (u8)record;
    gDisplayObject_apWorkSlots.slots[0] = &first;
    gDisplayObject_apWorkSlots.slots[1] = NULL;
    gDuel_aDeckCardRecords[number].id = result;
    gDuel_wPlacementCardId = 0x8000 | result;
    gDuel_wSceneStateFlags = DUEL_SCENE_FLAG_INITIALIZED | 7;
    gDuel_bSceneSubStep = DUEL_SCENE_SUBSTEP_STARTED | 4;
    gDuel_wTrapPresentationMode = DUEL_TRAP_PRESENTATION_STARTED | 0x40;
    DuelScene_UpdateCardPlacement();
    assert(gDuel_wTrapPresentationMode == 1);
    assert(gDuel_aCardRecords[record].data == &gDuel_aDeckCardRecords[number]);
    assert(gDuel_aCardRecords[record].card_id == result && pixels[record] == id_of(number));
}

/* The move keeps the card in the console's scratchpad, 1 KB at an address of its own. In a Windows process something else can lie
 * there already (the game's own programs are linked so that it is free): 0 then, and the moves are left out. */
static int map_scratchpad(void)
{
    void *at = SCRATCH_ADDR(0);
#ifdef _WIN32
    return VirtualAlloc(at, 0x1000, 0x3000 /* reserve and commit */, 4 /* read and write */) == at;
#else
    assert(mmap(at, 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == at);
    return 1;
#endif
}

int main(void)
{
    int number;
    const int scratchpad = map_scratchpad();
    /* What a caller gives for a card that is held: the number itself wherever the game can have one. */
    for (number = -1; number < COMBINED_DECK_SIZE; number++) {
        assert(DUEL_HELD_DECK_NUMBER(4, number) == number);
        assert((DUEL_HELD_DECK_NUMBER(15, number) == number) == (number < 0 || number >= DECK_SIZE));
    }
    board_made_again();
    plain_numbers();
    battle(5, 7, 3, 22, 12);
    battle(5, 21, 0, 9, 47);
    battle(11, 21, 39, 9, 47);
    battle(11, 8, 52, 24, 11);
    if (scratchpad) {
        move(17, 12, 23);
        move(17, 51, 23);
        move(2, 51, 8);
    } else {
        printf("the scratchpad's address is taken in this process: the moves are left out\n");
    }
    ritual(22, 12);
    ritual(22, 60);
    ritual(7, 60);
    hand_and_draw(1, 6, 55, 5);    /* the next card is the sixth, and the other deck's sixth is in the hand */
    hand_and_draw(1, 0, 79, 37);
    hand_and_draw(0, 12, 41, 5);
    hand_change(50);
    hand_change(3);
    fusion(17, 9);
    fusion(17, 48);
    fusion(21, 9);
    fusion(3, 48);
    puts("cards of the other side's deck stay what they are");
    return 0;
}
