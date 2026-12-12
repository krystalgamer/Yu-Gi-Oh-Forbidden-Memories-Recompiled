/* The Build Deck's folded chest (src/pc/cards/build_deck_fold.c): a card and its variants as one row, with
 * the variants stepped by the picks the player makes. The cards module and the settings are stubs: card 5 has
 * the variants 20 and 21, card 7 has 22, and card 6 none. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pc/cards/build_deck_fold.h"
#include "pc/cards/cards.h"
#include "pc/platform/settings.h"
#include "game/card_constants.h"

static int failures;
static int setting_on = 1;
static int variants_exist = 1;

#define CHECK(condition, ...)                                                                   \
    do {                                                                                        \
        if (!(condition)) {                                                                     \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                \
            fprintf(stderr, __VA_ARGS__);                                                       \
            fputc('\n', stderr);                                                                \
            failures++;                                                                         \
        }                                                                                       \
    } while (0)

int Cards_HaveVariants(void) { return variants_exist; }
int Cards_VariantOf(int id) { return id == 20 || id == 21 ? 5 : id == 22 ? 7 : 0; }
int Cards_VariantCount(int base) { return base == 5 ? 2 : base == 7 ? 1 : 0; }
int Cards_VariantMember(int base, int index)
{
    if (base == 5) return index == 0 ? 20 : index == 1 ? 21 : 0;
    if (base == 7) return index == 0 ? 22 : 0;
    return 0;
}
int Settings_Get(SettingId id)
{
    return id == SET_BUILD_DECK_FOLD_VARIANTS ? setting_on : 0;
}

/* Save states: the fold's one chunk, its fields one after the other (src/pc/guest/state.h). */
struct MemoriesState { int loading; };
typedef struct MemoriesStateField { void *data; size_t size; } MemoriesStateField;
static unsigned char chunk[sizeof(unsigned short) * 2 * CARD_TABLE_ID_END + 64];
static size_t chunk_size;   /* 0: the state has no chunk */
int Memories_StateLoading(const struct MemoriesState *state) { return state->loading; }
int Memories_StateChunk(struct MemoriesState *state, const char *tag, const MemoriesStateField *fields, size_t count)
{
    size_t at = 0, i;
    CHECK(!strcmp(tag, "deck-fold"), "the chunk's tag");
    if (state->loading && !chunk_size) return 0;
    for (i = 0; i < count; i++) {
        CHECK(at + fields[i].size <= sizeof(chunk), "the chunk's size");
        if (state->loading) memcpy(fields[i].data, chunk + at, fields[i].size);
        else memcpy(chunk + at, fields[i].data, fields[i].size);
        at += fields[i].size;
    }
    if (!state->loading) chunk_size = at;
    return state->loading;
}

int main(void)
{
    static unsigned char chest[CARD_TABLE_ID_END], deck[CARD_TABLE_ID_END];
    int ws_a, ws_b;
    const void *a = &ws_a, *b = &ws_b;

    /* Folded only while the setting is on and a mod added a variant. */
    CHECK(BuildDeckFold_Active(), "active");
    setting_on = 0;
    CHECK(!BuildDeckFold_Active(), "setting off");
    setting_on = 1;
    variants_exist = 0;
    CHECK(!BuildDeckFold_Active(), "no variants");
    variants_exist = 1;

    CHECK(BuildDeckFold_Head(20) == 5 && BuildDeckFold_Head(21) == 5 && BuildDeckFold_Head(5) == 5 &&
          BuildDeckFold_Head(6) == 6, "heads");

    /* A new screen shows the cards themselves. */
    BuildDeckFold_Begin(a);
    CHECK(BuildDeckFold_Shown(a, 5) == 5 && BuildDeckFold_Shown(a, 7) == 7, "head first");

    /* The row: shown for whatever the entry has, in the chest ("on") or only in the deck ("held"). */
    memset(chest, 0, sizeof(chest));
    memset(deck, 0, sizeof(deck));
    CHECK(BuildDeckFold_RowFlag(chest, deck, 5, 1, 0x80) == 0, "nothing: not shown");
    chest[21] = 2;
    CHECK(BuildDeckFold_RowFlag(chest, deck, 5, 1, 0x80) == 1, "a variant in the chest");
    chest[21] = 0;
    deck[20] = 1;
    CHECK(BuildDeckFold_RowFlag(chest, deck, 5, 1, 0x80) == 0x80, "only in the deck: held");
    deck[20] = 0;
    chest[5] = 3;
    chest[21] = 2;
    CHECK(BuildDeckFold_ChestTotal(chest, 5) == 5, "the entry's copies in the chest");
    CHECK(BuildDeckFold_ChestTotal(chest, 6) == 0 && BuildDeckFold_ChestTotal(chest, 7) == 0, "other entries");

    /* Stepping goes through the cards the player has, round again. */
    BuildDeckFold_Begin(a);
    CHECK(BuildDeckFold_Step(a, chest, deck, 5, 1) == 1 && BuildDeckFold_Shown(a, 5) == 21, "R3 skips the card the player lacks");
    CHECK(BuildDeckFold_Step(a, chest, deck, 5, 1) == 1 && BuildDeckFold_Shown(a, 5) == 5, "and wraps to the card itself");
    CHECK(BuildDeckFold_Step(a, chest, deck, 5, -1) == 1 && BuildDeckFold_Shown(a, 5) == 21, "L3 goes back");
    chest[20] = 1;
    CHECK(BuildDeckFold_Step(a, chest, deck, 5, -1) == 1 && BuildDeckFold_Shown(a, 5) == 20, "a variant the player has now");
    /* A card in the deck only still counts. */
    chest[21] = 0;
    deck[21] = 1;
    CHECK(BuildDeckFold_Step(a, chest, deck, 5, 1) == 1 && BuildDeckFold_Shown(a, 5) == 21, "held counts");
    /* Alone: nothing to step to. */
    CHECK(BuildDeckFold_Step(a, chest, deck, 6, 1) == 0, "no variants");
    memset(chest, 0, sizeof(chest));
    memset(deck, 0, sizeof(deck));
    chest[7] = 1;
    BuildDeckFold_Begin(a);
    CHECK(BuildDeckFold_Step(a, chest, deck, 7, 1) == 0 && BuildDeckFold_Shown(a, 7) == 7, "only the card");

    /* Another screen's workspace has its own picks. */
    chest[5] = 1;
    chest[20] = 1;
    BuildDeckFold_Begin(a);
    BuildDeckFold_Begin(b);
    BuildDeckFold_Pick(a, 20);
    CHECK(BuildDeckFold_Shown(a, 5) == 20 && BuildDeckFold_Shown(b, 5) == 5, "workspaces apart");
    BuildDeckFold_Pick(a, 5);
    CHECK(BuildDeckFold_Shown(a, 5) == 5, "back to the card itself");

    /* After a count changed: the card on show is one the player still has. */
    BuildDeckFold_Pick(a, 20);
    chest[20] = 0;
    BuildDeckFold_Settle(a, chest, deck, 5);
    CHECK(BuildDeckFold_Shown(a, 5) == 5, "the picked card is gone: the first the player has");
    memset(chest, 0, sizeof(chest));
    chest[21] = 1;
    BuildDeckFold_Settle(a, chest, deck, 5);
    CHECK(BuildDeckFold_Shown(a, 5) == 21, "only a variant is left");
    chest[21] = 0;
    BuildDeckFold_Settle(a, chest, deck, 5);
    CHECK(BuildDeckFold_Shown(a, 5) == 21, "none left: as it was");

    /* The picks in a save state (BuildDeckFold_State). A workspace's slot is given out in the order the game
     * first asks in a process, so a state is also loaded in a process that has met no workspace, and in one
     * that met them the other way round: each pane's pick must come back to it. Loading a state without the
     * chunk leaves the module as a new process has it. */
    {
        struct MemoriesState save = {0}, load = {1};
        size_t size;

        BuildDeckFold_State(&load);       /* as a new process */
        BuildDeckFold_Begin(a);
        BuildDeckFold_Begin(b);
        BuildDeckFold_Pick(a, 20);
        BuildDeckFold_Pick(b, 21);
        BuildDeckFold_State(&save);
        CHECK(BuildDeckFold_Shown(a, 5) == 20 && BuildDeckFold_Shown(b, 5) == 21, "a save changes nothing");
        size = chunk_size;

        chunk_size = 0;
        BuildDeckFold_State(&load);
        CHECK(BuildDeckFold_Shown(a, 5) == 5 && BuildDeckFold_Shown(b, 5) == 5, "no chunk: the heads");

        BuildDeckFold_State(&load);       /* a new process again: it has met no workspace */
        chunk_size = size;
        BuildDeckFold_State(&load);
        CHECK(BuildDeckFold_Shown(b, 5) == 21 && BuildDeckFold_Shown(a, 5) == 20, "a new process: the picks are back");

        chunk_size = 0;
        BuildDeckFold_State(&load);
        BuildDeckFold_Begin(b);           /* the other way round */
        BuildDeckFold_Begin(a);
        BuildDeckFold_Pick(a, 21);
        chunk_size = size;
        BuildDeckFold_State(&load);
        CHECK(BuildDeckFold_Shown(a, 5) == 20 && BuildDeckFold_Shown(b, 5) == 21, "the other order: not swapped");

        /* Saved with one pane met: the other takes the next slot after the load, not the first one's. */
        chunk_size = 0;
        BuildDeckFold_State(&load);
        BuildDeckFold_Begin(a);
        BuildDeckFold_Pick(a, 20);
        BuildDeckFold_State(&save);
        size = chunk_size;
        chunk_size = 0;
        BuildDeckFold_State(&load);
        chunk_size = size;
        BuildDeckFold_State(&load);
        BuildDeckFold_Begin(b);
        CHECK(BuildDeckFold_Shown(a, 5) == 20 && BuildDeckFold_Shown(b, 5) == 5, "one pane met: its pick stays");

        /* A damaged state's next slot (after the two owners) is not used as it is. */
        {
            const int damaged = -7;
            memcpy(chunk + 2 * sizeof(uint32_t), &damaged, sizeof(damaged));
            BuildDeckFold_State(&load);
            BuildDeckFold_Begin(b);
            BuildDeckFold_Pick(b, 21);
            CHECK(BuildDeckFold_Shown(b, 5) == 21, "a damaged next slot");
        }
    }

    if (failures) return 1;
    puts("Build Deck fold: the row, the picks and the steps are as expected");
    return 0;
}
