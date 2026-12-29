#ifndef AI_HARD_MODE_PLANNER_H
#define AI_HARD_MODE_PLANNER_H

/* What AI Hard Mode's planner takes and gives, as C: the script's tables (mods/ai-hard-mode/main.lua) have the same names.
 * ai_hard_script.h has the functions, which call the script. */
#define HM_ROW 5
#define HM_HAND 20
#define HM_USED 0x4000
#define HM_DOWN 0x1000
#define HM_DEFENSE 0x0800
#define HM_IMMUNE 0x0010
#define HM_PIERCE 0x0020
#define HM_DOOM 0x0040       /* its battles destroy both monsters */
#define HM_DOOM_SPARE 0x0080 /* the same, but for an immune one */
#define HM_WIN 1000000
/* monster_effects.h's triggers and actions, as HmEffect stores them
 * (MONSTER_WHEN_*, MONSTER_DO_*, MONSTER_TARGET_*, MONSTER_EACH_*). */
#define HM_WHEN_SUMMON 0
#define HM_WHEN_FLIP 1
#define HM_WHEN_DRAW 2
#define HM_WHEN_COMBAT 3
#define HM_WHEN_DESTROYED 4
#define HM_WHEN_DESTROY_OPPONENT 5
#define HM_WHEN_FACE_UP 6
#define HM_DO_MAGIC 0
#define HM_DO_BOOST 1
#define HM_DO_HEAL 2
#define HM_DO_DAMAGE 3
#define HM_DO_DESTROY 4
#define HM_DO_CHANGE_FIELD 5
#define HM_TARGET_SELF 0
#define HM_TARGET_OWN 1
#define HM_TARGET_OTHERS 2
#define HM_TARGET_OPPONENT 3
#define HM_TARGET_ALL 4
#define HM_TARGET_BATTLE 5
#define HM_EACH_NONE 0
#define HM_EACH_OWN 1
#define HM_EACH_OPPONENT 2
#define HM_EACH_ALL 3

#define HM_RESET_COPY 0
#define HM_RESET_SUMMON 0
#define HM_RESET_DUEL 1
#define HM_RESET_TURN 2

typedef struct {
    int id, effect, type, attack, defense, star, star2, flags;
    int worth; /* what a stat cut took off value(): a kill is worth as much */
    int zone;  /* an own field monster's zone + 1 (HmBoard's battles); 0 another card */
} HmCard;
/* A monster's own "monster_effects" entry (monster_effects.h's MonsterEffect),
 * as much of it as a plan can weigh: why it fires, what it does, whom it
 * reaches, how much, and whether a "for_each" multiplies it. */
#define HM_FX_MAX 8
typedef struct {
    unsigned char when, action, target; /* MONSTER_WHEN_*, MONSTER_DO_*, MONSTER_TARGET_* */
    short attack, defense; /* MONSTER_DO_BOOST */
    short amount;          /* MONSTER_DO_HEAL, MONSTER_DO_DAMAGE, clamped to a short */
    short card;            /* MONSTER_DO_MAGIC: the retail magic; MONSTER_DO_CHANGE_FIELD: the field */
    unsigned char each;    /* MONSTER_EACH_*: counted per monster, never certain */
    unsigned char conds;   /* how many conditions it has: not weighed, so half */
} HmEffect;
typedef struct {
    HmCard own[5], enemy[5], back[5], enemy_back[5], hand[HM_HAND];
    int hand_count, lp, max_lp, enemy_lp, pinned, enemy_pinned, terrain;
    int spellbinding, shadow_spell; /* what each takes off ATK and DEF */
    HmEffect own_fx[5][HM_FX_MAX], enemy_fx[5][HM_FX_MAX]; /* its effect list, by slot */
    unsigned char own_fx_count[5], enemy_fx_count[5];
    unsigned char enemy_immune[5];  /* bit i: enemy[j] cannot be destroyed by own[i] */
    unsigned char enemy_shields[5]; /* attacks enemy[j] survives before N-hit immunity expires */
    unsigned char enemy_shield_reset[5]; /* HM_RESET_* for enemy[j] multi-hit shield */
    unsigned char own_pierce[5];    /* bit j: own[i] inflicts piercing damage against enemy[j] */
    unsigned char own_immune[5];    /* bit j: own[i] cannot be destroyed by enemy[j] */
    unsigned char own_shields[5];   /* attacks own[i] survives before N-hit immunity expires */
    unsigned char own_shield_reset[5];   /* HM_RESET_* for own[i] multi-hit shield */
    unsigned char enemy_pierce[5];  /* bit i: enemy[j] inflicts piercing damage against own[i] */
    /* What the two monsters' "combat" boosts on the monster each battles
     * add to a battle's difference (the game's MonsterEffects_AiBattleEdge;
     * their own boosts are in the stats): edge[i][j][d] to own i's ATK less
     * enemy j's ATK (d 0) or DEF (d 1) when i attacks j; hit[j][i][d] to
     * enemy j's ATK less own i's ATK or DEF when j attacks i. All 0 without
     * such effects. */
    int edge[5][5][2], hit[5][5][2];
} HmBoard;
typedef struct {
    int hand, fusion, guardian, attacks, defense, spells, effective;
    int materials, budget, blind_risk, material_cost, trades;
    int persistent_shield_attacks;
    int blind_defense; /* weigh a face-down defender by what a failed attack costs */
    int effects;       /* weigh monster effects (0: plan as if none) */
} HmOptions;
typedef struct {
    HmCard (*card)(int id);
    int (*fusion)(int a, int b);
    int (*equip)(int equipment, int monster);
    int (*terrain)(int type, int terrain);
    int (*ritual)(int card);
    /* A card's "monster_effects", copied into out: their count, or 0. NULL
     * when the game has no effects (or they are off): then nothing changes. */
    int (*effects)(int id, HmEffect *out);
} HmRules;
typedef struct {
    /* Byte-for-byte contract with the game's twelve-byte pending selection. */
    unsigned char selection[12];
    int result, score, nodes;
} HmDecision;

/* The matchup the planner scores guardian stars by when a test sets one;
 * else the game's (Duel_CalcGuardianStarMatchup), or without a game the
 * disc's cycles. */
extern int (*Hm_StarMatchup)(int attacker, int defender);
int Hm_StarBonus(int a, int b);
int Hm_ChooseStar(const HmBoard *, const HmOptions *, HmCard, int pinned);
HmDecision Hm_PlanHand(const HmBoard *, const HmOptions *, const HmRules *);
HmDecision Hm_PlanField(const HmBoard *, const HmOptions *, const HmRules *,
                        const HmDecision *retail);
#endif
