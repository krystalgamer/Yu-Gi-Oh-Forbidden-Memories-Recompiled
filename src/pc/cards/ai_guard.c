/* The AI script guard (ai_guard.h).
 *
 * Why: a hand or field script that never ends (a modified WA_MRG.MRG, or a
 * hook of another mod that returns 0 without running a command) leaves the
 * opponent doing nothing for ever, with the game itself running. The counts
 * are the script's own commands, so the frames they spread over do not
 * matter, and the same limit holds on every machine.
 *
 * What it does instead of the script is the game's own unused fallback AI:
 * Ai_SelectHandPlay for a hand decision and Ai_SelectFieldPlay for a field
 * one (src/game/duel_scene.c). They fill gAi_Selection in the format the
 * action controllers already read, so the guard writes no play of its own.
 *
 * The line it logs is what a player sends us: the opponent, which script,
 * where its cursor was, how many commands ran, and the SHA-256 of the script
 * as loaded and as it is now, against the original's. It tells apart a
 * modified disc or data mod (loaded one is not the original), a script
 * overwritten during the duel (loaded original, now different), and another
 * mod's hook (no command at all). */
#include "pc/cards/ai_guard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port_ptr.h"
#include "pc/compat/fs.h"
#include "pc/debug/recorder.h"
#include "pc/guest/sha256.h"
#include "pc/guest/state.h"
#include "pc/sdk/disc.h"
#include "game/duel_card_layout.h"
#include "game/duel_package.h"

extern struct { /* AiScriptState's head, src/game/ai.h */
    unsigned char enabled, pad01[3];
    unsigned char *G32 script_base;
    unsigned char *G32 script_cursor;
    unsigned char *G32 previous_cursor;
} gAiScript_State;
extern unsigned char gAiScript_abFieldScript[];
extern signed char gDuel_bOpponentID;
extern struct { /* DuelSideState, src/game/duel_scene.h: the hand at +0x1A */
    unsigned char pad[0x1A];
    signed char hand[5];
    signed char card_view_mode;
} * G32 gDuel_pActiveSideState;
extern unsigned char gDuel_bTerrain;
extern signed char gDuel_bActiveSide;
/* The scene's state word and the hand phase's step and action substate
 * (src/game/duel_scene.h): what the hand phase leaves through when the hand
 * has no card. */
extern unsigned char gDuel_bSceneSubStep;
extern unsigned short gDuel_wActionSubstate;
extern unsigned short gDuel_wSceneStateFlags;
/* DUEL_SCENE_FLAG_INITIALIZED: the phase's first-call latch. */
#define DUEL_SCENE_FLAG_INITIALIZED 0x8000
/* The field grid (src/game/duel_grid.h): a side's 20 record indices, four
 * rows of five -- the other side's back row at +0 and monster row at +5,
 * then this side's monster row at +10 and back row at +15 (the table in
 * duel_field_layout.c). */
extern unsigned char gDuel_abFieldGridCardRecordIndices[];
/* The duel's card records (src/game/duel_card.h): the card's id at 0x0C and
 * the status word at 0x14, its flags in the high half (DuelCardStatus,
 * DUEL_CARD_STATUS_FLAGS). */
extern struct {
    unsigned char pad[0x0C];
    short card_id;
    unsigned char pad_0E[6];
    union { unsigned status; struct { unsigned short terrain_modifier, flags; } f; } status;
    unsigned char pad_tail[DUEL_CARD_RECORD_SIZE - 0x18];
} gDuel_aCardRecords[];
extern union { /* AiSelection gAi_Selection, src/game/ai.h */
    struct {
        signed char result, field1, field_02, pad_03[3], value, zero;
        unsigned char face_down;
        signed char source_code, target_code, change_position;
    } fields;
    unsigned char bytes[12];
} gAi_Selection;
/* The game's own fallback AI, unused by retail (src/game/duel_scene.c): they
 * fill gAi_Selection as a hand play or a field action. */
extern int Ai_SelectHandPlay(void);
extern int Ai_SelectFieldPlay(void);

#define SCRIPT_SIZE 0x1800
#define GUARD_SCRIPTS 2
#define GUARD_HAND 0
#define GUARD_FIELD 1
#define SELECTION_SIZE 12
#define HAND_SIZE 5
#define HAND_SLOT_CODE 0xB
#define DUEL_FIELD_ROW_SIZE 5   /* src/game/duel_grid.h */
#define DUEL_FIELD_SIDE_GRID_SLOT_COUNT 20
#define DUEL_CARD_SIDE_RECORD_COUNT 15   /* src/game/duel_card.h: 5 hand, 10 field */
#define DUEL_CARD_FLAG_OCCUPIED 0x8000
#define DUEL_CARD_FLAG_USED_THIS_TURN 0x4000
/* Hand plays tried before the guard gives up on the game's AI finding one
 * that names a card in hand: each draw is a fresh one of its rolls. */
#define HAND_DRAW_TRIES 64
/* Field plays the fallback AI may make in one turn: every card it plays is
 * marked used, so this is only a stop for a play that does not end. */
#define FIELD_PLAYS_MAX 20

/* The most commands one run of each original script did, over every opponent
 * and both turns' scripts (MEMORIES_AI_TRACE on the retail disc: hand 287,
 * field 1008; notes/ai-scripts.md). 30 times them is the limit. */
static const int original_max[GUARD_SCRIPTS] = {287, 1008};
/* The original scripts' SHA-256 prefixes (notes/ai-scripts.md §1). */
static const char *const original_prefix[GUARD_SCRIPTS] = {
    "0cda7f9ce737e35c", "d8bf4e5b8d135721",
};

static int limit_once = -1, limit_after = -1;
static int commands, zero_returns;
static int saved[GUARD_SCRIPTS];
/* Three digests of a script: the sectors as they came off the disc, the
 * buffer just after the game's copy, and the buffer now (at the trip). */
static unsigned char disc_hash[GUARD_SCRIPTS][32], copy_hash[GUARD_SCRIPTS][32],
    now_hash[GUARD_SCRIPTS][32];
static int disc_hashed[GUARD_SCRIPTS];
/* tripped: this decision has been ended by the guard (one simple play, and
 * the caller's end path taken again from the selection while it lasts);
 * ended: a duel has had one, so the limit is the shortened one; logged: the
 * line is written once a duel, and the notice given once. */
static int tripped, ended, logged;
static const void *current_base;
static int current_script;
static int notice_given;
/* The field plays of this turn (FIELD_PLAYS_MAX). */
static int field_plays;

int AiGuard_OriginalMax(int script) { return original_max[script & 1]; }

/* MEMORIES_AI_GUARD=<n> sets the limit, for tests (notes/ai-scripts.md).
 * Read once a duel and kept: AiGuard_Limit is asked on every command
 * (AiScript_Run), and the environment is the host's (on Windows
 * Memories_Getenv locks and allocates). A test that sets it starts a duel
 * after it (AiGuard_DuelStart reads it again). */
static int env_read, env_limit_value;
static int env_limit(void)
{
    const char *text;
    long value;
    if (env_read) return env_limit_value;
    env_read = 1;
    env_limit_value = 0;
    text = getenv("MEMORIES_AI_GUARD");
    if (!text || !*text) return 0;
    value = strtol(text, NULL, 10);
    env_limit_value = value > 0 && value <= 0x7FFFFFFF ? (int)value : 0;
    return env_limit_value;
}

static void full_limits(void)
{
    if (limit_once > 0) return;
    limit_once = 30 * original_max[GUARD_FIELD];
    /* The shortened limit after the first trip: still ten times the largest
     * count, since the field script's grows with the board (a full board must
     * not trip it). */
    limit_after = 10 * original_max[GUARD_FIELD];
}

int AiGuard_Limit(void)
{
    int setting = env_limit();
    if (setting) return setting;
    full_limits();
    return ended == 0 ? limit_once : limit_after;
}

static void prefix_of(const unsigned char *digest, char *out)
{
    static const char digits[] = "0123456789abcdef";
    int i;
    for (i = 0; i < 8; i++) {
        out[2 * i] = digits[digest[i] >> 4];
        out[2 * i + 1] = digits[digest[i] & 15];
    }
    out[16] = '\0';
}

static int is_original(int script, const unsigned char *digest)
{
    char prefix[17];
    prefix_of(digest, prefix);
    return strcmp(prefix, original_prefix[script]) == 0;
}

/* The script's sectors as the disc has them, read apart from the game's
 * transfer (Memories_DiscReadSectors) so a data mod's patch counts too: what
 * the buffer would hold had the copy gone right. They sit in this duel's
 * terrain package, as Duel_LoadPackageStage's stages 8 and 9 read them:
 * 0x16C6 + gDuel_bTerrain * 0xEB sectors in, then 184 (the hand) or 187
 * (the field). */
static void hash_disc(int script)
{
    unsigned char sectors[SCRIPT_SIZE];
    int lba, left = SCRIPT_SIZE / 2048, at;
    if (disc_hashed[script]) return;
    disc_hashed[script] = 1;
    if (Memories_DiscFileInfo("\\DATA\\WA_MRG.MRG;1", &lba, NULL) < 0) {
        memcpy(disc_hash[script], copy_hash[script], sizeof(disc_hash[script]));
        return;
    }
    at = lba + DUEL_TERRAIN_PACKAGE_FIRST_SECTOR +
         (int)gDuel_bTerrain * DUEL_TERRAIN_PACKAGE_SECTOR_COUNT +
         (script == GUARD_FIELD ? 187 : 184);
    if (Memories_DiscReadSectorsUntracked(at, left, sectors) != left) {
        memcpy(disc_hash[script], copy_hash[script], sizeof(disc_hash[script]));
        return;
    }
    Sha256(sectors, SCRIPT_SIZE, disc_hash[script]);
}

void AiGuard_Init(const void *base, int script, int from_disc)
{
    script &= 1;
    tripped = 0;
    if (script == GUARD_HAND) {
        /* A turn starts with the hand's decision: the field's plays count
         * from one. */
        field_plays = 0;
    }
    if (!saved[script]) {
        /* The first decision of this script in the duel: this is it as
         * loaded, before anything ran. The game's copy into the buffer is
         * hashed here; the disc's sectors only when this buffer came from
         * them (a hand script a mod's hook points elsewhere has no sectors
         * of its own here). */
        saved[script] = 1;
        /* A NULL base (AiScript_Init accepts one) has nothing to hash: the
         * line shows zeros for it, as for a script this session never had. */
        if (base) Sha256(base, SCRIPT_SIZE, copy_hash[script]);
        else memset(copy_hash[script], 0, sizeof(copy_hash[script]));
        if (from_disc) hash_disc(script);
        else memcpy(disc_hash[script], copy_hash[script], sizeof(disc_hash[script]));
    }
    commands = 0;
    zero_returns = 0;
    current_base = base;
    current_script = script;
}

/* A duel's start: the loaded scripts are hashed again and the limit goes
 * back to the full one (Duel_InitScene, and only when the duel starts: a
 * return from an animated battle keeps all of it). */
void AiGuard_DuelStart(void)
{
    int script;
    for (script = 0; script < GUARD_SCRIPTS; script++) saved[script] = disc_hashed[script] = 0;
    ended = 0;
    tripped = logged = 0;
    notice_given = 0;
    limit_once = limit_after = -1;
    env_read = 0;   /* the environment is read again (a test may have set it) */
    commands = zero_returns = field_plays = 0;
}

void AiGuard_Command(void)
{
    commands++;
    zero_returns = 0;
}

void AiGuard_Idle(void) { zero_returns++; }

int AiGuard_OverLimit(void) { return commands >= 4 * original_max[GUARD_FIELD]; }

int AiGuard_Tripped(void)
{
    int limit = AiGuard_Limit();
    if (commands < limit && zero_returns < limit) return 0;
    /* This duel has had its trip: the next decision's limit is the
     * shortened one (AiGuard_Init keeps the counts of this one). */
    ended = 1;
    return 1;
}

/* One line: where the script was, how many commands ran, and the three
 * prefixes against the original's. "disc" is the sectors off the disc (the
 * player's image, with any data mod's patch), "copy" the buffer the game's
 * transfer filled, "now" the buffer at the trip. A "disc" that is not the
 * original is a modified disc or data mod; a "copy" different from the
 * "disc" is a copy that went wrong; a "now" different from the "copy" is a
 * script overwritten during the duel.
 *
 * It goes to stderr, as the port's other "memories-pc: ..." lines do: the
 * monitor relays stderr into last-session.log in every release, while the
 * mods channel is kept for reports but only printed when MEMORIES_TRACE asks
 * for it. */
static int hand_full(void);

static void log_line(int script)
{
    char disc[17], copy[17], now[17];
    int offset = 0, prior = 0;
    if (current_base) {
        /* A cursor is NULL before any command ran (AiScript_Init zeroes the
           state, and a loaded one may hold zeros): its offset is 0, not
           NULL - base. */
        if (gAiScript_State.script_cursor)
            offset = (int)(gAiScript_State.script_cursor - gAiScript_State.script_base);
        if (gAiScript_State.previous_cursor)
            prior = (int)(gAiScript_State.previous_cursor - gAiScript_State.script_base);
        Sha256(current_base, SCRIPT_SIZE, now_hash[script]);
    } else {
        /* No script this session loaded (a state resumed before any decision
         * ran): nothing to hash, and the copy is all there is to show. */
        memcpy(now_hash[script], copy_hash[script], sizeof(now_hash[script]));
    }
    prefix_of(disc_hash[script], disc);
    prefix_of(copy_hash[script], copy);
    prefix_of(now_hash[script], now);
    fprintf(stderr, "memories-pc: ai guard: opponent %d %s script, cursor 0x%04x (previous 0x%04x), "
        "%d commands, disc %s (%s the original), copy %s%s, now %s%s (original %s); "
        "%s\n",
        (int)gDuel_bOpponentID, script == GUARD_HAND ? "hand" : "field", offset, prior, commands,
        disc, is_original(script, disc_hash[script]) ? "" : "not",
        copy, memcmp(copy_hash[script], disc_hash[script], 32) ? " (not the disc's)" : "",
        now, memcmp(now_hash[script], copy_hash[script], 32) ? " (not the copy's)" : "",
        original_prefix[script],
        script == GUARD_HAND && !hand_full() ?
            "the hand is not full, a state the game cannot play: leaving the decision as it is" :
            "ending the decision with the game's own fallback AI");
    fflush(stderr);
}

/* Whether the side's hand slot holds a card: a negative byte is an empty slot
 * (DuelSideState.hand, and a mod may deal fewer than five). */
static int hand_slot_filled(int slot)
{
    return slot >= 0 && slot < HAND_SIZE && gDuel_pActiveSideState->hand[slot] >= 0;
}

/* Whether every hand slot the selection names (bytes 0-4, 0xB + slot) holds a
 * card: Ai_SelectHandPlay's searches read the hand's card records, and an
 * empty slot's record keeps the card it held (the slot's byte is what says it
 * is gone), so a selection can name a slot the hand controller cannot use
 * (it reads the slot's card object, which is released when the card leaves). */
static int selection_in_hand(void)
{
    int i;
    for (i = 0; i < HAND_SIZE; i++) {
        int value = gAi_Selection.bytes[i];
        if (value == 0) return 1;
        if (value >= HAND_SLOT_CODE && !hand_slot_filled(value - HAND_SLOT_CODE)) return 0;
    }
    return 1;
}

/* The card record of a hand slot: the hand's records come first in a side's
 * (Duel_SetupCardRecord, the draw phase: record index = the slot), and its
 * card_id is the card's (0 for a slot the draw phase never filled). */
static int hand_card_id(int slot)
{
    if (!hand_slot_filled(slot)) return 0;
    return gDuel_aCardRecords[gDuel_bActiveSide * DUEL_CARD_SIDE_RECORD_COUNT + slot].card_id;
}

/* Whether all five hand slots hold a card: Ai_SelectHandPlay's last resort
 * reads the hand's five card records, and gDuel_adwCardStats for each card's
 * id -- an empty slot's record has card_id 0, so stats[-1]. */
static int hand_full(void)
{
    int slot;
    for (slot = 0; slot < HAND_SIZE; slot++) if (!hand_slot_filled(slot) || hand_card_id(slot) == 0) return 0;
    return 1;
}

/* Ai_SelectHandPlay's play for a full hand, if it names hand slots that hold
 * cards: its last resort picks one of the five hand records at random, and a
 * slot with no card's selection is one the hand controller cannot use. Drawn
 * again until it is a card's, at most HAND_DRAW_TRIES times (the selection
 * then is the last draw's, as the game would have it). Only a full hand is
 * asked (AiGuard_End). */
static void hand_play(void)
{
    int tries;
    for (tries = 0; tries < HAND_DRAW_TRIES; tries++) {
        memset(gAi_Selection.bytes, 0, SELECTION_SIZE);
        Ai_SelectHandPlay();
        if (selection_in_hand()) return;
    }
}

/* Whether the field action Ai_SelectFieldPlay chose can be played: the
 * source (byte 9, a table index of one of the side's 10 cards) is an occupied
 * card not used this turn -- DuelScene_UpdateFieldActions' case 3 buzzes and
 * returns for ever on one that is not -- the target (byte 0xA), when there is
 * one, is a slot the path knows: 0 none, 1..5 the AI's monster row,
 * 0x38..0x3C the player's, and the change position (byte 0xB) is 0 or 1. */
static int field_play_legal(void)
{
    int source = gAi_Selection.bytes[9], target = gAi_Selection.bytes[0xA];
    int record;
    if (source < 1 || source > 10) return 0;
    /* A side's slice of the grid: rows 2 (monster) and 3 (back) are this
     * side's, as DuelScene_UpdateFieldActions sets its TargetRow. */
    record = (int)gDuel_abFieldGridCardRecordIndices[
        (source - 1) % DUEL_FIELD_ROW_SIZE + (source >= 6 ? 3 : 2) * DUEL_FIELD_ROW_SIZE +
        (int)gDuel_bActiveSide * DUEL_FIELD_SIDE_GRID_SLOT_COUNT];
    if ((gDuel_aCardRecords[record].status.f.flags &
         (DUEL_CARD_FLAG_OCCUPIED | DUEL_CARD_FLAG_USED_THIS_TURN)) != DUEL_CARD_FLAG_OCCUPIED)
        return 0;
    if (gAi_Selection.bytes[0xB] > 1) return 0;
    return target == 0 || (target >= 1 && target <= DUEL_FIELD_ROW_SIZE) ||
           (target >= 0x38 && target < 0x38 + DUEL_FIELD_ROW_SIZE);
}

void AiGuard_End(int *end)
{
    int script = current_script;
    zero_returns = 0;
    if (tripped) {
        /* The game asked again before a new decision began: the same end, and
         * the selection it already has. A hand's is the one it gave (a play 1
         * only for a full hand; a hand the game cannot play has nothing to
         * repeat), the field's 3. */
        *end = script == GUARD_HAND ? (hand_full() ? 1 : 0) : 3;
        return;
    }
    tripped = 1;
    if (!logged) {
        logged = 1;
        log_line(script);
    }
    if (!notice_given) {
        notice_given = 1;
        if (script == GUARD_HAND && !hand_full())
            Recorder_Notify("AI script did not finish",
                            "The opponent's AI script did not finish, and its hand is not full, "
                            "which the game cannot play. See last-session.log.");
        else
            Recorder_Notify("AI script did not finish",
                            "The opponent's AI script did not finish, so it made a simple play. See last-session.log.");
    }
    if (script == GUARD_HAND) {
        if (!hand_full()) {
            /* Fewer than five cards: a state the game itself cannot play.
             * The hand controller's DuelHand_RefreshSelectionColors reads
             * every hand slot's card object, and a slot with no card has
             * none (Duel_ClearHandSlots sets them NULL), so the phase has no
             * exit this guard could give it -- and the empty-hand exit it
             * used to take (step 5) goes to DuelScene_UpdateCardUse, which
             * reads a NULL work slot. Nothing is played and nothing is
             * changed: the decision stays as the game has it (0), and the
             * trip stays logged once. */
            *end = 0;
            return;
        }
        hand_play();
        *end = 1;
        return;
    }
    if (field_plays >= FIELD_PLAYS_MAX) {
        field_plays = 0;
        *end = 3;
        return;
    }
    memset(gAi_Selection.bytes, 0, SELECTION_SIZE);
    Ai_SelectFieldPlay();
    if (gAi_Selection.fields.source_code == 0 || !field_play_legal()) {
        /* Nothing to do with, or a source the field action path would only
         * buzz at (already used this turn, not occupied): the turn goes on
         * as EndField lets it. */
        field_plays = 0;
        *end = 3;
        return;
    }
    /* As AiScript_PlayFieldCard's own play: the field action path runs the
     * selection (source, target, position). */
    field_plays++;
    *end = 2;
}

/* What a state keeps of the guard: the counts of the decision in progress
 * and the duel's flags (the guard's, not the game's: a load puts them back as
 * the saving game had them). */
typedef struct {
    int commands, zero_returns, tripped, ended, logged, notice_given, field_plays;
    int saved[GUARD_SCRIPTS], disc_hashed[GUARD_SCRIPTS];
} AiGuardState;

/* The guard in a save state (state_subsystems.c). The scripts' digests are
 * kept apart from the counts: they are of this session's buffers, and a load
 * in a fresh process has those at other addresses -- it hashes the script
 * again when a decision next begins (AiGuard_Init).
 *
 * A load also re-reads the script the resumed decision runs from the game's
 * own state, which the load has just restored (gAiScript_State): the field
 * script's buffer is the one known address, and anything else is the hand's.
 * The counts of the decision in progress are the saved ones, so a decision
 * resumed mid-loop trips as soon as it would have. */
void AiGuard_State(MemoriesState *state)
{
    AiGuardState counts;
    MemoriesStateField count_fields[] = {{&counts, sizeof(counts)}};
    MemoriesStateField hash_fields[] = {{copy_hash, sizeof(copy_hash)}, {disc_hash, sizeof(disc_hash)}};

    if (!Memories_StateLoading(state)) {
        counts.commands = commands;
        counts.zero_returns = zero_returns;
        counts.tripped = tripped;
        counts.ended = ended;
        counts.logged = logged;
        counts.notice_given = notice_given;
        counts.field_plays = field_plays;
        memcpy(counts.saved, saved, sizeof(saved));
        memcpy(counts.disc_hashed, disc_hashed, sizeof(disc_hashed));
        Memories_StateChunk(state, "ai-guard", count_fields, 1);
        Memories_StateChunk(state, "ai-guard-scripts", hash_fields, 2);
        return;
    }
    memset(&counts, 0, sizeof(counts));
    if (Memories_StateChunk(state, "ai-guard", count_fields, 1)) {
        commands = counts.commands;
        zero_returns = counts.zero_returns;
        tripped = counts.tripped;
        ended = counts.ended;
        logged = counts.logged;
        notice_given = counts.notice_given;
        field_plays = counts.field_plays;
        memcpy(saved, counts.saved, sizeof(saved));
        memcpy(disc_hashed, counts.disc_hashed, sizeof(disc_hashed));
    } else {
        /* A state from before the guard had one: nothing of it is known, and
         * the counts of this session's last duel must not stay. */
        commands = zero_returns = tripped = 0;
        ended = logged = notice_given = field_plays = 0;
        memset(saved, 0, sizeof(saved));
        memset(disc_hashed, 0, sizeof(disc_hashed));
    }
    /* The digests come back as saved, with saved[] and disc_hashed[]: a load
     * in the same session has the same buffers, and one that does not (a
     * fresh process) has them at other addresses -- the decision it resumes
     * is already under way, and the next one hashes them again in
     * AiGuard_Init (saved[] 0). A state from before the chunk keeps zeros. */
    if (!Memories_StateChunk(state, "ai-guard-scripts", hash_fields, 2)) {
        memset(copy_hash, 0, sizeof(copy_hash));
        memset(disc_hash, 0, sizeof(disc_hash));
    }
    limit_once = limit_after = -1;
    current_base = gAiScript_State.script_base;
    current_script = current_base == gAiScript_abFieldScript ? GUARD_FIELD : GUARD_HAND;
    /* The counts of the decision in progress stay the saved ones: a decision
     * resumed mid-loop is as far along as it was, so it trips as soon as it
     * would have (AiGuard_Tripped) and AiGuard_OverLimit's frame rule holds
     * too. Starting them over let a looping script run thousands of commands
     * more, at 32 a frame, before the limit was reached again. */
}
