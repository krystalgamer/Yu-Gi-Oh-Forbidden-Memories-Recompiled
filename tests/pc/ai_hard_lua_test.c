/* The AI Hard Mode mod in C (mods/ai-hard-mode/planner.c) against the same mod as a script (examples/mods/lua-ai-hard-mode):
 * random boards, options and rules to both, and every decision has to be the same, with its score and its nodes.
 *   ai_hard_lua_test [FIRST [COUNT]]   from the root of the repository */
#include "../../mods/ai-hard-mode/planner.h"
#include "pc/third_party/lua/lua.h"
#include "pc/third_party/lua/lualib.h"
#include "pc/third_party/lua/lauxlib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned long long seed;

static int R(int n)
{
    seed = seed * 6364136223846793005ull + 1442695040888963407ull;
    return n > 0 ? (int)((seed >> 33) % (unsigned)n) : 0;
}

static unsigned H(unsigned a, unsigned b)
{
    unsigned x = a * 2654435761u ^ (b + 77) * 40503u;
    x ^= x >> 13;
    x *= 0x5bd1e995u;
    return x ^ x >> 15;
}

static HmCard make(int id)
{
    HmCard c = {0};
    unsigned h;
    if (id <= 0 || id > 760) return c;
    h = H((unsigned)id, 1);
    c.id = id;
    c.type = h % 5 ? (int)(h / 7 % 20) : 20 + (int)(h / 7 % 4);
    c.effect = id;
    if (c.type < 20) {
        c.attack = (int)(h >> 8) % 40 * 100;
        c.defense = (int)(h >> 16) % 40 * 100;
        c.star = 1 + (int)(h % 10);
        c.star2 = 1 + (int)(h / 11 % 10);
        if (h % 41 == 0) c.flags |= HM_IMMUNE;
        if (h % 43 == 0) c.flags |= HM_PIERCE;
        if (h % 47 == 0) c.flags |= HM_DOOM;
        if (h % 53 == 0) c.flags |= HM_DOOM_SPARE;
    }
    return c;
}

static int fusion(int a, int b)
{
    unsigned h = H((unsigned)(a < b ? a : b), (unsigned)(a < b ? b : a));
    return h % 4 ? 0 : 1 + (int)(h / 4 % 722);
}

static int equip(int e, int m)
{
    return H((unsigned)e, (unsigned)m + 9) % 3 == 0;
}

static int terrain(int t, int f)
{
    int h = (int)(H((unsigned)t, (unsigned)f + 5) % 3);
    return f ? (h == 0 ? 500 : h == 1 ? -500 : 0) : 0;
}

static int ritual(int c)
{
    unsigned h = H((unsigned)c, 3);
    return h % 3 ? 0 : 1 + (int)(h / 3 % 722);
}

static int effects(int id, HmEffect *o)
{
    unsigned h = H((unsigned)id, 21);
    int n = h % 4 ? 0 : 1 + (int)(h / 4 % 3), i;
    for (i = 0; i < n; i++) {
        unsigned k = H((unsigned)id, 30u + (unsigned)i);
        memset(&o[i], 0, sizeof o[i]);
        o[i].when = (unsigned char)(k % 7);
        o[i].action = (unsigned char)(k / 7 % 6);
        o[i].target = (unsigned char)(k / 42 % 6);
        o[i].attack = (short)((int)(k / 256 % 11) * 100 - 500);
        o[i].defense = (short)((int)(k / 2816 % 11) * 100 - 500);
        o[i].amount = (short)(k / 512 % 20 * 100);
        o[i].card = (short)(o[i].action == HM_DO_CHANGE_FIELD ? k / 64 % 7 : 330 + k / 64 % 60);
        o[i].each = (unsigned char)(k / 1024 % 4);
        o[i].conds = (unsigned char)(k / 4096 % 2);
    }
    return n;
}

static HmCard field_card(int p)
{
    HmCard c = {0};
    if (R(100) >= p) return c;
    do c = make(1 + R(722));
    while (c.type >= 20);
    if (R(3) == 0) c.flags |= HM_DEFENSE;
    if (R(4) == 0) c.flags |= HM_DOWN;
    if (R(5) == 0) c.flags |= HM_USED;
    if (R(6) == 0) c.worth = R(6) * 100;
    return c;
}

static HmCard back_card(int p)
{
    HmCard c = {0};
    if (R(100) >= p) return c;
    do c = make(1 + R(722));
    while (c.type < 20);
    if (R(3) == 0) c.effect = 301 + R(400);
    if (R(3)) c.flags |= HM_DOWN;
    if (R(5) == 0) c.flags |= HM_USED;
    return c;
}

static void board(HmBoard *b)
{
    int i, j, p = 20 + R(80), q = 20 + R(80), fx = R(3) == 0;
    memset(b, 0, sizeof *b);
    for (i = 0; i < 5; i++) {
        b->own[i] = field_card(p);
        b->enemy[i] = field_card(q);
        if (b->own[i].id) b->own[i].zone = i + 1;
        b->back[i] = back_card(40);
        b->enemy_back[i] = back_card(30);
    }
    b->hand_count = R(4) ? 5 : R(HM_HAND + 1);
    for (i = 0; i < b->hand_count; i++) {
        b->hand[i] = R(20) ? make(1 + R(722)) : make(0);
        if (R(8) == 0 && b->hand[i].id && b->hand[i].type >= 20) b->hand[i].effect = 301 + R(400);
    }
    b->lp = R(5) ? 1 + R(8000) : 1 + R(500);
    b->max_lp = 8000;
    b->enemy_lp = R(4) ? 1 + R(8000) : 1 + R(900);
    b->pinned = R(6) == 0;
    b->enemy_pinned = R(6) == 0;
    b->terrain = R(3) ? 0 : R(7);
    b->spellbinding = R(2) ? 500 : 700;
    b->shadow_spell = R(2) ? 1000 : 800;
    for (i = 0; i < 5; i++) {
        if (fx && b->own[i].id) b->own_fx_count[i] = (unsigned char)effects(b->own[i].id, b->own_fx[i]);
        if (fx && b->enemy[i].id) b->enemy_fx_count[i] = (unsigned char)effects(b->enemy[i].id, b->enemy_fx[i]);
        if (R(4) == 0) {
            b->enemy_immune[i] = (unsigned char)R(32);
            b->own_immune[i] = (unsigned char)R(32);
            b->own_pierce[i] = (unsigned char)R(32);
            b->enemy_pierce[i] = (unsigned char)R(32);
            b->enemy_shields[i] = (unsigned char)R(4);
            b->own_shields[i] = (unsigned char)R(4);
            b->enemy_shield_reset[i] = (unsigned char)R(3);
            b->own_shield_reset[i] = (unsigned char)R(3);
        }
    }
    if (R(4) == 0) for (i = 0; i < 5; i++) for (j = 0; j < 5; j++) {
        b->edge[i][j][0] = (R(9) - 4) * 100;
        b->edge[i][j][1] = (R(9) - 4) * 100;
        b->hit[i][j][0] = (R(9) - 4) * 100;
        b->hit[i][j][1] = (R(9) - 4) * 100;
    }
}

static HmOptions option(void)
{
    HmOptions o;
    o.hand = R(8) != 0;
    o.fusion = R(8) != 0;
    o.guardian = R(6) != 0;
    o.attacks = R(8) != 0;
    o.defense = R(6) != 0;
    o.spells = R(6) != 0;
    o.effective = R(6) != 0;
    o.materials = 2 + R(4);
    o.budget = R(3) ? 6000 : 128 + R(2000);
    o.blind_risk = R(101);
    o.material_cost = R(3) ? 150 : R(1001);
    o.trades = R(2);
    o.persistent_shield_attacks = R(2);
    o.blind_defense = R(4) != 0;
    o.effects = R(4) != 0;
    return o;
}

static void N(lua_State *L, const char *k, int v)
{
    lua_pushinteger(L, v);
    lua_setfield(L, -2, k);
}

static void card(lua_State *L, HmCard c)
{
    lua_newtable(L);
#define C(f) N(L, #f, c.f);
    C(id) C(effect) C(type) C(attack) C(defense) C(star) C(star2) C(flags) C(worth) C(zone)
}

static void cards(lua_State *L, const char *k, const HmCard *c, int n)
{
    int i;
    lua_newtable(L);
    for (i = 0; i < n; i++) {
        card(L, c[i]);
        lua_rawseti(L, -2, i);
    }
    lua_setfield(L, -2, k);
}

static void bytes(lua_State *L, const char *k, const unsigned char *c, int n)
{
    int i;
    lua_newtable(L);
    for (i = 0; i < n; i++) {
        lua_pushinteger(L, c[i]);
        lua_rawseti(L, -2, i);
    }
    lua_setfield(L, -2, k);
}

static void effect(lua_State *L, const HmEffect *e)
{
    lua_newtable(L);
    N(L, "when", e->when);
    N(L, "action", e->action);
    N(L, "target", e->target);
    N(L, "attack", e->attack);
    N(L, "defense", e->defense);
    N(L, "amount", e->amount);
    N(L, "card", e->card);
    N(L, "each", e->each);
    N(L, "conds", e->conds);
}

static void fxs(lua_State *L, const char *k, HmEffect e[5][HM_FX_MAX])
{
    int i, j;
    lua_newtable(L);
    for (i = 0; i < 5; i++) {
        lua_newtable(L);
        for (j = 0; j < HM_FX_MAX; j++) {
            effect(L, &e[i][j]);
            lua_rawseti(L, -2, j);
        }
        lua_rawseti(L, -2, i);
    }
    lua_setfield(L, -2, k);
}

static void edges(lua_State *L, const char *k, int e[5][5][2])
{
    int i, j, d;
    lua_newtable(L);
    for (i = 0; i < 5; i++) {
        lua_newtable(L);
        for (j = 0; j < 5; j++) {
            lua_newtable(L);
            for (d = 0; d < 2; d++) {
                lua_pushinteger(L, e[i][j][d]);
                lua_rawseti(L, -2, d);
            }
            lua_rawseti(L, -2, j);
        }
        lua_rawseti(L, -2, i);
    }
    lua_setfield(L, -2, k);
}

static void push_board(lua_State *L, HmBoard *b)
{
    lua_newtable(L);
    cards(L, "own", b->own, 5);
    cards(L, "enemy", b->enemy, 5);
    cards(L, "back", b->back, 5);
    cards(L, "enemy_back", b->enemy_back, 5);
    cards(L, "hand", b->hand, HM_HAND);
#define B(f) N(L, #f, b->f);
    B(hand_count) B(lp) B(max_lp) B(enemy_lp) B(pinned) B(enemy_pinned) B(terrain) B(spellbinding) B(shadow_spell) fxs(L, "own_fx", b->own_fx);
    fxs(L, "enemy_fx", b->enemy_fx);
#define U(f) bytes(L, #f, b->f, 5);
    U(own_fx_count) U(enemy_fx_count) U(enemy_immune) U(enemy_shields) U(enemy_shield_reset) U(own_pierce) U(own_immune) U(own_shields) U(own_shield_reset) U(enemy_pierce) edges(L, "edge", b->edge);
    edges(L, "hit", b->hit);
}

static void push_option(lua_State *L, const HmOptions *o)
{
    lua_newtable(L);
#define O(f) N(L, #f, o->f);
    O(hand) O(fusion) O(guardian) O(attacks) O(defense) O(spells) O(effective) O(materials) O(budget) O(blind_risk) O(material_cost) O(trades) O(persistent_shield_attacks) O(blind_defense) O(effects)
}

static int I(lua_State *L, int i)
{
    return (int)luaL_checkinteger(L, i);
}

static int l_card(lua_State *L)
{
    card(L, make(I(L, 1)));
    return 1;
}

static int l_fusion(lua_State *L)
{
    lua_pushinteger(L, fusion(I(L, 1), I(L, 2)));
    return 1;
}

static int l_equip(lua_State *L)
{
    lua_pushinteger(L, equip(I(L, 1), I(L, 2)));
    return 1;
}

static int l_terrain(lua_State *L)
{
    lua_pushinteger(L, terrain(I(L, 1), I(L, 2)));
    return 1;
}

static int l_ritual(lua_State *L)
{
    lua_pushinteger(L, ritual(I(L, 1)));
    return 1;
}

static int l_effects(lua_State *L)
{
    HmEffect o[HM_FX_MAX];
    int i, n = effects(I(L, 1), o);
    for (i = 0; i < n && lua_istable(L, 2); i++) {
        effect(L, &o[i]);
        lua_rawseti(L, 2, i);
    }
    lua_pushinteger(L, n);
    return 1;
}

static void push_rules(lua_State *L, int fx)
{
    static const luaL_Reg f[] = {{"card", l_card}, {"fusion", l_fusion}, {"equip", l_equip}, {"terrain", l_terrain},
        {"ritual", l_ritual}, {NULL, NULL}};
    luaL_newlib(L, f);
    if (fx) {
        lua_pushcfunction(L, l_effects);
        lua_setfield(L, -2, "effects");
    }
}

static void push_decision(lua_State *L, const HmDecision *d)
{
    lua_newtable(L);
    bytes(L, "selection", d->selection, 12);
    N(L, "result", d->result);
    N(L, "score", d->score);
    N(L, "nodes", d->nodes);
}

static HmDecision get(lua_State *L)
{
    HmDecision d;
    int i;
    memset(&d, 0, sizeof d);
    lua_getfield(L, -1, "selection");
    for (i = 0; i < 12; i++) {
        lua_rawgeti(L, -1, i);
        d.selection[i] = (unsigned char)lua_tointeger(L, -1);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
#define G(f) lua_getfield(L, -1, #f); d.f = (int)lua_tointeger(L, -1); lua_pop(L, 1);
    G(result) G(score) G(nodes) return d;
}

static int same(const HmDecision *a, const HmDecision *b)
{
    return !memcmp(a->selection, b->selection, 12) && a->result == b->result && a->score == b->score &&
        a->nodes == b->nodes;
}

static void show(const char *w, const HmDecision *d)
{
    int i;
    printf("  %s:", w);
    for (i = 0; i < 12; i++) printf(" %d", d->selection[i]);
    printf(" | result %d score %d nodes %d\n", d->result, d->score, d->nodes);
}

/* The script's own surroundings, of which its planner needs none. */
static int nothing(lua_State *L)
{
    lua_pushinteger(L, 0);
    return 1;
}
static void surroundings(lua_State *L)
{
    static const luaL_Reg game[] = {{"hook", nothing}, {"call", nothing}, {"read", nothing}, {"write", nothing},
                                    {"address", nothing}, {"buffer", nothing}, {NULL, NULL}};
    static const luaL_Reg yfm[] = {{"log", nothing}, {"setting", nothing}, {"left", nothing}, {NULL, NULL}};
    luaL_newlib(L, yfm);
    luaL_newlib(L, game);
    lua_setfield(L, -2, "game");
    lua_setglobal(L, "yfm");
}

int main(int argc, char **argv)
{
    const int first = argc > 1 ? atoi(argv[1]) : 1, count = argc > 2 ? atoi(argv[2]) : 250;
    int n, wrong = 0;
    lua_State *L = luaL_newstate();
    luaL_requiref(L, "_G", luaopen_base, 1);
    luaL_requiref(L, "table", luaopen_table, 1);
    luaL_requiref(L, "math", luaopen_math, 1);
    luaL_requiref(L, "string", luaopen_string, 1);
    luaL_requiref(L, "coroutine", luaopen_coroutine, 1);
    lua_settop(L, 0);
    surroundings(L);
    if (luaL_dofile(L, "examples/mods/lua-ai-hard-mode/main.lua") || !lua_istable(L, -1)) {
        fprintf(stderr, "%s\n", lua_tostring(L, -1));
        return 1;
    }
    lua_pushnil(L); /* the fixtures' stars, not the game's */
    lua_setfield(L, -2, "StarMatchup");
    lua_setglobal(L, "P");
    for (n = first; n < first + count; n++) {
        HmBoard b;
        HmOptions o;
        HmRules r = {make, fusion, equip, terrain, ritual, NULL};
        HmDecision retail, want[2], got;
        int k, i, with_effects;
        seed = (unsigned long long)n * 1000003ull + 17;
        for (i = 0; i < 5; i++) R(2);
        board(&b);
        o = option();
        with_effects = R(2);
        if (with_effects) r.effects = effects;
        memset(&retail, 0, sizeof(retail));
        for (i = 0; i < 12; i++) retail.selection[i] = (unsigned char)R(12);
        retail.result = R(4);
        retail.score = R(100);
        want[0] = Hm_PlanHand(&b, &o, &r);
        want[1] = Hm_PlanField(&b, &o, &r, &retail);
        for (k = 0; k < 2; k++) {
            lua_getglobal(L, "P");
            lua_getfield(L, -1, k ? "PlanField" : "PlanHand");
            push_board(L, &b);
            push_option(L, &o);
            push_rules(L, with_effects);
            if (k) push_decision(L, &retail);
            if (lua_pcall(L, 3 + k, 1, 0)) {
                fprintf(stderr, "board %d, %s: %s\n", n, k ? "field" : "hand", lua_tostring(L, -1));
                return 1;
            }
            got = get(L);
            lua_settop(L, 0);
            if (same(&want[k], &got)) continue;
            wrong++;
            printf("board %d, %s:\n", n, k ? "field" : "hand");
            show("C  ", &want[k]);
            show("Lua", &got);
        }
    }
    lua_close(L);
    printf("ai hard mode: %d decisions, %d not the same in C and in Lua\n", 2 * count, wrong);
    return wrong != 0;
}
