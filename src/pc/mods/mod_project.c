/* Merges the editor's card changes into a mod.json text (mod_project.h). The
 * old file is parsed, a compact new one is written with JsonText, and that is
 * parsed and laid out again, so the result never depends on the old layout. */
#include "pc/compat/fs.h"
#include "mod_project.h"
#include "json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

const char *const ModProject_Fields[] = {
    "name", "description", "attack", "defense", "type", "attribute", "level", "stars", "frame", "tags", "effect",
    "trap_threshold", "monster_effects", "notes", "art", "thumbnail", "art_transparent", NULL
};

const char *const ModProject_AddedFields[] = {
    "name", "description", "attack", "defense", "type", "attribute", "level", "stars", "frame", "tags", "effect",
    "trap_threshold", "monster_effects", "notes", "art", "thumbnail", "art_transparent", "password", "drops",
    "opponents", NULL
};

const char *const ModProject_Members[] = {
    "limits", "chest_overflow", "equip_bonus_default", "trap_thresholds", "starter", "starter_pools", "guardian_stars", "packs",
    "tower", "data", "ui", "ai_levels", NULL
};

/* The edit of the top-level member `name`, or -1. */
static int member_edit(const ModProject *project, const char *name)
{
    int i;
    for (i = 0; name && i < project->member_count; i++) {
        if (strcmp(project->members[i].name, name) == 0) return i;
    }
    return -1;
}

/* One entry of "cards" as it is merged: an old one, or a new one when value is NULL. */
typedef struct Entry {
    const JsonValue *value;
    long replace; /* the card number its "replace" names, or -1 */
    long copy;    /* the card number its "copy" names, or -1 */
    int card;     /* index in project->cards, or -1 */
    int added;    /* index in project->added, or -1 */
    int with_fields;
} Entry;

static int fail(char *why, size_t size, const char *text)
{
    if (why && size) snprintf(why, size, "%s", text);
    return 0;
}

static int is_field(const char *name)
{
    int i;
    for (i = 0; ModProject_Fields[i]; i++) {
        if (strcmp(name, ModProject_Fields[i]) == 0) return 1;
    }
    return 0;
}

static int is_added_field(const char *name)
{
    int i;
    for (i = 0; ModProject_AddedFields[i]; i++) {
        if (strcmp(name, ModProject_AddedFields[i]) == 0) return 1;
    }
    return 0;
}

/* The card number a "replace" value names: a number, a string holding one, or a name. */
static long replace_number(const JsonValue *value, const ModProject *project)
{
    long number;
    if (Json_TypeOf(value) == JSON_NUMBER) return Json_Number(value, -1);
    if (Json_TypeOf(value) != JSON_STRING) return -1;
    number = Json_Number(value, -1);
    if (number >= 0) return number;
    if (project->card_named) return project->card_named(Json_String(value, ""));
    return -1;
}

/* The number the editor gives the mod's own card `text` names, or 0. */
static int own_card(const char *text, const ModProject *project)
{
    int i;
    if (!project->own) return 0;
    for (i = 0; i < project->own_count; i++) {
        if (project->own[i].text && strcmp(project->own[i].text, text) == 0) return project->own[i].id;
    }
    return 0;
}

/* Whether `card` is one of the mod's own. */
static int own_has(const ModProject *project, int card)
{
    int i;
    if (!project->own) return 0;
    for (i = 0; i < project->own_count; i++) {
        if (project->own[i].id == card) return 1;
    }
    return 0;
}

/* The card of a "cards" entry, as the screen reads it (editor/project.lua number_of): a text is a number only when it is
 * all digits. An entry the screen does not see ("0x4", which the game takes for 4) is left as it is, with its picture. */
static long entry_number(const JsonValue *value, const ModProject *project)
{
    const char *text = Json_TypeOf(value) == JSON_STRING ? Json_String(value, "") : NULL;
    if (text && strspn(text, "0123456789") != strlen(text)) return project->card_named ? project->card_named(text) : -1;
    return replace_number(value, project);
}

/* Whether a "cards" entry is one the mod adds: a "copy" and no "replace". */
static int is_added(const JsonValue *entry)
{
    return Json_TypeOf(entry) == JSON_OBJECT && Json_Member(entry, "copy") && !Json_Member(entry, "replace");
}

/* The key cards.c knows such an entry by: its "id" when that is a text and not empty ("007" too), else
 * "entry-<index>", its place in the list from 0 (in `fallback`). */
static const char *added_key(const JsonValue *entry, int index, char *fallback, size_t size)
{
    const JsonValue *id = Json_Member(entry, "id");
    const char *text = Json_TypeOf(id) == JSON_STRING ? Json_String(id, "") : NULL;
    if (text && *text) return text;
    snprintf(fallback, size, "entry-%d", index);
    return fallback;
}

/* A card a fusion rule names, as replace_number reads one, when it is a card: 1. */
static int card_number(const JsonValue *value, const ModProject *project, int *card)
{
    long number = replace_number(value, project);
    if (number < 1 || number > 722) return 0;
    *card = (int)number;
    return 1;
}

/* A fusion rule's card: card_number's, or one of the mod's own written as its text (723 up). The
 * fusions have this reader of their own: the other callers of card_number take disc cards only. */
static int fusion_card_number(const JsonValue *value, const ModProject *project, int *card)
{
    if (card_number(value, project, card)) return 1;
    if (Json_TypeOf(value) != JSON_STRING) return 0;
    *card = own_card(Json_String(value, ""), project);
    return *card > 0;
}

static void add_comma(JsonText *out, int *first)
{
    if (!*first) JsonText_Add(out, ", ");
    *first = 0;
}

/* A value written as it is, with no name before it. */
static void add_element(JsonText *out, int *first, const JsonValue *value)
{
    add_comma(out, first);
    JsonText_Value(out, value, 0);
}

/* An empty object member. */
static void add_empty(JsonText *out, int *first, const char *name)
{
    add_comma(out, first);
    JsonText_String(out, name);
    JsonText_Add(out, ": {}");
}

static void add_member(JsonText *out, int *first, const char *name, const JsonValue *value)
{
    add_comma(out, first);
    JsonText_String(out, name);
    JsonText_Add(out, ": ");
    JsonText_Value(out, value, 0);
}

static void add_string_member(JsonText *out, int *first, const char *name, const char *text)
{
    add_comma(out, first);
    JsonText_String(out, name);
    JsonText_Add(out, ": ");
    JsonText_String(out, text);
}

/* The mod's own texts that the editor may write beside its name, in the order a file has them. */
#define INFO_COUNT 3
static const char *const info_names[INFO_COUNT] = {"version", "author", "description"};
static const char *info_text(const ModProject *project, int which)
{
    return which == 0 ? project->version : which == 1 ? project->author : project->description;
}

static int info_of(const char *name)
{
    int i;
    for (i = 0; i < INFO_COUNT; i++) if (strcmp(name, info_names[i]) == 0) return i;
    return -1;
}

/* Those the file `root` does not have. */
static void add_missing_info(JsonText *out, int *first, const ModProject *project, const JsonValue *root)
{
    int i;
    for (i = 0; i < INFO_COUNT; i++) {
        const char *text = info_text(project, i);
        if (text && *text && !(root && Json_Member(root, info_names[i]))) add_string_member(out, first, info_names[i], text);
    }
}

static void add_number_member(JsonText *out, int *first, const char *name, long number)
{
    add_comma(out, first);
    JsonText_String(out, name);
    JsonText_Add(out, ": ");
    JsonText_Number(out, number);
}

/* How many of the editor's fields a fields object has. */
static int fields_count(const JsonValue *fields)
{
    int i, count = 0;
    for (i = 0; ModProject_Fields[i]; i++) {
        if (Json_Member(fields, ModProject_Fields[i])) count++;
    }
    return count;
}

static void add_fields(JsonText *out, int *first, const JsonValue *fields)
{
    int i;
    for (i = 0; ModProject_Fields[i]; i++) {
        const JsonValue *value = Json_Member(fields, ModProject_Fields[i]);
        if (value) add_member(out, first, ModProject_Fields[i], value);
    }
}

static void add_added_fields(JsonText *out, int *first, const JsonValue *fields)
{
    int i;
    for (i = 0; ModProject_AddedFields[i]; i++) {
        const JsonValue *value = Json_Member(fields, ModProject_AddedFields[i]);
        if (value) add_member(out, first, ModProject_AddedFields[i], value);
    }
}

/* Members of an added entry that are neither "copy", "id" nor an added field, in their order. */
static void add_added_others(JsonText *out, int *first, const JsonValue *entry)
{
    const JsonValue *member;
    for (member = Json_At(entry, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member);
        if (!name || strcmp(name, "copy") == 0 || strcmp(name, "id") == 0 || is_added_field(name)) continue;
        add_member(out, first, name, member);
    }
}

/* Members of an entry that are neither "replace" nor the editor's fields. */
static int other_count(const JsonValue *entry)
{
    const JsonValue *member;
    int count = 0;
    for (member = Json_At(entry, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member);
        if (name && strcmp(name, "replace") != 0 && !is_field(name)) count++;
    }
    return count;
}

/* An entry that says only the modder's notes: the game takes nothing else from it (cards.c notes_only). */
static int notes_only(const JsonValue *entry)
{
    const JsonValue *member;
    for (member = Json_At(entry, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member);
        if (name && strcmp(name, "replace") != 0 && strcmp(name, "notes") != 0 && strcmp(name, "id") != 0) return 0;
    }
    return Json_Member(entry, "notes") != NULL;
}

static void add_others(JsonText *out, int *first, const JsonValue *entry)
{
    const JsonValue *member;
    for (member = Json_At(entry, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member);
        if (!name || strcmp(name, "replace") == 0 || is_field(name)) continue;
        add_member(out, first, name, member);
    }
}

static void add_entry(JsonText *out, const Entry *entry, JsonDocument *const *docs)
{
    const JsonValue *replace;
    int first = 1;
    if (entry->card < 0) {
        JsonText_Value(out, entry->value, 0);
        return;
    }
    JsonText_Add(out, "{");
    replace = Json_Member(entry->value, "replace");
    if (replace) add_member(out, &first, "replace", replace);
    if (entry->with_fields) add_fields(out, &first, Json_Root(docs[entry->card]));
    add_others(out, &first, entry->value);
    JsonText_Add(out, "}");
}

/* A copy with no "id" of its own is known to a save by its place in the array ("entry-<index>",
 * cards.c). When the merge moves it, the old place is written as its "id", so the player keeps the
 * card in the chest and the deck. */
static void add_entry_kept(JsonText *out, const Entry *entry, int old, int place, JsonDocument *const *docs)
{
    const JsonValue *member;
    char key[32];
    int first = 1, stamped = 0;
    if (old == place || Json_TypeOf(entry->value) != JSON_OBJECT || Json_Member(entry->value, "replace") ||
        *Json_String(Json_Member(entry->value, "id"), "")) {
        add_entry(out, entry, docs);
        return;
    }
    snprintf(key, sizeof key, "entry-%d", old);
    JsonText_Add(out, "{");
    for (member = Json_At(entry->value, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member);
        /* Only an "id" that is empty or no text goes: the old place takes its place. */
        if (name && strcmp(name, "id") == 0 && (Json_TypeOf(member) != JSON_STRING || !*Json_String(member, "")))
            continue;
        add_member(out, &first, name, member);
        if (stamped) continue;
        add_string_member(out, &first, "id", key);
        stamped = 1;
    }
    if (!stamped) add_string_member(out, &first, "id", key);
    JsonText_Add(out, "}");
}

/* An added card the file has: its "copy" (the edit's number when it is not 0 and is another), its "id" as it was,
 * the edit's fields, then its other members. Its place is kept; when it moves and has no id, add_entry_kept's rule
 * writes its old place as one. */
static void add_added_kept(JsonText *out, const Entry *entry, int old, int place, const ModProject *project,
                           JsonDocument *const *added_docs)
{
    const ModProjectAdded *edit = &project->added[entry->added];
    const JsonValue *copy = Json_Member(entry->value, "copy"), *id = Json_Member(entry->value, "id");
    int stamp = old != place && !*Json_String(id, "");
    char key[32];
    int first = 1;
    JsonText_Add(out, "{");
    if (copy && (edit->copy == 0 || edit->copy == entry->copy)) add_member(out, &first, "copy", copy);
    else add_number_member(out, &first, "copy", edit->copy);
    if (id && !(stamp && (Json_TypeOf(id) != JSON_STRING || !*Json_String(id, "")))) add_member(out, &first, "id", id);
    if (stamp) {
        snprintf(key, sizeof key, "entry-%d", old);
        add_string_member(out, &first, "id", key);
    }
    add_added_fields(out, &first, Json_Root(added_docs[entry->added]));
    add_added_others(out, &first, entry->value);
    JsonText_Add(out, "}");
}

/* An added card the file has not: at the very end of "cards". */
static void add_added_new(JsonText *out, int index, const ModProject *project, JsonDocument *const *added_docs)
{
    const ModProjectAdded *edit = &project->added[index];
    int first = 1;
    JsonText_Add(out, "{");
    add_number_member(out, &first, "copy", edit->copy);
    add_string_member(out, &first, "id", edit->key);
    add_added_fields(out, &first, Json_Root(added_docs[index]));
    JsonText_Add(out, "}");
}

/* One thing written in the merged "cards": an old entry, a changed card that had none, or an added one. */
typedef struct Item { int old; int card; long replace; int added; } Item;

static void add_new_entry(JsonText *out, int card, const ModProject *project, JsonDocument *const *docs)
{
    int first = 1;
    JsonText_Add(out, "{");
    add_number_member(out, &first, "replace", project->cards[card].id);
    add_fields(out, &first, Json_Root(docs[card]));
    JsonText_Add(out, "}");
}

static void add_cards(JsonText *out, const Item *items, int item_count, const Entry *entries,
                      const ModProject *project, JsonDocument *const *docs, JsonDocument *const *added_docs)
{
    int i, first = 1;
    JsonText_Add(out, "[");
    for (i = 0; i < item_count; i++) {
        if (!first) JsonText_Add(out, ", ");
        first = 0;
        if (items[i].added >= 0) add_added_new(out, items[i].added, project, added_docs);
        else if (items[i].old >= 0 && entries[items[i].old].added >= 0)
            add_added_kept(out, &entries[items[i].old], items[i].old, i, project, added_docs);
        else if (items[i].old >= 0) add_entry_kept(out, &entries[items[i].old], items[i].old, i, docs);
        else add_new_entry(out, items[i].card, project, docs);
    }
    JsonText_Add(out, "]");
}

static int card_index(const ModProject *project, long id)
{
    int i;
    for (i = 0; i < project->count; i++) {
        if (project->cards[i].id == id) return i;
    }
    return -1;
}

static int card_fields(JsonDocument *const *docs, int card)
{
    return fields_count(Json_Root(docs[card]));
}

/* Whether a card already has an entry in `items`, old or new. */
static int inserted(const Item *items, int item_count, const ModProject *project, int card)
{
    int i;
    for (i = 0; i < item_count; i++) {
        if (items[i].replace == project->cards[card].id) return 1;
    }
    return 0;
}

/* Adds the changed cards that had no entry, each after the last entry whose "replace" is smaller -- but never
 * after the first copy of that card: a copy is made from its base as the entries before it left it. */
static void insert_new(Item *items, int *item_count, const ModProject *project, JsonDocument *const *docs,
                       const Entry *entries)
{
    for (;;) {
        int i, card = -1, pos = -1;
        long id;
        for (i = 0; i < project->count; i++) {
            if (card_fields(docs, i) > 0 && !inserted(items, *item_count, project, i) &&
                (card < 0 || project->cards[i].id < project->cards[card].id)) card = i;
        }
        if (card < 0) return;
        id = project->cards[card].id;
        for (i = 0; i < *item_count; i++) {
            if (items[i].replace >= 0 && items[i].replace < id) pos = i;
        }
        for (i = 0; i <= pos; i++) {
            const Entry *old;
            long copy;
            if (items[i].old < 0) continue;
            old = &entries[items[i].old];
            /* An edited one counts by the copy it will have. */
            copy = old->copy;
            if (old->added >= 0 && project->added[old->added].copy) copy = project->added[old->added].copy;
            if (copy != id) continue;
            pos = i - 1; /* just before the copy */
            break;
        }
        memmove(&items[pos + 2], &items[pos + 1], (size_t)(*item_count - pos - 1) * sizeof items[0]);
        items[pos + 1].old = -1;
        items[pos + 1].card = card;
        items[pos + 1].replace = id;
        items[pos + 1].added = -1;
        (*item_count)++;
    }
}

/* --- the opponents' pools ("drops", "decks") ------------------------------- */
/*
 * The script is the only place that decides whose entry a key of the file is (editor/project.lua):
 * it reads the file as the game does and hands each pool edit the exact key texts of the duelist's
 * own entries (`own`) and of the others' that reach it too (`also`, "all"). C compares those texts
 * with strcmp, and knows no name and no "all".
 *
 * An edited pool is written once, in the duelist's own entry that is last in the table (a new entry
 * under the stock name when there is none), and taken out of its other own entries. What else they
 * have stays as it was, and one left with nothing goes. The entry with the edit is put after every
 * entry of `also`: the game applies them all in the file's order (tables.c read_pool_table), and the
 * edit is what the script worked out to be applied last.
 */

enum { TABLE_DROPS, TABLE_DECKS, TABLE_COUNT };
static const char *const table_names[TABLE_COUNT] = { "drops", "decks" };
enum { POOL_NAMES = 3 };
static const char *const pool_names[POOL_NAMES] = { "pow", "bcd", "tec" };

static int table_of(const char *key)
{
    int t;
    for (t = 0; key && t < TABLE_COUNT; t++) {
        if (strcmp(key, table_names[t]) == 0) return t;
    }
    return -1;
}

static int listed(const char *const *list, int count, const char *written)
{
    int i;
    for (i = 0; i < count; i++) {
        if (list[i] && strcmp(list[i], written) == 0) return 1;
    }
    return 0;
}

/* An edit of the duelist whose own entry `written` is, or NULL: every edit of one duelist has the
 * same `own` and `also`. */
static const ModProjectPool *entry_edit(const ModProject *project, int table, const char *written)
{
    int i;
    for (i = 0; i < project->pool_count; i++) {
        const ModProjectPool *edit = &project->pools[i];
        if (table_of(edit->key) == table && listed(edit->own, edit->own_count, written)) return edit;
    }
    return NULL;
}

/* The edit of a duelist's pool (`pool` NULL for a deck), or NULL. */
static const ModProjectPool *pool_edit(const ModProject *project, int table, const char *duelist, const char *pool)
{
    int i;
    for (i = 0; i < project->pool_count; i++) {
        const ModProjectPool *edit = &project->pools[i];
        if (table_of(edit->key) != table || strcmp(edit->duelist, duelist) != 0) continue;
        if (pool ? edit->pool && strcmp(edit->pool, pool) == 0 : !edit->pool) return edit;
    }
    return NULL;
}

static int table_edited(const ModProject *project, int table)
{
    int i;
    for (i = 0; i < project->pool_count; i++) {
        if (table_of(project->pools[i].key) == table) return 1;
    }
    return 0;
}

/* Whether `member` is the first of its name in `object`: the one Json_Member, and so the game, reads. */
static int first_named(const JsonValue *object, const JsonValue *member)
{
    const char *name = Json_Name(member);
    return name && Json_Member(object, name) == member;
}

static void pool_prefix(char *buffer, size_t size, const ModProjectPool *edit)
{
    const char *key = edit->key ? edit->key : "";
    const char *duelist = edit->duelist ? edit->duelist : "";
    if (edit->pool) snprintf(buffer, size, "\"%s\" \"%s\" \"%s\": ", key, duelist, edit->pool);
    else snprintf(buffer, size, "\"%s\" \"%s\": ", key, duelist);
}

/* Checks one edit's key, pool and body: an object of counts of 0 or more, or "replace": true|false. */
static int check_pool(const ModProjectPool *edit, JsonDocument *doc, char *why, size_t why_size)
{
    const JsonValue *root = Json_Root(doc), *member;
    char prefix[256], message[512];
    if (!edit->key || table_of(edit->key) < 0) return fail(why, why_size, "a pool edit has no table");
    if (!edit->duelist) return fail(why, why_size, "a pool edit has no duelist");
    if (table_of(edit->key) == TABLE_DROPS) {
        int i, known = 0;
        for (i = 0; i < POOL_NAMES; i++) {
            if (edit->pool && strcmp(edit->pool, pool_names[i]) == 0) known = 1;
        }
        if (!known) return fail(why, why_size, "a \"drops\" edit has no pool (pow, bcd or tec)");
    } else if (edit->pool) {
        return fail(why, why_size, "a \"decks\" edit has a pool");
    }
    pool_prefix(prefix, sizeof prefix, edit);
    if (Json_TypeOf(root) != JSON_OBJECT) {
        snprintf(message, sizeof message, "%sthe body is not an object", prefix);
        return fail(why, why_size, message);
    }
    for (member = Json_At(root, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member) ? Json_Name(member) : "";
        if (strcmp(name, "replace") == 0) {
            if (Json_TypeOf(member) != JSON_BOOL) {
                snprintf(message, sizeof message, "%s\"replace\" is not true or false", prefix);
                return fail(why, why_size, message);
            }
        } else if (Json_TypeOf(member) != JSON_NUMBER || Json_Number(member, -1) < 0) {
            snprintf(message, sizeof message, "%s\"%s\" is not a count of 0 or more", prefix, name);
            return fail(why, why_size, message);
        }
    }
    return 1;
}

/* A pool's body, after a check, as it is written. */
static void add_body(JsonText *out, const JsonValue *body)
{
    const JsonValue *member;
    int first = 1;
    JsonText_Add(out, "{");
    for (member = Json_At(body, 0); member; member = Json_Next(member)) {
        add_member(out, &first, Json_Name(member) ? Json_Name(member) : "", member);
    }
    JsonText_Add(out, "}");
}

/* The pool a written name is ("S/A-POW" is "pow"), or -1: the same spellings as editor/project.lua's. */
static int pool_index(const char *name)
{
    static const char *const spellings[POOL_NAMES][3] = {
        {"pow", "S/A-POW", "SA-POW"}, {"bcd", "B/C/D", "BCD"}, {"tec", "S/A-TEC", "SA-TEC"}};
    int i, j;
    for (i = 0; i < POOL_NAMES; i++) {
        for (j = 0; j < 3; j++) {
            const char *a = name, *b = spellings[i][j];
            /* Letters only, as the game compares them (tables.c same_letters). */
            for (;;) {
                while (*a && !isalnum((unsigned char)*a)) a++;
                while (*b && !isalnum((unsigned char)*b)) b++;
                if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) break;
                if (!*a) return i;
                a++, b++;
            }
        }
    }
    return -1;
}

/* An edited pool under `name`, or nothing when the edit takes it away. Whether it wrote it. */
static int add_edit(JsonText *out, int *first, const char *name, const JsonValue *body)
{
    if (Json_Count(body) == 0) return 0;
    add_comma(out, first);
    JsonText_String(out, name);
    JsonText_Add(out, ": ");
    add_body(out, body);
    return 1;
}

/* One entry of an edited duelist. `value` is what the file has for it, NULL for a new one, and
 * `keeper` whether the edited pools are written in it: each where the entry has it first, under the
 * name it has there, and the ones it has not at its end. 0 when nothing is left of it. */
static int add_own_entry(JsonText *out, int *first, const char *written, const JsonValue *value, int table,
                         const ModProject *project, JsonDocument *const *bodies, const char *duelist, int keeper)
{
    JsonText text = {0};
    const JsonValue *member;
    const ModProjectPool *edit;
    int i, inner = 1, taken = 0, wrote = 0, done[POOL_NAMES] = {0};
    if (table == TABLE_DECKS) { /* the entry is the pool */
        edit = pool_edit(project, table, duelist, NULL);
        return keeper && edit && add_edit(out, first, written, Json_Root(bodies[edit - project->pools]));
    }
    JsonText_Add(&text, "{");
    for (member = Json_TypeOf(value) == JSON_OBJECT ? Json_At(value, 0) : NULL; member; member = Json_Next(member)) {
        const char *name = Json_Name(member) ? Json_Name(member) : "";
        int which = pool_index(name);
        edit = which >= 0 ? pool_edit(project, table, duelist, pool_names[which]) : NULL;
        if (!edit) {
            add_member(&text, &inner, name, member);
            wrote = 1;
            continue;
        }
        taken = 1;
        if (!keeper || done[which]) continue;
        done[which] = 1;
        wrote |= add_edit(&text, &inner, name, Json_Root(bodies[edit - project->pools]));
    }
    for (i = 0; keeper && i < POOL_NAMES; i++) {
        edit = done[i] ? NULL : pool_edit(project, table, duelist, pool_names[i]);
        if (edit) wrote |= add_edit(&text, &inner, pool_names[i], Json_Root(bodies[edit - project->pools]));
    }
    JsonText_Add(&text, "}");
    if (text.failed) out->failed = 1;
    if (wrote && !text.failed) {
        add_comma(out, first);
        JsonText_String(out, written);
        JsonText_Add(out, ": ");
        JsonText_Add(out, text.text);
    } else if (!wrote && !taken && value) {
        /* Nothing of it was the edit's, so it stays, be it empty or no object at all. */
        add_member(out, first, written, value);
        wrote = 1;
    }
    JsonText_Free(&text);
    return wrote;
}

/* A duelist's own entry that is last in the table, or NULL. `before_also` is set when an entry of
 * the others that reaches the duelist comes after it. */
static const JsonValue *last_own(const JsonValue *table, const ModProjectPool *edit, int *before_also)
{
    const JsonValue *found = NULL, *each;
    *before_also = 0;
    for (each = Json_TypeOf(table) == JSON_OBJECT ? Json_At(table, 0) : NULL; each; each = Json_Next(each)) {
        const char *name = Json_Name(each) ? Json_Name(each) : "";
        if (listed(edit->own, edit->own_count, name)) { found = each; *before_also = 0; }
        else if (listed(edit->also, edit->also_count, name)) *before_also = 1;
    }
    return found;
}

/* A whole table: its entries in place, then the new ones, then the edited ones an entry of the
 * others came after; 0 when nothing is left of it. */
static int add_table(JsonText *out, int *first, const char *key, const JsonValue *value, int table,
                     const ModProject *project, JsonDocument *const *bodies)
{
    JsonText text = {0}, held = {0};
    const JsonValue *member;
    int i, j, inner = 1, held_first = 1, late;
    JsonText_Add(&text, "{");
    for (member = Json_TypeOf(value) == JSON_OBJECT ? Json_At(value, 0) : NULL; member; member = Json_Next(member)) {
        const char *name = Json_Name(member) ? Json_Name(member) : "";
        const ModProjectPool *edit = entry_edit(project, table, name);
        if (!edit) add_member(&text, &inner, name, member);
        else if (last_own(value, edit, &late) != member)
            add_own_entry(&text, &inner, name, member, table, project, bodies, edit->duelist, 0);
        else
            add_own_entry(late ? &held : &text, late ? &held_first : &inner, name, member, table, project, bodies,
                          edit->duelist, 1);
    }
    for (i = 0; i < project->pool_count; i++) {
        const ModProjectPool *edit = &project->pools[i];
        if (table_of(edit->key) != table || last_own(value, edit, &late)) continue;
        /* One new entry per duelist, at its first edit. */
        for (j = 0; j < i; j++) {
            if (table_of(project->pools[j].key) == table && strcmp(project->pools[j].duelist, edit->duelist) == 0) break;
        }
        if (j == i) add_own_entry(&text, &inner, edit->duelist, NULL, table, project, bodies, edit->duelist, 1);
    }
    if (!held_first) {
        add_comma(&text, &inner);
        JsonText_Add(&text, held.text ? held.text : "");
    }
    JsonText_Add(&text, "}");
    if (text.failed || held.failed) out->failed = 1;
    if (!inner) {
        add_comma(out, first);
        JsonText_String(out, key);
        JsonText_Add(out, ": ");
        JsonText_Add(out, text.text ? text.text : "{}");
    }
    JsonText_Free(&held);
    JsonText_Free(&text);
    return !inner;
}

/* --- fusions --------------------------------------------------------------- */

/* Whether a card written in a fusion rule is `card`: its number, the same in a
 * string, or -- when the project names cards -- its name. */
static int card_is(const JsonValue *value, int card, const ModProject *project)
{
    long number;
    if (Json_TypeOf(value) == JSON_NUMBER) return Json_Number(value, -1) == card;
    if (Json_TypeOf(value) != JSON_STRING) return 0;
    number = Json_Number(value, -1);
    if (number >= 0) return number == card;
    if (project->card_named && card > 0 && project->card_named(Json_String(value, "")) == card) return 1;
    return card > 0 && own_card(Json_String(value, ""), project) == card;
}

/* A card as mod.json writes it: its number, or the text of one of the mod's own. */
static void add_card_name(JsonText *out, int card, const ModProject *project)
{
    int i;
    if (project->own) {
        for (i = 0; i < project->own_count; i++) {
            if (project->own[i].id == card && project->own[i].text) {
                JsonText_String(out, project->own[i].text);
                return;
            }
        }
    }
    JsonText_Number(out, card);
}

/* The two cards of a rule's "with", in ascending order: 0 when it names no pair
 * the editor knows. */
static int rule_pair(const JsonValue *rule, const ModProject *project, int *a, int *b)
{
    const JsonValue *with = Json_Member(rule, "with");
    int first, second;
    if (Json_Count(with) != 2) return 0;
    if (!fusion_card_number(Json_At(with, 0), project, &first) || !fusion_card_number(Json_At(with, 1), project, &second))
        return 0;
    *a = first < second ? first : second;
    *b = first < second ? second : first;
    return 1;
}

/* The rule that makes a pair, if the editor set one. */
static const ModProjectFusion *fusion_edit(const ModProject *project, int a, int b)
{
    int i;
    for (i = 0; i < project->fusion_count; i++) {
        const ModProjectFusion *edit = &project->fusions[i];
        int low = edit->a < edit->b ? edit->a : edit->b, high = edit->a < edit->b ? edit->b : edit->a;
        if (low == a && high == b) return edit;
    }
    return NULL;
}

/* Whether the pair's rules are dropped: they leave the file, and none is written in their place. */
static int fusion_dropped(const ModProject *project, int a, int b)
{
    const ModProjectFusion *edit = fusion_edit(project, a, b);
    return edit && edit->drop;
}

static int fusion_edited(const ModProject *project)
{
    return project->fusion_count > 0 || project->fusion_removed_count > 0;
}

/* Whether a card a fusion rule names is one the editor removed, as tables.c
 * reads a remove: `card`, or every rule (-1) for "remove": "all". */
static int remove_is(const JsonValue *removed, int card, const ModProject *project)
{
    if (card < 0) {
        /* "remove": "all", unless a card is named all (tables.c removes_all). */
        return Json_TypeOf(removed) == JSON_STRING && strcmp(Json_String(removed, ""), "all") == 0 &&
               !(project->card_named && project->card_named("all"));
    }
    return card_is(removed, card, project);
}

/* Whether an old rule stays: not one the editor changed. A remove takes the
 * disc's answer away only -- the game asks the mods' table first and filters
 * the disc's when no row matched (Tables_Fusion, Tables_FilterFusion) -- so a
 * rule of the file's keeps fusing under a remove of its result, and stays. A
 * rule it cannot read stays as it was, and a remove stays as written
 * (add_fusions writes one only when the file has none). */
static int rule_stays(const JsonValue *rule, const ModProject *project)
{
    int a, b;
    if (Json_Member(rule, "remove")) return 1;
    if (!rule_pair(rule, project, &a, &b)) return 1;
    if (fusion_dropped(project, a, b)) return 0;
    return !fusion_edit(project, a, b);
}

/* One rule the editor set, as the game reads it. */
static void add_fusion_rule(JsonText *out, int *first, const ModProjectFusion *edit, const ModProject *project)
{
    int low = edit->a < edit->b ? edit->a : edit->b, high = edit->a < edit->b ? edit->b : edit->a;
    add_comma(out, first);
    JsonText_Add(out, "{\"with\": [");
    add_card_name(out, low, project);
    JsonText_Add(out, ", ");
    add_card_name(out, high, project);
    JsonText_Add(out, "], \"result\": ");
    if (edit->result) add_card_name(out, edit->result, project);
    else JsonText_Add(out, "null");
    JsonText_Add(out, "}");
}

/* The "fusions" list: the old rules that stay, in place, then the editor's. 0 when
 * there is nothing to write (no old list and no edit). */
static int add_fusions(JsonText *out, int *first, const JsonValue *value, const ModProject *project)
{
    JsonText text = {0};
    const JsonValue *rule;
    int inner = 1, i;
    /* A list the file has, or the editor's own when it has none. */
    const JsonValue *rules = Json_TypeOf(value) == JSON_ARRAY ? value : NULL;
    JsonText_Add(&text, "[");
    for (rule = Json_At(rules, 0); rule; rule = Json_Next(rule)) {
        if (rule_stays(rule, project) || !fusion_edited(project)) add_element(&text, &inner, rule);
    }
    for (i = 0; i < project->fusion_count; i++) {
        if (!project->fusions[i].drop) add_fusion_rule(&text, &inner, &project->fusions[i], project);
    }
    /* The results taken away, each as a remove the game reads (tables.c read_fusion).
     * A result the file already has a remove for is not written twice. */
    for (i = 0; i < project->fusion_removed_count; i++) {
        int card = project->fusion_removed[i], had = 0;
        for (rule = Json_At(rules, 0); rule && !had; rule = Json_Next(rule)) {
            had = Json_Member(rule, "remove") && remove_is(Json_Member(rule, "remove"), card, project);
        }
        if (had) continue;
        add_comma(&text, &inner);
        if (card < 0) JsonText_Add(&text, "{\"remove\": \"all\"}");
        else {
            JsonText_Add(&text, "{\"remove\": ");
            add_card_name(&text, card, project);
            JsonText_Add(&text, "}");
        }
    }
    JsonText_Add(&text, "]");
    if (text.failed) out->failed = 1;
    if (!value && inner) { /* nothing was there and nothing was edited */
        JsonText_Free(&text);
        return 0;
    }
    add_comma(out, first);
    JsonText_String(out, "fusions");
    JsonText_Add(out, ": ");
    JsonText_Add(out, text.text ? text.text : "[]");
    JsonText_Free(&text);
    return 1;
}

/* --- equips --------------------------------------------------------------- */

static int equips_edited(const ModProject *project)
{
    return project->equip_count > 0 || project->equip_steps != NULL;
}

/* One entry the editor set, as the game reads it: its card first, then its members. */
static void add_equip_entry(JsonText *out, int *first, const ModProjectEquip *edit, const JsonValue *body,
                            const ModProject *project)
{
    const JsonValue *member;
    int inner = 1;
    add_comma(out, first);
    JsonText_Add(out, "{\"card\": ");
    add_card_name(out, edit->card, project);
    if (body && Json_Count(body) > 0) {
        JsonText_Add(out, ", ");
        /* The members of the parsed body, not its text: what it is, not how the script wrote it. */
        for (member = Json_At(body, 0); member; member = Json_Next(member))
            add_member(out, &inner, Json_Name(member) ? Json_Name(member) : "", member);
        JsonText_Add(out, "}");
    } else {
        /* No members: an entry with "add" and "remove" empty still is the editor's own, so
         * that the next Save knows to replace it. */
        JsonText_Add(out, ", \"add\": [], \"remove\": []}");
    }
}

/* An old entry with another bonus, or a new one: its other members as they were, then the points. */
static void add_equip_bonus(JsonText *out, int *first, const JsonValue *entry, const ModProjectEquipStep *change)
{
    const JsonValue *member;
    int inner = 1;
    add_comma(out, first);
    JsonText_Add(out, "{");
    if (!entry) add_number_member(out, &inner, "card", change->card);
    for (member = Json_At(entry, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member) ? Json_Name(member) : "";
        if (strcmp(name, "bonus") && strcmp(name, "bonus_attack") && strcmp(name, "bonus_defense"))
            add_member(out, &inner, name, member);
    }
    if (change->points && change->attack == change->defense) {
        add_number_member(out, &inner, "bonus", change->attack);
    } else if (change->points) {
        add_number_member(out, &inner, "bonus_attack", change->attack);
        add_number_member(out, &inner, "bonus_defense", change->defense);
    }
    JsonText_Add(out, "}");
}

/* The "equips" list: every old entry as it was, less the own entries the editor's rules name
 * (own_at, the script's: the place in this list of the entry the editor wrote), then one entry
 * per rule the script gives, at the end (the game takes the last entry that says anything,
 * tables.c equip_rule). A rule with an empty body is a removal: nothing is written in its place.
 * 0 when there is nothing to write (no old list and no edit). */
static int add_equips(JsonText *out, int *first, const JsonValue *value, const ModProject *project,
                      JsonDocument *const *equip_docs)
{
    JsonText text = {0};
    const JsonValue *entry;
    int inner = 1, i, any = 0, at, step;
    const JsonValue *entries = Json_TypeOf(value) == JSON_ARRAY ? value : NULL;
    JsonText_Add(&text, "[");
    if (project->equip_steps) any = value != NULL;
    for (step = 0, entry = Json_At(entries, 0); project->equip_steps ? step < project->equip_step_count : entry != NULL; step++) {
        const ModProjectEquipStep *change = NULL;
        int own = 0;
        at = step + 1;
        if (project->equip_steps) {
            at = project->equip_steps[step].at;
            change = project->equip_steps[step].change ? &project->equip_steps[step] : NULL;
            entry = at > 0 ? Json_At(entries, at - 1) : NULL;
        }
        for (i = 0; at > 0 && i < project->equip_count; i++) own = own || project->equips[i].own_at == at;
        if (own) {
            /* The editor's own entry: written at the end instead (or not at all, when
             * nothing is left of it). */
            any = 1; /* its list stays, even when nothing is written in it */
        } else if (change) {
            add_equip_bonus(&text, &inner, entry, change);
            any = 1;
        } else if (entry) {
            /* Not the editor's own entry: as it was, byte for byte. */
            add_element(&text, &inner, entry);
            any = 1;
        }
        if (!project->equip_steps) entry = Json_Next(entry);
    }
    for (i = 0; i < project->equip_count; i++) {
        const ModProjectEquip *edit = &project->equips[i];
        /* Nothing left of the rule: its own entry is gone, and no entry takes its place. */
        if (!edit->present) continue;
        add_equip_entry(&text, &inner, edit, equip_docs[i] ? Json_Root(equip_docs[i]) : NULL, project);
        any = 1;
    }
    JsonText_Add(&text, "]");
    if (text.failed) out->failed = 1;
    if (!value && !any) {
        JsonText_Free(&text);
        return 0;
    }
    add_comma(out, first);
    JsonText_String(out, "equips");
    JsonText_Add(out, ": ");
    JsonText_Add(out, text.text ? text.text : "[]");
    JsonText_Free(&text);
    return 1;
}

/* --- rituals --------------------------------------------------------------- */

static int rituals_edited(const ModProject *project)
{
    return project->ritual_count > 0;
}

/* One entry the editor set, as the game reads it: its card and the rest of the
 * entry, every key of it (a body the editor made from what the screen has). A
 * gate the body has is written as it is, after the card. */
static void add_ritual_rule(JsonText *out, int *first, const ModProjectRitual *edit, const JsonValue *body,
                            const ModProject *project)
{
    const JsonValue *member;
    add_comma(out, first);
    JsonText_Add(out, "{\"card\": ");
    add_card_name(out, edit->card, project);
    for (member = Json_At(body, 0); member; member = Json_Next(member)) {
        int first_member = 1;
        JsonText_Add(out, ", ");
        add_member(out, &first_member, Json_Name(member) ? Json_Name(member) : "", member);
    }
    JsonText_Add(out, "}");
}

/* The "rituals" list: every old entry as it was, less the own entries the
 * editor's rules name (own_at, the script's: the place in this list of the
 * entry the editor wrote), then one entry per rule the script gives, at the
 * end (the game reads the last entry of a card, Tables_RitualRule). A rule
 * with an empty body is a removal: nothing is written in its place. 0 when
 * there is nothing to write (no old list and no edit). `bodies` is one parsed
 * body per ritual edit. */
static int add_rituals(JsonText *out, int *first, const JsonValue *value, const ModProject *project,
                       JsonDocument *const *bodies)
{
    JsonText text = {0};
    const JsonValue *entry;
    int inner = 1, i, any = 0, at = 0;
    const JsonValue *rules = Json_TypeOf(value) == JSON_ARRAY ? value : NULL;
    JsonText_Add(&text, "[");
    for (entry = Json_At(rules, 0); entry; entry = Json_Next(entry)) {
        int own = 0;
        at++;
        for (i = 0; i < project->ritual_count; i++) own = own || project->rituals[i].own_at == at;
        if (own) {
            /* The editor's own entry of a card it edited: written at the end
             * instead (or not at all, when nothing is left of it). */
            any = 1; /* its list stays, even when nothing is written in it */
            continue;
        }
        /* Not one the editor wrote (or one it no longer has): as it was, byte for byte. */
        add_element(&text, &inner, entry);
        any = 1;
    }
    for (i = 0; i < project->ritual_count; i++) {
        /* Nothing left of the rule: its own entry is gone, and no entry takes its place. */
        if (Json_Count(Json_Root(bodies[i])) == 0) continue;
        add_ritual_rule(&text, &inner, &project->rituals[i], Json_Root(bodies[i]), project);
        any = 1;
    }
    JsonText_Add(&text, "]");
    if (text.failed) out->failed = 1;
    if (!value && !any) {
        JsonText_Free(&text);
        return 0;
    }
    add_comma(out, first);
    JsonText_String(out, "rituals");
    JsonText_Add(out, ": ");
    JsonText_Add(out, text.text ? text.text : "[]");
    /* A list whose building ran out of memory is short, not empty: the merge fails on it rather
     * than writing what is left. */
    if (text.failed) out->failed = 1;
    JsonText_Free(&text);
    return 1;
}

/* --- the duelists ------------------------------------------------------------ */

static int duelists_edited(const ModProject *project)
{
    return project->duelist_count > 0 || project->face_count > 0;
}

/* A text member an edit sets: in the place of the first one the entry has, or last. */
static void set_text(JsonText *out, int *inner, const char *name, const char *text, int *written)
{
    if (!text || *written) return;
    add_comma(out, inner);
    JsonText_String(out, name);
    JsonText_Add(out, ": ");
    JsonText_String(out, text);
    *written = 1;
}

/* One entry the editor changed: the file's entry, every member and its order, with "name" and "portrait" set
 * or taken away as `edit` and `face` say; NULL leaves its own as it is. The game reads the first of a
 * repeated member, so only that one is written. */
static void add_duelist_entry(JsonText *out, int *first, const JsonValue *entry, const ModProjectDuelist *edit,
                              const ModProjectFace *face)
{
    const JsonValue *member;
    int inner = 1, named = 0, faced = 0;
    add_comma(out, first);
    if (Json_TypeOf(entry) != JSON_OBJECT) {
        /* read_one_duelist refuses it: it is kept exactly as it is, the metatable's nulls too. */
        JsonText_Value(out, entry, 0);
        return;
    }
    JsonText_Add(out, "{");
    for (member = Json_At(entry, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member);
        if (edit && name && strcmp(name, "name") == 0) set_text(out, &inner, name, edit->name, &named);
        else if (face && name && strcmp(name, "portrait") == 0) set_text(out, &inner, name, face->portrait, &faced);
        else add_member(out, &inner, name ? name : "", member);
    }
    if (edit) set_text(out, &inner, "name", edit->name, &named);
    if (face) set_text(out, &inner, "portrait", face->portrait, &faced);
    JsonText_Add(out, "}");
}

/* The "duelists" list: every old entry by its place, less the removed ones and the changed ones (written
 * where they were, changed), then the added ones at the end. A "duelists" that is not a list (a file's
 * name) is left as it is, unless added entries need one: then the old value goes and the list is written
 * from the adds (the editor refuses that case). 0 when there is nothing to write. `entries` is one parsed
 * entry per edit that adds one. */
static int add_duelists(JsonText *out, int *first, const JsonValue *value, const ModProject *project,
                        JsonDocument *const *entries)
{
    JsonText text = {0};
    const JsonValue *entry;
    int inner = 1, i, any = 0, at = 0;
    const JsonValue *list = Json_TypeOf(value) == JSON_ARRAY ? value : NULL;
    JsonText_Add(&text, "[");
    for (entry = Json_At(list, 0); entry; entry = Json_Next(entry)) {
        const ModProjectDuelist *edit = NULL;
        const ModProjectFace *face = NULL;
        at++;
        for (i = 0; i < project->duelist_count; i++) {
            if (project->duelists[i].place == at) edit = &project->duelists[i];
        }
        for (i = 0; i < project->face_count; i++) {
            if (project->faces[i].place == at) face = &project->faces[i];
        }
        if (edit && !edit->present) continue;
        if (edit || face) add_duelist_entry(&text, &inner, entry, edit, face);
        else add_element(&text, &inner, entry);
        any = 1;
    }
    for (i = 0; i < project->duelist_count; i++) {
        const ModProjectDuelist *edit = &project->duelists[i];
        if (edit->place || !edit->present) continue;
        add_element(&text, &inner, Json_Root(entries[i]));
        any = 1;
    }
    JsonText_Add(&text, "]");
    if (text.failed) {
        out->failed = 1;
        JsonText_Free(&text);
        return 0;
    }
    /* An old list whose every entry is taken away is written as an empty list, as the equips and
     * rituals are: the editor's Save said it went. A "duelists" that is not a list (a file's name)
     * with nothing added is left as it is -- the editor locks it, so only a mistake gets there. */
    if (!any && !list) {
        JsonText_Free(&text);
        return 0;
    }
    add_comma(out, first);
    JsonText_String(out, "duelists");
    JsonText_Add(out, ": ");
    JsonText_Add(out, text.text);
    JsonText_Free(&text);
    return 1;
}

/* --- the cards' passwords and prices ("passwords") --------------------------- */
/*
 * A disc card's password and price go in the mod's top-level "passwords" table, as the FM Editor
 * writes them (tools/pc/fm_editor/manifest.py build_passwords) and the game reads them (tables.c
 * read_passwords). The script is the only place that decides which entry of the file is a card's
 * (editor/project.lua reads it as the game does, "all" first, then the card's own in the file's
 * order): it hands each edit the card, its disc name and the exact key texts the file names it
 * under, and C looks for those texts and no others (as it does for the pools).
 *
 * Every other entry of the table is kept as it was, byte for byte, in its order, and so are the
 * members of an edited entry that the edit did not change. A changed member goes from every entry
 * of the card, and the new one is written in its last entry (the game applies the last one), which
 * is made when the card has none. An entry left with nothing is taken out.
 */

static const ModProjectPassword *password_edit_of(const ModProject *project, const char *written)
{
    int i, j;
    for (i = 0; i < project->password_count; i++) {
        const ModProjectPassword *edit = &project->passwords[i];
        for (j = 0; j < edit->key_count; j++) {
            if (edit->keys[j] && strcmp(edit->keys[j], written) == 0) return edit;
        }
    }
    return NULL;
}

/* Whether `name` is a member an edit changes: its password (when it sets or takes one out) or its
 * price (when it sets one: "starchips" and "starchips_percent"). */
static int password_member(const ModProjectPassword *edit, const char *name)
{
    if (edit->password_set && strcmp(name, "password") == 0) return 1;
    return edit->price_set && (strcmp(name, "starchips") == 0 || strcmp(name, "starchips_percent") == 0);
}

/* The members of an entry after the edit, and how many. The card's last entry takes it, the password where it stands or at
 * the end, the price at the end; an earlier one only loses the members changed. */
static int add_password_entry(JsonText *out, const JsonValue *entry, const ModProjectPassword *edit, int last)
{
    const JsonValue *member;
    int first = 1, count = 0, password = last && edit->password_set && edit->password;
    JsonText_Add(out, "{");
    for (member = Json_TypeOf(entry) == JSON_OBJECT ? Json_At(entry, 0) : NULL; member; member = Json_Next(member)) {
        const char *name = Json_Name(member) ? Json_Name(member) : "";
        if (!password_member(edit, name)) add_member(out, &first, name, member);
        else if (password && strcmp(name, "password") == 0) {
            add_string_member(out, &first, "password", edit->password);
            password = 0;
        } else continue;
        count++;
    }
    if (password) { add_string_member(out, &first, "password", edit->password); count++; }
    if (last && edit->price_set && edit->price >= 0) { add_number_member(out, &first, "starchips", edit->price); count++; }
    JsonText_Add(out, "}");
    return count;
}

static int passwords_edited(const ModProject *project)
{
    return project->password_count > 0;
}

/* Whether `member` is the last entry of its card in the file: the one the edits are written in. */
static int last_password_entry(const ModProject *project, const JsonValue *member)
{
    const ModProjectPassword *edit = password_edit_of(project, Json_Name(member) ? Json_Name(member) : "");
    const JsonValue *each;
    if (!edit) return 0;
    for (each = Json_Next(member); each; each = Json_Next(each)) {
        if (password_edit_of(project, Json_Name(each) ? Json_Name(each) : "") == edit) return 0;
    }
    return 1;
}

/* The "passwords" table: its entries in place, each edited one written with its edit (and taken out
 * when nothing is left of it), then an entry for each edited card the file does not name. 0 when
 * there is nothing to write (no old table and no edit). */
static int add_passwords(JsonText *out, int *first, const JsonValue *value, const ModProject *project)
{
    JsonText text = {0};
    const JsonValue *member;
    int inner = 1, i, any = 0;
    JsonText_Add(&text, "{");
    for (member = Json_TypeOf(value) == JSON_OBJECT ? Json_At(value, 0) : NULL; member; member = Json_Next(member)) {
        const char *name = Json_Name(member) ? Json_Name(member) : "";
        const ModProjectPassword *edit = password_edit_of(project, name);
        if (!edit) {
            add_member(&text, &inner, name, member);
            any = 1;
            continue;
        }
        {
            /* An entry with nothing left is taken out: an empty object would still be an entry. */
            JsonText one = {0};
            int wrote = add_password_entry(&one, member, edit, last_password_entry(project, member));
            if (one.failed) text.failed = 1;
            if (wrote > 0) {
                add_comma(&text, &inner);
                JsonText_String(&text, name);
                JsonText_Add(&text, ": ");
                JsonText_Add(&text, one.text);
                any = 1;
            }
            JsonText_Free(&one);
        }
    }
    for (i = 0; i < project->password_count; i++) {
        const ModProjectPassword *edit = &project->passwords[i];
        int named = 0, j;
        for (j = 0; j < edit->key_count; j++) {
            for (member = Json_TypeOf(value) == JSON_OBJECT ? Json_At(value, 0) : NULL; member && edit->keys[j];
                 member = Json_Next(member)) {
                const char *name = Json_Name(member) ? Json_Name(member) : "";
                if (strcmp(name, edit->keys[j]) == 0) named = 1;
            }
        }
        if (named) continue;
        /* The card is named under none of its texts: a new entry, under its first key (its disc name),
         * with the edit's members only (the empty price is no member). */
        {
            JsonText one = {0};
            int wrote = add_password_entry(&one, NULL, edit, 1);
            if (one.failed) text.failed = 1;
            if (wrote > 0) {
                add_comma(&text, &inner);
                JsonText_String(&text, edit->key_count > 0 ? edit->keys[0] : "");
                JsonText_Add(&text, ": ");
                JsonText_Add(&text, one.text);
                any = 1;
            }
            JsonText_Free(&one);
        }
    }
    JsonText_Add(&text, "}");
    if (text.failed) out->failed = 1;
    if (!any && !(value && Json_Count(value) == 0)) { /* nothing left of it; an empty one that was there stays */
        JsonText_Free(&text);
        return 0;
    }
    add_comma(out, first);
    JsonText_String(out, "passwords");
    JsonText_Add(out, ": ");
    JsonText_Add(out, text.text ? text.text : "{}");
    JsonText_Free(&text);
    return 1;
}

/* The tables the editor changed that the file does not have. */
static void add_missing_tables(JsonText *out, int *first, const ModProject *project, int *present,
                               JsonDocument *const *bodies)
{
    int table;
    for (table = 0; table < TABLE_COUNT; table++) {
        if (present[table] || !table_edited(project, table)) continue;
        add_table(out, first, table_names[table], NULL, table, project, bodies);
        present[table] = 1;
    }
}

int ModProject_Merge(const char *old, const ModProject *project, JsonText *out, char *why, size_t why_size)
{
    JsonDocument *old_doc = NULL, *merged_doc = NULL, **docs = NULL, **bodies = NULL, **added_docs = NULL;
    JsonDocument **equip_docs = NULL, **ritual_bodies = NULL, **duelist_entries = NULL, **member_docs = NULL;
    const JsonValue *root = NULL, *cards = NULL, *member;
    Entry *entries = NULL;
    Item *items = NULL;
    JsonText compact = {0};
    char error[256], message[320];
    int count = project && project->count > 0 ? project->count : 0;
    int pool_count = project && project->pool_count > 0 ? project->pool_count : 0;
    int equip_count = project && project->equip_count > 0 ? project->equip_count : 0;
    int ritual_count = project && project->ritual_count > 0 ? project->ritual_count : 0;
    int duelist_count = project && project->duelist_count > 0 ? project->duelist_count : 0;
    int password_count = project && project->password_count > 0 ? project->password_count : 0;
    int member_count = project && project->member_count > 0 ? project->member_count : 0;
    int added_count = project && project->added_count > 0 ? project->added_count : 0;
    int entry_count = 0, item_count = 0, i, j, has_cards = 0, ok = 0, first, any_fields = 0;
    int fusions_present = 0, equips_present = 0, rituals_present = 0, duelists_present = 0, passwords_present = 0;
    int tables_present[TABLE_COUNT] = { 0, 0 }, tables_exist[TABLE_COUNT] = { 0, 0 };

    if (!project || !out) return fail(why, why_size, "no project");
    for (i = 0; i < (project->equip_steps ? project->equip_step_count : 0); i++) {
        const ModProjectEquipStep *step = &project->equip_steps[i];
        if (step->at < 0 || (step->at == 0 && (step->card < 1 || step->card > 722 || !step->change || !step->points)))
            return fail(why, why_size, "an equip's bonus has no card");
    }
    docs = calloc((size_t)(count > 0 ? count : 1), sizeof *docs);
    bodies = calloc((size_t)(pool_count > 0 ? pool_count : 1), sizeof *bodies);
    equip_docs = calloc((size_t)(equip_count > 0 ? equip_count : 1), sizeof *equip_docs);
    ritual_bodies = calloc((size_t)(ritual_count > 0 ? ritual_count : 1), sizeof *ritual_bodies);
    duelist_entries = calloc((size_t)(duelist_count > 0 ? duelist_count : 1), sizeof *duelist_entries);
    member_docs = calloc((size_t)(member_count > 0 ? member_count : 1), sizeof *member_docs);
    added_docs = calloc((size_t)(added_count > 0 ? added_count : 1), sizeof *added_docs);
    if (!docs || !bodies || !equip_docs || !ritual_bodies || !duelist_entries || !member_docs || !added_docs) {
        fail(why, why_size, "out of memory");
        goto done;
    }
    for (i = 0; i < duelist_count; i++) {
        const ModProjectDuelist *edit = &project->duelists[i];
        if (edit->place < 0) {
            snprintf(message, sizeof message, "duelist edit %d has no place", i + 1);
            fail(why, why_size, message);
            goto done;
        }
        if (!edit->present || edit->place) continue;
        duelist_entries[i] = Json_Parse(edit->entry ? edit->entry : "{}", error, sizeof error);
        if (!duelist_entries[i]) {
            snprintf(message, sizeof message, "an added duelist: %s", error);
            fail(why, why_size, message);
            goto done;
        }
        if (Json_TypeOf(Json_Root(duelist_entries[i])) != JSON_OBJECT) {
            fail(why, why_size, "an added duelist is not an object");
            goto done;
        }
    }
    for (i = 0; i < ritual_count; i++) {
        const char *body = project->rituals[i].body ? project->rituals[i].body : "{}";
        if (project->rituals[i].card < 1 || (project->rituals[i].card > 722 && !own_has(project, project->rituals[i].card))) {
            snprintf(message, sizeof message, "ritual card %d is not 1 to 722 and no card of the mod's own",
                     project->rituals[i].card);
            fail(why, why_size, message);
            goto done;
        }
        ritual_bodies[i] = Json_Parse(body, error, sizeof error);
        if (!ritual_bodies[i]) {
            snprintf(message, sizeof message, "ritual %d's body: %s", project->rituals[i].card, error);
            fail(why, why_size, message);
            goto done;
        }
        if (Json_TypeOf(Json_Root(ritual_bodies[i])) != JSON_OBJECT) {
            snprintf(message, sizeof message, "ritual %d's body is not an object", project->rituals[i].card);
            fail(why, why_size, message);
            goto done;
        }
    }
    for (i = 0; i < pool_count; i++) {
        const char *body = project->pools[i].body ? project->pools[i].body : "{}";
        bodies[i] = Json_Parse(body, error, sizeof error);
        if (!bodies[i]) {
            pool_prefix(message, sizeof message, &project->pools[i]);
            snprintf(message + strlen(message), sizeof message - strlen(message), "the body: %s", error);
            fail(why, why_size, message);
            goto done;
        }
        if (!check_pool(&project->pools[i], bodies[i], why, why_size)) goto done;
    }
    for (i = 0; i < count; i++) {
        const char *fields = project->cards[i].fields ? project->cards[i].fields : "{}";
        const JsonValue *field_root, *key;
        if (project->cards[i].id < 1 || project->cards[i].id > 722) {
            snprintf(message, sizeof message, "card %d is not 1 to 722", project->cards[i].id);
            fail(why, why_size, message);
            goto done;
        }
        docs[i] = Json_Parse(fields, error, sizeof error);
        if (!docs[i]) {
            snprintf(message, sizeof message, "card %d fields: %s", project->cards[i].id, error);
            fail(why, why_size, message);
            goto done;
        }
        field_root = Json_Root(docs[i]);
        if (Json_TypeOf(field_root) != JSON_OBJECT) {
            snprintf(message, sizeof message, "card %d fields are not an object", project->cards[i].id);
            fail(why, why_size, message);
            goto done;
        }
        for (key = Json_At(field_root, 0); key; key = Json_Next(key)) {
            if (!is_field(Json_Name(key) ? Json_Name(key) : "")) {
                snprintf(message, sizeof message, "card %d has an unknown field \"%s\"", project->cards[i].id,
                         Json_Name(key) ? Json_Name(key) : "");
                fail(why, why_size, message);
                goto done;
            }
        }
        if (card_fields(docs, i) > 0) any_fields = 1;
    }
    /* The equip entries the editor set: each a card of the disc's, or the mod's own (723 up), its body an
     * object. */
    for (i = 0; i < equip_count; i++) {
        const ModProjectEquip *edit = &project->equips[i];
        if (edit->card < 1 || (edit->card > 722 && !own_has(project, edit->card))) {
            snprintf(message, sizeof message, "equip card %d is not 1 to 722 and no card of the mod's own", edit->card);
            fail(why, why_size, message);
            goto done;
        }
        if (!edit->present) continue;
        equip_docs[i] = Json_Parse(edit->body ? edit->body : "{}", error, sizeof error);
        if (!equip_docs[i]) {
            snprintf(message, sizeof message, "equip card %d body: %s", edit->card, error);
            fail(why, why_size, message);
            goto done;
        }
        if (Json_TypeOf(Json_Root(equip_docs[i])) != JSON_OBJECT) {
            snprintf(message, sizeof message, "equip card %d body is not an object", edit->card);
            fail(why, why_size, message);
            goto done;
        }
    }
    for (i = 0; i < member_count; i++) {
        const ModProjectMember *edit = &project->members[i];
        for (j = 0; edit->name && ModProject_Members[j] && strcmp(ModProject_Members[j], edit->name); j++) {}
        if (!edit->name || !ModProject_Members[j] || member_edit(project, edit->name) != i) {
            snprintf(message, sizeof message, "\"%.60s\" is no member of mod.json the editor writes, or is there twice",
                     edit->name ? edit->name : "");
            fail(why, why_size, message);
            goto done;
        }
        if (edit->json && !(member_docs[i] = Json_Parse(edit->json, error, sizeof error))) {
            snprintf(message, sizeof message, "\"%s\" is not valid JSON: %.200s", edit->name, error);
            fail(why, why_size, message);
            goto done;
        }
    }
    /* The password edits: each a card of the disc's, a price of -1 (take it out) or 0 to 999999, and
     * a password of digits. */
    for (i = 0; i < password_count; i++) {
        const ModProjectPassword *edit = &project->passwords[i];
        int j;
        if (edit->card < 1 || edit->card > 722) {
            snprintf(message, sizeof message, "password card %d is not 1 to 722", edit->card);
            fail(why, why_size, message);
            goto done;
        }
        if (edit->price_set && (edit->price < -1 || edit->price > 999999)) {
            snprintf(message, sizeof message, "card %d's price is not 0 to 999999: %ld", edit->card, edit->price);
            fail(why, why_size, message);
            goto done;
        }
        if (edit->password_set && edit->password) {
            size_t length = strlen(edit->password);
            if (length > 8 || strspn(edit->password, "0123456789") != length) {
                snprintf(message, sizeof message, "card %d's password is up to 8 digits", edit->card);
                fail(why, why_size, message);
                goto done;
            }
        }
        for (j = 0; j < edit->key_count; j++) {
            if (!edit->keys[j]) {
                snprintf(message, sizeof message, "card %d has a key that is no text", edit->card);
                fail(why, why_size, message);
                goto done;
            }
        }
    }
    /* The cards the mod adds: a key of the file's kind, once, and fields of the editor's. */
    for (i = 0; i < added_count; i++) {
        const ModProjectAdded *edit = &project->added[i];
        const JsonValue *field_root, *key;
        size_t length = edit->key ? strlen(edit->key) : 0;
        if (!edit->key || !*edit->key || length > 80 ||
            strspn(edit->key, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != length) {
            snprintf(message, sizeof message, "added card \"%.80s\": its key is empty, over 80 letters, or has another",
                     edit->key ? edit->key : "");
            fail(why, why_size, message);
            goto done;
        }
        for (j = 0; j < i; j++) {
            if (strcmp(project->added[j].key, edit->key) == 0) {
                snprintf(message, sizeof message, "added card \"%s\" is there twice", edit->key);
                fail(why, why_size, message);
                goto done;
            }
        }
        added_docs[i] = Json_Parse(edit->fields ? edit->fields : "{}", error, sizeof error);
        if (!added_docs[i]) {
            snprintf(message, sizeof message, "added card \"%s\" fields: %s", edit->key, error);
            fail(why, why_size, message);
            goto done;
        }
        field_root = Json_Root(added_docs[i]);
        if (Json_TypeOf(field_root) != JSON_OBJECT) {
            snprintf(message, sizeof message, "added card \"%s\" fields are not an object", edit->key);
            fail(why, why_size, message);
            goto done;
        }
        for (key = Json_At(field_root, 0); key; key = Json_Next(key)) {
            if (!is_added_field(Json_Name(key) ? Json_Name(key) : "")) {
                snprintf(message, sizeof message, "added card \"%s\" has an unknown field \"%s\"", edit->key,
                         Json_Name(key) ? Json_Name(key) : "");
                fail(why, why_size, message);
                goto done;
            }
        }
    }
    /* A fusion rule's cards: disc cards 1 to 722, or the mod's own (723 up). A number above 722
     * the mod's own list has not is no card. */
    for (i = 0; i < (project->fusions ? project->fusion_count : 0); i++) {
        const ModProjectFusion *edit = &project->fusions[i];
        const int named[3] = { edit->a, edit->b, edit->result };
        int k;
        for (k = 0; k < 3; k++) {
            if (named[k] == 0) continue;
            if (named[k] > 722 && !own_has(project, named[k])) {
                snprintf(message, sizeof message, "fusion card %d is not 1 to 722 and no card of the mod's own", named[k]);
                fail(why, why_size, message);
                goto done;
            }
        }
    }
    if (old) {
        old_doc = Json_Parse(old, error, sizeof error);
        if (!old_doc) {
            snprintf(message, sizeof message, "mod.json: %s", error);
            fail(why, why_size, message);
            goto done;
        }
        root = Json_Root(old_doc);
        if (Json_TypeOf(root) != JSON_OBJECT) { fail(why, why_size, "mod.json: not an object"); goto done; }
        cards = Json_Member(root, "cards");
        if (cards && Json_TypeOf(cards) != JSON_ARRAY) {
            fail(why, why_size, "mod.json: \"cards\" is not a list");
            goto done;
        }
        /* An edit cannot be applied to a "passwords" that is no object (a list, a file's name): the
         * Save fails rather than writing the old member back as if it had. The editor locks it. */
        if (password_count > 0) {
            const JsonValue *passwords = Json_Member(root, "passwords");
            if (passwords && Json_TypeOf(passwords) != JSON_OBJECT) {
                snprintf(message, sizeof message, "mod.json: \"passwords\" is not an object (%s)",
                         Json_TypeOf(passwords) == JSON_STRING ? Json_String(passwords, "") : "a list");
                fail(why, why_size, message);
                goto done;
            }
        }
    }
    if (cards) entry_count = Json_Count(cards);
    entries = calloc((size_t)(entry_count > 0 ? entry_count : 1), sizeof *entries);
    items = calloc((size_t)(entry_count + count + added_count + 1), sizeof *items);
    if (!entries || !items) { fail(why, why_size, "out of memory"); goto done; }
    for (j = 0; j < entry_count; j++) {
        const JsonValue *value = Json_At(cards, j), *replace;
        entries[j].value = value;
        entries[j].replace = -1;
        entries[j].copy = -1;
        entries[j].card = -1;
        entries[j].added = -1;
        if (Json_TypeOf(value) != JSON_OBJECT) continue;
        replace = Json_Member(value, "replace");
        if (is_added(value)) {
            char fallback[32];
            const char *text = added_key(value, j, fallback, sizeof fallback);
            int k;
            entries[j].copy = entry_number(Json_Member(value, "copy"), project);
            for (k = 0; k < added_count; k++) {
                if (strcmp(project->added[k].key, text) == 0) entries[j].added = k;
            }
            /* One key once, for a key the editor edits: cards.c refuses the second entry of a key. Without an
             * edit both are written as they are. */
            for (k = 0; entries[j].added >= 0 && k < j; k++) {
                char other[32];
                if (!is_added(entries[k].value)) continue;
                if (strcmp(added_key(entries[k].value, k, other, sizeof other), text) != 0) continue;
                snprintf(message, sizeof message, "mod.json: two cards have the key \"%s\"", text);
                fail(why, why_size, message);
                goto done;
            }
            continue;
        }
        if (!replace) continue;
        entries[j].replace = entry_number(replace, project);
        if (entries[j].replace >= 0) entries[j].card = card_index(project, entries[j].replace);
    }
    /* A card the mod adds is a copy of a card of the disc: a new one needs its number, an edit of the file's
     * takes 0 for the file's own. */
    for (j = 0; j < added_count; j++) {
        int at = -1, k;
        if (project->added[j].removed) continue;
        for (k = 0; k < entry_count; k++) {
            if (entries[k].added == j) at = k;
        }
        if (at < 0 ? (project->added[j].copy < 1 || project->added[j].copy > 722)
                   : (project->added[j].copy != 0 && (project->added[j].copy < 1 || project->added[j].copy > 722))) {
            if (at < 0)
                snprintf(message, sizeof message, "added card \"%s\" is a copy of no card of the disc", project->added[j].key);
            else
                snprintf(message, sizeof message, "added card \"%s\" (cards[%d]) is a copy of no card of the disc",
                         project->added[j].key, at);
            fail(why, why_size, message);
            goto done;
        }
    }
    for (j = 0; j < entry_count; j++) {
        int k, last = 1, notes;
        if (entries[j].card < 0) continue;
        /* The fields go to the last entry that is more than notes, or the last one when none is: given to one of notes
         * after it, they would make it the card's entry, and the picture the other one names would be gone (cards.c). */
        notes = notes_only(entries[j].value);
        for (k = 0; k < entry_count; k++) {
            int other;
            if (k == j || entries[k].card != entries[j].card) continue;
            other = notes_only(entries[k].value);
            if (notes ? !other || k > j : !other && k > j) last = 0;
        }
        entries[j].with_fields = last && card_fields(docs, entries[j].card) > 0;
    }
    for (j = 0; j < entry_count; j++) {
        /* One of notes goes with them, which are the card's now: what is left of it would be an entry that names nothing. */
        if (entries[j].card >= 0 && !entries[j].with_fields &&
            (other_count(entries[j].value) == 0 || notes_only(entries[j].value)))
            continue;
        if (entries[j].added >= 0 && project->added[entries[j].added].removed) continue; /* the entry goes */
        if (entries[j].added >= 0) any_fields = 1; /* a file without "cards" gets the list for them */
        items[item_count].old = j;
        items[item_count].card = -1;
        items[item_count].replace = entries[j].replace;
        items[item_count].added = -1;
        item_count++;
    }
    insert_new(items, &item_count, project, docs, entries);
    /* The added cards the file has not, at the very end, in the order given. */
    for (j = 0; j < added_count; j++) {
        int k, in_file = 0;
        if (project->added[j].removed) continue;
        for (k = 0; k < entry_count; k++) {
            if (entries[k].added == j) in_file = 1;
        }
        if (in_file) continue;
        items[item_count].old = -1;
        items[item_count].card = -1;
        items[item_count].replace = -1;
        items[item_count].added = j;
        item_count++;
        any_fields = 1;
    }
    JsonText_Add(&compact, "{");
    first = 1;
    if (root) {
        for (member = Json_At(root, 0); member; member = Json_Next(member)) {
            const char *name = Json_Name(member);
            if (name && table_of(name) >= 0 && !tables_exist[table_of(name)] && first_named(root, member))
                tables_exist[table_of(name)] = 1;
        }
        for (member = Json_At(root, 0); member; member = Json_Next(member)) {
            const char *name = Json_Name(member);
            if (member == cards) { /* the first of two, as the game reads it */
                has_cards = 1;
                if (item_count == 0 && Json_Count(cards) > 0) continue;
                add_comma(&compact, &first);
                JsonText_String(&compact, "cards");
                JsonText_Add(&compact, ": ");
                add_cards(&compact, items, item_count, entries, project, docs, added_docs);
                add_missing_tables(&compact, &first, project, tables_exist, bodies);
            } else if (name && strcmp(name, "fusions") == 0 && !fusions_present && first_named(root, member)) {
                /* The editor's fusion edits go here; a second "fusions" is kept as it is. */
                fusions_present = 1;
                if (Json_TypeOf(member) == JSON_STRING) {
                    if (fusion_edited(project)) {
                        snprintf(message, sizeof message, "mod.json: \"fusions\" names a file (%s)",
                                 Json_String(member, ""));
                        fail(why, why_size, message);
                        goto done;
                    }
                    add_member(&compact, &first, name, member);
                } else if (Json_TypeOf(member) != JSON_ARRAY) {
                    fail(why, why_size, "mod.json: \"fusions\" is not a list");
                    goto done;
                } else {
                    add_fusions(&compact, &first, member, project);
                }
            } else if (name && strcmp(name, "equips") == 0 && !equips_present && first_named(root, member)) {
                /* The editor's equip edits go here; a second "equips" is kept as it is. */
                equips_present = 1;
                if (Json_TypeOf(member) == JSON_STRING) {
                    if (equips_edited(project)) {
                        snprintf(message, sizeof message, "mod.json: \"equips\" names a file (%s)",
                                 Json_String(member, ""));
                        fail(why, why_size, message);
                        goto done;
                    }
                    add_member(&compact, &first, name, member);
                } else if (Json_TypeOf(member) != JSON_ARRAY) {
                    fail(why, why_size, "mod.json: \"equips\" is not a list");
                    goto done;
                } else {
                    add_equips(&compact, &first, member, project, equip_docs);
                }
            } else if (name && strcmp(name, "rituals") == 0 && !rituals_present && first_named(root, member)) {
                /* The editor's ritual edits go here; a second "rituals" is kept as it is. */
                rituals_present = 1;
                if (Json_TypeOf(member) == JSON_STRING) {
                    if (rituals_edited(project)) {
                        snprintf(message, sizeof message, "mod.json: \"rituals\" names a file (%s)",
                                 Json_String(member, ""));
                        fail(why, why_size, message);
                        goto done;
                    }
                    add_member(&compact, &first, name, member);
                } else if (Json_TypeOf(member) != JSON_ARRAY) {
                    fail(why, why_size, "mod.json: \"rituals\" is not a list");
                    goto done;
                } else {
                    add_rituals(&compact, &first, member, project, ritual_bodies);
                }
            } else if (name && strcmp(name, "duelists") == 0 && !duelists_present && first_named(root, member)) {
                /* The editor's duelist edits go here; a second "duelists" is kept as it is. */
                duelists_present = 1;
                if (Json_TypeOf(member) != JSON_ARRAY && duelists_edited(project)) {
                    /* A file's name, or not a list: the edits cannot be applied to it. The editor locks
                     * it, so only a mistake gets here -- and the Save fails, rather than writing the old
                     * member back as if it had. */
                    snprintf(message, sizeof message, "mod.json: \"duelists\" is not a list (%s)",
                             Json_TypeOf(member) == JSON_STRING ? Json_String(member, "") : "an object");
                    fail(why, why_size, message);
                    goto done;
                }
                /* Nothing to write (no edit): the member stays as it is. */
                if (!add_duelists(&compact, &first, member, project, duelist_entries))
                    add_member(&compact, &first, name, member);
            } else if (name && strcmp(name, "name") == 0) {
                if (project->name) add_string_member(&compact, &first, "name", project->name);
                else add_member(&compact, &first, name, member);
                if (first_named(root, member)) add_missing_info(&compact, &first, project, root);
            } else if (member_edit(project, name) >= 0 && (first_named(root, member) || !member_docs[member_edit(project, name)])) {
                /* Written whole; a second member of the name is kept as it is, and goes too when it is taken out. */
                i = member_edit(project, name);
                if (member_docs[i]) add_member(&compact, &first, name, Json_Root(member_docs[i]));
            } else if (name && strcmp(name, "passwords") == 0 && !passwords_present && first_named(root, member)) {
                /* The editor's password edits go here; a second "passwords" is kept as it is. */
                passwords_present = 1;
                if (Json_TypeOf(member) != JSON_OBJECT) {
                    /* Refused above when there is an edit; with none, kept as it is. */
                    add_member(&compact, &first, name, member);
                } else {
                    add_passwords(&compact, &first, member, project);
                }
            } else if (name && info_of(name) >= 0 && info_text(project, info_of(name))) {
                const char *text = info_text(project, info_of(name));
                if (*text) add_string_member(&compact, &first, name, text);
            } else if (name && table_of(name) >= 0 && !tables_present[table_of(name)] &&
                       first_named(root, member)) {
                int table = table_of(name);
                tables_present[table] = 1;
                if (Json_TypeOf(member) == JSON_STRING) {
                    if (table_edited(project, table)) {
                        snprintf(message, sizeof message, "mod.json: \"%s\" names a file (%s)", name,
                                 Json_String(member, ""));
                        fail(why, why_size, message);
                        goto done;
                    }
                    add_member(&compact, &first, name, member);
                } else if (Json_TypeOf(member) != JSON_OBJECT) {
                    snprintf(message, sizeof message, "mod.json: \"%s\" is not an object", name);
                    fail(why, why_size, message);
                    goto done;
                } else if (!add_table(&compact, &first, name, member, table, project, bodies)) {
                    /* nothing left of it: an empty one that was there stays */
                    if (Json_Count(member) == 0) add_empty(&compact, &first, name);
                }
            } else {
                add_member(&compact, &first, name ? name : "", member);
            }
        }
        if (!Json_Member(root, "name")) {
            if (project->name) add_string_member(&compact, &first, "name", project->name);
            add_missing_info(&compact, &first, project, root);
        }
        if (!has_cards && any_fields) {
            add_comma(&compact, &first);
            JsonText_String(&compact, "cards");
            JsonText_Add(&compact, ": ");
            add_cards(&compact, items, item_count, entries, project, docs, added_docs);
        }
        /* A table that was not there goes after "cards" when there is one, else at the end. */
        if (!has_cards) add_missing_tables(&compact, &first, project, tables_exist, bodies);
        /* And the fusions after them, whether or not the file has "cards": an editor-made mod's is [] and
         * still leaves no place for them. */
        if (fusion_edited(project) && !fusions_present) add_fusions(&compact, &first, NULL, project);
        if (equips_edited(project) && !equips_present) add_equips(&compact, &first, NULL, project, equip_docs);
        if (rituals_edited(project) && !rituals_present) add_rituals(&compact, &first, NULL, project, ritual_bodies);
        if (duelists_edited(project) && !duelists_present) add_duelists(&compact, &first, NULL, project, duelist_entries);
        if (passwords_edited(project) && !passwords_present) add_passwords(&compact, &first, NULL, project);
        for (i = 0; i < member_count; i++) {
            if (member_docs[i] && !Json_Member(root, project->members[i].name))
                add_member(&compact, &first, project->members[i].name, Json_Root(member_docs[i]));
        }
    } else {
        add_string_member(&compact, &first, "id", project->id ? project->id : "");
        add_string_member(&compact, &first, "name", project->name ? project->name : "");
        if (!project->version) add_string_member(&compact, &first, "version", "1.0");
        add_missing_info(&compact, &first, project, NULL);
        add_comma(&compact, &first);
        JsonText_String(&compact, "cards");
        JsonText_Add(&compact, ": ");
        add_cards(&compact, items, item_count, entries, project, docs, added_docs);
        for (i = 0; i < TABLE_COUNT; i++) {
            if (table_edited(project, i)) add_table(&compact, &first, table_names[i], NULL, i, project, bodies);
        }
        if (fusion_edited(project)) add_fusions(&compact, &first, NULL, project);
        if (equips_edited(project)) add_equips(&compact, &first, NULL, project, equip_docs);
        if (rituals_edited(project)) add_rituals(&compact, &first, NULL, project, ritual_bodies);
        if (duelists_edited(project)) add_duelists(&compact, &first, NULL, project, duelist_entries);
        if (passwords_edited(project)) add_passwords(&compact, &first, NULL, project);
        for (i = 0; i < member_count; i++) {
            if (member_docs[i]) add_member(&compact, &first, project->members[i].name, Json_Root(member_docs[i]));
        }
    }
    JsonText_Add(&compact, "}");
    if (compact.failed) { fail(why, why_size, "out of memory"); goto done; }
    merged_doc = Json_Parse(compact.text, error, sizeof error);
    if (!merged_doc) {
        snprintf(message, sizeof message, "the merged text is not valid JSON: %.80s", compact.text ? compact.text : "");
        fail(why, why_size, message);
        goto done;
    }
    JsonText_Value(out, Json_Root(merged_doc), 0);
    JsonText_Add(out, "\n");
    if (out->failed) { fail(why, why_size, "out of memory"); goto done; }
    ok = 1;
done:
    JsonText_Free(&compact);
    if (merged_doc) Json_Free(merged_doc);
    if (old_doc) Json_Free(old_doc);
    for (i = 0; i < count; i++) {
        if (docs && docs[i]) Json_Free(docs[i]);
    }
    for (i = 0; i < pool_count; i++) {
        if (bodies && bodies[i]) Json_Free(bodies[i]);
    }
    for (i = 0; member_docs && i < member_count; i++) Json_Free(member_docs[i]);
    free(member_docs);
    for (i = 0; added_docs && i < added_count; i++) Json_Free(added_docs[i]);
    free(added_docs);
    for (i = 0; i < equip_count; i++) {
        if (equip_docs && equip_docs[i]) Json_Free(equip_docs[i]);
    }
    for (i = 0; i < ritual_count; i++) {
        if (ritual_bodies && ritual_bodies[i]) Json_Free(ritual_bodies[i]);
    }
    for (i = 0; i < duelist_count; i++) {
        if (duelist_entries && duelist_entries[i]) Json_Free(duelist_entries[i]);
    }
    free(docs);
    free(bodies);
    free(equip_docs);
    free(ritual_bodies);
    free(duelist_entries);
    free(entries);
    free(items);
    return ok;
}
