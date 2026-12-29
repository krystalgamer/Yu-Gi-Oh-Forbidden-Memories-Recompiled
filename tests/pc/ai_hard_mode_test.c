#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ai_hard_script.h"

static int probes;
static HmCard card(int id)
{
    HmCard c = {id, id, 0, 1000, 800, 1, 2, 0, 0, 0};
    if (id == 100) c.attack = c.defense = 3000;
    if (id == 101) c.attack = c.defense = 3500;
    return c;
}
static int fusion(int a, int b)
{
    probes++;
    if ((a == 10 && b == 11) || (a == 11 && b == 10)) return 100;
    if ((a == 100 && b == 12) || (a == 12 && b == 100)) return 101;
    return 0;
}
static int equip(int a, int b) { return a == 657 && b > 0; }
static int terrain(int type, int field) { return type == 0 && field == 3 ? 500 : 0; }
static int ritual(int id) { return id == 700; }
/* A mod's table: star 11 beats Saturn (3) by 1000 and nothing else counts. */
static int custom_matchup(int a, int d) { return a == 11 && d == 3 ? 1000 : a == 3 && d == 11 ? -1000 : 0; }
static int effects_of(int id, HmEffect *out);
static const HmRules rules = {card, fusion, equip, terrain, ritual, effects_of};
static HmOptions opts(void)
{
    HmOptions o = {1,1,1,1,1,1,1,4,6000,50,150,1,1,1,1};
    return o;
}
static HmBoard empty(void)
{
    HmBoard b = {0};
    int i;
    b.lp = b.max_lp = b.enemy_lp = 8000;
    b.spellbinding = 500; b.shadow_spell = 1000;
    for (i = 0; i < 5; i++) {
        b.enemy_shield_reset[i] = HM_RESET_TURN;
        b.own_shield_reset[i] = HM_RESET_TURN;
    }
    return b;
}
static HmCard monster(int id, int atk, int def)
{
    HmCard c = card(id); c.attack = atk; c.defense = def; return c;
}
static HmCard magic(int id, int type)
{
    HmCard c = {id,id,type,0,0,0,0,0,0,0}; return c;
}
/* No monster effect in this table: every board plans as it did before them. */
static HmEffect given[40][HM_FX_MAX];
static int given_count[40];
static int effects_of(int id, HmEffect *out)
{
    int i, n = id >= 1 && id <= 40 ? given_count[id - 1] : 0;
    for (i = 0; i < n; i++) out[i] = given[id - 1][i];
    return n;
}
static void forget(void) { memset(given, 0, sizeof(given)); memset(given_count, 0, sizeof(given_count)); }
static void give(int id, int when, int action, int target, int amount)
{
    HmEffect *e = &given[id - 1][given_count[id - 1]++];
    memset(e, 0, sizeof(*e));
    e->when = (unsigned char)when; e->action = (unsigned char)action;
    e->target = (unsigned char)target; e->amount = (short)amount;
}
/* The board carries its monsters' effects (the adapter's board() does it). */
static void effects_on(HmBoard *b)
{
    int i;
    for (i = 0; i < 5; i++) {
        if (b->own[i].id > 0) b->own_fx_count[i] = (unsigned char)effects_of(b->own[i].id, b->own_fx[i]);
        if (b->enemy[i].id > 0) b->enemy_fx_count[i] = (unsigned char)effects_of(b->enemy[i].id, b->enemy_fx[i]);
    }
}
/* The players' examples, by name. */
static void does_not_attack_into_lethal_combat_damage(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    forget();
    /* 900 LP, the only target hits for 1000 before the damage: no attack. */
    b.lp = 900; b.own[0] = monster(1, 2000, 1000); b.enemy[0] = monster(20, 1500, 1000);
    give(20, HM_WHEN_COMBAT, HM_DO_DAMAGE, HM_TARGET_OPPONENT, 1000);
    effects_on(&b);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[10] != 56);
    forget();
}
static void kill_the_drain_not_the_big_one(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    forget();
    /* 500 LP, one attacker beats both: the weak one burns 500 a draw (in
       defense, so killing it deals no damage), the strong one hits back. */
    b.lp = 500; b.own[0] = monster(1, 3500, 2500);
    b.enemy[0] = monster(20, 500, 500); b.enemy[0].flags = HM_DEFENSE;
    b.enemy[1] = monster(21, 3000, 1000);
    give(20, HM_WHEN_DRAW, HM_DO_DAMAGE, HM_TARGET_OPPONENT, 500);
    effects_on(&b);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[10] == 56);
    forget();
}
static void heal_100_vs_5000(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    forget();
    /* Two hand monsters of equal stats, one heals 100 on summon, one 5000;
       2000 LP facing 3000: the 5000 one. */
    b.lp = 2000; b.enemy[0] = monster(20, 3000, 1000);
    b.hand[0] = monster(1, 1000, 1000); b.hand[1] = monster(2, 1000, 1000); b.hand_count = 2;
    give(1, HM_WHEN_SUMMON, HM_DO_HEAL, HM_TARGET_SELF, 100);
    give(2, HM_WHEN_SUMMON, HM_DO_HEAL, HM_TARGET_SELF, 5000);
    effects_on(&b);
    d = Hm_PlanHand(&b, &o, &rules); assert(d.selection[0] == 12);
    /* A 100 heal against a monster 300 ATK stronger: the stronger one. */
    b = empty(); forget(); b.lp = 2000; b.enemy[0] = monster(20, 1300, 1000);
    b.hand[0] = monster(1, 1000, 1000); b.hand[1] = monster(2, 1300, 1000); b.hand_count = 2;
    give(1, HM_WHEN_SUMMON, HM_DO_HEAL, HM_TARGET_SELF, 100);
    effects_on(&b);
    d = Hm_PlanHand(&b, &o, &rules); assert(d.selection[0] == 12);
    forget();
}
/* (1) A destroyed burn of 1000 is not a win at 2000 LP: the effect's worth
   (4 a point, plus HM_WIN when lethal) is not life points. */
static void lost_attack_needs_real_lethal(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    forget();
    b.own[0] = monster(1, 500, 500); b.enemy[0] = monster(20, 1800, 1000);
    b.enemy_lp = 2000;
    give(1, HM_WHEN_DESTROYED, HM_DO_DAMAGE, HM_TARGET_OPPONENT, 1000);
    effects_on(&b);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[10] != 56);
    forget();
}
/* (2) The enemy's heal is priced by the enemy's life, not the AI's: the AI's
   own life points do not change what the player's heal is worth. */
static void enemy_heal_uses_enemy_life(void)
{
    HmBoard b = empty(); HmOptions o = opts();
    int rich, poor;
    forget();
    b.lp = 7900; b.enemy_lp = 2000; b.enemy[0] = monster(20, 1000, 1000);
    b.own[0] = monster(1, 1000, 1000); b.own[1] = monster(2, 1000, 1000);
    give(20, HM_WHEN_DRAW, HM_DO_HEAL, HM_TARGET_SELF, 5000);
    effects_on(&b);
    rich = Hm_PlanField(&b, &o, &rules, 0).score;
    b.lp = 2000;
    poor = Hm_PlanField(&b, &o, &rules, 0).score;
    assert(rich == poor);
    forget();
}
/* (5) A "for_each" boost counts an unknown number: worth half the same
   boost without it. */
static void boost_follows_target(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    int whole, each;
    forget();
    b.own[0] = monster(3, 1700, 2100);
    b.enemy[0] = monster(20, 2000, 1000);
    give(3, HM_WHEN_DRAW, HM_DO_BOOST, HM_TARGET_OWN, 0); given[2][0].attack = 500;
    effects_on(&b);
    whole = Hm_PlanField(&b, &o, &rules, 0).score;
    b.own_fx[0][0].each = 1;
    each = Hm_PlanField(&b, &o, &rules, 0).score;
    assert(whole >= 0 && each == whole / 2);
    /* No attack to make, no spell in the back row, and a draw effect worth
       something: the decision still ends the field (result 3), never a code
       the game does not know (it would wait forever). */
    b = empty();
    b.own[0] = monster(3, 1000, 1000); b.own[0].flags = HM_USED;
    give(3, HM_WHEN_DRAW, HM_DO_DAMAGE, HM_TARGET_OPPONENT, 500);
    effects_on(&b);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.result >= 0 && d.result <= 3);
    forget();
}
/* (2) A player monster whose draw effect is a retail magic that runs the
   attack search (Stop Defense) on a killable drain monster: fx_worth(MAGIC)
   -> spell() -> attacks() -> fx_worth(DRAW) -> spell() ... must end. */
static void magic_recursion_ends(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    forget();
    b.own[0] = monster(1, 2500, 2000);
    b.enemy[0] = monster(20, 500, 500); b.enemy[0].flags = HM_DEFENSE;
    b.enemy[1] = monster(21, 1000, 1000);
    give(20, HM_WHEN_DRAW, HM_DO_MAGIC, HM_TARGET_OPPONENT, 0);
    given[19][0].card = 320; /* Stop Defense */
    effects_on(&b);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.result >= 0 && d.result <= 3);
    forget();
}
/* (3) A boost reaches the monsters its target names, from its OWNER:
   "opponent" on the AI's monster boosts the player's row, "opponent" on the
   player's monster boosts the AI's. A boost big enough to decide the fight
   shows which row was hit. */
static void boost_target_selects_slots(void)
{
    HmBoard b = empty(); HmOptions o = opts();
    int none, aimed_at_theirs, aimed_at_mine;
    forget();
    /* The AI's 2500 beats the player's 2000: an attack worth making. */
    b.own[0] = monster(1, 2500, 1000); b.own[1] = monster(2, 1000, 1000);
    b.enemy[0] = monster(20, 2000, 1000);
    none = Hm_PlanField(&b, &o, &rules, 0).score;
    assert(none > 0);
    /* The AI's monster boosts its opponent, the player's 2000: 5000, and the
       attack is gone. */
    give(1, HM_WHEN_DRAW, HM_DO_BOOST, HM_TARGET_OPPONENT, 0); given[0][0].attack = 3000;
    effects_on(&b);
    aimed_at_theirs = Hm_PlanField(&b, &o, &rules, 0).score;
    assert(aimed_at_theirs < none);
    forget();
    /* The AI's 1000 against the player's 2000: no attack as it stands. */
    b = empty();
    b.own[0] = monster(1, 1000, 1000);
    b.enemy[0] = monster(20, 2000, 1000); b.enemy[1] = monster(21, 1000, 1000);
    none = Hm_PlanField(&b, &o, &rules, 0).score;
    assert(none == 0);
    /* The player's monster boosts its opponent, the AI's 1000: now it wins. */
    give(21, HM_WHEN_DRAW, HM_DO_BOOST, HM_TARGET_OPPONENT, 0); given[20][0].attack = 3000;
    effects_on(&b);
    aimed_at_mine = Hm_PlanField(&b, &o, &rules, 0).score;
    assert(aimed_at_mine > none);
    forget();
}
/* (6) A boost whose attack search reads a draw boost that reads the boost
   again ends: the plan finishes (the depth guard). */
static void boost_recursion_ends(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    forget();
    b.own[0] = monster(3, 1700, 2100); b.own[0].flags = HM_DEFENSE;
    b.enemy[0] = monster(20, 2000, 1000);
    give(3, HM_WHEN_DRAW, HM_DO_BOOST, HM_TARGET_OWN, 0); given[2][0].attack = 500;
    give(3, HM_WHEN_SUMMON, HM_DO_BOOST, HM_TARGET_OWN, 0); given[2][1].attack = 500;
    effects_on(&b);
    o.budget = 6000;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.result || d.score);
    forget();
}
/* (4) A "combat" damage with a "for_each" is made once per counted monster,
   whose are the owner's: 300 x 3 of the player's own face-up row against the
   AI's 600 LP is lethal, so no attack; a face-down monster is not counted. */
static void combat_damage_counts_each(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    forget();
    b.lp = 600; b.own[0] = monster(1, 2000, 1000);
    b.enemy[0] = monster(20, 1500, 1000);
    b.enemy[1] = monster(21, 1500, 1000); b.enemy[2] = monster(22, 1500, 1000);
    /* The player's monster counts the player's row for_each: three there. */
    give(20, HM_WHEN_COMBAT, HM_DO_DAMAGE, HM_TARGET_OPPONENT, 300);
    given[19][0].each = HM_EACH_OWN;
    effects_on(&b);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[10] != 56);
    /* Two of them set face down leave one counted: 300 is not lethal, so
       the 1500 becomes a target again. */
    b.enemy[1].flags = b.enemy[2].flags = HM_DOWN | HM_DEFENSE;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[10] == 56);
    forget();
}
/* (5) A "battle" destroy takes only the monster it battles, not the row. */
static void battle_destroy_takes_one(void)
{
    HmBoard b = empty(); HmOptions o = opts();
    int row, one;
    forget();
    b.own[0] = monster(3, 1000, 1000); b.enemy[0] = monster(20, 1500, 1000);
    b.enemy[1] = monster(21, 1500, 1000); b.enemy[2] = monster(22, 1500, 1000);
    b.hand[0] = monster(1, 1000, 1000); b.hand_count = 1;
    give(1, HM_WHEN_SUMMON, HM_DO_DESTROY, HM_TARGET_OPPONENT, 0);
    effects_on(&b);
    row = Hm_PlanHand(&b, &o, &rules).score;
    forget(); b.own_fx_count[0] = 0;
    give(1, HM_WHEN_SUMMON, HM_DO_DESTROY, HM_TARGET_BATTLE, 0);
    effects_on(&b);
    one = Hm_PlanHand(&b, &o, &rules).score;
    assert(one < row);
    forget();
}
/* (7) A heal that makes the AI survive a lethal next turn is worth the
   duel-saving bonus, though guarded() already counts that turn as a win. */
static void heal_saves_the_duel(void)
{
    HmBoard b = empty(); HmOptions o = opts();
    int small, saving;
    forget();
    /* 500 LP, a 1500 monster facing a 3000 one: the next turn ends it, and a
       100 heal cannot stop that while a 5000 one can. */
    b.lp = 500; b.own[0] = monster(1, 1500, 1500); b.enemy[0] = monster(20, 3000, 3000);
    give(1, HM_WHEN_DRAW, HM_DO_HEAL, HM_TARGET_SELF, 100);
    effects_on(&b);
    small = Hm_PlanField(&b, &o, &rules, 0).score;
    forget(); b.own_fx_count[0] = 0;
    give(1, HM_WHEN_DRAW, HM_DO_HEAL, HM_TARGET_SELF, 5000);
    effects_on(&b);
    saving = Hm_PlanField(&b, &o, &rules, 0).score;
    /* More than the 4900 more heal at 3 each: the saving bonus on top. */
    assert(saving - small > 4900 * 3 + HM_WIN / 2 - 2000);
    forget();
}
static void flip_is_the_only_chance(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    forget();
    /* 1000 LP, two player monsters: a summon that destroys one monster, or
       a set flip that deals 1000 (lethal). The flip is the better chance,
       and the card chosen is what this checks (byte 8 is set for every hand
       play, so it does not tell the two apart). */
    b.lp = 8000; b.enemy_lp = 1000;
    b.enemy[0] = monster(20, 1000, 1000); b.enemy[1] = monster(21, 1000, 1000);
    b.hand[0] = monster(1, 800, 800); b.hand[1] = monster(2, 800, 800); b.hand_count = 2;
    give(1, HM_WHEN_SUMMON, HM_DO_DESTROY, HM_TARGET_OPPONENT, 0);
    give(2, HM_WHEN_FLIP, HM_DO_DAMAGE, HM_TARGET_OPPONENT, 1000);
    effects_on(&b);
    d = Hm_PlanHand(&b, &o, &rules);
    assert(d.selection[0] == 12);
    forget();
}
static void play_the_booster(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    forget();
    /* One player monster of ATK 2000; two AI monsters in defense, 1700/2100.
       In hand a plain 1500 monster, and a 1000 one that gives its side +500
       on each draw: the booster. */
    b.enemy[0] = monster(20, 2000, 1000);
    b.own[0] = monster(3, 1700, 2100); b.own[0].flags = HM_DEFENSE;
    b.own[1] = monster(4, 1700, 2100); b.own[1].flags = HM_DEFENSE;
    b.hand[0] = monster(1, 1500, 1000); b.hand[1] = monster(2, 1000, 1000); b.hand_count = 2;
    give(2, HM_WHEN_DRAW, HM_DO_BOOST, HM_TARGET_OWN, 0);
    given[1][0].attack = 500;
    effects_on(&b);
    d = Hm_PlanHand(&b, &o, &rules);
    assert(d.selection[0] == 12);
    forget();
}
static void die_on_purpose(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    forget();
    /* An own 500 ATK monster whose destruction deals 1000, the player at
       1000 LP with a 1800 monster in attack: it attacks with it on purpose
       (the 500 one loses, but its effect wins the duel). */
    b.own[0] = monster(1, 500, 500); b.enemy[0] = monster(20, 1800, 1000);
    b.enemy_lp = 1000;
    give(1, HM_WHEN_DESTROYED, HM_DO_DAMAGE, HM_TARGET_OPPONENT, 1000);
    effects_on(&b);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 1 && d.selection[10] == 56);
    forget();
}
static void tactical_cases(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d; int i;
    b.own[0] = monster(2, 800, 2000); b.enemy_lp = 500;
    d = Hm_PlanField(&b,&o,&rules,0);
    assert(d.selection[9] == 1 && d.selection[10] == 58 && d.score >= HM_WIN);
    b.pinned = 1;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 0);
    b.pinned = 0; b.enemy_lp = 8000; b.enemy[0] = monster(20,1800,1000);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[11] == 1);
    b.own[0].flags |= HM_USED;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.result == 3);
    /* Equally safe stances (an empty or pinned opponent): a wall takes
       defense, an attacker keeps attack. */
    b = empty(); b.own[0] = monster(2, 0, 3000);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[11] == 1);
    b.own[0] = monster(2, 1800, 1000); b.pinned = 1;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[11] == 0);
    b.pinned = 0;
    b.own[0] = monster(2, 500, 3500); b.enemy[0] = monster(20,2600,1000); b.enemy_pinned = 1;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[11] == 1);

    b = empty(); b.enemy[0] = monster(20,2100,1000); b.enemy[0].star = 3;
    assert(Hm_ChooseStar(&b,&o,monster(10,1800,1000),0) == 1);
    assert(Hm_StarBonus(2,3) == 500 && Hm_StarBonus(3,2) == -500);
    assert(Hm_StarBonus(6,1) == 500 && Hm_StarBonus(10,7) == 500);
    assert(Hm_StarBonus(6,7) == 0 && Hm_StarBonus(0,1) == 0);
    /* In the game the planner scores stars by the game's matchup, which a
       mod's "guardian_stars" changes (stars 11-15 included). */
    Hm_StarMatchup = custom_matchup;
    assert(Hm_StarBonus(11,3) == 1000 && Hm_StarBonus(3,11) == -1000 && Hm_StarBonus(2,3) == 0);
    assert(Hm_StarBonus(0,11) == 0 && Hm_StarBonus(11,16) == 0);
    b = empty(); b.enemy[0] = monster(20,2100,1000); b.enemy[0].star = 3;
    {
        HmCard c = monster(10,1800,1000);
        c.star = 2; c.star2 = 11;
        assert(Hm_ChooseStar(&b,&o,c,0) == 1);
    }
    Hm_StarMatchup = 0;

    b = empty(); b.own[0] = monster(1,3000,2500); b.own[1] = monster(3,1600,1000);
    b.enemy[0] = monster(4,1500,1000); b.enemy_lp = 3000;
    d = Hm_PlanField(&b,&o,&rules,0);
    assert(d.selection[9] == 2 && d.selection[10] == 56 && d.score >= HM_WIN);
    b.own[0] = (HmCard){0}; b.own[1].attack = 1500; b.enemy[0].defense = 3000;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 2 && d.selection[10] == 56);
    o.trades = 0;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 0);

    /* A 0 ATK wall does not lead an attack it adds nothing to. */
    b = empty(); o = opts(); b.own[0] = monster(2,0,3000); b.own[1] = monster(3,3000,2500);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 2 && d.selection[10] == 58);
    /* A 500/3500 wall takes defense rather than hit for 500; a mid monster
       still attacks an empty field, and a wall still makes a lethal hit. */
    b.own[1] = (HmCard){0}; b.own[0] = monster(2,500,3500);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] == 0 && d.selection[11] == 1);
    b.own[0] = monster(3,1500,1800);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] == 58);
    b.own[0] = monster(2,400,2200); b.enemy_lp = 300;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 58 && d.score > HM_WIN / 2);
    /* An equal trade with the last monster, which would hold in defense,
       opens the field to whatever the opponent plays next. */
    b = empty(); b.own[0] = monster(3,1500,2000); b.enemy[0] = monster(4,1500,2100);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] == 0 && d.selection[11] == 1);
    b.own[1] = monster(6,1000,2500); b.own[1].flags = HM_USED;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] == 56);

    /* Millennium Shield beats a DEF 100 defender only by its star (0 + 500):
       it does not take it out so the others can attack directly, and stay
       the opponent's free hit, unless that wins the duel or Swords holds the
       opponent through its next turn. A 0/3000 off the original script's
       list is a wall by its stats alike. */
    for (i = 0; i < 2; i++) {
        b = empty(); o = opts();
        b.own[0] = monster(i ? 5 : 362,0,3000); b.own[0].star = 9;
        b.own[1] = monster(3,2700,0); b.own[2] = monster(4,2300,1900);
        b.enemy[0] = monster(20,900,100); b.enemy[0].star = 10; b.enemy[0].flags = HM_DEFENSE;
        b.enemy[1] = monster(21,2600,2500); b.enemy[1].star = 8; b.enemy[1].flags = HM_DEFENSE;
        d = Hm_PlanField(&b,&o,&rules,0); assert(d.result == 2 && d.selection[9] != 1);
        b.own[1].flags = b.own[2].flags = HM_USED;
        d = Hm_PlanField(&b,&o,&rules,0);
        assert(d.selection[9] == 1 && !d.selection[10] && d.selection[11] == 1);
        b.own[1].flags = b.own[2].flags = 0; b.enemy_pinned = 1;
        d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] == 56);
        b.enemy_pinned = 0; b.enemy_lp = 2300;
        d = Hm_PlanField(&b,&o,&rules,0);
        assert(d.selection[9] == 1 && d.selection[10] == 56 && d.score >= HM_WIN);
    }
    /* No free direct damage either: an 1800/3600 that nothing seen or
       unseen beats stays a wall, unless the hit wins the duel. */
    b = empty(); b.own[0] = monster(5,1800,3600);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && !d.selection[10] && d.selection[11] == 1);
    b.enemy_lp = 1800;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 58 && d.score >= HM_WIN);
    /* Nor is a wall's star chosen for a fight it will not make: this 800/1700
       takes Mercury, which holds against the Neptune 1500, not Mars, which
       would only beat the Jupiter defender. */
    b = empty();
    b.enemy[0] = monster(20,1500,500); b.enemy[0].star = 6;
    b.enemy[1] = monster(21,1700,1100); b.enemy[1].star = 2; b.enemy[1].flags = HM_DEFENSE;
    {
        HmCard c = monster(30,800,1700);
        c.star = 1; c.star2 = 7;
        assert(Hm_ChooseStar(&b,&o,c,0) == 1);
        c.star = 7; b.own[0] = c; b.own[0].zone = 1;
        d = Hm_PlanField(&b,&o,&rules,0);
        assert(d.selection[9] == 1 && !d.selection[10] && d.selection[11] == 1);
    }

    /* A star is chosen for the plan it leads to: this 1800/2200 is not
       worth sending at the 0/300 (the 2600 hits back), so it defends, and
       its first star holds against the 2600 where the second, which only
       helps that attack, does not. */
    b = empty();
    b.enemy[0] = monster(20,2600,1000); b.enemy[0].star = 2;
    b.enemy[1] = monster(21,0,300); b.enemy[1].star = 5; b.enemy[1].flags = HM_DEFENSE;
    {
        HmCard c = monster(10,1800,2200);
        c.star = 1; c.star2 = 4;
        assert(Hm_ChooseStar(&b,&o,c,0) == 0);
        b.own[0] = c; b.own[0].zone = 1;
        d = Hm_PlanField(&b,&o,&rules,0);
        assert(d.selection[9] == 1 && !d.selection[10] && d.selection[11] == 1);
    }

    b = empty(); o = opts(); b.own[0] = monster(1,3000,2500);
    b.enemy[0] = (HmCard){-1,0,0,0,0,0,0,HM_DOWN,0,0}; o.blind_risk = 0;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 0);
    o.blind_risk = 100;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 56 && d.score < HM_WIN);
    b.enemy[0].flags |= HM_DEFENSE; o.blind_risk = 0;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 0);

    /* Face-down monsters, by their position alone. In attack position an
       1800 attacker stays below the 2000 the default risk asks for; in
       defense a failed attack costs only the difference, so it goes, unless
       the option is off; a 1000 attacker would mostly bounce, and does not. */
    b = empty(); o = opts(); b.own[0] = monster(3,1800,1000); b.own[0].zone = 1;
    b.enemy[0] = (HmCard){-1,0,0,0,0,0,0,HM_DOWN,0,0};
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] == 0);
    b.enemy[0].flags |= HM_DEFENSE;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] == 56);
    o.blind_defense = 0;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 0);
    o = opts(); b.own[0] = monster(3,1000,1000);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 0);
    /* A cautious risk setting still raises the bar: 1800 at 10. */
    o.blind_risk = 10; b.own[0] = monster(3,1700,1000);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 0);
    b.own[0].attack = 1800;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 56);
    o = opts();
    /* The defender's price, term by term (default risk): a 1500 goes, a
       1300 does not (the 500 LP a failed attack may cost decides); at risk
       30 the 1500 does not either (the removal weighs less); and an 1800
       that a visible 2600 would punish left in attack stays back. */
    b.own[0] = monster(3,1500,1000);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 56);
    b.own[0].attack = 1300;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 0);
    o.blind_risk = 30; b.own[0].attack = 1500;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 0);
    o = opts(); b.own[0] = monster(3,1800,2700); b.enemy[1] = monster(20,2600,500);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] != 56);
    /* Whatever a hidden defender hides, the price is the same. */
    {
        HmBoard leaked;
        HmDecision seen;
        b = empty(); b.own[0] = monster(3,1500,1000); b.own[0].zone = 1;
        b.enemy[0] = (HmCard){-1,0,0,0,0,0,0,HM_DOWN | HM_DEFENSE,0,0};
        d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 56);
        for (i = 0; i < 2; i++) {
            leaked = b; leaked.enemy[0].attack = 3000; leaked.enemy[0].defense = i ? 4000 : 100;
            leaked.enemy[0].star = 3; leaked.enemy[0].type = 4;
            seen = Hm_PlanField(&leaked,&o,&rules,0);
            assert(seen.result == d.result && !memcmp(seen.selection, d.selection, 12));
        }
    }
    /* A 2000 attacker no longer hits a face-down attacker blind when a
       visible 2600 would punish it left in attack position. */
    b = empty(); b.own[0] = monster(3,2000,2500); b.own[0].zone = 1;
    b.enemy[0] = (HmCard){-1,0,0,0,0,0,0,HM_DOWN,0,0};
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] == 56);
    b.enemy[1] = monster(20,2600,500);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] != 56);
}

static void spell_cases(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d; int i;
    b.enemy_lp = 900; b.back[0] = magic(347,20);
    d = Hm_PlanField(&b,&o,&rules,0);
    assert(d.selection[9] == 6 && d.selection[10] == 6 && d.score >= HM_WIN);
    b.enemy_back[0] = magic(687,21);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.result == 3);
    b.enemy_back[0] = (HmCard){-1,0,21,0,0,0,0,HM_DOWN,0,0};
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 6);

    b = empty(); b.back[0] = magic(342,20);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.result == 3);
    b.lp = 1000;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 6);
    b = empty(); b.back[0] = magic(672,20);
    b.enemy_back[0] = (HmCard){-1,0,21,0,0,0,0,HM_DOWN,0,0};
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 6);

    b = empty(); b.back[0] = magic(336,20); b.own[0] = monster(1,3000,2500);
    b.enemy[0] = monster(4,500,500); b.pinned = 1;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] <= 5);
    b.own[0] = (HmCard){0};
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 6);

    b = empty(); b.back[0] = magic(332,20); b.own[0] = monster(10,1000,1000); b.pinned = 1;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 6);
    b.terrain = 3;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] != 6);

    b = empty(); b.own[0] = monster(10,1000,1000); b.own[1] = monster(11,2000,1000);
    b.enemy[0] = monster(12,2500,2000); b.back[0] = magic(657,23);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 6 && d.selection[10] == 2);
    /* An equip goes before the attack it improves, even a direct one. */
    b = empty(); b.own[0] = monster(1,3000,2500); b.back[0] = magic(657,23);
    d = Hm_PlanField(&b,&o,&rules,0);
    assert(d.selection[9] == 6 && d.selection[10] == 1);
    /* Stop Defense goes before the attacks it opens up. */
    b = empty(); b.own[0] = monster(10,2000,1000); b.own[1] = monster(11,2000,1000);
    b.enemy[0] = monster(12,1500,2500); b.enemy[0].flags = HM_DEFENSE; b.enemy[1] = monster(13,1000,500);
    b.back[0] = magic(320,20);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 6);
    /* Shadow Spell only when it changes a fight or a threat. */
    b = empty(); b.own[0] = monster(1,3000,2500); b.own[0].flags = HM_USED;
    b.enemy[0] = monster(12,1000,800); b.enemy[0].flags = HM_DEFENSE; b.back[0] = magic(669,20);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] != 6);
    b.own[0] = monster(10,1800,1000); b.enemy[0] = monster(12,2200,2000);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 6);
    /* Swords only against a threat. */
    b = empty(); b.own[0] = monster(1,3000,2500); b.own[0].flags = HM_USED;
    b.enemy[0] = monster(12,1000,800); b.back[0] = magic(348,20);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] != 6);
    b.own[0] = monster(10,1000,800); b.own[0].flags = HM_USED; b.enemy[0] = monster(12,2500,2000);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 6);
    /* The reported board: weak defenders an unused attacker beats anyway. */
    b = empty(); b.own[0] = monster(1,3000,2500); b.back[0] = magic(669,20);
    for (i = 0; i < 3; i++) { b.enemy[i] = monster(12 + i,1000,800); b.enemy[i].flags = HM_DEFENSE; }
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1);
    /* Spellbinding Circle's one level turns this fight. */
    b = empty(); b.own[0] = monster(10,1800,1000); b.enemy[0] = monster(12,2200,2000);
    b.back[0] = magic(349,20);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 6);
    /* No equip first on a turn the attack already wins. */
    b = empty(); b.own[0] = monster(1,2000,1500); b.enemy_lp = 1500; b.back[0] = magic(657,23);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.score >= HM_WIN);
    /* From the hand, Swords over a weak monster when the opponent's next
       turn would end the duel. */
    b = empty(); b.lp = 1500; b.own[0] = monster(10,1000,800);
    for (i = 0; i < 3; i++) b.enemy[i] = monster(12 + i,2000,1000);
    b.hand[0] = magic(348,20); b.hand[1] = monster(11,1200,1000); b.hand_count = 2;
    d = Hm_PlanHand(&b,&o,&rules); assert(d.selection[0] == 11 && !d.selection[8]);
    b = empty(); b.back[0] = magic(999,20);
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.result == 3);
}

static void hand_cases(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    b.hand_count = 2; b.hand[0] = card(10); b.hand[1] = card(11);
    d = Hm_PlanHand(&b,&o,&rules);
    assert(d.result == 1 && d.selection[0] >= 11 && d.selection[1] >= 11 && !d.selection[2]);
    assert(d.selection[0] != d.selection[1] && d.selection[6] == 1);
    o.fusion = 0; d = Hm_PlanHand(&b,&o,&rules); assert(d.selection[1] == 0);
    o.fusion = 1; b.own[0] = card(10); b.hand[0] = card(11); b.hand_count = 1;
    d = Hm_PlanHand(&b,&o,&rules);
    assert(d.selection[0] == 11 && !d.selection[1] && !d.selection[8]);
    b = empty(); b.hand_count = 3; b.hand[0] = card(10); b.hand[1] = card(11); b.hand[2] = card(12);
    o.materials = 2; d = Hm_PlanHand(&b,&o,&rules); assert(!d.selection[2]);
    o.materials = 3; o.material_cost = 0; d = Hm_PlanHand(&b,&o,&rules); assert(d.selection[2] >= 11);
    b = empty(); b.hand_count = 1; b.hand[0] = magic(347,20); b.enemy_lp = 900;
    d = Hm_PlanHand(&b,&o,&rules); assert(d.selection[0] == 11 && !d.selection[8]);
    /* A replacement Magic with an ai_effect acts like that analogue; without
     * one it is safely set rather than guessed as its obsolete retail card.
     * A trap analogue is still a reactive face-down card, never a spell. */
    b.hand[0] = (HmCard){500,347,20,0,0,0,0,0,0,0};
    d = Hm_PlanHand(&b,&o,&rules); assert(d.selection[0] == 11 && !d.selection[8]);
    b.hand[0].effect = 0;
    d = Hm_PlanHand(&b,&o,&rules); assert(d.selection[0] == 11 && d.selection[8]);
    b.hand[0] = (HmCard){501,681,21,0,0,0,0,0,0,0};
    d = Hm_PlanHand(&b,&o,&rules);
    assert(d.selection[0] == 11 && d.selection[6] == 6 && d.selection[8]);
    /* Retail trap analogues currently have no utility score. Keep this
     * deliberately cross-type fixture as a future-proof guard: even if a
     * Trap is assigned positive utility, it must still be set, never cast. */
    b.hand[0] = (HmCard){502,347,21,0,0,0,0,0,0,0};
    d = Hm_PlanHand(&b,&o,&rules); assert(d.selection[0] == 11 && d.selection[8]);
    b = empty(); b.hand_count = 1; b.hand[0] = magic(657,23);
    b.own[0] = monster(10,1800,1000); b.own[0].star = 2;
    b.enemy[0] = monster(20,2600,1000); b.enemy[0].star = 3;
    o.fusion = 0;
    d = Hm_PlanHand(&b,&o,&rules);
    assert(d.selection[6] == 1 && !d.selection[8] && d.selection[7] == 1);
}

static void retail_cases(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d, retail = {{0},3,0,0};
    b.own[0] = monster(2,800,2000); b.enemy[0] = monster(3,3000,3000);
    o.attacks = o.defense = o.spells = 0;
    d = Hm_PlanField(&b,&o,&rules,&retail); assert(d.result == 3);
    /* The script ends the field phase only with no unused monster left. */
    o.attacks = 1; b.own[0].flags = HM_USED;
    d = Hm_PlanField(&b,&o,&rules,&retail); assert(d.result == 3);
    b.own[0].flags = 0;
    retail.result = 2; retail.selection[9] = 1; retail.selection[11] = 1;
    d = Hm_PlanField(&b,&o,&rules,&retail);
    assert(d.result == 2 && d.selection[9] == 1 && d.selection[11] == 1);

    /* Without situational defense, a back-row card the planner turns down
       still leaves the script's rules for the field: its walls (Millennium
       Shield) to defense, then, no attack being worth it, the rest but the
       eight that stay. */
    b = empty(); o = opts(); o.defense = 0;
    b.own[0] = monster(3,1800,1000); b.own[1] = monster(362,0,3000); b.own[1].zone = 2;
    b.enemy[0] = monster(20,2500,1000); b.back[0] = magic(999,20);
    retail = (HmDecision){{0},2,0,0}; retail.selection[9] = 6; retail.selection[10] = 6;
    d = Hm_PlanField(&b,&o,&rules,&retail);
    assert(d.result == 2 && d.selection[9] == 2 && !d.selection[10] && d.selection[11] == 1);
    b.own[1].flags = HM_USED | HM_DEFENSE;
    d = Hm_PlanField(&b,&o,&rules,&retail);
    assert(d.result == 2 && d.selection[9] == 1 && !d.selection[10] && d.selection[11] == 1);
    b.own[0] = monster(1,3000,2500); b.enemy[0] = monster(20,3500,1000);
    d = Hm_PlanField(&b,&o,&rules,&retail);
    assert(d.result == 2 && d.selection[9] == 1 && !d.selection[10] && !d.selection[11]);
    /* The script's own order: a back-row card the planner plays still
       comes before the walls. */
    b.own[1].flags = 0; b.back[0] = magic(347,20); b.enemy_lp = 900;
    d = Hm_PlanField(&b,&o,&rules,&retail); assert(d.result == 2 && d.selection[9] == 6);
    b.back[0] = magic(999,20); b.enemy_lp = 8000; b.own[1].flags = HM_USED | HM_DEFENSE;
    /* Without attack planning either, the script's attacks are unknown. */
    o.attacks = 0;
    d = Hm_PlanField(&b,&o,&rules,&retail); assert(d.result == 3);
}

static unsigned random_state = 1;
static unsigned rnd(void) { random_state = random_state * 1664525u + 1013904223u; return random_state; }
/* A battle that destroys both is a trade, whoever wins it: not worth a strong monster for a weak one, worth a
 * weak one for a strong one it beats, and no loss for an immune attacker when the effect spares it. */
static void doom_cases(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    b.own[0] = monster(1,3000,2500); b.own[0].zone = 1; b.enemy[0] = monster(20,500,500); b.enemy[0].flags = HM_DEFENSE;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] == 56);
    b.enemy[0].flags = HM_DEFENSE | HM_DOOM;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] != 56);
    b.enemy[0].flags = HM_DEFENSE | HM_DOOM_SPARE; b.own[0].flags = HM_IMMUNE;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] == 56);
}
static void bounded_fixtures(void)
{
    int round, i, j;
    HmOptions o = opts(); o.budget = 128; o.materials = 5;
    for (round = 0; round < 500; round++) {
        HmBoard b = empty(); HmBoard saved; HmDecision d;
        b.hand_count = 1 + rnd() % 20;
        for (i = 0; i < b.hand_count; i++) b.hand[i] = card(10 + rnd() % 3);
        for (i = 0; i < 5; i++) {
            if (rnd() % 2) b.own[i] = monster(10 + i, rnd() % 4000, rnd() % 4000);
            if (rnd() % 2) b.enemy[i] = monster(20 + i, rnd() % 4000, rnd() % 4000);
            b.enemy[i].flags = rnd() % 2 ? HM_DEFENSE : 0;
        }
        saved = b; probes = 0; d = Hm_PlanHand(&b,&o,&rules);
        assert(d.result == 1 && probes <= o.budget && d.nodes <= o.budget);
        assert(!d.selection[5] && d.selection[6] >= 1 && d.selection[6] <= 5);
        for (i = 0; i < 5 && d.selection[i]; i++) {
            assert(d.selection[i] >= 11 && d.selection[i] < 11 + b.hand_count);
            for (j = 0; j < i; j++) assert(d.selection[i] != d.selection[j]);
        }
        d = Hm_PlanField(&b,&o,&rules,0);
        assert(d.nodes <= o.budget && (d.result == 2 || d.result == 3));
        if (d.result == 2) {
            assert(d.selection[9] >= 1 && d.selection[9] <= 5);
            assert(b.own[d.selection[9]-1].id);
            if (d.selection[10]) {
                int t = d.selection[10] - 56;
                assert(t >= 0 && t < 5);
                assert(b.enemy[t].id || d.selection[10] == 58);
            }
        }
        assert(!memcmp(&b,&saved,sizeof(b)));
        /* Only a hidden card's position counts: whatever it hides (here
           stats, star, type and a trap's identity left in the record)
           changes no decision. */
        {
            HmBoard hidden = b, leaked; HmDecision x, y;
            hidden.back[0] = rnd() % 2 ? magic(343 + rnd() % 5, 20) : magic(338 + rnd() % 5, 20);
            hidden.lp = 1000;
            for (i = 0; i < 5; i++) {
                if (rnd() % 2) hidden.enemy[i] = (HmCard){-1,0,0,0,0,0,0,HM_DOWN | (rnd() % 2 ? HM_DEFENSE : 0),0,0};
                if (rnd() % 2) hidden.enemy_back[i] = (HmCard){-1,0,21,0,0,0,0,HM_DOWN,0,0};
            }
            leaked = hidden;
            for (i = 0; i < 5; i++) {
                if (leaked.enemy[i].id < 0) {
                    leaked.enemy[i].attack = rnd() % 4000; leaked.enemy[i].defense = rnd() % 4000;
                    leaked.enemy[i].star = 1 + rnd() % 10; leaked.enemy[i].type = rnd() % 20;
                    leaked.enemy[i].effect = rnd() % 700; leaked.enemy[i].worth = rnd() % 900;
                }
                if (leaked.enemy_back[i].id < 0) leaked.enemy_back[i].effect = 687 + rnd() % 2;
            }
            x = Hm_PlanField(&hidden,&o,&rules,0); y = Hm_PlanField(&leaked,&o,&rules,0);
            assert(x.result == y.result && !memcmp(x.selection, y.selection, 12));
            x = Hm_PlanHand(&hidden,&o,&rules); y = Hm_PlanHand(&leaked,&o,&rules);
            assert(x.result == y.result && !memcmp(x.selection, y.selection, 12));
        }
    }
}

/* The "combat" boosts each monster puts on the one it battles (the board's
 * edge and hit, which the game foresees): an attack they turn into a loss
 * is not made, and a monster they let the enemy beat goes to defense. */
static void combat_cases(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    b.own[0] = monster(2, 1500, 500); b.own[0].zone = 1;
    b.enemy[0] = monster(20, 1000, 1000);
    d = Hm_PlanField(&b,&o,&rules,0);
    assert(d.result == 2 && d.selection[9] == 1 && d.selection[10] == 56);
    /* The enemy takes 800 ATK off what it battles, attacking or attacked. */
    b.edge[0][0][0] = b.edge[0][0][1] = -800;
    b.hit[0][0][0] = b.hit[0][0][1] = 800;
    d = Hm_PlanField(&b,&o,&rules,0);
    assert(d.result == 2 && d.selection[9] == 1 && !d.selection[10] && d.selection[11] == 1);
    /* Its own boost on the enemy in defense: a stronger wall is still beaten. */
    b = empty(); b.own[0] = monster(2, 1500, 500); b.own[0].zone = 1;
    b.enemy[0] = monster(20, 1000, 1800); b.enemy[0].flags = HM_DEFENSE;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[10] != 56);
    b.edge[0][0][1] = 400;
    d = Hm_PlanField(&b,&o,&rules,0); assert(d.selection[9] == 1 && d.selection[10] == 56);
    /* An equip on a field monster: the attack it would win counts its edge. */
    {
        HmDecision free_hit, cut_hit;
        o.spells = 0;
        b = empty(); b.own[0] = monster(2, 1500, 500); b.own[0].zone = 1;
        b.enemy[0] = monster(20, 2000, 1000);
        b.hand[0] = magic(657, 23); b.hand_count = 1;
        free_hit = Hm_PlanHand(&b,&o,&rules);
        b.edge[0][0][0] = -1000;
        cut_hit = Hm_PlanHand(&b,&o,&rules);
        assert(free_hit.result == 1 && cut_hit.result == 1 && cut_hit.score < free_hit.score);
    }
}

static void immunity_and_piercing_cases(void)
{
    HmBoard b = empty(); HmOptions o = opts(); HmDecision d;
    /* Do not waste a 0-damage attack on a defense-position immune monster. */
    b.own[0] = monster(1, 2500, 2000);
    b.enemy[0] = monster(2, 1000, 1500); b.enemy[0].flags = HM_DEFENSE | HM_IMMUNE;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 1 && d.selection[10] == 0);

    /* A piercing attacker still damages a defense-position immune monster. */
    b.own[0].flags |= HM_PIERCE; b.enemy_lp = 1000;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 1 && d.selection[10] == 56 && d.score >= HM_WIN);

    /* Regression test: non-piercing attacker and raw 0x0200 (DUEL_CARD_FLAG_USE_GUARDIAN_STAR_2)
     * do not deal piercing damage against a defense monster. */
    b.own[0].flags &= ~HM_PIERCE;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.score < HM_WIN);
    b.own[0].flags = 0x0200;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.score < HM_WIN);

    /* Regression test: enemy with 0x0200 does not pierce defenders. */
    b = empty();
    b.enemy_lp = 8000;
    b.enemy[0] = monster(20, 2500, 1000);
    b.enemy[0].flags = 0x0200;
    b.own[0] = monster(2, 500, 3000);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[11] == 1);

    /* Prefer the piercing attacker against a defense target so the other can attack directly. */
    b = empty();
    b.own[0] = monster(1, 2000, 1500);
    b.own[1] = monster(3, 2000, 1500); b.own[1].flags = HM_PIERCE;
    b.enemy[0] = monster(2, 1000, 1000); b.enemy[0].flags = HM_DEFENSE;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 2 && d.selection[10] == 56);

    /* Attack-position immune monster: attack for LP damage, but do not assume
     * it leaves the field to open a direct attack. */
    b = empty(); b.enemy_lp = 2000;
    b.own[0] = monster(1, 2500, 2000); b.own[1] = monster(3, 1200, 1000);
    b.enemy[0] = monster(2, 1500, 1000); b.enemy[0].flags = HM_IMMUNE;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 1 && d.selection[10] == 56 && d.score < HM_WIN);

    /* N-hit battle immunity (first_attacked / destroyed_after_2_attacks):
     * a single attacker holds back, while two attackers chain to break a
     * 1-hit shield, leading with the economical attacker. */
    b = empty();
    b.own[0] = monster(1, 3000, 2500);
    b.enemy[0] = monster(2, 1000, 1500); b.enemy[0].flags = HM_DEFENSE;
    b.enemy_shields[0] = 1;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 1 && d.selection[10] == 0);
    b.own[1] = monster(3, 1800, 1500);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 2 && d.selection[10] == 56);
    b.enemy_shields[0] = 2;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[10] == 0);
    b.own[2] = monster(4, 1900, 1500);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 2 && d.selection[10] == 56);

    /* Persistent shields (copy / duel): when persistent_shield_attacks is
     * enabled, a single attacker chips the shield across turns if it takes
     * 0 recoil (ATK > DEF); when disabled, it holds back. */
    b = empty();
    b.own[0] = monster(1, 3000, 2500);
    b.enemy[0] = monster(2, 1000, 1500); b.enemy[0].flags = HM_DEFENSE;
    b.enemy_shields[0] = 1;
    b.enemy_shield_reset[0] = HM_RESET_COPY;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 1 && d.selection[10] == 56);

    b.enemy_shield_reset[0] = HM_RESET_DUEL;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 1 && d.selection[10] == 56);

    {
        HmOptions no_chip = o;
        no_chip.persistent_shield_attacks = 0;
        d = Hm_PlanField(&b, &no_chip, &rules, 0);
        assert(d.selection[10] == 0);
    }

    b.own[0] = monster(1, 1400, 1000);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[10] == 0);

    /* Attacker-specific immunity: skip the blocked attacker and clear the
     * target with the unblocked one. */
    b = empty();
    b.own[0] = monster(1, 3000, 2500);
    b.enemy[0] = monster(2, 1000, 1500); b.enemy[0].flags = HM_DEFENSE;
    b.enemy_immune[0] = 1u << 0;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[10] == 0);
    b.own[1] = monster(3, 1800, 1500);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 2 && d.selection[10] == 56);

    /* Enemy piercing makes a lower-DEF defense stance take more damage than
     * staying in attack position; own immunity holds without burning Swords. */
    b = empty();
    b.own[0] = monster(1, 2000, 1500);
    b.enemy[0] = monster(2, 2200, 1000);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 1 && d.selection[11] == 1);
    b.enemy[0].flags = HM_PIERCE;
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 1 && d.selection[11] == 0);

    b = empty();
    b.own[0] = monster(1, 1000, 800); b.own[0].flags = HM_USED | HM_DEFENSE | HM_IMMUNE;
    b.enemy[0] = monster(2, 2500, 2000); b.back[0] = magic(348, 20);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] != 6);

    /* Stop Defense turns a high-DEF immune wall into an attack-position LP target. */
    b = empty();
    b.own[0] = monster(1, 2000, 1500);
    b.enemy[0] = monster(2, 1000, 2500); b.enemy[0].flags = HM_DEFENSE | HM_IMMUNE;
    b.back[0] = magic(320, 20);
    d = Hm_PlanField(&b, &o, &rules, 0);
    assert(d.selection[9] == 6);

    /* Hand planning recognizes a lethal piercing play against a defense monster. */
    b = empty(); b.enemy_lp = 800;
    b.enemy[0] = monster(2, 1000, 1000); b.enemy[0].flags = HM_DEFENSE;
    b.hand[0] = monster(10, 2000, 1500);
    b.hand[1] = monster(11, 1900, 1500); b.hand[1].flags = HM_PIERCE;
    b.hand_count = 2; o.fusion = 0;
    d = Hm_PlanHand(&b, &o, &rules);
    assert(d.selection[0] == 12 && d.score >= HM_WIN);
}

/* (F) Nothing changes when no monster effect is weighed: 200 seeded boards
 * planned with the table below, one hash each of result, score, nodes and the
 * twelve selection bytes, recorded from the planner before effects existed.
 * The rules here return no effects, so every board must hash the same. */
#define REGRESSION_BOARDS 200
static const unsigned regression[REGRESSION_BOARDS] = {
    0x31f4a7ecu, 0x6d4237c2u, 0x19b58c59u, 0x41fe7eb1u, 0xa94cbd37u, 0xf1fc1875u,
    0x65b20f2cu, 0xf5bbc16au, 0xa94cbd37u, 0xd06c00edu, 0x9c361dffu, 0xf2603b55u,
    0xd7508353u, 0xfa93ea4bu, 0xe6bcae6bu, 0xdd4af69fu, 0x6f54c989u, 0xa94cbd37u,
    0x0f548366u, 0xf1fc1875u, 0x6a30e2a5u, 0x4ea47c38u, 0xccf09679u, 0x466623d2u,
    0x3567cee4u, 0x284cae81u, 0x59207e26u, 0xa94cbd37u, 0x0ff779f9u, 0xa94cbd37u,
    0x5b1afc73u, 0xa07c0e5cu, 0xa94cbd37u, 0x1d8c5353u, 0x5479ab35u, 0x139f6a11u,
    0x78fd0e2fu, 0xa6592569u, 0x85940df5u, 0x5d98b89bu, 0x0b2b6e82u, 0x312cc734u,
    0xe094bce2u, 0xa94cbd37u, 0x0431ddf3u, 0x9c6ae529u, 0xa94cbd37u, 0x59207e26u,
    0x4a5ee44au, 0x53cab99cu, 0x5268e671u, 0xa50f48aau, 0x1c122d9au, 0xa94cbd37u,
    0xa94cbd37u, 0xe1baaea0u, 0x2c0c7eefu, 0xaaa1e225u, 0xa94cbd37u, 0x6eeb15d5u,
    0x1be37971u, 0x5b9a804cu, 0x3306a2c9u, 0xa94cbd37u, 0xd641709eu, 0x292f01f4u,
    0x4a451d4du, 0xf1fc1875u, 0x59207e26u, 0x0233dcd5u, 0xddda1b7fu, 0x7b7efacdu,
    0x43b7b3f6u, 0x100262adu, 0xe9de2fd5u, 0x72906dcfu, 0xf1fc1875u, 0xf1fc1875u,
    0xa94cbd37u, 0xa94cbd37u, 0xf1fc1875u, 0xa94cbd37u, 0xc39af09cu, 0xb3d4add4u,
    0x7cc4b5fau, 0x0bb5cd9eu, 0x651e246fu, 0x3d2625c0u, 0x3450eb77u, 0x4c6a96d5u,
    0xc0de6575u, 0x9150e1e1u, 0x79facaaau, 0xf1fc1875u, 0xa94cbd37u, 0x2ec67da6u,
    0x498b58b9u, 0xbf965fefu, 0x3567cee4u, 0xdbef1a09u, 0x14e14dbau, 0xba249f35u,
    0x3567cee4u, 0x0233dcd5u, 0xe151dfddu, 0x7fe3b782u, 0xde4347adu, 0xcf3454e2u,
    0x06777f80u, 0xa94cbd37u, 0x326f8206u, 0x9ab09e72u, 0x227bc023u, 0xa94cbd37u,
    0x4ec09684u, 0x12d98ae6u, 0xea0550dau, 0xd5997f4au, 0x9935a10fu, 0xa94cbd37u,
    0x4bfabba5u, 0x6cacdfd1u, 0x63f7489au, 0xa5a4d737u, 0x14e14dbau, 0x87a03cc9u,
    0x1cfd9f0bu, 0xa94cbd37u, 0x6a707fe8u, 0x2ec67da6u, 0xe6db8ba6u, 0xc7eb3db0u,
    0x13c2fcb0u, 0xa94cbd37u, 0x5c9379aeu, 0xb1c9546du, 0xf1693975u, 0x0233dcd5u,
    0xdfd2f916u, 0xd5b7e3bbu, 0x4b2a0ddau, 0xaa4f3113u, 0x6dc4ef2du, 0x783a3cf7u,
    0xf1fc1875u, 0x810c4c06u, 0xf1fc1875u, 0x23935f29u, 0xbc4470f6u, 0x1a6d4d4cu,
    0x03d90d17u, 0x75a3f9feu, 0x1d3392bdu, 0x02421b9fu, 0x5f00f834u, 0xa94cbd37u,
    0x5aecb996u, 0x85940df5u, 0xa94cbd37u, 0xf1fc1875u, 0x1ba8fdc6u, 0x7eba48ffu,
    0x6edac95cu, 0xa1e73e74u, 0x152e900fu, 0x3458c160u, 0xd885740bu, 0x56496601u,
    0x82931600u, 0x7d7c518au, 0xcee6f5a4u, 0x3567cee4u, 0xb00939d6u, 0x0233dcd5u,
    0xfc667a68u, 0x59677e8fu, 0x0cbfc82eu, 0x8e4eee82u, 0x92987c9au, 0xb2c5389bu,
    0x8bc1aae0u, 0x35405883u, 0x59207e26u, 0xf1fc1875u, 0xf7b04d1cu, 0x0fbed4bdu,
    0xd4638ce4u, 0xa94cbd37u, 0x80600c56u, 0x1243d659u, 0x23eb3bc2u, 0xa94cbd37u,
    0xf1fc1875u, 0x0acef963u, 0x158d7c5cu, 0x21d0adf7u, 0xe73375bcu, 0x87ad9d44u,
    0xc6fb14b0u, 0x359cb9ebu,
};
static unsigned rng = 12345u;
static unsigned roll(unsigned n) { rng = rng * 1103515245u + 12345u; return (rng >> 16) % n; }
static int pick(const int *from, int n) { return from[roll((unsigned)n)]; }
static unsigned mix(unsigned h, int v)
{
    int i;
    for (i = 0; i < 4; i++) { h ^= (unsigned)((v >> (i * 8)) & 0xff); h *= 16777619u; }
    return h;
}
static HmCard random_monster(void)
{
    static const int flags[] = {0, 0, HM_USED, HM_DEFENSE, HM_IMMUNE, HM_PIERCE, HM_DOOM, HM_DOOM_SPARE};
    HmCard c = card(1 + (int)roll(40));
    c.attack = (int)roll(35) * 100; c.defense = (int)roll(35) * 100;
    c.star = (int)roll(11); c.star2 = (int)roll(11); c.flags = pick(flags, 8);
    c.worth = (int)roll(3) * 100;
    return c;
}
static HmCard random_magic(void)
{
    static const int effects[] = {320, 329, 330, 332, 336, 337, 338, 339, 340, 341, 342, 343,
                                  344, 345, 346, 347, 348, 349, 350, 661, 662, 663, 669, 672};
    static const int types[] = {20, 20, 20, 21, 22, 23};
    /* Two picks as one call's arguments would be rolled in the compiler's
       order (gcc right to left, clang left to right): the type is rolled
       first, which is the order the regression table was made with. */
    const int type = pick(types, 6);
    HmCard c = magic(pick(effects, 24), type);
    c.id = 200 + (int)roll(30);
    return c;
}
static HmDecision random_plan(HmBoard b, HmOptions o)
{
    HmDecision retail = {{0}, 0, 0, 0};
    int use_retail = (int)roll(2), hand = (int)roll(2);
    if (use_retail) {
        int i;
        retail.result = 1 + (int)roll(3);
        for (i = 0; i < 12; i++) retail.selection[i] = (unsigned char)roll(12);
    }
    return hand ? Hm_PlanHand(&b, &o, &rules) : Hm_PlanField(&b, &o, &rules, use_retail ? &retail : 0);
}
static void regression_boards(void)
{
    int n;
    rng = 12345u;
    for (n = 0; n < REGRESSION_BOARDS; n++) {
        HmBoard b = empty();
        HmOptions o = opts();
        HmDecision d;
        unsigned h = 2166136261u;
        int i;
        o.budget = 300;
        o.attacks = (int)roll(2); o.defense = (int)roll(2); o.spells = (int)roll(2);
        o.trades = (int)roll(2); o.blind_risk = (int)roll(5) * 25;
        o.material_cost = (int)roll(3) * 100; o.guardian = (int)roll(2);
        o.fusion = (int)roll(2); o.materials = 2 + (int)roll(4); o.effective = (int)roll(2);
        o.blind_defense = (int)roll(2);
        b.lp = b.max_lp = (int)roll(9) * 1000;
        b.enemy_lp = (int)roll(9) * 1000;
        b.terrain = (int)roll(8); b.pinned = (int)roll(4) == 0; b.enemy_pinned = (int)roll(4) == 0;
        for (i = 0; i < 5; i++) {
            if (roll(3)) b.own[i] = random_monster();
            if (roll(3)) { b.enemy[i] = random_monster(); if (roll(4) == 0) b.enemy[i].id = -1; }
            if (roll(5) == 0) b.back[i] = random_magic();
            if (roll(5) == 0) { b.enemy_back[i] = random_magic(); b.enemy_back[i].type = 21; }
            b.enemy_shields[i] = (unsigned char)(roll(4) == 0 ? roll(4) : 0);
            b.own_shields[i] = (unsigned char)(roll(4) == 0 ? roll(4) : 0);
            b.enemy_shield_reset[i] = (unsigned char)roll(3);
            b.own_shield_reset[i] = (unsigned char)roll(3);
        }
        for (i = 0; i < 5; i++) if (b.own[i].id) b.own[i].zone = i + 1;
        b.hand_count = (int)roll(6);
        for (i = 0; i < b.hand_count; i++) b.hand[i] = roll(2) ? random_monster() : random_magic();
        d = random_plan(b, o);
        /* The game knows only 0..3 (a hand play, a field action, end): a
           4 would leave its field phase waiting forever (duel_scene.c). */
        assert(d.result >= 0 && d.result <= 3);
        h = mix(h, d.result); h = mix(h, d.score); h = mix(h, d.nodes);
        for (i = 0; i < 12; i++) h = mix(h, d.selection[i]);
        if (!regression[0]) printf("    0x%08xu,%s", h, (n + 1) % 6 ? " " : "\n");
        else assert(h == regression[n]);
    }
}

int main(void)
{
    hm_start(NULL, NULL);
    tactical_cases(); spell_cases(); hand_cases(); retail_cases(); combat_cases();
    immunity_and_piercing_cases(); doom_cases(); does_not_attack_into_lethal_combat_damage(); kill_the_drain_not_the_big_one(); heal_100_vs_5000(); lost_attack_needs_real_lethal(); enemy_heal_uses_enemy_life(); boost_follows_target(); boost_target_selects_slots(); magic_recursion_ends(); boost_recursion_ends(); combat_damage_counts_each(); battle_destroy_takes_one(); heal_saves_the_duel(); flip_is_the_only_chance(); play_the_booster(); die_on_purpose(); bounded_fixtures(); regression_boards();
    puts("AI hard mode: tactical, spell, fusion, combat, immunity/piercing, 500 bounded and 200 regression fixtures passed");
    return 0;
}
