/* AI Hard Mode's decisions, held one by one: random boards, options and rules from fixed seeds to the planner as it ships
 * (mods/ai-hard-mode/main.lua), against tests/pc/ai_hard_decisions.txt. That file was made by the mod's planner in C, which
 * the script replaced, and the script gave the same 500, with the same scores and nodes.
 *   ai_hard_lua_test                  from the root of the repository
 *   ai_hard_lua_test --write [BOARDS] writes the file anew: after a change that is meant to decide otherwise, whose diff shows
 *                                     how many decisions it moved */
#include "ai_hard_script.h"
#define DECISIONS "tests/pc/ai_hard_decisions.txt"
#define BOARDS 250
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

static void decide(int n, HmDecision got[2])
{
    HmBoard b;
    HmOptions o;
    HmRules r = {make, fusion, equip, terrain, ritual, NULL};
    HmDecision retail;
    int i;
    seed = (unsigned long long)n * 1000003ull + 17;
    for (i = 0; i < 5; i++) R(2);
    board(&b);
    o = option();
    if (R(2)) r.effects = effects;
    memset(&retail, 0, sizeof(retail));
    for (i = 0; i < 12; i++) retail.selection[i] = (unsigned char)R(12);
    retail.result = R(4);
    retail.score = R(100);
    got[0] = Hm_PlanHand(&b, &o, &r);
    got[1] = Hm_PlanField(&b, &o, &r, &retail);
}

/* A decision a line: the board, the twelve bytes of the selection, the result, the score and the nodes. */
static void line_of(char *line, size_t size, int n, int field, const HmDecision *d)
{
    int at = snprintf(line, size, "%d %s ", n, field ? "field" : "hand"), i;
    for (i = 0; i < 12; i++) at += snprintf(line + at, size - (size_t)at, "%02x", d->selection[i]);
    snprintf(line + at, size - (size_t)at, " %d %d %d\n", d->result, d->score, d->nodes);
}

int main(int argc, char **argv)
{
    const int writing = argc > 1 && !strcmp(argv[1], "--write");
    int boards = writing && argc > 2 ? atoi(argv[2]) : BOARDS, n, k, wrong = 0;
    char line[128], want[128];
    FILE *file = fopen(DECISIONS, writing ? "wb" : "rb");
    if (!file) {
        fprintf(stderr, "%s: cannot be opened\n", DECISIONS);
        return 1;
    }
    hm_start(NULL, NULL);
    for (n = 1; n <= boards; n++) {
        HmDecision got[2];
        decide(n, got);
        for (k = 0; k < 2; k++) {
            line_of(line, sizeof(line), n, k, &got[k]);
            if (writing) {
                fputs(line, file);
                continue;
            }
            if (!fgets(want, sizeof(want), file)) want[0] = 0;
            if (!strcmp(line, want)) continue;
            if (wrong++ < 10) printf("  was %s  is  %s", want[0] ? want : "nothing\n", line);
        }
    }
    if (!writing && fgetc(file) != EOF) wrong++, puts("the file has more boards");
    fclose(file);
    printf("ai hard mode: %d decisions, %d not as they were\n", 2 * (n - 1), wrong);
    return wrong != 0;
}
