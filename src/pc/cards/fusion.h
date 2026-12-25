#ifndef MEMORIES_PC_FUSION_H
#define MEMORIES_PC_FUSION_H
/* Pure five-card planner. Slots identify materials, including duplicates.
 * A prefix is the player's actual pick order. No query changes game state. */
#define FUSION_HAND 5
/* modifier goes to ATK and DEF; defense_modifier to DEF beyond it (an equip
 * whose DEF bonus differs, duel_card.h). */
typedef struct { int id, type, attack, defense, modifier, terrain, defense_modifier; } FusionCard;
typedef struct { FusionCard card; int count, slots[FUSION_HAND], failed; } FusionLine;
typedef struct {
    FusionCard (*card)(int id);
    int (*fusion)(int a, int b);
    int (*equip)(int equipment, int monster);
    /* What `equipment` adds to `monster`, which already carries `modifier`.
     * NULL: the disc's +500 (+1000 for Megamorph, 657). */
    int (*bonus)(int equipment, int monster, int modifier);
    /* Both halves, over `bonus` when set: what `equipment` adds to ATK and
     * to DEF of a monster carrying `modifier` and `defense_modifier`. */
    void (*bonuses)(int equipment, int monster, int modifier, int defense_modifier, int *attack, int *defense);
} FusionRules;
int Fusion_Step(const FusionRules *, FusionCard first, FusionCard second, FusionCard *out);
/* Whether `second` played after `first` does something, in either's order
 * of the equip: FUSION_FITS_FUSION when they fuse, FUSION_FITS_EQUIP when one
 * equips the other, 0 when the step would fail (or a card is missing). */
enum { FUSION_FITS_FUSION = 1, FUSION_FITS_EQUIP = 2 };
int Fusion_Fits(const FusionRules *, FusionCard first, FusionCard second);
int Fusion_Attack(FusionCard card);
int Fusion_Defense(FusionCard card);
/* The caps Fusion_Attack and Fusion_Defense clamp to (9999 each until set):
 * the duel's, which a mod's "limits" may move (tables.h). */
void Fusion_SetCaps(int attack, int defense);
/* Invalid/duplicate picks fail closed. Best ends in a successful combination;
 * ties consume fewer cards, then use the other stat, then leftmost order. */
void Fusion_Plan(const FusionRules *, const FusionCard hand[FUSION_HAND],
                 const int *prefix, int count, int defense, FusionLine *selected, FusionLine *best);
/* Whether the picks so far head cleanly (no failed step) for `target`, as
 * Fusion_Plan's best: 2 when they make it now, 1 when more picks can (the
 * shortest such line in *route), 0 when they cannot. */
int Fusion_Toward(const FusionRules *, const FusionCard hand[FUSION_HAND],
                  const int *prefix, int count, FusionCard target, FusionLine *route);
/* The same two, played onto `base`, a monster on the field: placement makes
 * it the first material and the picks follow, so the lines' slots are the
 * hand's alone. Only lines with no failed step count (a failed step there
 * costs the monster); *selected is the picks' own line, failures marked. */
void Fusion_PlanOnto(const FusionRules *, FusionCard base, const FusionCard hand[FUSION_HAND],
                     const int *prefix, int count, int defense, FusionLine *selected, FusionLine *best);
int Fusion_TowardOnto(const FusionRules *, FusionCard base, const FusionCard hand[FUSION_HAND],
                      const int *prefix, int count, FusionCard target, FusionLine *route);
#endif
