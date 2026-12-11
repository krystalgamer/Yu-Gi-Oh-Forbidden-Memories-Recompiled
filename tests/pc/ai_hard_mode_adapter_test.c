/* Compile for i386: exercises the shipped adapter and guest layouts, with
 * presentation stubs. The planner has separate portable/sanitizer fixtures. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include "../../mods/ai-hard-mode/ai_hard_mode.c"

AiScriptState gAiScript_State;
AiActiveCard gDuel_aActiveCards[112];
s32 gAiScript_aMemory[20];
AiOpponentData gDuel_aOpponentData[40];
s8 gDuel_bOpponentID;
s8 gDuel_bSide0ControllerSelector[2];
u8 gDuel_bActiveSide;
DuelSideState gDuel_aSideStates[2];
DuelSideState *gDuel_pActiveSideState;
FileStagingBuffer gFile_StagingBuffer;
AiSelection gAi_Selection;
u8 gAiScript_abFieldScript[6144], gDuel_abHandCardRecordIndices[10];
DuelDeckCardRecord gDuel_aDeckCardRecords[80];
DuelCardRecord gDuel_aCardRecords[30];
DuelHandSlot gDuelHand_aSlots[5];
u8 gDuel_bTerrain;
s8 gDuel_aTerrainBoost[20][6];
s32 gDuel_adwCardStats[1024];
static DisplayObject objects[10];
static int spawned, released, original_calls, hidden_lookups, observed_visibility, observed_mode;
static int deck_mode, hidden_mode, custom_window = 20, retail_hand = 1;
/* -1: the host has no stored value, so the mod's own default applies. */
static int blind_defense = -1;
static int terrain_override, terrain_points, star_points;
static int ai_card, ai_value;
static int edge_calls;

/* Own slot 1 attacking enemy slot 56: +700 against its ATK, +300 against
 * its DEF; that enemy attacking own slot 1: -400 against either. */
int MonsterEffects_AiBattleEdge(int attacker_slot, int target_slot, int against_defense)
{
    edge_calls++;
    if (attacker_slot == 1 && target_slot == 56) return against_defense ? 300 : 700;
    if (attacker_slot == 56 && target_slot == 1) return -400;
    return 0;
}

int Cards_Valid(int id) { return id > 0 && id < 1024; }
int Cards_EffectId(int id) { if (id == 999) hidden_lookups++; return id; }
int Cards_AiId(int id) { return id == ai_card ? ai_value : id; }
int Tables_TerrainBonus(int field, int type, int *bonus)
{
    if (!terrain_override || field != 2 || type != 3) return 0;
    *bonus = terrain_points;
    return 1;
}
/* A mod that makes Shadow Spell take 1200; Spellbinding Circle as retail. */
long Tables_Value(int which, long retail) { return which == TABLES_VALUE_SHADOW_SPELL ? 1200 : retail; }
s32 Duel_CalcGuardianStarMatchup(s32 attacker, s32 defender)
{
    return attacker == 11 && defender == 12 ? star_points : 0;
}
s32 Duel_CheckFusion(s32 a, s32 b) { (void)a; (void)b; return 0; }
s32 Duel_CheckEquip(s32 a, s32 b) { (void)a; (void)b; return 0; }
s32 Duel_CheckRitual(DuelRitualResult *out, s32 id) { (void)out; (void)id; return 0; }
void Ai_RefreshBoardSnapshot(void) { }
void AiScript_Init(u8 *script)
{
    memset(&gAiScript_State,0,sizeof(gAiScript_State));
    gAiScript_State.script_base = gAiScript_State.script_cursor = script;
}
s32 AiScript_Run(void) { original_calls++; return 1; }
s32 Ai_GetHandSearchCount(void) { return 20; }
void Duel_ApplyAiHandSelection(void) { original_calls++; }
void AiScript_FindStrongest(void)
{
    u8 *p = gAiScript_State.script_cursor;
    observed_visibility = gAiScript_aMemory[p[2]];
    observed_mode = gAiScript_aMemory[p[0]];
    gAiScript_aMemory[p[4]] = 77;
    gAiScript_State.script_cursor += 5;
}
void AiScript_FindWeakest(void) { AiScript_FindStrongest(); }
void AiScript_FindCard(void) { }
void AiScript_MatchType(void) { }
void AiScript_FindDefenseStopper(void) { }
DuelCardRecord *Duel_SetupCardRecord(s32 index, s32 deck)
{
    gDuel_aCardRecords[index].card_id = gDuel_aDeckCardRecords[deck].id;
    return 0;
}
DisplayObject *Duel_CreateHandCardDisplayObject(DuelCardRecord *record, s32 x, s32 y)
{
    (void)record;
    assert(spawned < 5);
    objects[5+spawned].xy.s.x = x; objects[5+spawned].xy.s.y = y;
    return &objects[5+spawned++];
}
void DisplayObject_ReleaseIfPresent(struct DisplayObject *p) { assert(p); released++; }
static int fake_setting(const MemoriesModHost *h, const char *key, int fallback)
{
    (void)h;
    if (!strcmp(key,"deck_access")) return deck_mode;
    if (!strcmp(key,"hidden_cards")) return hidden_mode;
    if (!strcmp(key,"deck_window")) return custom_window;
    if (!strcmp(key,"hand_planning")) return retail_hand;
    if (!strcmp(key,"blind_defense") && blind_defense >= 0) return blind_defense;
    return fallback;
}
static int fake_hook(const MemoriesModHost *h, void *fn, void *replacement, void **previous)
{
    (void)h; assert(replacement); *previous = fn; return 1;
}
static MemoriesModHost fake_host;

static void reset(void)
{
    int i;
    memset(gDuel_aActiveCards,0,sizeof(gDuel_aActiveCards));
    memset(&gAi_Selection,0,12); memset(gDuel_aSideStates,0,sizeof(gDuel_aSideStates));
    gDuel_bActiveSide = 1; gDuel_bSide0ControllerSelector[0] = -1; gDuel_bSide0ControllerSelector[1] = 8; gDuel_bOpponentID = 8;
    gDuel_pActiveSideState = &gDuel_aSideStates[1];
    for (i = 0; i < 2; i++) {
        int j;
        gDuel_aSideStates[i].deck_draw_cursor = 5;
        gDuel_aSideStates[i].life_points.unsigned_value = gDuel_aSideStates[i].max_life_points = 8000;
        for (j = 0; j < 5; j++) gDuel_aSideStates[i].hand[j] = i*40+j;
    }
    for (i = 0; i < 1024; i++) gDuel_adwCardStats[i] = (100 | (100 << 9) | (1 << 22) | (2 << 18));
    for (i = 0; i < 80; i++) {
        gDuel_aDeckCardRecords[i].id = i + 1;
        gDuel_aDeckCardRecords[i].deck_index = i;
        gDuel_aDeckCardRecords[i].data_block_index = i;
    }
    for (i = 0; i < 5; i++) {
        gDuelHand_aSlots[i].object = &objects[i];
        objects[i].xy.s.x = i*20; objects[i].xy.s.y = 100;
        gDuel_abHandCardRecordIndices[i+5] = i+15;
    }
    spawned = released = original_calls = hidden_lookups = 0;
    ai_card = ai_value = 0;
    hidden_mode = deck_mode = 0; retail_hand = 1;
    initialize(gFile_StagingBuffer.bytes);
}

int main(void)
{
    MemoriesMod mod = {0}; HmOptions o; HmBoard b; int i;
    fake_host.api = 4; fake_host.setting = fake_setting; fake_host.hook = fake_hook;
    assert(MemoriesModInit(&fake_host,&mod));
    /* The adapter must use modded terrain and stars, including a zero
     * terrain override instead of falling back to the retail bonus. */
    gDuel_aTerrainBoost[3][1] = 50;
    assert(rules.terrain(3, 2) == 500);
    terrain_override = 1; terrain_points = -750;
    assert(rules.terrain(3, 2) == -750);
    terrain_points = 0;
    assert(rules.terrain(3, 2) == 0);
    assert(rules.terrain(20, 2) == 0 && rules.terrain(3, 7) == 0);
    star_points = 1200;
    assert(Hm_StarBonus(11, 12) == 1200);
    star_points = -300;
    assert(Hm_StarBonus(11, 12) == -300 && Hm_StarBonus(12, 11) == 0);
    terrain_override = star_points = 0;
    reset(); assert(window() == 20);
    deck_mode = 1; assert(window() == 5);
    deck_mode = 2; custom_window = 999; assert(window() == 20);
    gDuel_aSideStates[1].deck_draw_cursor = 39; assert(window() == 6);
    gDuel_aActiveCards[17].card_id = 500;
    initialize(gFile_StagingBuffer.bytes); assert(!gDuel_aActiveCards[17].card_id);
    gDuel_aSideStates[1].hand[4] = -1; assert(window() == 4);

    /* "Attack face-down defenders" is read, on unless set off. */
    o = options(); assert(o.blind_defense == 1);
    blind_defense = 0; o = options(); assert(o.blind_defense == 0);
    blind_defense = 1; o = options(); assert(o.blind_defense == 1);
    blind_defense = -1;

    reset(); hidden_mode = 1;
    gDuel_aActiveCards[56] = (AiActiveCard){999,9999,9999,HM_DOWN,0,8,9,0};
    o = options(); b = board(&o);
    assert(b.enemy[0].id == -1 && !b.enemy[0].effect && !b.enemy[0].attack && !b.enemy[0].star);
    assert(hidden_lookups == 0);
    hidden_mode = 2; b = board(&o); assert(b.enemy[0].id == 999 && b.enemy[0].attack == 9999);
    assert(hidden_lookups == 1);
    gDuel_aSideStates[1].swords_turns_remaining = 2; b = board(&o); assert(b.pinned && !b.enemy_pinned);
    assert(b.spellbinding == 500 && b.shadow_spell == 1200);
    /* The opponent's last locked turn is behind it at 1: its count drops
       before it plays. */
    gDuel_aSideStates[0].swords_turns_remaining = 2; b = board(&o); assert(b.enemy_pinned);
    gDuel_aSideStates[0].swords_turns_remaining = 1; b = board(&o); assert(!b.enemy_pinned);
    gDuel_aSideStates[0].swords_turns_remaining = 0;

    /* The "combat" edges between the field's monsters, from the game; not
       against a hidden enemy, and none on printed stats. */
    gDuel_aActiveCards[1] = (AiActiveCard){10,1000,1000,0,0,1,2,0};
    gDuel_aActiveCards[56].flags = 0;
    edge_calls = 0; b = board(&o);
    assert(b.own[0].zone == 1 && !b.enemy[0].zone && b.edge[0][0][0] == 700 && b.edge[0][0][1] == 300);
    assert(b.hit[0][0][0] == -400 && b.hit[0][0][1] == -400 && edge_calls == 4);
    gDuel_aActiveCards[56].flags = HM_DOWN; hidden_mode = 1;
    edge_calls = 0; b = board(&o); assert(!edge_calls && !b.edge[0][0][0]);
    hidden_mode = 2; o.effective = 0;
    edge_calls = 0; b = board(&o); assert(!edge_calls && !b.hit[0][0][0]);
    o = options(); gDuel_aActiveCards[1].card_id = 0;
    hidden_mode = 1;
    for (i = 0; i < 5; i++) gFile_StagingBuffer.bytes[i] = i;
    gAiScript_aMemory[2] = 123;
    strongest(); assert(observed_visibility == 1 && gAiScript_aMemory[2] == 123 && gAiScript_aMemory[4] == 77);
    gAiScript_State.script_cursor = gFile_StagingBuffer.bytes; gFile_StagingBuffer.bytes[4] = 2;
    strongest(); assert(gAiScript_aMemory[2] == 77);
    gAiScript_State.script_cursor = gFile_StagingBuffer.bytes;
    gFile_StagingBuffer.bytes[0] = 2; gFile_StagingBuffer.bytes[4] = 4; gAiScript_aMemory[2] = 0;
    strongest();
    assert(observed_mode == 0 && observed_visibility == 1 && gAiScript_aMemory[2] == 0);
    assert(gAiScript_State.script_cursor == gFile_StagingBuffer.bytes + 5);

    /* A replacement spell/trap's retail effect is not its tactical effect.
     * Hard mode must use the approved analogue, or treat it as unknown. */
    reset();
    gDuel_adwCardStats[499] = CARD_TYPE_MAGIC << CARD_STAT_TYPE_SHIFT;
    ai_card = 500; ai_value = 337;
    assert(card_info(500).effect == 337);
    ai_value = -1;
    assert(card_info(500).effect == 0);
    gDuel_adwCardStats[499] = 0;
    assert(card_info(500).effect == 500);

    /* A selected held material is reserved. The lowest-value other held card
     * swaps with an upcoming card; both deck identity and art index follow. */
    reset(); gDuel_adwCardStats[40] = 300; gDuel_adwCardStats[41] = 50;
    gDuel_adwCardStats[42] = 70; gDuel_adwCardStats[43] = 400; gDuel_adwCardStats[44] = 250;
    gAi_Selection.bytes[0] = 12; gAi_Selection.bytes[1] = 16; gAi_Selection.bytes[2] = 17;
    gDuel_aActiveCards[16].deck_index = 50; gDuel_aActiveCards[17].deck_index = 51;
    swap_selection();
    assert(gAi_Selection.bytes[0] == 12 && gAi_Selection.bytes[1] == 13 && gAi_Selection.bytes[2] == 15);
    assert(gDuel_aDeckCardRecords[41].id == 42);
    assert(gDuel_aDeckCardRecords[42].id == 51 && gDuel_aDeckCardRecords[50].id == 43);
    assert(gDuel_aDeckCardRecords[42].data_block_index == 50);
    assert(gDuel_aDeckCardRecords[42].deck_index == 42 && gDuel_aDeckCardRecords[50].deck_index == 50);
    assert(gDuel_aDeckCardRecords[44].id == 52 && spawned == 2 && released == 2);
    assert(gDuelHand_aSlots[2].object->xy.s.x == 40);

    reset(); gDuel_aActiveCards[11].card_id = 10;
    assert(run() == 1 && gAi_Selection.bytes[0] == 11 && !original_calls);
    retail_hand = 0; assert(run() == 1 && original_calls == 1);
    gDuel_bSide0ControllerSelector[1] = -1; assert(run() == 1 && original_calls == 2);
    puts("AI hard mode adapter: hand windows, redaction, Swords, retail fallback and real deck swaps passed");
    return 0;
}
