#ifndef TESTS_AI_HARD_SCRIPT_H
#define TESTS_AI_HARD_SCRIPT_H
/* The planner and the board of AI Hard Mode as it ships (mods/ai-hard-mode/main.lua), for tests in C: the functions of
 * ai_hard_planner.h, each a call of the script's with the numbers carried over and back. A test gives its own rules, or the
 * script's (`rules`), which ask the game. */
#include "shipped_script.h"
#include "ai_hard_planner.h"

int (*Hm_StarMatchup)(int attacker, int defender); /* a test's own matchups; NULL for the script's or the disc's */
static MemoriesLua *hard;
static const HmRules rules_of_the_script, *hm_rules;

static void hm_number(lua_State *L, const char *key, int value)
{
    lua_pushinteger(L, value);
    lua_setfield(L, -2, key);
}
static int hm_field(lua_State *L, const char *key)
{
    int value;
    lua_getfield(L, -1, key);
    value = (int)luaL_checkinteger(L, -1);
    lua_pop(L, 1);
    return value;
}
/* Every field of the C's structures by its name in the script: NAME(x) for each. */
#define HM_CARD_FIELDS(X) X(id) X(effect) X(type) X(attack) X(defense) X(star) X(star2) X(flags) X(worth) X(zone)
#define HM_EFFECT_FIELDS(X) X(when) X(action) X(target) X(attack) X(defense) X(amount) X(card) X(each) X(conds)
#define HM_BOARD_NUMBERS(X) X(hand_count) X(lp) X(max_lp) X(enemy_lp) X(pinned) X(enemy_pinned) X(terrain) X(spellbinding) X(shadow_spell)
#define HM_BOARD_BYTES(X) X(own_fx_count) X(enemy_fx_count) X(enemy_immune) X(enemy_shields) X(enemy_shield_reset) X(own_pierce) \
    X(own_immune) X(own_shields) X(own_shield_reset) X(enemy_pierce)
#define HM_OPTION_FIELDS(X) X(hand) X(fusion) X(guardian) X(attacks) X(defense) X(spells) X(effective) X(materials) X(budget) \
    X(blind_risk) X(material_cost) X(trades) X(persistent_shield_attacks) X(blind_defense) X(effects)

/* Arrays are 0-based in the script, as in the C. */
#define HM_ROWS(L, count, push) do { \
    lua_newtable(L); \
    for (int row = 0; row < (count); row++) { push; lua_rawseti(L, -2, row); } } while (0)
#define HM_EACH(L, key, count, take) do { \
    lua_getfield(L, -1, key); \
    luaL_checktype(L, -1, LUA_TTABLE); \
    for (int row = 0; row < (count); row++) { lua_rawgeti(L, -1, row); take; lua_pop(L, 1); } \
    lua_pop(L, 1); } while (0)

static void hm_push_card(lua_State *L, const HmCard *c)
{
    lua_newtable(L);
#define X(f) hm_number(L, #f, c->f);
    HM_CARD_FIELDS(X)
#undef X
}
static HmCard hm_card(lua_State *L)
{
    HmCard c;
#define X(f) c.f = hm_field(L, #f);
    HM_CARD_FIELDS(X)
#undef X
    return c;
}
static void hm_push_effect(lua_State *L, const HmEffect *e)
{
    lua_newtable(L);
#define X(f) hm_number(L, #f, e->f);
    HM_EFFECT_FIELDS(X)
#undef X
}
static HmEffect hm_effect(lua_State *L)
{
    HmEffect e;
#define X(f) e.f = (__typeof__(e.f))hm_field(L, #f);
    HM_EFFECT_FIELDS(X)
#undef X
    return e;
}
static void hm_push_effects(lua_State *L, const HmEffect e[HM_FX_MAX]) { HM_ROWS(L, HM_FX_MAX, hm_push_effect(L, &e[row])); }
static void hm_effects(lua_State *L, HmEffect e[HM_FX_MAX])
{
    for (int j = 0; j < HM_FX_MAX; j++) lua_rawgeti(L, -1, j), e[j] = hm_effect(L), lua_pop(L, 1);
}
static void hm_push_edge(lua_State *L, const int e[5][2])
{
    lua_newtable(L);
    for (int j = 0; j < 5; j++) {
        HM_ROWS(L, 2, lua_pushinteger(L, e[j][row]));
        lua_rawseti(L, -2, j);
    }
}
static void hm_edge(lua_State *L, int e[5][2])
{
    for (int j = 0; j < 5; j++) {
        lua_rawgeti(L, -1, j);
        for (int d = 0; d < 2; d++) lua_rawgeti(L, -1, d), e[j][d] = (int)luaL_checkinteger(L, -1), lua_pop(L, 1);
        lua_pop(L, 1);
    }
}

static void hm_push_board(lua_State *L, const HmBoard *b)
{
    lua_newtable(L);
#define X(f) hm_number(L, #f, b->f);
    HM_BOARD_NUMBERS(X)
#undef X
#define ROW(f, count) HM_ROWS(L, count, hm_push_card(L, &b->f[row])); lua_setfield(L, -2, #f);
    ROW(own, 5) ROW(enemy, 5) ROW(back, 5) ROW(enemy_back, 5) ROW(hand, HM_HAND)
#undef ROW
#define X(f) HM_ROWS(L, 5, lua_pushinteger(L, b->f[row])); lua_setfield(L, -2, #f);
    HM_BOARD_BYTES(X)
#undef X
    HM_ROWS(L, 5, hm_push_effects(L, b->own_fx[row])); lua_setfield(L, -2, "own_fx");
    HM_ROWS(L, 5, hm_push_effects(L, b->enemy_fx[row])); lua_setfield(L, -2, "enemy_fx");
    HM_ROWS(L, 5, hm_push_edge(L, b->edge[row])); lua_setfield(L, -2, "edge");
    HM_ROWS(L, 5, hm_push_edge(L, b->hit[row])); lua_setfield(L, -2, "hit");
}
static HmBoard hm_board(lua_State *L)
{
    HmBoard b;
    memset(&b, 0, sizeof(b));
#define X(f) b.f = hm_field(L, #f);
    HM_BOARD_NUMBERS(X)
#undef X
#define ROW(f, count) HM_EACH(L, #f, count, b.f[row] = hm_card(L));
    ROW(own, 5) ROW(enemy, 5) ROW(back, 5) ROW(enemy_back, 5) ROW(hand, HM_HAND)
#undef ROW
#define X(f) HM_EACH(L, #f, 5, b.f[row] = (unsigned char)luaL_checkinteger(L, -1));
    HM_BOARD_BYTES(X)
#undef X
    HM_EACH(L, "own_fx", 5, hm_effects(L, b.own_fx[row]));
    HM_EACH(L, "enemy_fx", 5, hm_effects(L, b.enemy_fx[row]));
    HM_EACH(L, "edge", 5, hm_edge(L, b.edge[row]));
    HM_EACH(L, "hit", 5, hm_edge(L, b.hit[row]));
    return b;
}
static void hm_push_options(lua_State *L, const HmOptions *o)
{
    lua_newtable(L);
#define X(f) hm_number(L, #f, o->f);
    HM_OPTION_FIELDS(X)
#undef X
}

/* A test's rules, as the script asks them. */
static int hm_ask_card(lua_State *L)
{
    const HmCard c = hm_rules->card((int)luaL_checkinteger(L, 1));
    hm_push_card(L, &c);
    return 1;
}
#define HM_ASK_1(name) \
    static int hm_ask_##name(lua_State *L) \
    { lua_pushinteger(L, hm_rules->name((int)luaL_checkinteger(L, 1))); return 1; }
#define HM_ASK_2(name) \
    static int hm_ask_##name(lua_State *L) \
    { lua_pushinteger(L, hm_rules->name((int)luaL_checkinteger(L, 1), (int)luaL_checkinteger(L, 2))); return 1; }
HM_ASK_1(ritual) HM_ASK_2(fusion) HM_ASK_2(equip) HM_ASK_2(terrain)
static int hm_ask_effects(lua_State *L)
{
    HmEffect e[HM_FX_MAX];
    const int count = hm_rules->effects((int)luaL_checkinteger(L, 1), e);
    luaL_checktype(L, 2, LUA_TTABLE);
    for (int i = 0; i < count; i++) hm_push_effect(L, &e[i]), lua_rawseti(L, 2, i);
    lua_pushinteger(L, count);
    return 1;
}
static int hm_ask_star(lua_State *L)
{
    lua_pushinteger(L, Hm_StarMatchup((int)luaL_checkinteger(L, 1), (int)luaL_checkinteger(L, 2)));
    return 1;
}
static void hm_push_rules(lua_State *L, const HmRules *rules)
{
    static const luaL_Reg asks[] = {{"card", hm_ask_card}, {"fusion", hm_ask_fusion}, {"equip", hm_ask_equip},
                                    {"terrain", hm_ask_terrain}, {"ritual", hm_ask_ritual}, {NULL, NULL}};
    if (rules == &rules_of_the_script) {
        lua_getglobal(L, "shipped");
        lua_getfield(L, -1, "rules");
        lua_remove(L, -2);
        return;
    }
    hm_rules = rules;
    luaL_newlib(L, asks);
    if (rules->effects) lua_pushcfunction(L, hm_ask_effects), lua_setfield(L, -2, "effects");
}
static void hm_push_decision(lua_State *L, const HmDecision *d)
{
    lua_newtable(L);
    HM_ROWS(L, 12, lua_pushinteger(L, d->selection[row])); lua_setfield(L, -2, "selection");
    hm_number(L, "result", d->result), hm_number(L, "score", d->score), hm_number(L, "nodes", d->nodes);
}
static HmDecision hm_decision(lua_State *L)
{
    HmDecision d;
    HM_EACH(L, "selection", 12, d.selection[row] = (unsigned char)luaL_checkinteger(L, -1));
    d.result = hm_field(L, "result"), d.score = hm_field(L, "score"), d.nodes = hm_field(L, "nodes");
    return d;
}

/* One call of the script's: `ask` and what it takes and gives. */
typedef struct {
    int (*ask)(lua_State *L);
    const HmBoard *board; const HmOptions *options; const HmRules *rules; const HmDecision *retail;
    HmCard card;
    int a, b, c, number;
    HmBoard out_board; HmDecision decision; HmOptions out_options;
    HmEffect *effects;
} HmCall;
static void hm_function(lua_State *L, const char *name)
{
    lua_getglobal(L, "shipped");
    lua_getfield(L, -1, name);
    lua_remove(L, -2);
}
static int hm_call_body(lua_State *L)
{
    static int given;
    lua_getglobal(L, "shipped");
    if (Hm_StarMatchup || given) { /* a test's own, and the disc's again once it takes them away */
        if (Hm_StarMatchup) lua_pushcfunction(L, hm_ask_star);
        else lua_pushnil(L);
        lua_setfield(L, -2, "StarMatchup");
        given = Hm_StarMatchup != NULL;
    }
    hm_function(L, "forget"); /* what the last thought asked: a test changes its game between them */
    lua_call(L, 0, 0);
    lua_settop(L, 1);
    return ((HmCall *)lua_touserdata(L, 1))->ask(L);
}
static void hm_call(HmCall *call)
{
    if (!MemoriesLua_Run(hard, hm_call_body, call, "the planner", SCRIPT_BUDGET)) script_failed(hard);
}

static int hm_plan_body(lua_State *L)
{
    HmCall *call = lua_touserdata(L, 1);
    hm_function(L, call->a ? "PlanField" : "PlanHand");
    hm_push_board(L, call->board), hm_push_options(L, call->options), hm_push_rules(L, call->rules);
    if (call->retail) hm_push_decision(L, call->retail);
    else lua_pushnil(L);
    lua_call(L, 4, 1);
    call->decision = hm_decision(L);
    return 0;
}
static HmDecision hm_plan(int field, const HmBoard *b, const HmOptions *o, const HmRules *r, const HmDecision *retail)
{
    HmCall call = {.ask = hm_plan_body, .a = field, .board = b, .options = o, .rules = r, .retail = retail};
    hm_call(&call);
    return call.decision;
}
HmDecision Hm_PlanHand(const HmBoard *b, const HmOptions *o, const HmRules *r) { return hm_plan(0, b, o, r, NULL); }
HmDecision Hm_PlanField(const HmBoard *b, const HmOptions *o, const HmRules *r, const HmDecision *retail)
{
    return hm_plan(1, b, o, r, retail);
}
static int hm_star_body(lua_State *L)
{
    HmCall *call = lua_touserdata(L, 1);
    hm_function(L, "StarBonus");
    lua_pushinteger(L, call->a), lua_pushinteger(L, call->b);
    lua_call(L, 2, 1);
    call->number = (int)luaL_checkinteger(L, -1);
    return 0;
}
int Hm_StarBonus(int a, int b)
{
    HmCall call = {.ask = hm_star_body, .a = a, .b = b};
    hm_call(&call);
    return call.number;
}
static int hm_choose_body(lua_State *L)
{
    HmCall *call = lua_touserdata(L, 1);
    hm_function(L, "ChooseStar");
    hm_push_board(L, call->board), hm_push_options(L, call->options), hm_push_card(L, &call->card), lua_pushinteger(L, call->a);
    lua_call(L, 4, 1);
    call->number = (int)luaL_checkinteger(L, -1);
    return 0;
}
int Hm_ChooseStar(const HmBoard *b, const HmOptions *o, HmCard c, int pinned)
{
    HmCall call = {.ask = hm_choose_body, .board = b, .options = o, .card = c, .a = pinned};
    hm_call(&call);
    return call.number;
}

#ifdef HM_READS_THE_GAME
/* What of it reads the game. */
static int hm_options_body(lua_State *L)
{
    HmCall *call = lua_touserdata(L, 1);
    hm_function(L, "options");
    lua_call(L, 0, 1);
#define X(f) call->out_options.f = hm_field(L, #f);
    HM_OPTION_FIELDS(X)
#undef X
    return 0;
}
__attribute__((unused)) static HmOptions options(void)
{
    HmCall call = {.ask = hm_options_body};
    hm_call(&call);
    return call.out_options;
}
static int hm_board_body(lua_State *L)
{
    HmCall *call = lua_touserdata(L, 1);
    hm_function(L, "board");
    hm_push_options(L, call->options);
    lua_call(L, 1, 1);
    call->out_board = hm_board(L);
    return 0;
}
__attribute__((unused)) static HmBoard board(const HmOptions *o)
{
    HmCall call = {.ask = hm_board_body, .options = o};
    hm_call(&call);
    return call.out_board;
}
static int hm_card_body(lua_State *L)
{
    HmCall *call = lua_touserdata(L, 1);
    hm_function(L, call->number ? "snapshot" : "card_info");
    lua_pushinteger(L, call->a), lua_pushinteger(L, call->b), lua_pushinteger(L, call->c);
    lua_call(L, 3, 1);
    call->card = hm_card(L);
    return 0;
}
__attribute__((unused)) static HmCard card_info(int id)
{
    HmCall call = {.ask = hm_card_body, .a = id};
    hm_call(&call);
    return call.card;
}
__attribute__((unused)) static HmCard snapshot(int index, int effective, int secret)
{
    HmCall call = {.ask = hm_card_body, .number = 1, .a = index, .b = effective, .c = secret};
    hm_call(&call);
    return call.card;
}
static int hm_rule_body(lua_State *L)
{
    HmCall *call = lua_touserdata(L, 1);
    hm_push_rules(L, &rules_of_the_script);
    if (call->effects) {
        lua_getfield(L, -1, "effects");
        lua_pushinteger(L, call->a), hm_push_effects(L, call->effects);
        lua_pushvalue(L, -1), lua_insert(L, -4);
        lua_call(L, 2, 1);
        call->number = (int)luaL_checkinteger(L, -1);
        lua_pop(L, 1);
        hm_effects(L, call->effects);
        return 0;
    }
    lua_getfield(L, -1, "terrain");
    lua_pushinteger(L, call->a), lua_pushinteger(L, call->b);
    lua_call(L, 2, 1);
    call->number = (int)luaL_checkinteger(L, -1);
    return 0;
}
__attribute__((unused)) static int terrain_of(int type, int field)
{
    HmCall call = {.ask = hm_rule_body, .a = type, .b = field};
    hm_call(&call);
    return call.number;
}
__attribute__((unused)) static int effects_of(int id, HmEffect out[HM_FX_MAX])
{
    HmCall call = {.ask = hm_rule_body, .a = id, .effects = out};
    hm_call(&call);
    return call.number;
}
#endif

/* The script itself. `names`: the test's stand-ins of the game (shipped_script.h), or NULL for the planner alone, which then
 * has the disc's guardian stars. */
static int hm_forget_stars(lua_State *L)
{
    lua_getglobal(L, "shipped");
    lua_pushnil(L);
    lua_setfield(L, -2, "StarMatchup");
    return 0;
}
static void hm_start(const ScriptName *names, int (*setting)(void *, const char *, int))
{
    static MemoriesLuaHost host = {.mod_id = "ai-hard-mode", .mod_directory = "mods/ai-hard-mode"};
    script_names = names;
    host.setting = setting;
    hard = script_start(&host);
    if (!names && !MemoriesLua_Run(hard, hm_forget_stars, NULL, "test", SCRIPT_BUDGET)) script_failed(hard);
}
#endif
