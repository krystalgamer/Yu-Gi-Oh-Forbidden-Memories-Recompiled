/* DuelScene_UpdateDrawResolution (src/game/duel_draw_resolution.c, included
 * as it is): a turn that starts with a full hand has nothing to draw, so the
 * draw ends at once and touches no hand slot, hand[] entry or deck card. The
 * count went below zero there and the draw ran past the hand until the deck
 * was out. One empty slot still draws it. Compile as 32-bit for the game's
 * layouts. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <string.h>
#include "../../src/game/duel_draw_resolution.c"

u8 gDuel_bPendingDrawCount, gDuel_bDrawStepCountdown, gDuel_bActiveSide, gDuel_abHandCardRecordIndices[2 * HAND_SIZE];
u8 gDuel_abCardStagingBuffer[0x60000];
/* The deck view's asm label carries no leading underscore on Windows. */
#ifdef _WIN32
__asm__(".globl gDuel_abCardStagingBuffer\n.set gDuel_abCardStagingBuffer, _D_8015C424");
#endif
u16 gDuel_wSceneStateFlags;
u8 gDuel_bWinnerSide;
DuelSideState gDuel_aSideStates[DUEL_SIDE_COUNT];
DuelSideState *gDuel_pActiveSideState;
DuelCardRecord gDuel_aCardRecords[8];
/* The game's gDuelHand_aSlots with one slot after it, so a draw past the hand can be
 * seen. The header declares it with HAND_SIZE entries, so the name is bound
 * to this storage instead of being defined. */
DuelHandSlot hand_slots[HAND_SIZE + 1] = {{0}};   /* initialised: no common symbol */
#ifdef _WIN32
__asm__(".globl _D_800EA030\n.set _D_800EA030, _hand_slots");
#else
__asm__(".globl gDuelHand_aSlots\n.set gDuelHand_aSlots, hand_slots");
#endif

int Cards_ExodiaPiece(int id) { (void)id; return 0; }

static DisplayObject card_object;
static DuelDeckCardRecord deck_card;
static int allocated, set_up, placed, sounds, last_k, last_deck;
/* Whether a card is still sliding into the hand (tag 1). */
static int sliding;

void *DisplayObject_FindAllocatedByTag(s32 value)
{
    (void)value;
    allocated++;
    return sliding ? &card_object : 0;
}
u8 *Duel_SetupCardRecord(s32 k, s32 deck)
{
    set_up++;
    last_k = k;
    last_deck = deck;
    return 0;
}
void Duel_UpdateDrawCardSlide(DisplayObject *object) { (void)object; }
void SD_SEPlayFull(u32 id) { (void)id; sounds++; }
DuelCardDisplayObject *Duel_CreateHandCardDisplayObject(DuelCardRecord *card, s32 x, s32 y)
{
    (void)card; (void)x; (void)y;
    placed++;
    return (DuelCardDisplayObject *)&card_object;
}

static void reset(int empty_slots)
{
    memset(&card_object, 0, sizeof(card_object));
    memset(gDuel_aSideStates, 0x5A, sizeof(gDuel_aSideStates));
    memset(hand_slots, 0x5A, sizeof(hand_slots));
    gDuel_pActiveSideState = &gDuel_aSideStates[0];
    gDuel_pActiveSideState->deck_draw_cursor = 6;
    gDuel_bActiveSide = 0;
    gDuel_bPendingDrawCount = (u8)empty_slots;
    gDuel_bDrawStepCountdown = 0;
    gDuel_wSceneStateFlags = 0;
    gDuel_abHandCardRecordIndices[HAND_SIZE - 1] = 2;
    /* The drawn card's record, which points at its deck entry. */
    deck_card.deck_index = 3;
    ((DuelCardReplayRecordBlock *)(gDuel_abCardStagingBuffer + DUEL_CARD_STAGING_REPLAY_BASE_OFFSET))->record.data =
        (u8 *)&deck_card;
    allocated = set_up = placed = sounds = 0;
    sliding = 1;
}

int main(void)
{
    DuelSideState side_before;
    DuelHandSlot slots_before[HAND_SIZE + 1];
    int i;

    /* A full hand: it is done at once, with everything left as it was. */
    reset(0);
    memcpy(&side_before, gDuel_aSideStates, sizeof(side_before));
    memcpy(slots_before, hand_slots, sizeof(slots_before));
    DuelScene_UpdateDrawResolution();
    assert(gDuel_wSceneStateFlags & 0x4000);
    assert(gDuel_bPendingDrawCount == 0);
    assert(gDuel_pActiveSideState->deck_draw_cursor == 6);
    assert(!memcmp(&side_before, gDuel_aSideStates, sizeof(side_before)));
    assert(!memcmp(slots_before, hand_slots, sizeof(slots_before)));
    assert(!set_up && !placed && !sounds);

    /* The next frame is the settled branch: with no card sliding in, the
     * Exodia check runs and the turn goes on (4). */
    sliding = 0;
    DuelScene_UpdateDrawResolution();
    assert(allocated == 1 && set_up == 0 && gDuel_pActiveSideState->deck_draw_cursor == 6);
    assert(gDuel_wSceneStateFlags == 4);

    /* A full hand and an empty deck: nothing to draw, so no deck-out. */
    reset(0);
    gDuel_pActiveSideState->deck_draw_cursor = DECK_SIZE;
    gDuel_bWinnerSide = 0x77;
    DuelScene_UpdateDrawResolution();
    assert(gDuel_wSceneStateFlags & 0x4000);
    assert(gDuel_wSceneStateFlags != 0xC && gDuel_bWinnerSide == 0x77);
    assert(gDuel_pActiveSideState->deck_draw_cursor == DECK_SIZE);

    /* One empty slot: the last slot draws, the deck card is the next one,
     * and the draw ends. */
    reset(1);
    DuelScene_UpdateDrawResolution();
    assert(set_up == 1 && last_k == 2 && last_deck == 6);
    assert(placed == 1 && sounds == 1);
    assert(gDuel_bPendingDrawCount == 0);
    assert(gDuel_pActiveSideState->deck_draw_cursor == 7);
    assert(hand_slots[HAND_SIZE - 1].object == (u8 *)&card_object);
    for (i = 0; i < HAND_SIZE - 1; i++) assert(hand_slots[i].object == slots_before[i].object);
    assert(!memcmp(&hand_slots[HAND_SIZE], &slots_before[HAND_SIZE], sizeof(DuelHandSlot)));
    assert(gDuel_pActiveSideState->hand[HAND_SIZE - 1] == 3);
    assert(gDuel_wSceneStateFlags & 0x4000);
    for (i = 0; i < HAND_SIZE - 1; i++) assert(gDuel_pActiveSideState->hand[i] == 0x5A);
    return 0;
}
