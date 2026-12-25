#ifndef MEMORIES_PC_MODS_MOD_PROJECT_H
#define MEMORIES_PC_MODS_MOD_PROJECT_H
/* Merges what the in-game editor changed about a mod's cards into the mod's
 * mod.json text, keeping every other member of the file as it was. */
#include <stddef.h>
#include "json_write.h"

/* One card the editor changed: `id` the disc card's number (1 to 722), `fields` a JSON object's text with ALL the
 * fields the mod is to have for it among ModProject_Fields, "{}" for none. */
typedef struct ModProjectCard { int id; const char *fields; } ModProjectCard;

/* One card the mod ADDS: a "cards" entry with a "copy" and no "replace". Its key is the entry's "id" when that
 * is a text and not empty, else "entry-<index>", <index> its place in the file's list from 0. `copy` is the
 * disc card it is a copy of (1 to 722), 0 to keep the file's; `fields` a JSON object's text with the members the
 * mod is to have for it among ModProject_AddedFields ("{}" for none); `removed` 1 takes the entry away. */
typedef struct ModProjectAdded { const char *key; int copy; const char *fields; int removed; } ModProjectAdded;

/* The card keys the editor owns, in the order they are written; NULL ends it. */
extern const char *const ModProject_Fields[];   /* "name", "description", "attack", "defense", "type",
                                                   "attribute", "level", "stars", "frame", "tags",
                                                   "effect", "trap_threshold",
                                                   "monster_effects", "notes" */

/* The card keys an added card's fields may have: ModProject_Fields' and "password", "drops", "opponents", in the
 * order they are written; NULL ends it. */
extern const char *const ModProject_AddedFields[];

/* One opponent's pool the editor changed: the edit's whole text, "{}" to take it away. `key` is "drops" or "decks",
 * `duelist` the opponent's stock name, or the identity of one the mod adds ("<mod>:<id>"), `pool` "pow", "bcd" or "tec", and NULL in "decks", whose body is the duelist's
 * value itself. `own` are the names the opponent's own entries have in the file (none: an entry under `duelist` is
 * added), and `also` those of the others' entries that reach it too ("all"), which the edit is to come after. The
 * script decides whose an entry is; C looks for these texts and no others. Every edit of one opponent in one table
 * has the same lists. */
typedef struct ModProjectPool {
    const char *key, *duelist, *pool, *body;
    const char *const *own, *const *also; /* may be NULL when their count is 0 */
    int own_count, also_count;
} ModProjectPool;

/* One fusion rule the editor set: the two cards of the pair (either order) and what they make, 0 to forbid it.
 * `drop` 1: the pair's rules leave the file and none is written in their place (a null would forbid the
 * fusion a copy has from its base). */
typedef struct ModProjectFusion { int a, b, result; int drop; } ModProjectFusion;

/* One card the mod itself adds, as the editor numbers it: `id` the number the editor gives the mod's own cards
 * (723 up, disc cards are 1 to 722), `text` the key the mod's "cards" entry has, which mod.json writes as
 * "<mod id>:<key>:1" wherever a card is a text. */
typedef struct ModProjectOwn { int id; const char *text; } ModProjectOwn;

/* One equip entry the editor set: `card` the disc equip card's number (1 to 722), `present` whether mod.json is to
 * have the entry at all (0: the card's own entry is taken away), `body` a JSON object's text with the entry's
 * members but "card" (it is written first), as the game reads them ("{}" for an entry of nothing but its card), and
 * `own_at` the place (1-based) in the old file's "equips" list of the entry the editor's own: that entry is left
 * out, and this one written after every other (0: none, as when the editor has no own entry of the card). The
 * script decides it: the entry at that place is the one it reads as its own. */
typedef struct ModProjectEquip { int card; int present; const char *body; int own_at; } ModProjectEquip;

/* The old file's "equips" list as a change of an equip's bonus leaves it, entry by entry: `at` the place (1-based) of the old
 * entry, 0 for a new one of `card`, and `change` whether its "bonus", "bonus_attack" and "bonus_defense" go, for `attack` and
 * `defense` when `points` is 1. An old entry the steps do not name is left out; the edits' `own_at` still count places in the
 * old list. */
typedef struct ModProjectEquipStep { int at, card, change, points, attack, defense; } ModProjectEquipStep;

/* A member of mod.json the editor writes whole ("limits"): `name` is one of ModProject_Members, `json` its value's text, NULL
 * to take it out. It goes where the file has the first member of that name, else at the end. */
typedef struct ModProjectMember { const char *name, *json; } ModProjectMember;
extern const char *const ModProject_Members[];  /* NULL ends it */

/* One ritual rule the editor set, as the game reads a "rituals" entry (tables.c read_rituals): `card` the
 * ritual card, `body` the entry's other members as JSON object text (what tributes it takes, from where, and
 * what it summons), which is written as it is -- every key the entry had, none left out. A `card` of 0 is
 * the same as none. */
typedef struct ModProjectRitual {
    int card;
    const char *body;
    int own_at; /* the place of the editor's own entry in the old "rituals" list, 0 for none: it is
                   not written again, the new one is written at the end instead */
} ModProjectRitual;

/* One edit of a mod's "duelists" list, as the game reads it (duelists.c read_one_duelist): `place` is the
 * entry's place in the old file's list (1-based) for an entry the file has -- 0 for an added one -- and
 * `entry` the text of an added entry (a JSON object: {"id": ..., "copy" or "replace": ..., "name": ...}), NULL
 * for none. `present` 0 takes the entry away; otherwise `name` is the entry's new "name" (NULL: its old one, or
 * none), and the entry keeps every other member it has, in its order. */
typedef struct ModProjectDuelist { int place; int present; const char *name; const char *entry; } ModProjectDuelist;
/* An old entry's face, changed: "portrait" set, or taken away when NULL. It may go with a ModProjectDuelist
 * of the same place, or stand alone. */
typedef struct ModProjectFace { int place; const char *portrait; } ModProjectFace;

/* One card's password and price the editor changed, as the game reads a "passwords" entry
 * (tables.c read_passwords, read_shop_entry): `card` the disc card's number (1 to 722), `keys` the
 * texts the file names the card under (its disc name, its number), which stay Lua's until the Save
 * ends. `password_set` 1 writes "password" (the last entry of the card gets `password`, "" is no
 * password), and NULL takes it out; `price_set` 1 writes "starchips" (`price`, taking out
 * "starchips" and "starchips_percent"), and a `price` of -1 takes the price out. The other entries of
 * the card lose the members changed. A card with no entry under its keys gets one, under its disc
 * name. */
typedef struct ModProjectPassword {
    int card;
    const char *const *keys;
    int key_count;
    int password_set;
    const char *password;
    int price_set;
    long price;
} ModProjectPassword;

typedef struct ModProject {
    const char *id, *name;            /* written first when `old` is NULL; `name` also replaces the old one when
                                        not NULL */
    const char *author, *version, *description; /* the mod's own: NULL as they were, "" to take one away */
    const ModProjectCard *cards;      /* no card twice; may be NULL when count is 0 */
    int count;
    int (*card_named)(const char *name);   /* a card's number by its disc name, 0 for none ("replace" may be a
                                             name); may be NULL */
    const ModProjectPool *pools;     /* no (opponent, table, pool) twice; may be NULL when pool_count is 0 */
    int pool_count;
    const ModProjectFusion *fusions;  /* no pair twice; may be NULL when fusion_count is 0 */
    int fusion_count;
    const int *fusion_removed;       /* results the editor took away (-1: every rule); may be NULL */
    int fusion_removed_count;        /* how many there are */
    const ModProjectEquip *equips;    /* no card twice; may be NULL when equip_count is 0 */
    int equip_count;
    const ModProjectEquipStep *equip_steps; /* the whole list; NULL when no bonus changed */
    int equip_step_count;
    const ModProjectRitual *rituals; /* no ritual card twice; may be NULL when ritual_count is 0 */
    int ritual_count;
    const ModProjectDuelist *duelists; /* no place twice; may be NULL when duelist_count is 0 */
    int duelist_count;
    const ModProjectFace *faces; /* no place twice; may be NULL when face_count is 0 */
    int face_count;
    const ModProjectMember *members; /* no name twice; may be NULL when member_count is 0 */
    int member_count;
    const ModProjectPassword *passwords; /* no card twice; may be NULL when password_count is 0 */
    int password_count;
    /* The mod's own cards, by the number the editor gives them (723 up, disc cards are 1 to 722):
     * mod.json writes each one as the text ("<mod id>:<key>:1"). May be NULL when own_count is 0. */
    const ModProjectOwn *own;
    int own_count;
    /* The cards the mod adds, in the order a new one is written; no key twice. A key the file has changes that
     * entry where it is, and `removed` takes it away; one it has not makes a new entry at the end of "cards". */
    const ModProjectAdded *added;    /* may be NULL when added_count is 0 */
    int added_count;
} ModProject;

/* The new mod.json in `out`, laid out by JsonText_Value (indent 0) and ended with a newline: 1, or 0 with why in
 * `why`. `old` is the file's text, or NULL for a new mod. */
int ModProject_Merge(const char *old, const ModProject *project, JsonText *out, char *why, size_t why_size);

#endif
