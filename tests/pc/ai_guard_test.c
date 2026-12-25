/* Tests for the AI script guard (src/pc/cards/ai_guard.c): the kind of a
 * decision and the end it gives, the play it takes from the game's own
 * fallback AI (Ai_SelectHandPlay / Ai_SelectFieldPlay), its counters and
 * limits, and what a save state's load does to them.
 *
 * Only what the guard calls is linked in (--gc-sections drops the rest), so
 * the game's fallback AI, the hand's state and the script state are stood in
 * for below, each behaving as its real one does in the part the guard uses.
 */
#define _POSIX_C_SOURCE 200809L /* setenv, under -std=c11 */
#ifdef NDEBUG
#undef NDEBUG /* a Release build defines it, and then the checks below would not run */
#endif
#include "pc/cards/ai_guard.h"
/* AiGuard_State is a save state's (pc/guest/state.h, which pulls in the
 * guest's headers; this test's stand-in state is a plain struct). */
void AiGuard_State(void *state);
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Card ids, and the kind the stand-in table gives them. */
enum { WEAK = 101, STRONG = 102, MAGIC = 201, TRAP = 202 };

int Cards_Type(int id)
{
    if (id == MAGIC) return 20; /* CARD_TYPE_MAGIC */
    if (id == TRAP) return 21;  /* CARD_TYPE_TRAP */
    return 0;                  /* a monster */
}

/* The side's state (DuelSideState, src/game/duel_scene.h): the hand at +0x1A,
 * a negative byte for an empty slot. */
struct StandInSideState {
    unsigned char pad[0x1A];
    signed char hand[5];
    signed char card_view_mode;
};
static struct StandInSideState side_state;
struct StandInSideState *gDuel_pActiveSideState = &side_state;

signed char gDuel_bActiveSide;
unsigned char gDuel_bTerrain;
signed char gDuel_bOpponentID;
/* The scene's state word and the hand phase's step (src/game/duel_scene.h):
 * an empty hand's end leaves the hand phase through them. */
unsigned short gDuel_wSceneStateFlags;
unsigned short gDuel_wActionSubstate;
unsigned char gDuel_bSceneSubStep;
/* AiScriptState's head (src/game/ai.h), and the field script's buffer: an
 * array, as the game declares it (src/game/duel_scene.h), so that the guard's
 * `base == gAiScript_abFieldScript` is the game's comparison. */
static unsigned char field_script[0x1800];
unsigned char gAiScript_abFieldScript[0x1800];
struct {
    unsigned char enabled, pad01[3];
    unsigned char *script_base, *script_cursor, *previous_cursor;
} gAiScript_State;
union { /* AiSelection, src/game/ai.h */
    struct {
        signed char result, field1, field_02, pad_03[3], value, zero;
        unsigned char face_down;
        signed char source_code, target_code, change_position;
    } fields;
    unsigned char bytes[12];
} gAi_Selection;

/* The game's fallback AI, as src/game/duel_scene.c has it: the hand's names
 * one of the five hand records at random (its last resort), the field's names
 * a source and a target, or gives up with source 0. */
static int hand_draw = 0;
static int field_answer = 1;
static int hand_calls = 0;
/* The field's: the source code it names (0: none), and the target and
 * change-position bytes it writes beside it. */
static int field_source = 0, field_target = 0x38, field_position = 0;
/* The field grid, verbatim from src/game/duel_field_layout.c
 * (gDuel_abFieldGridCardRecordIndices). A side's twenty entries are two rows
 * of five at a time: for the active side 0, +0..4 is the other side's back
 * row, +5..9 its monster row, +10..14 the active side's monster row and
 * +15..19 its back row (src/game/duel_grid.h, duel_scene.c's GRID_CARD). */
unsigned char gDuel_abFieldGridCardRecordIndices[2 * 20] = {
    29, 28, 27, 26, 25, 24, 23, 22, 21, 20,
    5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
    14, 13, 12, 11, 10, 9, 8, 7, 6, 5,
    20, 21, 22, 23, 24, 25, 26, 27, 28, 29,
};
/* DuelCardRecord (src/game/duel_card.h) as far as the guard reads it: the
 * card's id at 0x0C and the status word at 0x14. */
typedef struct {
    unsigned char pad[0x0C];
    short card_id;
    unsigned char pad_0E[6];
    unsigned status;
    unsigned char table_index;
} CardRecord;
CardRecord gDuel_aCardRecords[30];
/* DuelCardStatus: terrain_modifier in the low half, the flags in the high
 * one (DUEL_CARD_STATUS_FLAGS). */
#define OCCUPIED (0x8000u << 16)
#define USED_THIS_TURN (0x4000u << 16)
int Ai_SelectHandPlay(void)
{
    hand_calls++;
    gAi_Selection.fields.result = (signed char)(hand_draw % 5 + 0xB);
    gAi_Selection.fields.value = 1;
    gAi_Selection.fields.face_down = 1;
    hand_draw++;
    return 0;
}
/* As the game's: a source (byte 9, a table index) and a target (byte 0xA, 0
 * for none), or source 0 for nothing to do. */
int Ai_SelectFieldPlay(void)
{
    if (!field_answer || !field_source) {
        gAi_Selection.fields.source_code = 0;
        return 0;
    }
    gAi_Selection.fields.source_code = (signed char)field_source;
    gAi_Selection.fields.target_code = (signed char)field_target;
    gAi_Selection.fields.change_position = (signed char)field_position;
    return 0;
}

/* The guard's notice goes to the game's recorder, which a test does not have:
   the last text is kept for the cases that check it. */
static int notices;
static char notice_text[256];
void Recorder_Notify(const char *title, const char *text)
{
    (void)title;
    notices++;
    snprintf(notice_text, sizeof(notice_text), "%s", text);
}

/* No disc here: these decisions are never the disc's script (AiGuard_Init's
 * from_disc is 0), so these are only what links. */
int Memories_DiscFileInfo(const char *path, int *lba, unsigned *size)
{
    (void)path; (void)lba; (void)size;
    return -1;
}
int Memories_DiscReadSectorsUntracked(int lba, int sectors, void *out)
{
    (void)lba; (void)sectors; (void)out;
    return 0;
}

/* A save state's memory, as much of it as these fields need: the guard's
 * two chunks, kept by tag in a fixed table (state_io.c does the same with a
 * state's real chunks). */
#define STATE_CHUNKS 8
struct Chunk { char tag[32]; unsigned char bytes[512]; size_t size; };
struct StandInState { int loading; struct Chunk chunks[STATE_CHUNKS]; int count; };
struct StandInState stand_in_state;
int Memories_StateLoading(const void *state) { return ((const struct StandInState *)state)->loading; }
int Memories_StateChunk(void *memory_state, const char *tag, const void *fields, size_t count)
{
    struct StandInState *state = memory_state;
    const struct { void *data; size_t size; } *field = fields;
    size_t need = 0, at = 0;
    int i;
    for (i = 0; i < (int)count; i++) need += field[i].size;
    for (i = 0; i < state->count; i++) {
        if (strcmp(state->chunks[i].tag, tag) == 0) break;
    }
    if (i == state->count) {
        if (!state->loading) {
            assert(state->count < STATE_CHUNKS);
            assert(need <= sizeof(state->chunks[i].bytes));
            snprintf(state->chunks[i].tag, sizeof(state->chunks[i].tag), "%s", tag);
            state->chunks[i].size = need;
            state->count++;
        } else {
            return 0;
        }
    } else if (state->chunks[i].size != need) {
        return 0;
    }
    for (int k = 0; k < (int)count; k++) {
        if (state->loading) memcpy(field[k].data, state->chunks[i].bytes + at, field[k].size);
        else memcpy(state->chunks[i].bytes + at, field[k].data, field[k].size);
        at += field[k].size;
    }
    return 1;
}

static unsigned char script[0x1800];

/* The guard's simple play reads the hand's card ids from the hand's card
 * records (the card_id at 0x0C) and the card's kind: stand-ins for those, as
 * the game has them (Cards_Type is above). */
int Cards_IsMonsterType(int type) { return type < 20; }


static void reset_duel(void)
{
    AiGuard_DuelStart();
    gAiScript_State.script_base = gAiScript_State.script_cursor = gAiScript_State.previous_cursor = script;
}

static void counters(void)
{
    int i;
    for (i = 0; i < (int)sizeof(script); i++) script[i] = (unsigned char)(i * 7);
    /* The full limit: 30 times the field script's largest count. */
    assert(AiGuard_OriginalMax(0) == 287 && AiGuard_OriginalMax(1) == 1008);
    reset_duel();
    AiGuard_Init(script, 0, 0);
    assert(AiGuard_Limit() == 30 * 1008);
    for (i = 0; i < 30 * 1008 - 1; i++) {
        AiGuard_Command(); /* a command a call ran, however many frames it took */
        assert(!AiGuard_Tripped());
    }
    AiGuard_Command();
    assert(AiGuard_Tripped());
    /* Consecutive calls that ran no command: a hook returning 0. (A new
     * duel, so the limit is the full one again: one trip shortens it.) */
    reset_duel();
    AiGuard_Init(script, 0, 0);
    for (i = 0; i < 30 * 1008 - 1; i++) {
        AiGuard_Idle();
        assert(!AiGuard_Tripped());
    }
    AiGuard_Idle();
    assert(AiGuard_Tripped());
    /* A command breaks the run of empty calls. */
    reset_duel();
    AiGuard_Init(script, 0, 0);
    for (i = 0; i < 1000; i++) AiGuard_Idle();
    AiGuard_Command();
    for (i = 0; i < 1000; i++) AiGuard_Idle();
    assert(!AiGuard_Tripped());
    /* The shortened limit after a duel's first trip: still ten times the
     * largest count, so a full board does not trip it. */
    reset_duel();
    AiGuard_Init(script, 0, 0);
    for (i = 0; i < 30 * 1008; i++) AiGuard_Command();
    assert(AiGuard_Tripped());
    AiGuard_Init(script, 1, 0);   /* (the trip's own decision ends in the game, AiGuard_End) */
    assert(AiGuard_Limit() == 10 * 1008);
    for (i = 0; i < 10 * 1008 - 1; i++) AiGuard_Command();
    assert(!AiGuard_Tripped());
    /* A frame runs 32 commands until the decision is past 4 * 1008, and
     * 4000 after that (AiScript_Run's rule). */
    reset_duel();
    AiGuard_Init(script, 1, 0);
    for (i = 0; i < 4 * 1008 - 1; i++) AiGuard_Command();
    assert(!AiGuard_OverLimit());
    AiGuard_Command();
    assert(AiGuard_OverLimit());
}

/* A field state: the field script's buffer is an array in the game, and
 * the guard knows its base, so its end is the field's: a play (2) with the
 * fallback AI's selection, not the hand's 1. */
static void field_state(void)
{
    int i, end;
    reset_duel();
    memset(gDuel_aCardRecords, 0, sizeof(gDuel_aCardRecords));
    gDuel_bActiveSide = 0;
    gDuel_aCardRecords[10].status = OCCUPIED;   /* source 6: the active side's back row, first */

    field_answer = 1;
    field_source = 6;
    field_target = 0x38;
    field_position = 0;
    AiGuard_Init(gAiScript_abFieldScript, 1, 0);
    for (i = 0; i < 100; i++) AiGuard_Command();
    stand_in_state.loading = 0;
    stand_in_state.count = 0;
    AiGuard_State(&stand_in_state);
    stand_in_state.loading = 1;
    gAiScript_State.script_base = gAiScript_State.script_cursor = gAiScript_abFieldScript;
    AiGuard_State(&stand_in_state);
    stand_in_state.loading = 0;
    end = 0;
    AiGuard_End(&end);
    assert(end == 2);
}

/* MEMORIES_AI_GUARD sets the limit, for tests: the game reads it with
 * getenv. This is the last thing the test does: taking it back out again does
 * not reach getenv on every runtime (the Windows C runtime's view of the
 * environment is the OS's, and the helper's cached one may differ), so
 * nothing is checked after it. */
static void limit_env(void)
{
#ifdef _WIN32
    /* No setenv in the Windows C runtime: _putenv_s is what pc/compat/fs.c's
     * Memories_Setenv calls. */
    assert(!_putenv_s("MEMORIES_AI_GUARD", "3"));
#else
    /* setenv, not a write into environ: its last NULL slot is not the
       table's to write past (the runtime owns the block). */
    assert(setenv("MEMORIES_AI_GUARD", "3", 1) == 0);
#endif
    AiGuard_DuelStart();   /* the limit is read once a duel */
    assert(AiGuard_Limit() == 3);
#ifdef _WIN32
    assert(!_putenv_s("MEMORIES_AI_GUARD", ""));
#else
    assert(setenv("MEMORIES_AI_GUARD", "", 1) == 0);
#endif
    /* Unset again: the earlier value must not stay (the full limit), on the
     * first ask and on the next ones (the environment is read once a duel). */
    AiGuard_DuelStart();
    assert(AiGuard_Limit() == 30 * 1008);
    assert(AiGuard_Limit() == 30 * 1008);
#ifdef _WIN32
    assert(!_putenv_s("MEMORIES_AI_GUARD", "3"));
#else
    assert(setenv("MEMORIES_AI_GUARD", "3", 1) == 0);
#endif
    AiGuard_DuelStart();
    assert(AiGuard_Limit() == 3);
    AiGuard_Init(script, 1, 0);
    AiGuard_Command();
    AiGuard_Command();
    assert(!AiGuard_Tripped());
    AiGuard_Command();
    assert(AiGuard_Tripped());
}

/* The end a decision's kind gives, and the play: the hand's is 1 with a
 * selection naming cards in hand, the field's 2 with Ai_SelectFieldPlay's (or
 * 3 when it found nothing), and a hand with no card ends the hand phase (0,
 * an empty selection, the phase's step at its end). */
static void ends(void)
{
    int end, i;
    reset_duel();
    for (i = 0; i < 5; i++) side_state.hand[i] = -1;
    memset(gDuel_aCardRecords, 0, sizeof(gDuel_aCardRecords));

    /* No card in hand: a state the game cannot play (the hand controller's
     * DuelHand_RefreshSelectionColors reads every slot's card object, and an
     * empty slot's is NULL), so the guard leaves the decision as the game has
     * it: end 0, the selection and the phase's words untouched. */
    AiGuard_Init(script, 0, 0);
    memset(gAi_Selection.bytes, 0, sizeof(gAi_Selection.bytes));
    gDuel_bSceneSubStep = 2;
    gDuel_wActionSubstate = 0x8001;
    end = 1;
    AiGuard_End(&end);
    assert(end == 0);
    assert(gDuel_bSceneSubStep == 2);
    assert(gDuel_wActionSubstate == 0x8001);
    assert(strstr(notice_text, "hand is not full") != NULL);
    assert(strstr(notice_text, "simple play") == NULL);
    for (i = 0; i < (int)sizeof(gAi_Selection.bytes); i++) assert(gAi_Selection.bytes[i] == 0);
    /* Still tripped: asked again, the same 0, and nothing logged or noticed
     * a second time. */
    { int noticed = notices;
      end = 1;
      AiGuard_End(&end);
      assert(end == 0);
      assert(gDuel_bSceneSubStep == 2 && gDuel_wActionSubstate == 0x8001);
      assert(notices == noticed);
    }

    /* Three cards in hand: not full either, so the same: 0, nothing changed
     * (not even the selection the caller left). */
    for (i = 0; i < 5; i++) side_state.hand[i] = i < 3 ? 0 : -1;
    AiGuard_Init(script, 0, 0);
    memset(gAi_Selection.bytes, 0x55, sizeof(gAi_Selection.bytes));
    gDuel_bSceneSubStep = 2;
    gDuel_wActionSubstate = 0x8001;
    end = 1;
    AiGuard_End(&end);
    assert(end == 0);
    assert(gDuel_bSceneSubStep == 2 && gDuel_wActionSubstate == 0x8001);
    for (i = 0; i < (int)sizeof(gAi_Selection.bytes); i++) assert(gAi_Selection.bytes[i] == 0x55);

    /* A full hand: the fallback AI's play, 1, its selection naming a filled
     * hand slot -- and the notice of a play (one per duel). Asked again, the
     * same end and selection. */
    reset_duel();
    for (i = 0; i < 5; i++) {
        side_state.hand[i] = 0;
        gDuel_aCardRecords[i].card_id = WEAK;
    }
    hand_draw = 0;
    AiGuard_Init(script, 0, 0);
    memset(gAi_Selection.bytes, 0, sizeof(gAi_Selection.bytes));
    end = 0;
    AiGuard_End(&end);
    assert(end == 1);
    assert(gAi_Selection.bytes[0] >= 0xB && gAi_Selection.bytes[0] < 0xB + 5);
    assert(side_state.hand[gAi_Selection.bytes[0] - 0xB] >= 0);
    assert(strstr(notice_text, "simple play") != NULL);
    AiGuard_End(&end);
    assert(end == 1);

    /* The field: a play is 2, with the selection the fallback AI wrote. */
    AiGuard_Init(script, 1, 0);
    field_answer = 1;
    field_source = 6;        /* the back row's first zone (grid row 3) */
    field_target = 0x38;
    field_position = 0;
    gDuel_bActiveSide = 0;   /* the guard reads the active side's grid */
    gDuel_aCardRecords[10].status = OCCUPIED;   /* the active side's back row, first */
    end = 0;
    AiGuard_End(&end);
    assert(end == 2);
    assert(gAi_Selection.fields.source_code == 6 && gAi_Selection.fields.target_code == 0x38);

    /* Nothing to do with: 3, as EndField. */
    AiGuard_Init(script, 1, 0);
    field_answer = 0;
    field_source = 0;
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);

    /* A source the field action path would refuse (the buzzer, for ever):
     * a record already used this turn, or one not occupied. The turn ends
     * instead (3). */
    AiGuard_Init(script, 1, 0);
    field_answer = 1;
    field_source = 6;
    gDuel_aCardRecords[10].status = OCCUPIED | USED_THIS_TURN;
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);
    AiGuard_Init(script, 1, 0);
    gDuel_aCardRecords[10].status = 0;
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);
    gDuel_aCardRecords[10].status = OCCUPIED;

    /* At most 20 field plays a turn, then 3; a new turn's hand decision
     * starts them again. */
    reset_duel();
    side_state.hand[0] = 0;
    field_answer = 1;
    field_source = 6;
    for (i = 0; i < 20; i++) {
        AiGuard_Init(script, 1, 0);
        end = 0;
        AiGuard_End(&end);
        assert(end == 2);
    }
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);
    AiGuard_Init(script, 0, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 1);
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 2);

    /* The rows a side's 20 entries are: source 1 is the active side's monster
     * row's first zone (grid row 2, +10), source 6 its back row's first (grid
     * row 3, +15) -- not the other side's rows at +0/+5. A monster of the
     * active side, occupied and unused, while the other side's mirrored
     * back-row zone (grid row 0) is empty: legal. */
    memset(gDuel_aCardRecords, 0, sizeof(gDuel_aCardRecords));
    gDuel_aCardRecords[5].status = OCCUPIED;   /* active side, monster row, first (grid slot 10) */
    field_answer = 1;
    field_source = 1;
    field_target = 0;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 2);

    /* An active-side back-row card (source 6) used this turn is not legal,
     * even with the other side's mirrored monster (grid row 1) occupied and
     * unused: rows 0/1 are not the active side's. */
    memset(gDuel_aCardRecords, 0, sizeof(gDuel_aCardRecords));
    gDuel_aCardRecords[24].status = OCCUPIED;   /* other side's monster row, first (grid slot 5) */
    gDuel_aCardRecords[10].status = OCCUPIED | USED_THIS_TURN;  /* active side, back row, first */
    field_source = 6;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);
    memset(gDuel_aCardRecords, 0, sizeof(gDuel_aCardRecords));

    /* Active side 1 (the opponent, the side the AI plays): its slice is
     * entries 20..39, so its monster row (row 2) is records 20..24 and its
     * back row (row 3) records 25..29. */
    memset(gDuel_aCardRecords, 0, sizeof(gDuel_aCardRecords));
    gDuel_bActiveSide = 1;
    gDuel_aCardRecords[20].status = OCCUPIED;   /* side 1's monster row, first */
    field_source = 1;
    field_target = 0;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 2);
    gDuel_aCardRecords[25].status = OCCUPIED | USED_THIS_TURN;  /* side 1's back row, first */
    field_source = 6;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);
    gDuel_aCardRecords[25].status = OCCUPIED;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 2);
    /* A full hand on side 1: its records are 15..19. */
    for (i = 0; i < 5; i++) {
        side_state.hand[i] = 0;
        gDuel_aCardRecords[15 + i].card_id = WEAK;
    }
    AiGuard_Init(script, 0, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 1);
    assert(gAi_Selection.bytes[0] >= 0xB && gAi_Selection.bytes[0] < 0xB + 5);
    gDuel_bActiveSide = 0;
    memset(gDuel_aCardRecords, 0, sizeof(gDuel_aCardRecords));

    /* The target is byte 0xA, and byte 0xB is the change position: a target
     * code there is not one (6, 0x37, 0x3D), and the change position is 0 or
     * 1. A source past the side's 10 cards (11) is not legal either. */
    gDuel_aCardRecords[10].status = OCCUPIED;
    field_source = 6;
    field_target = 6;
    field_position = 0;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);
    field_target = 0x37;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);
    field_target = 0x3D;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);
    /* A legal target, with the change position past 1: not legal. */
    field_target = 1;
    field_position = 2;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);
    field_position = 1;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 2);
    field_position = 0;
    /* A source past the side's 10 cards. */
    field_source = 11;
    AiGuard_Init(script, 1, 0);
    end = 0;
    AiGuard_End(&end);
    assert(end == 3);
    field_source = 6;
}

/* A hand the game cannot play (fewer than five cards) gets no play from the
 * guard, and the guard's retries of the fallback AI cost at most its cap: a
 * full hand is always answered, and a hand with a slot whose record has no
 * card id is not full either (Ai_SelectHandPlay's last resort would read
 * stats[-1] for it).
 */
static void hand_failure(void)
{
    int end, i, calls;
    reset_duel();
    for (i = 0; i < 5; i++) {
        side_state.hand[i] = 0;
        gDuel_aCardRecords[i].card_id = WEAK;
    }
    hand_draw = 0;
    calls = hand_calls;
    AiGuard_Init(script, 0, 0);
    memset(gAi_Selection.bytes, 0, sizeof(gAi_Selection.bytes));
    end = 0;
    AiGuard_End(&end);
    assert(end == 1);
    assert(gAi_Selection.bytes[0] >= 0xB && gAi_Selection.bytes[0] < 0xB + 5);
    assert(hand_calls - calls <= 64);

    /* A filled slot with no card id: not a full hand, so no play. */
    gDuel_aCardRecords[2].card_id = 0;
    AiGuard_Init(script, 0, 0);
    memset(gAi_Selection.bytes, 0, sizeof(gAi_Selection.bytes));
    end = 1;
    AiGuard_End(&end);
    assert(end == 0);
    for (i = 0; i < (int)sizeof(gAi_Selection.bytes); i++) assert(gAi_Selection.bytes[i] == 0);
}

/* A state's load: the counts are the saved ones (a decision resumed mid-loop
 * trips as soon as it would have); the duel's flags come back as saved; and
 * the script is the restored one (the field's is its known buffer).
 */
static void states(void)
{
    int i, end;
    for (i = 0; i < (int)sizeof(script); i++) script[i] = (unsigned char)(i * 3);
    reset_duel();
    AiGuard_Init(script, 0, 0);
    for (i = 0; i < 1234; i++) AiGuard_Command();
    stand_in_state.loading = 0;
    stand_in_state.count = 0;
    AiGuard_State(&stand_in_state);
    assert(stand_in_state.count == 2);

    /* The same session, a load: the counts are the saved ones, so the
     * decision goes on from 1234, and trips at the limit. */
    stand_in_state.loading = 1;
    gAiScript_State.script_base = gAiScript_State.script_cursor = field_script;
    AiGuard_State(&stand_in_state);
    stand_in_state.loading = 0;
    for (i = 1234; i < 30 * 1008 - 1; i++) {
        AiGuard_Command();
        assert(!AiGuard_Tripped());
    }
    AiGuard_Command();
    assert(AiGuard_Tripped());
    /* The duel's first trip did not stay loaded, so the limit of a new duel
       is the full one again. */
    reset_duel();
    assert(AiGuard_Limit() == 30 * 1008);

    /* A state from before the guard had a chunk: nothing of it known, the
     * duel's flags cleared and the counts at zero. Read the limit before the
     * trip is asked about: AiGuard_Tripped sets the trip flag again from the
     * old decision's counts, which the state did not clear here. */
    reset_duel();
    AiGuard_Init(script, 0, 0);
    for (i = 0; i < 30 * 1008; i++) AiGuard_Command();
    assert(AiGuard_Tripped());
    stand_in_state.loading = 1;
    stand_in_state.count = 0;
    gAiScript_State.script_base = gAiScript_State.script_cursor = script;
    AiGuard_State(&stand_in_state);
    stand_in_state.loading = 0;
    assert(AiGuard_Limit() == 30 * 1008);   /* the trip's shortened limit did not stay */
    /* The old state has no counts: the decision goes on from zero, and these
     * commands do not tip it over the limit. */
    for (i = 0; i < 10; i++) {
        AiGuard_Command();
        assert(!AiGuard_Tripped());
    }
    reset_duel();
    for (i = 0; i < 5; i++) {   /* a full hand: the hand's end is a play (1) */
        side_state.hand[i] = 0;
        gDuel_aCardRecords[i].card_id = WEAK;
    }
    AiGuard_Init(script, 0, 0);
    assert(!AiGuard_Tripped());
    end = 0;
    AiGuard_End(&end);                     /* the hand's, not the field's: the base is not the field's */
    assert(end == 1);

    /* A state saved past 4 * 1008 commands stays past it: a frame runs 4000
     * commands, not 32, right after the load (AiScript_Run's rule). */
    reset_duel();
    AiGuard_Init(script, 1, 0);
    for (i = 0; i < 4 * 1008; i++) AiGuard_Command();
    assert(AiGuard_OverLimit());
    stand_in_state.loading = 0;
    stand_in_state.count = 0;
    AiGuard_State(&stand_in_state);
    stand_in_state.loading = 1;
    gAiScript_State.script_base = gAiScript_State.script_cursor = field_script;
    AiGuard_State(&stand_in_state);
    stand_in_state.loading = 0;
    assert(AiGuard_OverLimit());
}

/* AiScript_Init accepts a NULL buffer (a mod's hook may point the script
 * state elsewhere, and the guard is told the base it has): the guard must not
 * hash it. */
static void null_base(void)
{
    int end;
    reset_duel();
    AiGuard_Init(NULL, 0, 0);
    AiGuard_Command();
    assert(!AiGuard_Tripped());
    end = 0;
    AiGuard_End(&end);
    assert(end == 0);   /* no hand: no play */
}

int main(void)
{
    ends();
    hand_failure();
    counters();
    null_base();
    field_state();
    states();
    limit_env(); /* last: it sets the variable for the rest of the process */
    /* The notice once a duel: at least one per duel the ends() above tripped
     * in, and none from a load. */
    assert(notices >= 1);
    printf("ai_guard_test: the game's fallback AI ends each decision, the counts trip at the limit\n");
    return 0;
}
