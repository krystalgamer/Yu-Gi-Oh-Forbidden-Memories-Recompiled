/* What AI Hard Mode's script reads of the game and writes there (mods/ai-hard-mode/main.lua), over the game's own structures
 * with stand-ins of its functions. For i386, whose layouts are the console's. The planner has its own fixtures. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#define AI_GET_HAND_SIZE_RETURNS_S32 /* Native override serves word-sized callers. */
#include "game/ai.h"
#include "game/ai_script.h"
#include "game/duel_card.h"
#include "game/duel_scene.h"
#define D_8009B360_AS_SIDE_ARRAY
#define DUEL_TERRAIN_SCALAR_IN_DATA
#include "game/duel_effect_object_pool.h"
#include "game/duel_card_stat_rules.h"
#define DUEL_PACKAGE_STAGE_RAW_ARENAS
#include "game/display_object_system.h"
#include "pc/cards/cards.h"
#include "pc/cards/monster_effects_duel.h"
#include "pc/cards/fields.h"
#include "pc/cards/tables.h"
#define HM_READS_THE_GAME
#include "ai_hard_script.h"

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
static int active_field = -1;
int Fields_Active(void) { return active_field; }
static DisplayObject objects[10];
static int spawned, released, original_calls, hidden_lookups, observed_visibility, observed_mode;
static int deck_mode, hidden_mode, custom_window = 20, retail_hand = 1;
/* -1: the host has no stored value, so the mod's own default applies. */
static int blind_defense = -1;
static int terrain_override, terrain_points, star_points;
static int ai_card, ai_value;
static int immunity_queries, immune_record = -999, immune_attacker = -999, immune_return;
static int pierce_record = -999, pierce_defender = -999;

int MonsterEffects_BattleImmunity(int attacker_record, int defender_record)
{
    if (defender_record == 5) immunity_queries++;
    if (defender_record == immune_record && (immune_attacker == -999 || attacker_record == immune_attacker))
        return immune_return;
    return 0;
}
int MonsterEffects_DestroysBoth(int record) { (void)record; return 0; }
int MonsterEffects_HasPiercingDamage(int attacker_record, int defender_record)
{
    if (attacker_record == 5 || defender_record == 5) immunity_queries++;
    return attacker_record == pierce_record && (pierce_defender == -999 || defender_record == pierce_defender);
}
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
static int own_type_card;   /* of a type that a mod added, 30: Dragon in its stats */
int Cards_Type(int id) { return id == own_type_card ? 30 : (int)(((unsigned)gDuel_adwCardStats[id - 1] >> 26) & 0x1F); }
int Cards_AiId(int id) { return id == ai_card ? ai_value : id; }
static int effects_card, effects_count;
static unsigned short magic_card;
int Cards_MonsterEffects(int card, const MonsterEffect **effects)
{
    /* Cards 10 and 11 have effects: 10 summons and heals, 11 draws. */
    static MonsterEffect list[] = {
        {MONSTER_WHEN_SUMMON, MONSTER_DO_DAMAGE, MONSTER_TARGET_SELF, -1, -1, 0, 0, 0, 300, 0, 0, -1},
        {MONSTER_WHEN_DESTROYED, MONSTER_DO_HEAL, MONSTER_TARGET_SELF, -1, -1, 0, 0, 0, 500, 0, 0, -1},
        {MONSTER_WHEN_DRAW, MONSTER_DO_DESTROY, MONSTER_TARGET_OPPONENT, -1, -1, 0, 0, 0, 0, 0, 0, -1}
    };
    list[0].card = magic_card;
    effects_card = card; effects_count = card == 10 ? 2 : card == 11 ? 1 : 0;
    if (effects) *effects = card == 10 ? list : card == 11 ? list + 2 : 0;
    return effects_count;
}
int Cards_MonsterEffectsEx(int card, const MonsterEffectEx **effects_ex)
{
    /* Card 10's first effect has one condition (not weighed from the board). */
    static MonsterEffectEx list[2];
    list[0].cond_count = 1;
    if (effects_ex) *effects_ex = card == 10 ? list : 0;
    return card == 10 ? 2 : 0;
}
/* Card 20's own effects in the place of its retail one, every field of an entry told apart; 21 the same with an "ai_effect". */
static unsigned char replaced_conds;
int Cards_CardEffectsReplace(int id) { return id == 20 || id == 21; }
int Cards_CardEffects(int id, const MonsterEffect **effects)
{
    static const MonsterEffect list[] = {
        {0, MONSTER_DO_BOOST, MONSTER_TARGET_ALL, -1, 300, 0, 700, -800, 0, MONSTER_EACH_OPPONENT, (signed char)200, -1},
        {0, MONSTER_DO_DAMAGE, MONSTER_TARGET_OPPONENT, 5, -1, 337, 0, 0, 70000, 0, -1, 9}
    };
    *effects = id == 20 || id == 21 ? list : NULL;
    return *effects ? 2 : 0;
}
int Cards_CardEffectsEx(int id, const MonsterEffectEx **effects)
{
    static MonsterEffectEx list[2];
    list[1].cond_count = replaced_conds;
    *effects = id == 20 ? list : NULL;
    return *effects ? 2 : 0;
}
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
/* The retail script: its last command stands before the cursor. A play of the field is asked for by its cards. */
static int retail_plays;
s32 AiScript_Run(void)
{
    original_calls++;
    if (!retail_plays) return 1;
    assert(gAiScript_State.script_cursor == gAiScript_abFieldScript + 40);
    gAiScript_State.previous_cursor = gAiScript_State.script_cursor++;
    gAi_Selection.bytes[9] = 1; gAi_Selection.bytes[10] = 56;
    return 2;
}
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
static int fake_setting(void *context, const char *key, int fallback)
{
    (void)context;
    if (!strcmp(key,"deck_access")) return deck_mode;
    if (!strcmp(key,"hidden_cards")) return hidden_mode;
    if (!strcmp(key,"deck_window")) return custom_window;
    if (!strcmp(key,"hand_planning")) return retail_hand;
    if (!strcmp(key,"attack_planning")) return !retail_plays;
    if (!strcmp(key,"blind_defense") && blind_defense >= 0) return blind_defense;
    return fallback;
}
/* The names the script asks for (the port's among them), and what stands there. */
static const ScriptName names[] = {
    VARIABLE_NAME(gAiScript_State), VARIABLE_NAME(gDuel_aActiveCards), VARIABLE_NAME(gAiScript_aMemory), VARIABLE_NAME(gDuel_bOpponentID),
    VARIABLE_NAME(gDuel_bSide0ControllerSelector), VARIABLE_NAME(gDuel_bActiveSide), VARIABLE_NAME(gDuel_aSideStates),
    VARIABLE_NAME(gDuel_pActiveSideState), VARIABLE_NAME(gFile_StagingBuffer), VARIABLE_NAME(gAi_Selection),
    VARIABLE_NAME(gAiScript_abFieldScript), VARIABLE_NAME(gDuel_abHandCardRecordIndices), VARIABLE_NAME(gDuel_aDeckCardRecords),
    VARIABLE_NAME(gDuel_aCardRecords), VARIABLE_NAME(gDuelHand_aSlots), VARIABLE_NAME(gDuel_bTerrain), VARIABLE_NAME(gDuel_aTerrainBoost),
    VARIABLE_NAME(gDuel_adwCardStats),
    FUNCTION_NAME(Fields_Active), FUNCTION_NAME(MonsterEffects_BattleImmunity), FUNCTION_NAME(MonsterEffects_DestroysBoth),
    FUNCTION_NAME(MonsterEffects_HasPiercingDamage), FUNCTION_NAME(MonsterEffects_AiBattleEdge), FUNCTION_NAME(Cards_Valid),
    FUNCTION_NAME(Cards_CardEffectsReplace), FUNCTION_NAME(Cards_CardEffects), FUNCTION_NAME(Cards_CardEffectsEx),
    FUNCTION_NAME(Cards_EffectId), FUNCTION_NAME(Cards_Type), FUNCTION_NAME(Cards_AiId), FUNCTION_NAME(Cards_MonsterEffects), FUNCTION_NAME(Cards_MonsterEffectsEx),
    FUNCTION_NAME(Tables_TerrainBonus), FUNCTION_NAME(Tables_Value), FUNCTION_NAME(Duel_CalcGuardianStarMatchup),
    FUNCTION_NAME(Duel_CheckFusion), FUNCTION_NAME(Duel_CheckEquip), FUNCTION_NAME(Duel_CheckRitual), FUNCTION_NAME(Ai_RefreshBoardSnapshot),
    FUNCTION_NAME(AiScript_Init), FUNCTION_NAME(AiScript_Run), FUNCTION_NAME(Ai_GetHandSearchCount), FUNCTION_NAME(Duel_ApplyAiHandSelection),
    FUNCTION_NAME(AiScript_FindStrongest), FUNCTION_NAME(AiScript_FindWeakest), FUNCTION_NAME(AiScript_FindCard), FUNCTION_NAME(AiScript_MatchType),
    FUNCTION_NAME(AiScript_FindDefenseStopper), FUNCTION_NAME(Duel_SetupCardRecord), FUNCTION_NAME(Duel_CreateHandCardDisplayObject),
    FUNCTION_NAME(DisplayObject_ReleaseIfPresent), {NULL, NULL}};
/* The game's calls. A thought takes the frames it needs: AiScript_Run gives 0 until it is over, and each frame has its part of it. */
static void initialize(u8 *script) { CALL(AiScript_Init)(script); }
static s32 window(void) { return CALL(Ai_GetHandSearchCount)(); }
static void strongest(void) { CALL(AiScript_FindStrongest)(); }
static void swap_selection(void) { CALL(Duel_ApplyAiHandSelection)(); }
static void a_frame(void) { if (!MemoriesLua_Work(hard, 25000)) script_failed(hard); }
static s32 run(void)
{
    s32 result = 0;
    int frames;
    for (frames = 0; !(result = CALL(AiScript_Run)()) && frames < 10000; frames++) a_frame();
    return result;
}

/* The planner's own depth of effects within effects: `fx_depth` goes in, and what was there comes out. */
static int fx_depth;
static int swap_fx_depth(lua_State *L)
{
    const int now = fx_depth;
    lua_getglobal(L, "shipped");
    fx_depth = hm_field(L, "s_fx_depth");
    hm_number(L, "s_fx_depth", now);
    return 0;
}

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
    spawned = released = original_calls = hidden_lookups = immunity_queries = 0;
    immune_record = immune_attacker = pierce_record = pierce_defender = -999;
    immune_return = 0;
    ai_card = ai_value = 0;
    hidden_mode = deck_mode = 0; retail_hand = 1;
    active_field = -1;
    initialize(gFile_StagingBuffer.bytes);
}

int main(void)
{
    HmOptions o; HmBoard b; int i;
    hm_start(names, fake_setting);
    /* The adapter must use modded terrain and stars, including a zero
     * terrain override instead of falling back to the retail bonus. */
    gDuel_aTerrainBoost[3][1] = 50;
    assert(terrain_of(3, 2) == 500);
    terrain_override = 1; terrain_points = -750;
    assert(terrain_of(3, 2) == -750);
    terrain_points = 0;
    assert(terrain_of(3, 2) == 0);
    assert(terrain_of(20, 2) == 0 && terrain_of(3, 7) == 0);
    star_points = 1200;
    assert(Hm_StarBonus(11, 12) == 1200);
    star_points = -300;
    assert(Hm_StarBonus(11, 12) == -300 && Hm_StarBonus(12, 11) == 0);
    terrain_override = star_points = 0;
    /* An added field may borrow any retail board, but tactical terrain
     * scoring must receive the logical id declared by the field registry. */
    reset(); gDuel_bTerrain = 2; active_field = 7; o = options(); b = board(&o);
    assert(b.terrain == 7);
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
    own_type_card = 500;
    script_run(hard, "local P = shipped local c, r = P.card_info(500), P.rules assert(c.type == 30 - 256 and P.card_info(501).type >= 0)\n"
                     "assert(P.meant(r, c, 30 - 256, -1) and P.meant(r, c, -1, -1) and not P.meant(r, c, 0, -1) and not P.meant(r, c, 200 - 256, -1))");
    own_type_card = 0;

    /* What a mod put there, read from the game's own structures (monster_effects.h). */
    ai_card = 20; ai_value = -1; replaced_conds = 3;
    script_run(hard,
        "local list = shipped.rules.replaced(20) assert(#list == 2)\n"
        "local a, b = list[1], list[2]\n"
        "assert(a.action == 1 and a.target == 4 and a.type == -1 and a.attribute == 300 and a.attack == 700 and a.defense == -800)\n"
        "assert(a.each == 2 and a.each_type == 200 - 256 and a.each_attribute == -1 and a.conds == 0)\n"
        "assert(b.action == 3 and b.target == 3 and b.type == 5 and b.attribute == -1 and b.card == 337 and b.amount == 70000)\n"
        "assert(b.each == 0 and b.each_type == -1 and b.each_attribute == 9 and b.conds == 3)\n"
        "assert(shipped.rules.replaced(21) == false and shipped.rules.replaced(22) == false and shipped.rules.replaced(0) == false)");
    ai_card = 0;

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

    /* Hidden face-down enemy monsters must not leak battle immunity or piercing
     * when sees_hidden() is false; visible or revealed slots populate board masks. */
    reset(); hidden_mode = 1;
    immune_record = 5; immune_attacker = -999; immune_return = -1;
    pierce_record = 20; pierce_defender = 5;
    gDuel_aActiveCards[1] = (AiActiveCard){10,2000,1500,0,0,1,0,0};
    gDuel_aActiveCards[56] = (AiActiveCard){999,1000,1500,HM_DOWN | HM_DEFENSE,0,8,9,0};
    o = options(); b = board(&o);
    assert(b.enemy[0].id == -1 && !(b.enemy[0].flags & HM_IMMUNE) && !b.enemy_immune[0] && !b.own_pierce[0]);
    assert(immunity_queries == 0);
    hidden_mode = 2; b = board(&o);
    assert(b.enemy[0].id == 999 && (b.enemy[0].flags & HM_IMMUNE) && (b.enemy_immune[0] & 1) && (b.own_pierce[0] & 1));
    assert(immunity_queries > 0);
    immune_return = 2; b = board(&o);
    assert(!(b.enemy[0].flags & HM_IMMUNE) && b.enemy_shields[0] == 2);
    immune_record = -10; immune_return = -1; pierce_record = -10; pierce_defender = -1;
    assert((card_info(10).flags & (HM_IMMUNE | HM_PIERCE)) == (HM_IMMUNE | HM_PIERCE));

    /* Regression test: DUEL_CARD_FLAG_USE_GUARDIAN_STAR_2 (0x0200) in guest
     * flags must not leak through snapshot() as HM_PIERCE. */
    reset();
    gDuel_aActiveCards[1] = (AiActiveCard){5, 1000, 1000, 0x0200, 0, 1, 0, 0};
    assert(!(snapshot(1, 0, 0).flags & HM_PIERCE));
    o = options(); b = board(&o);
    assert(!(b.own[0].flags & HM_PIERCE));
    gDuel_aActiveCards[56] = (AiActiveCard){5, 1000, 1000, 0x0200, 0, 1, 0, 0};
    b = board(&o);
    assert(!(b.enemy[0].flags & HM_PIERCE));

    /* Monster effects reach the board from the card's list, only for a
     * card the AI may see; the option and a rules table without effects
     * leave them out. */
    reset();
    gDuel_aActiveCards[1] = (AiActiveCard){10, 1000, 1000, 0, 0, 1, 0, 0};
    gDuel_aActiveCards[56] = (AiActiveCard){11, 1000, 1000, 0, 0, 1, 0, 0};
    o = options(); b = board(&o);
    assert(b.own_fx_count[0] == 2 && b.own_fx[0][0].when == MONSTER_WHEN_SUMMON);
    assert(b.own_fx[0][1].action == MONSTER_DO_HEAL && b.own_fx[0][1].amount == 500);
    assert(b.own_fx[0][0].conds == 1 && b.own_fx[0][1].conds == 0);
    /* A "magic" keeps its card, a big amount is clamped, never wrapped. */
    assert(b.own_fx[0][0].card == 0 && b.own_fx[0][0].amount == 300);
    assert(b.enemy_fx_count[0] == 1 && b.enemy_fx[0][0].when == MONSTER_WHEN_DRAW);
    assert(effects_of(0, b.own_fx[1]) == 0);
    /* An added card's number past a short is its end, not a negative one. */
    magic_card = 0xFFFF; effects_of(10, b.own_fx[1]); assert(b.own_fx[1][0].card == 0x7FFF); magic_card = 0;
    o.effects = 0; b = board(&o); assert(!b.own_fx_count[0] && !b.enemy_fx_count[0]);
    o.effects = 1; hidden_mode = 1; gDuel_aActiveCards[56].flags = HM_DOWN; b = board(&o);
    assert(b.enemy[0].id == -1 && !b.enemy_fx_count[0]);
    hidden_mode = 2; gDuel_aActiveCards[56].flags = 0; b = board(&o);
    assert(b.enemy[0].id == 11 && b.enemy_fx_count[0] == 1);
    /* A face-down monster has no effects yet, its own or the player's. */
    gDuel_aActiveCards[56].flags = HM_DOWN;
    b = board(&o); assert(b.enemy_fx_count[0] == 0);
    gDuel_aActiveCards[56].flags = 0; gDuel_aActiveCards[1].flags = HM_DOWN;
    b = board(&o); assert(b.own_fx_count[0] == 0);

    reset(); gDuel_aActiveCards[11].card_id = 10;
    assert(run() == 1 && gAi_Selection.bytes[0] == 11 && !original_calls);
    retail_hand = 0; assert(run() == 1 && original_calls == 1);
    gDuel_bSide0ControllerSelector[1] = -1; assert(run() == 1 && original_calls == 2);

    /* A thought over what the retail script chose. While it lasts the script stands at the command that chose, so that a state
     * loaded in the middle of it asks for the same again. */
    reset(); initialize(gAiScript_abFieldScript); retail_plays = 1;
    gDuel_aActiveCards[1] = (AiActiveCard){10, 3000, 1000, 0, 0, 1, 0, 0};
    gDuel_aActiveCards[56] = (AiActiveCard){11, 500, 500, 0, 0, 1, 0, 0};
    gAiScript_State.script_cursor = gAiScript_abFieldScript + 40;
    assert(!CALL(AiScript_Run)() && original_calls == 1 && gAiScript_State.script_cursor == gAiScript_abFieldScript + 40);
    MemoriesLua_EndWorks(hard);
    if (!MemoriesLua_Call(hard, "reset", MEMORIES_LUA_CALLBACK_BUDGET)) script_failed(hard);
    i = run();
    assert(i == 2 && original_calls == 2 && gAi_Selection.bytes[9] == 1 && gAi_Selection.bytes[10] == 56);
    /* A new decision of the game's ends the thought of the last one, and one that was cut inside an effect leaves nothing of it. */
    gAiScript_State.script_cursor = gAiScript_abFieldScript + 40;
    fx_depth = 9; if (!MemoriesLua_Run(hard, swap_fx_depth, NULL, "the depth", SCRIPT_BUDGET)) script_failed(hard);
    assert(!CALL(AiScript_Run)() && MemoriesLua_Works(hard) == 1);
    fx_depth = 0; if (!MemoriesLua_Run(hard, swap_fx_depth, NULL, "the depth", SCRIPT_BUDGET)) script_failed(hard);
    assert(fx_depth == 0);
    initialize(gAiScript_abFieldScript);
    assert(!MemoriesLua_Works(hard));
    retail_plays = 0;
    puts("AI hard mode adapter: hand windows, redaction, Swords, immunity/piercing, retail fallback and real deck swaps passed");
    return 0;
}
