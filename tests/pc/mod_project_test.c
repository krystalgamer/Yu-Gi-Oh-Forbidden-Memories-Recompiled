/* Tests for ModProject_Merge (mod_project.h). */
#include "pc/compat/fs.h"
#include "pc/mods/mod_project.h"
#include "pc/mods/json_write.h"
#include <stdio.h>
#include <string.h>

static int named(const char *name)
{
    if (strcmp(name, "Blue-Eyes") == 0) return 3;
    if (strcmp(name, "Caf\u00e9") == 0) return 12;
    return 0;
}

static int failures;

/* A list of key texts as the script gives them, ending with NULL (the edit counts them). */
#define KEYS(...) (const char *const[]){ __VA_ARGS__, NULL }

/* One pool edit as the editor's script hands it to C: `own` the file's key texts for the duelist, in
 * the file's order (NULL: none, so the edit's entry is appended under the stock name), and `also` the
 * entries of others that reach it too ("all"). Both end with NULL. */
static ModProjectPool pool_edit(const char *key, const char *duelist, const char *pool, const char *body,
                                const char *const *own, const char *const *also)
{
    ModProjectPool edit = { .key = key, .duelist = duelist, .pool = pool, .body = body, .own = own, .also = also };
    /* The lists end with NULL, but KEYS makes a temporary: one read here is all they get. */
    while (own && own[edit.own_count]) edit.own_count++;
    while (also && also[edit.also_count]) edit.also_count++;
    return edit;
}

/* Merges `old` with `cards` (and no pool) and compares the text, written out in full, with `expected`. */
static void check(const char *what, const char *old, const ModProjectCard *cards, int count, const char *name,
                  const char *expected)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    int ok;
    project.id = "mod";
    project.name = name;
    project.cards = cards;
    project.count = count;
    project.card_named = named;
    project.pools = NULL;
    project.pool_count = 0;
    ok = ModProject_Merge(old, &project, &out, why, sizeof why);
    if (!ok) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
    } else if (!out.text || strcmp(out.text, expected) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, out.text ? out.text : "(null)", expected);
        failures++;
    } else {
        JsonText again = {0};
        if (!ModProject_Merge(out.text, &project, &again, why, sizeof why) || strcmp(again.text, out.text) != 0) {
            printf("FAIL %s: merging again changed the text\n", what);
            failures++;
        }
        JsonText_Free(&again);
    }
    JsonText_Free(&out);
}

/* Merges `old` with some added cards and compares the text with `expected`, then merges again. */
static void check_added(const char *what, const char *old, const ModProjectAdded *added, int added_count,
                        const char *expected)
{
    ModProject project = {0};
    JsonText out = {0}, again = {0};
    char why[256] = "";
    project.id = "mod";
    project.name = NULL;
    project.card_named = named;
    project.added = added;
    project.added_count = added_count;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
    } else if (!out.text || strcmp(out.text, expected) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, out.text ? out.text : "(null)", expected);
        failures++;
    } else if (!ModProject_Merge(out.text, &project, &again, why, sizeof why) || strcmp(again.text, out.text) != 0) {
        printf("FAIL %s: merging again changed the text\n", what);
        failures++;
    }
    JsonText_Free(&again);
    JsonText_Free(&out);
}

/* The same with one card edit as well. */
static void check_added_card(const char *what, const char *old, const ModProjectCard *card,
                             const ModProjectAdded *added, int added_count, const char *expected)
{
    ModProject project = {0};
    JsonText out = {0}, again = {0};
    char why[256] = "";
    project.id = "mod";
    project.name = NULL;
    project.card_named = named;
    project.cards = card;
    project.count = 1;
    project.added = added;
    project.added_count = added_count;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
    } else if (!out.text || strcmp(out.text, expected) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, out.text ? out.text : "(null)", expected);
        failures++;
    } else if (!ModProject_Merge(out.text, &project, &again, why, sizeof why) || strcmp(again.text, out.text) != 0) {
        printf("FAIL %s: merging again changed the text\n", what);
        failures++;
    }
    JsonText_Free(&again);
    JsonText_Free(&out);
}

/* Whether a merge with these added cards is refused, with `part` in the reason. */
static void refuse_added(const char *what, const char *old, const ModProjectAdded *added, int added_count,
                         const char *part)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.name = NULL;
    project.card_named = named;
    project.added = added;
    project.added_count = added_count;
    if (ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: accepted\n", what);
        failures++;
    } else if (!strstr(why, part)) {
        printf("FAIL %s: wrong reason (%s), wanted \"%s\"\n", what, why, part);
        failures++;
    }
    JsonText_Free(&out);
}

/* The cards a mod adds: new ones, edits of the file's by key, and removals. */
static void added_tests(void)
{
    /* A new card goes at the very end of "cards", after everything the file and the card edits have. */
    static const ModProjectCard four[] = { { 4, "{\"name\": \"Four\"}" } };
    static const ModProjectAdded dragon[] = { { "dragon", 3, "{\"name\": \"Dragon\", \"attack\": 1200}", 0 } };
    check_added_card("an added card goes last", "{\"cards\": [{\"replace\": 4, \"title\": \"x\"}]}", four, dragon, 1,
                     "{\n    \"cards\": [\n        {\"replace\": 4, \"name\": \"Four\", \"title\": \"x\"},\n"
                     "        {\"copy\": 3, \"id\": \"dragon\", \"name\": \"Dragon\", \"attack\": 1200}\n    ]\n}\n");
    /* A file with no "cards" gets the list, as for a changed card. */
    static const ModProjectAdded elf[] = { { "elf", 2, "{}", 0 } };
    check_added("cards made for an added card", "{\"id\": \"m\"}", elf, 1,
                "{\n    \"id\": \"m\",\n    \"cards\": [{\"copy\": 2, \"id\": \"elf\"}]\n}\n");
    static const ModProjectAdded knight[] = { { "knight", 1, "{\"name\": \"Knight\"}", 0 } };
    check_added("a new mod's added card", NULL, knight, 1,
                "{\n    \"id\": \"mod\",\n    \"name\": \"\",\n    \"version\": \"1.0\",\n    \"cards\": "
                "[{\"copy\": 1, \"id\": \"knight\", \"name\": \"Knight\"}]\n}\n");
    /* Two new ones in the order given. */
    static const ModProjectAdded pair[] = { { "a", 1, "{}", 0 }, { "b", 2, "{}", 0 } };
    check_added("two added cards keep their order", "{\"cards\": []}", pair, 2,
                "{\n    \"cards\": [{\"copy\": 1, \"id\": \"a\"}, {\"copy\": 2, \"id\": \"b\"}]\n}\n");
    /* An edit by its "id": the other members stay, in their order, and a field it leaves out goes. */
    static const ModProjectAdded hero[] = { { "h", 0, "{\"name\": \"N\"}", 0 } };
    check_added("an added card edited by its id",
                "{\"cards\": [{\"id\": \"h\", \"copy\": 3, \"name\": \"Old\", \"count\": 2, "
                "\"variant_permille\": 5, \"finish\": \"f\", \"xyz\": 1}]}", hero, 1,
                "{\n    \"cards\": [{\"copy\": 3, \"id\": \"h\", \"name\": \"N\", \"count\": 2, "
                "\"variant_permille\": 5, \"finish\": \"f\", \"xyz\": 1}]\n}\n");
    static const ModProjectAdded drop_attack[] = { { "s", 0, "{\"name\": \"New\"}", 0 } };
    check_added("a field the edit leaves out goes", "{\"cards\": [{\"id\": \"s\", \"copy\": 1, \"name\": \"Old\", "
                "\"attack\": 5}]}", drop_attack, 1,
                "{\n    \"cards\": [{\"copy\": 1, \"id\": \"s\", \"name\": \"New\"}]\n}\n");
    /* An edit by "entry-<index>", of an entry with no "id" that does not move: no id is written. */
    static const ModProjectAdded by_place[] = { { "entry-1", 0, "{\"name\": \"B\"}", 0 } };
    check_added("an entry without an id edited by its place",
                "{\"cards\": [{\"copy\": 5, \"finish\": \"a\"}, {\"copy\": 6, \"title\": \"b\"}]}", by_place, 1,
                "{\n    \"cards\": [{\"copy\": 5, \"finish\": \"a\"}, {\"copy\": 6, \"name\": \"B\", "
                "\"title\": \"b\"}]\n}\n");
    /* The same when a disc card's new entry comes before them: each old place is written once as its id. */
    static const ModProjectCard disc_four[] = { { 4, "{\"attack\": 100}" } };
    check_added_card("a moved entry without an id keeps its place",
                     "{\"cards\": [{\"copy\": 5, \"finish\": \"a\"}, {\"copy\": 6, \"title\": \"b\"}]}", disc_four,
                     by_place, 1,
                     "{\n    \"cards\": [\n        {\"replace\": 4, \"attack\": 100},\n        {\"copy\": 5, "
                     "\"id\": \"entry-0\", \"finish\": \"a\"},\n        {\"copy\": 6, \"id\": \"entry-1\", "
                     "\"name\": \"B\", \"title\": \"b\"}\n    ]\n}\n");
    /* Any text that is not empty is a key, "007" too. */
    static const ModProjectAdded digits[] = { { "007", 0, "{\"name\": \"y\"}", 0 } };
    check_added("\"007\" is a key", "{\"cards\": [{\"id\": \"007\", \"copy\": 2, \"finish\": \"x\"}]}", digits, 1,
                "{\n    \"cards\": [{\"copy\": 2, \"id\": \"007\", \"name\": \"y\", \"finish\": \"x\"}]\n}\n");
    /* A "copy" written as a name: kept when the edit's copy is 0 or the same card, written when it is another. */
    static const ModProjectAdded keep_copy[] = { { "n", 0, "{}", 0 } };
    check_added("a name kept with copy 0", "{\"cards\": [{\"id\": \"n\", \"copy\": \"Blue-Eyes\"}]}", keep_copy, 1,
                "{\n    \"cards\": [{\"copy\": \"Blue-Eyes\", \"id\": \"n\"}]\n}\n");
    static const ModProjectAdded same_copy[] = { { "n", 3, "{}", 0 } };
    check_added("a name kept when the number is the same", "{\"cards\": [{\"id\": \"n\", \"copy\": \"Blue-Eyes\"}]}",
                same_copy, 1, "{\n    \"cards\": [{\"copy\": \"Blue-Eyes\", \"id\": \"n\"}]\n}\n");
    static const ModProjectAdded other_copy[] = { { "n", 5, "{}", 0 } };
    check_added("another copy is written as a number", "{\"cards\": [{\"id\": \"n\", \"copy\": \"Blue-Eyes\"}]}",
                other_copy, 1, "{\n    \"cards\": [{\"copy\": 5, \"id\": \"n\"}]\n}\n");
    /* Removed: the entry goes, and the next one without an id gets its old place as its id. */
    static const ModProjectAdded away[] = { { "gone", 0, "{}", 1 } };
    check_added("an added card removed", "{\"cards\": [{\"id\": \"gone\", \"copy\": 1}, {\"copy\": 2, "
                "\"finish\": \"b\"}]}", away, 1,
                "{\n    \"cards\": [{\"copy\": 2, \"id\": \"entry-1\", \"finish\": \"b\"}]\n}\n");
    static const ModProjectAdded not_there[] = { { "nope", 0, "{}", 1 } };
    check_added("a removal of nothing changes nothing", "{\"id\": \"m\", \"cards\": [{\"id\": \"x\", \"copy\": 1}]}",
                not_there, 1, "{\n    \"id\": \"m\",\n    \"cards\": [{\"id\": \"x\", \"copy\": 1}]\n}\n");
    check_added("a removal alone makes no cards list", "{\"id\": \"m\"}", not_there, 1, "{\n    \"id\": \"m\"\n}\n");
    /* Two entries with one key, no edit of it: both stay as they are. */
    static const ModProjectAdded other[] = { { "other", 0, "{\"name\": \"z\"}", 0 } };
    check_added("two entries of one key stay when it is not edited",
                "{\"cards\": [{\"id\": \"k\", \"copy\": 1, \"finish\": \"a\"}, {\"id\": \"k\", \"copy\": 2, "
                "\"finish\": \"b\"}, {\"id\": \"other\", \"copy\": 3}]}", other, 1,
                "{\n    \"cards\": [\n        {\"id\": \"k\", \"copy\": 1, \"finish\": \"a\"},\n        "
                "{\"id\": \"k\", \"copy\": 2, \"finish\": \"b\"},\n        {\"copy\": 3, \"id\": \"other\", "
                "\"name\": \"z\"}\n    ]\n}\n");
    /* What is refused: a bad key, a key twice, a copy that is no card, bad fields, a key the file has twice. */
    static const ModProjectAdded empty_key[] = { { "", 1, "{}", 0 } };
    static const ModProjectAdded long_key[] = { { "012345678901234567890123456789012345678901234567890123456789"
                                                  "012345678901234567890123456789", 1, "{}", 0 } };
    static const ModProjectAdded odd_key[] = { { "a b", 1, "{}", 0 } };
    static const ModProjectAdded twice[] = { { "dup", 1, "{}", 0 }, { "dup", 2, "{}", 0 } };
    static const ModProjectAdded no_copy[] = { { "x", 0, "{}", 0 } };
    static const ModProjectAdded high_copy[] = { { "x", 723, "{}", 0 } };
    static const ModProjectAdded list_fields[] = { { "x", 1, "[1]", 0 } };
    static const ModProjectAdded odd_field[] = { { "x", 1, "{\"colour\": \"red\"}", 0 } };
    static const ModProjectAdded edit_key[] = { { "k", 0, "{}", 0 } };
    static const ModProjectAdded edit_copy[] = { { "k", 900, "{}", 0 } };
    refuse_added("an empty key", "{}", empty_key, 1, "its key");
    refuse_added("a key over 80 letters", "{}", long_key, 1, "its key");
    refuse_added("a key with another letter", "{}", odd_key, 1, "its key");
    refuse_added("a key twice", "{}", twice, 2, "is there twice");
    refuse_added("a new card with no copy", "{}", no_copy, 1, "is a copy of no card");
    refuse_added("a new card with a copy past the disc", "{}", high_copy, 1, "is a copy of no card");
    refuse_added("fields that are not an object", "{}", list_fields, 1, "are not an object");
    refuse_added("an unknown field", "{}", odd_field, 1, "unknown field");
    refuse_added("a key the file has twice", "{\"cards\": [{\"id\": \"k\", \"copy\": 1}, {\"id\": \"k\", "
                 "\"copy\": 2}]}", edit_key, 1, "two cards have the key");
    refuse_added("an edit with a copy past the disc", "{\"cards\": [{\"id\": \"k\", \"copy\": 1}]}", edit_copy, 1,
                 "is a copy of no card");
}

/* The same of a mod's own texts, with no card. */
static void check_info(const char *what, const char *old, const char *name, const char *author, const char *version,
                       const char *description, const char *expected)
{
    ModProject project = {0};
    JsonText out = {0}, again = {0};
    char why[256] = "";
    project.id = "mod";
    project.name = name;
    project.author = author;
    project.version = version;
    project.description = description;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why) || strcmp(out.text, expected) != 0 ||
        !ModProject_Merge(out.text, &project, &again, why, sizeof why) || strcmp(again.text, out.text) != 0) {
        printf("FAIL %s: %s\n--- got ---\n%s\n--- want ---\n%s\n", what, why, out.text ? out.text : "(null)", expected);
        failures++;
    }
    JsonText_Free(&out);
    JsonText_Free(&again);
}

static void refuse(const char *what, const char *old, const ModProjectCard *cards, int count)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.name = NULL;
    project.cards = cards;
    project.count = count;
    project.card_named = named;
    project.pools = NULL;
    project.pool_count = 0;
    if (ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: accepted\n", what);
        failures++;
    } else if (!strstr(why, "mod.json") && !strstr(why, "card")) {
        printf("FAIL %s: unclear reason (%s)\n", what, why);
        failures++;
    }
    JsonText_Free(&out);
}

/* Merges `old` with some pool edits and compares the text with `expected`, then merges again. */
static void check_pools(const char *what, const char *old, const ModProjectPool *pools, int pool_count,
                        const char *expected)
{
    ModProject project = {0};
    JsonText out = {0}, again = {0};
    char why[256] = "";
    project.id = "mod";
    project.name = NULL;
    project.cards = NULL;
    project.count = 0;
    project.card_named = named;
    project.pools = pools;
    project.pool_count = pool_count;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
    } else if (!out.text || strcmp(out.text, expected) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, out.text ? out.text : "(null)", expected);
        failures++;
    } else if (!ModProject_Merge(out.text, &project, &again, why, sizeof why) ||
               strcmp(again.text, out.text) != 0) {
        printf("FAIL %s: merging again changed the text\n%s--- again ---\n%s", what, out.text,
               again.text ? again.text : "(null)");
        failures++;
    }
    JsonText_Free(&again);
    JsonText_Free(&out);
}

/* Whether a merge with these pool edits is refused, with a reason. */
static void refuse_pools(const char *what, const char *old, const ModProjectPool *pools, int pool_count)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.name = NULL;
    project.cards = NULL;
    project.count = 0;
    project.card_named = named;
    project.pools = pools;
    project.pool_count = pool_count;
    if (ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: accepted\n", what);
        failures++;
    } else if (!why[0]) {
        printf("FAIL %s: no reason\n", what);
        failures++;
    }
    JsonText_Free(&out);
}

/* The mod's own cards, for the fusion tests that have some (NULL: none), set by each of them. */
static const ModProjectOwn *test_own;
static int test_own_count;

static void check_fusions(const char *what, const char *old, const ModProjectFusion *fusions, int fusion_count,
                          const int *removed, int removed_count, const char *name, const char *expected)
{
    ModProject project = {0};
    JsonText out = {0}, again = {0};
    char why[256] = "";
    project.id = "mod";
    project.name = name;
    project.cards = NULL;
    project.count = 0;
    project.card_named = named;
    project.pools = NULL;
    project.pool_count = 0;
    project.fusions = fusions;
    project.fusion_count = fusion_count;
    project.fusion_removed = removed;
    project.fusion_removed_count = removed_count;
    project.own = test_own;
    project.own_count = test_own_count;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
    } else if (!out.text || strcmp(out.text, expected) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, out.text ? out.text : "(null)", expected);
        failures++;
    } else if (!ModProject_Merge(out.text, &project, &again, why, sizeof why) ||
               strcmp(again.text, out.text) != 0) {
        printf("FAIL %s: merging again changed the text\n", what);
        failures++;
    }
    JsonText_Free(&again);
    JsonText_Free(&out);
}

/* Whether a merge with fusion edits is refused, with a reason. */
static void refuse_fusions(const char *what, const char *old, const ModProjectFusion *fusions, int fusion_count,
                           const int *removed, int removed_count)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.name = NULL;
    project.cards = NULL;
    project.count = 0;
    project.card_named = named;
    project.pools = NULL;
    project.pool_count = 0;
    project.fusions = fusions;
    project.fusion_count = fusion_count;
    project.fusion_removed = removed;
    project.fusion_removed_count = removed_count;
    project.own = test_own;
    project.own_count = test_own_count;
    if (ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: accepted\n", what);
        failures++;
    } else if (!why[0]) {
        printf("FAIL %s: no reason\n", what);
        failures++;
    } else if (out.text) {
        printf("FAIL %s: wrote a text though it refused\n", what);
        failures++;
    }
    JsonText_Free(&out);
}

/* Merges `old` with ritual edits and compares the text with `expected`. The body is the entry's
 * members after "card", as editor_data.c's collect_rituals makes it. */
static void check_rituals(const char *what, const char *old, const ModProjectRitual *rituals, int ritual_count,
                          const char *expected)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.card_named = named;
    project.rituals = rituals;
    project.ritual_count = ritual_count;
    project.own = test_own;
    project.own_count = test_own_count;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
    } else if (!out.text || strcmp(out.text, expected) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, out.text ? out.text : "(null)", expected);
        failures++;
    }
    JsonText_Free(&out);
}

/* Whether a merge with ritual edits is refused, with a reason. */
static void refuse_rituals(const char *what, const char *old, const ModProjectRitual *rituals, int ritual_count)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.card_named = named;
    project.rituals = rituals;
    project.ritual_count = ritual_count;
    project.own = test_own;
    project.own_count = test_own_count;
    if (ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: accepted\n", what);
        failures++;
    } else if (!why[0]) {
        printf("FAIL %s: no reason\n", what);
        failures++;
    }
    JsonText_Free(&out);
}

static void compact(const char *text, JsonText *out)
{
    char error[256];
    JsonDocument *document = text ? Json_Parse(text, error, sizeof error) : NULL;
    if (!document) return;
    JsonText_Value(out, Json_Root(document), 0);
    Json_Free(document);
}

/* Merges `old` with some pool edits, then reads the text back as the game does: the pool the edit
 * wrote for `duelist` (a member of "drops"/"decks", or the duelist's value itself in "decks"), and
 * compares it with `expected_body` (the members' order as written counts). */
static void check_written_pool(const char *what, const char *old, const ModProjectPool *pools, int pool_count,
                               const char *table, const char *duelist, const char *pool,
                               const char *expected_body)
{
    ModProject project = {0};
    JsonText out = {0}, got = {0}, want = {0};
    char why[256] = "", error[256];
    JsonDocument *read = NULL;
    const JsonValue *written, *body = NULL;
    project.id = "mod";
    project.name = NULL;
    project.cards = NULL;
    project.count = 0;
    project.card_named = named;
    project.pools = pools;
    project.pool_count = pool_count;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
        goto done;
    }
    read = Json_Parse(out.text, error, sizeof error);
    written = read ? Json_Member(Json_Root(read), table) : NULL;
    body = written ? Json_Member(written, duelist) : NULL;
    if (body && pool) body = Json_Member(body, pool);
    if (body) JsonText_Value(&got, body, 0);
    compact(expected_body, &want);
    if (!body || strcmp(got.text ? got.text : "", want.text ? want.text : expected_body) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, got.text ? got.text : "(nothing)",
               want.text ? want.text : expected_body);
        failures++;
    }
done:
    JsonText_Free(&want);
    JsonText_Free(&got);
    JsonText_Free(&out);
    if (read) Json_Free(read);
}

/* Merges `old` with some equip edits and compares the text with `expected` (not merged again: an edit's own_at
 * is a place in `old`'s list, which the list the merge writes does not keep). */
/* Merges `old` with some equip edits and compares the text with `expected`, then merges again with the
 * edits as the script gives them after the first merge: own_at the place of the entry just written (the last
 * of the new list), 0 for one that wrote nothing. It proves a second merge changes nothing. */
static void check_equips(const char *what, const char *old, const ModProjectEquip *equips, int equip_count,
                         const char *expected)
{
    ModProject project = {0};
    JsonText out = {0}, again = {0};
    char why[256] = "", error[256];
    JsonDocument *read = NULL;
    ModProjectEquip written[16];
    const JsonValue *list;
    int i;
    project.id = "mod";
    project.card_named = named;
    project.equips = equips;
    project.equip_count = equip_count;
    project.own = test_own;
    project.own_count = test_own_count;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
    } else if (!out.text || strcmp(out.text, expected) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, out.text ? out.text : "(null)", expected);
        failures++;
    } else {
        read = Json_Parse(out.text, error, sizeof error);
        list = read ? Json_Member(Json_Root(read), "equips") : NULL;
        for (i = 0; i < equip_count && i < 16; i++) {
            written[i] = equips[i];
            written[i].own_at = 0;
            if (equips[i].present && list) written[i].own_at = Json_Count(list);
        }
        project.equips = written;
        if (!ModProject_Merge(out.text, &project, &again, why, sizeof why) ||
            strcmp(again.text, out.text) != 0) {
            printf("FAIL %s: merging again changed the text\n--- first ---\n%s\n--- again ---\n%s\n", what,
                   out.text, again.text ? again.text : "(null)");
            failures++;
        }
        if (read) Json_Free(read);
    }
    JsonText_Free(&again);
    JsonText_Free(&out);
}

/* Whether a merge with equip edits is refused, with a reason. */
static void refuse_equips(const char *what, const char *old, const ModProjectEquip *equips, int equip_count)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.card_named = named;
    project.equips = equips;
    project.equip_count = equip_count;
    project.own = test_own;
    project.own_count = test_own_count;
    if (ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: accepted\n", what);
        failures++;
    } else if (!why[0]) {
        printf("FAIL %s: no reason\n", what);
        failures++;
    }
    JsonText_Free(&out);
}

/* Merges `old` with some member edits (the tables written whole, ModProject_Members) and compares the text
 * with `expected`, then merges again. */
static void check_members(const char *what, const char *old, const ModProjectMember *edits, int edit_count,
                          const char *expected)
{
    ModProject project = {0};
    JsonText out = {0}, again = {0};
    char why[256] = "";
    project.id = "mod";
    project.name = NULL;
    project.card_named = named;
    project.members = edits;
    project.member_count = edit_count;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
    } else if (!out.text || strcmp(out.text, expected) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, out.text ? out.text : "(null)", expected);
        failures++;
    } else if (!ModProject_Merge(out.text, &project, &again, why, sizeof why) || strcmp(again.text, out.text) != 0) {
        printf("FAIL %s: merging again changed the text\n", what);
        failures++;
    }
    JsonText_Free(&again);
    JsonText_Free(&out);
}

/* Merges `old` with some duelist edits and compares the text with `expected`. */
static void check_duelists(const char *what, const char *old, const ModProjectDuelist *edits, int edit_count,
                           const char *expected)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.duelists = edits;
    project.duelist_count = edit_count;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
    } else if (!out.text || strcmp(out.text, expected) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, out.text ? out.text : "(null)", expected);
        failures++;
    }
    JsonText_Free(&out);
}

/* Merges `old` with some duelist edits that cannot be applied to it, and says whether the merge failed with a
 * reason (a Save that says it wrote is a failure). */
static void refuse_duelists(const char *what, const char *old, const ModProjectDuelist *edits, int edit_count)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.duelists = edits;
    project.duelist_count = edit_count;
    if (ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: accepted, and wrote:\n%s\n", what, out.text ? out.text : "(nothing)");
        failures++;
    } else if (why[0] == '\0') {
        printf("FAIL %s: refused with no reason\n", what);
        failures++;
    }
    JsonText_Free(&out);
}

/* Merges `old` with some password edits and compares the text with `expected`, then merges again:
 * the second time, the file is the first save's and the same edits are the file's already, so
 * nothing more is written. */
static void check_passwords(const char *what, const char *old, const ModProjectPassword *edits, int edit_count,
                            const char *expected)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.passwords = edits;
    project.password_count = edit_count;
    if (!ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: refused (%s)\n", what, why);
        failures++;
    } else if (!out.text || strcmp(out.text, expected) != 0) {
        printf("FAIL %s:\n--- got ---\n%s\n--- want ---\n%s\n", what, out.text ? out.text : "(null)", expected);
        failures++;
    } else {
        JsonText again = {0};
        if (!ModProject_Merge(out.text, &project, &again, why, sizeof why) || strcmp(again.text, out.text) != 0) {
            printf("FAIL %s: merging again changed the text\n%s--- again ---\n%s", what, out.text,
                   again.text ? again.text : "(null)");
            failures++;
        }
        JsonText_Free(&again);
    }
    JsonText_Free(&out);
}

/* Merges `old` with password edits that cannot be applied, and says whether the merge failed with a reason. */
static void refuse_passwords(const char *what, const char *old, const ModProjectPassword *edits, int edit_count)
{
    ModProject project = {0};
    JsonText out = {0};
    char why[256] = "";
    project.id = "mod";
    project.passwords = edits;
    project.password_count = edit_count;
    if (ModProject_Merge(old, &project, &out, why, sizeof why)) {
        printf("FAIL %s: accepted, and wrote:\n%s\n", what, out.text ? out.text : "(nothing)");
        failures++;
    } else if (!why[0]) {
        printf("FAIL %s: refused with no reason\n", what);
        failures++;
    }
    JsonText_Free(&out);
}

int main(void)
{
    static const ModProjectCard none[] = { { 0, NULL } };    static const ModProjectCard two[] = { { 2, "{}" } };
    static const ModProjectCard one[] = { { 1, "{\"name\": \"new\"}" } };
    static const ModProjectCard three[] = { { 3, "{\"attack\": 3000}" } };
    static const ModProjectCard seven[] = { { 7, "{\"level\": 4}" } };
    static const ModProjectCard five[] = { { 5, "{\"name\": \"five\"}" } };
    static const ModProjectCard twelve[] = { { 12, "{\"name\": \"Caf\\u00e9 \\\"quoted\\\"\"}" } };
    static const ModProjectCard bad_field[] = { { 1, "{\"colour\": \"red\"}" } };
    static const ModProjectCard bad_json[] = { { 1, "{\"name\": " } };
    static const ModProjectCard bad_id[] = { { 723, "{}" } };

    check("untouched", "{\"id\": \"m\", \"extra\": {\"a\": 1}, \"cards\": [{\"copy\": 2, \"finish\": \"n\"}, "
          "{\"replace\": 4, \"title\": \"x\"}], \"name\": \"M\"}", none, 0, NULL,
          "{\n"
          "    \"id\": \"m\",\n"
          "    \"extra\": {\n"
          "        \"a\": 1\n"
          "    },\n"
          "    \"cards\": [{\"copy\": 2, \"finish\": \"n\"}, {\"replace\": 4, \"title\": \"x\"}],\n"
          "    \"name\": \"M\"\n"
          "}\n");
    check("new mod", NULL, none, 0, "N",
          "{\n"
          "    \"id\": \"mod\",\n"
          "    \"name\": \"N\",\n"
          "    \"version\": \"1.0\",\n"
          "    \"cards\": []\n"
          "}\n");
    check_info("what a mod says of itself, added after its name", "{\"id\": \"m\", \"name\": \"M\", \"drops\": {}}", NULL, "Ana", NULL, "a\nb",
          "{\n    \"id\": \"m\",\n    \"name\": \"M\",\n    \"author\": \"Ana\",\n    \"description\": \"a\\nb\",\n    \"drops\": {}\n}\n");
    check_info("changed where it stands, one taken away, the rest kept", "{\"author\": \"Ana\", \"x\": 1, \"version\": \"1.0\", \"name\": \"M\"}",
          "N", "", "1.1", NULL, "{\n    \"x\": 1,\n    \"version\": \"1.1\",\n    \"name\": \"N\"\n}\n");
    check_info("a file with no name", "{\"id\": \"m\"}", "N", "Ana", NULL, NULL,
          "{\n    \"id\": \"m\",\n    \"name\": \"N\",\n    \"author\": \"Ana\"\n}\n");
    check_info("one to take away that is not there", "{\"id\": \"m\", \"name\": \"M\"}", NULL, "", NULL, "",
          "{\n    \"id\": \"m\",\n    \"name\": \"M\"\n}\n");
    check_info("a new mod's", NULL, "N", "Ana", "0.1", NULL,
          "{\n    \"id\": \"mod\",\n    \"name\": \"N\",\n    \"version\": \"0.1\",\n    \"author\": \"Ana\",\n    \"cards\": []\n}\n");
    {
        /* The passwords: the rest of the table kept, in its order, and only the card changed gets it:
         *   - "password" is replaced in its place, or added at the end of the entry;
         *   - a new price takes out "starchips" and "starchips_percent" and adds "starchips";
         *   - an entry left empty is taken out;
         *   - a card named twice: its last entry is changed, and the earlier ones lose the members
         *     changed;
         *   - a "passwords" that is not an object is refused when there is an edit;
         *   - a mod with no "passwords" gets one, and a new mod too;
         *   - merging again changes nothing. */
        static const char *const card1[] = {"Card 1", "1", NULL};
        static const char *const card2[] = {"Card 2", NULL};
        static const char *const card3[] = {"Card 3", NULL};
        static ModProjectPassword one_change[] = { { 1, card1, 2, 1, "12345678", 0, 0 } };
        check_passwords("a password changed in its place, the rest kept",
                        "{\"id\": \"m\", \"passwords\": {\"Card 1\": {\"password\": \"11111111\", \"starchips\": 5, "
                        "\"note\": 2}, \"Card 2\": {\"password\": \"22222222\"}, \"all\": {\"starchips\": 7}}}",
                        one_change, 1,
                        "{\n    \"id\": \"m\",\n    \"passwords\": {\n        \"Card 1\": {\"password\": \"12345678\", "
                        "\"starchips\": 5, \"note\": 2},\n        \"Card 2\": {\"password\": \"22222222\"},\n"
                        "        \"all\": {\"starchips\": 7}\n    }\n}\n");
        static ModProjectPassword added[] = { { 2, card2, 1, 1, "87654321", 0, 0 } };
        check_passwords("a password added at the end of the entry",
                        "{\"id\": \"m\", \"passwords\": {\"Card 2\": {\"starchips\": 9}}}", added, 1,
                        "{\n    \"id\": \"m\",\n    \"passwords\": {\n        \"Card 2\": {\"starchips\": 9, "
                        "\"password\": \"87654321\"}\n    }\n}\n");
        static ModProjectPassword price[] = { { 3, card3, 1, 0, NULL, 1, 100 } };
        check_passwords("a new price takes out both price members",
                        "{\"id\": \"m\", \"passwords\": {\"Card 3\": {\"password\": \"33333333\", "
                        "\"starchips_percent\": 50, \"starchips\": 7, \"x\": true}}}", price, 1,
                        "{\n    \"id\": \"m\",\n    \"passwords\": {\n        \"Card 3\": {\"password\": "
                        "\"33333333\", \"x\": true, \"starchips\": 100}\n    }\n}\n");
        static ModProjectPassword emptied[] = { { 3, card3, 1, 0, NULL, 1, -1 } };
        check_passwords("an entry left empty is taken out",
                        "{\"id\": \"m\", \"passwords\": {\"Card 3\": {\"starchips\": 7}, \"Card 2\": {\"password\": "
                        "\"22222222\"}}}", emptied, 1,
                        "{\n    \"id\": \"m\",\n    \"passwords\": {\n        \"Card 2\": {\"password\": "
                        "\"22222222\"}\n    }\n}\n");
        static ModProjectPassword taken_out[] = { { 1, card1, 2, 1, NULL, 0, 0 } };
        check_passwords("a password taken out, the entry staying with its price",
                        "{\"id\": \"m\", \"passwords\": {\"Card 1\": {\"password\": \"11111111\", \"starchips\": 5}}}",
                        taken_out, 1,
                        "{\n    \"id\": \"m\",\n    \"passwords\": {\n        \"Card 1\": {\"starchips\": 5}\n    }\n}\n");
        /* A card named twice: the last entry takes it, and the earlier one loses it. The keys are the
         * file's texts, and C looks for those and no others. */
        static const char *const twice2[] = {"Card 4", NULL};
        static ModProjectPassword two_entries[] = { { 4, twice2, 1, 1, "44444444", 1, 20 } };
        check_passwords("a card named twice: the last entry changed, the earlier one loses it",
                        "{\"id\": \"m\", \"passwords\": {\"Card 4\": {\"password\": \"00000001\", \"starchips\": 1, "
                        "\"kept\": 1}, \"all\": {\"x\": 2}, \"Card 4\": {\"password\": \"00000002\"}}}",
                        two_entries, 1,
                        "{\n    \"id\": \"m\",\n    \"passwords\": {\n        \"Card 4\": {\"kept\": 1},\n"
                        "        \"all\": {\"x\": 2},\n        \"Card 4\": {\"password\": \"44444444\", "
                        "\"starchips\": 20}\n    }\n}\n");
        static const char *const card5[] = {"Card 5", NULL};
        static ModProjectPassword no_entry[] = { { 5, card5, 1, 1, "12345678", 0, 0 } };
        check_passwords("a card with no entry gets one, under its disc name",
                        "{\"id\": \"m\", \"passwords\": {\"all\": {\"starchips\": 7}}}", no_entry, 1,
                        "{\n    \"id\": \"m\",\n    \"passwords\": {\n        \"all\": {\"starchips\": 7},\n"
                        "        \"Card 5\": {\"password\": \"12345678\"}\n    }\n}\n");
        static const char *const card6[] = {"6", NULL};
        static ModProjectPassword first_entry[] = { { 6, card6, 1, 1, "66666666", 0, 0 } };
        check_passwords("a mod with no passwords gets one",
                        "{\"id\": \"m\", \"name\": \"M\", \"cards\": []}", first_entry, 1,
                        "{\n    \"id\": \"m\",\n    \"name\": \"M\",\n    \"cards\": [],\n    \"passwords\": {\n"
                        "        \"6\": {\"password\": \"66666666\"}\n    }\n}\n");
        check_passwords("a new mod's", NULL, first_entry, 1,
                        "{\n    \"id\": \"mod\",\n    \"name\": \"\",\n    \"version\": \"1.0\",\n    \"cards\": [],\n"
                        "    \"passwords\": {\n        \"6\": {\"password\": \"66666666\"}\n    }\n}\n");
        static const ModProjectPassword no_edit[] = { 0 };
        check_passwords("a passwords that is a list is kept when nothing is edited",
                        "{\"id\": \"m\", \"passwords\": [1, 2]}", no_edit, 0,
                        "{\n    \"id\": \"m\",\n    \"passwords\": [1, 2]\n}\n");
        refuse_passwords("a passwords that is a list, with an edit", "{\"id\": \"m\", \"passwords\": [1, 2]}",
                         first_entry, 1);
        refuse_passwords("a passwords that is a text, with an edit", "{\"id\": \"m\", \"passwords\": \"p.json\"}",
                         first_entry, 1);
    }
    check("last field gone", "{\"id\": \"m\", \"cards\": [{\"replace\": 2, \"name\": \"old\"}]}", two, 1, NULL,
          "{\n"
          "    \"id\": \"m\"\n"
          "}\n");
    check("two entries", "{\"cards\": [{\"replace\": 1, \"name\": \"a\", \"finish\": \"n1\"}, "
          "{\"replace\": 1, \"description\": \"d\", \"title\": \"z\"}]}", one, 1, NULL,
          "{\n"
          "    \"cards\": [{\"replace\": 1, \"finish\": \"n1\"}, {\"replace\": 1, \"name\": \"new\", \"title\": \"z\"}]\n"
          "}\n");
    /* A card not touched: the entries of another card and the copies of it keep their order, while the
     * touched card's entry is written. (A touched base's entries are folded into one, after its copies:
     * insert_new.) */
    {
        static const ModProjectCard five[] = { { 5, "{\"attack\": 1}" } };
        check("an untouched card's entries and copy keep their order",
              "{\"id\": \"m\", \"cards\": [{\"replace\": 1, \"attack\": 1000}, {\"copy\": 1, \"id\": \"twin\"}, "
              "{\"replace\": 1, \"attack\": 2200}]}", five, 1, NULL,
              "{\n    \"id\": \"m\",\n    \"cards\": [\n        {\"replace\": 1, \"attack\": 1000},\n"
              "        {\"copy\": 1, \"id\": \"twin\"},\n        {\"replace\": 1, \"attack\": 2200},\n"
              "        {\"replace\": 5, \"attack\": 1}\n    ]\n}\n");
    }
    /* A copy with no "id" is known to a save by its place in the array (cards.c): a moved one keeps its
     * old place as its "id", after its first member. */
    {
        static const ModProjectCard four[] = { { 4, "{\"name\": \"N\", \"attack\": 5}" } };
        check("a moved copy keeps its old place",
              "{\"cards\": [{\"copy\": 4, \"name\": \"A\", \"attack\": 100, \"art\": \"a.png\"}, "
              "{\"copy\": 300, \"outline_color\": 1}]}", four, 1, NULL,
              "{\n"
              "    \"cards\": [\n"
              "        {\"replace\": 4, \"name\": \"N\", \"attack\": 5},\n"
              "        {\"copy\": 4, \"id\": \"entry-0\", \"name\": \"A\", \"attack\": 100, \"art\": \"a.png\"},\n"
              "        {\"copy\": 300, \"id\": \"entry-1\", \"outline_color\": 1}\n"
              "    ]\n"
              "}\n");
    }
    {
        static const ModProjectCard bare[] = { { 1, "{}" } };
        check("an entry dropped before a copy: the copy keeps its old place",
              "{\"cards\": [{\"replace\": 1, \"notes\": \"n\"}, {\"copy\": 5, \"name\": \"B\"}]}", bare, 1, NULL,
              "{\n    \"cards\": [{\"copy\": 5, \"id\": \"entry-1\", \"name\": \"B\"}]\n}\n");
        check("a copy with an id of its own is written as it was",
              "{\"cards\": [{\"copy\": 6, \"id\": \"mine\", \"name\": \"C\"}]}", one, 1, NULL,
              "{\n    \"cards\": [{\"replace\": 1, \"name\": \"new\"}, "
              "{\"copy\": 6, \"id\": \"mine\", \"name\": \"C\"}]\n}\n");
        check("a copy in its place gets no id", "{\"cards\": [{\"copy\": 7, \"name\": \"D\"}]}", NULL, 0, NULL,
              "{\n    \"cards\": [{\"copy\": 7, \"name\": \"D\"}]\n}\n");
        check("an empty or no-text id gives way to the old place",
              "{\"cards\": [{\"replace\": 1, \"notes\": \"n\"}, {\"copy\": 8, \"id\": \"\", \"name\": \"E\"}, "
              "{\"copy\": 9, \"id\": 5, \"x\": 1}]}", bare, 1, NULL,
              "{\n    \"cards\": [{\"copy\": 8, \"id\": \"entry-1\", \"name\": \"E\"}, "
              "{\"copy\": 9, \"id\": \"entry-2\", \"x\": 1}]\n}\n");
        check("an entry that is no object counts as a place",
              "{\"cards\": [7, {\"copy\": 10, \"name\": \"F\"}]}", one, 1, NULL,
              "{\n    \"cards\": [{\"replace\": 1, \"name\": \"new\"}, 7, "
              "{\"copy\": 10, \"id\": \"entry-1\", \"name\": \"F\"}]\n}\n");
    }
    /* The game takes a card's picture from its last entry that is more than notes (cards.c): the fields go there. */
    check("an entry of notes after the card's", "{\"cards\": [{\"replace\": 1, \"title\": \"z\"}, "
          "{\"replace\": 1, \"notes\": \"n\"}]}", one, 1, NULL,
          "{\n"
          "    \"cards\": [{\"replace\": 1, \"name\": \"new\", \"title\": \"z\"}]\n"
          "}\n");
    check("one of notes with an id", "{\"cards\": [{\"replace\": 1, \"title\": \"z\"}, "
          "{\"replace\": 1, \"id\": \"k\", \"notes\": \"n\"}]}", one, 1, NULL,
          "{\n"
          "    \"cards\": [{\"replace\": 1, \"name\": \"new\", \"title\": \"z\"}]\n"
          "}\n");
    check("entries of notes alone", "{\"cards\": [{\"replace\": 1, \"notes\": \"m\"}, "
          "{\"replace\": 1, \"notes\": \"n\"}]}", one, 1, NULL,
          "{\n"
          "    \"cards\": [{\"replace\": 1, \"name\": \"new\"}]\n"
          "}\n");
    /* An entry the screen does not see is not its to change: the picture it names stays. */
    check("a card's number in no digits", "{\"cards\": [{\"replace\": \"0x1\", \"art\": \"z\"}, "
          "{\"replace\": \"1\", \"name\": \"a\"}]}", one, 1, NULL,
          "{\n"
          "    \"cards\": [{\"replace\": \"0x1\", \"art\": \"z\"}, {\"replace\": \"1\", \"name\": \"new\"}]\n"
          "}\n");
    check("replace by name", "{\"cards\": [{\"replace\": \"Blue-Eyes\", \"name\": \"x\"}]}", three, 1, NULL,
          "{\n"
          "    \"cards\": [{\"replace\": \"Blue-Eyes\", \"attack\": 3000}]\n"
          "}\n");
    {
        static const ModProjectCard framed[] = { { 3, "{\"level\": 4, \"frame\": \"Purple\", \"tags\": [\"god\", \"hero\"], \"effect\": 337, \"trap_threshold\": null, \"notes\": \"a\\nb\"}" } };
        check("a frame and tags", "{\"cards\": [{\"replace\": 3, \"frame\": \"Gold\", \"frame_style\": \"x\", \"tags\": [], \"notes\": \"c\", \"trap_threshold\": 5, \"effect\": \"y\"}]}", framed, 1, NULL,
              "{\n"
              "    \"cards\": [\n"
              "        {\n"
              "            \"replace\": 3,\n"
              "            \"level\": 4,\n"
              "            \"frame\": \"Purple\",\n"
              "            \"tags\": [\"god\", \"hero\"],\n"
              "            \"effect\": 337,\n"
              "            \"trap_threshold\": null,\n"
              "            \"notes\": \"a\\nb\",\n"
              "            \"frame_style\": \"x\"\n"
              "        }\n"
              "    ]\n"
              "}\n");
    }
    check("a frame, tags and an effect taken away go from every entry of the card",
          "{\"cards\": [{\"replace\": 1, \"frame\": \"Gold\", \"tags\": [\"god\"], \"effect\": 4, \"title\": \"x\"}, "
          "{\"replace\": 1, \"attack\": 500}]}", one, 1, NULL,
          "{\n"
          "    \"cards\": [{\"replace\": 1, \"title\": \"x\"}, {\"replace\": 1, \"name\": \"new\"}]\n"
          "}\n");
    {
        /* A picture is the card's fields now: written once, and a title (no field) stays. */
        static const ModProjectCard pictured[] = { { 1, "{\"name\": \"new\", \"art\": \"a.png\", \"thumbnail\": \"t.png\"}" } };
        check("art and thumbnail are fields, and a title stays",
              "{\"cards\": [{\"replace\": 1, \"art\": \"old.png\", \"thumbnail\": \"old.png\", \"title\": \"x\"}]}", pictured, 1, NULL,
              "{\n"
              "    \"cards\": [{\"replace\": 1, \"name\": \"new\", \"art\": \"a.png\", \"thumbnail\": \"t.png\", \"title\": \"x\"}]\n"
              "}\n");
    }
    {
        /* A bonus changed in its place, one taken out, an entry left out, one new before the rest, and an own entry of the
         * pairs (the fourth) that another edit leaves out. */
        static const ModProjectEquipStep steps[] = { { 0, 9, 1, 1, 700, 700 }, { 1, 5, 1, 1, 300, -200 }, { 2, 6, 1, 0, 0, 0 },
                                                     { 4, 0, 0, 0, 0, 0 }, { 5, 0, 0, 0, 0, 0 } };
        static const ModProjectEquip pairs[] = { { 7, 1, "{\"add\": [1], \"remove\": []}", 4 } };
        static const ModProjectEquipStep lost[] = { { 0, 0, 1, 1, 1, 1 } };
        ModProject project = { .id = "m", .equip_steps = steps, .equip_step_count = 5, .equips = pairs, .equip_count = 1 };
        JsonText out = {0};
        char why[256] = "";
        const char *want = "{\n    \"id\": \"m\",\n    \"equips\": [\n"
            "        {\"card\": 9, \"bonus\": 700},\n"
            "        {\"card\": 5, \"bonus_if\": {\"Dragon\": 9}, \"note\": 1, \"bonus_attack\": 300, \"bonus_defense\": -200},\n"
            "        {\"card\": \"Six\", \"add\": [2]},\n"
            "        {\"card\": 8, \"bonus\": 5},\n"
            "        {\"card\": 7, \"add\": [1], \"remove\": []}\n"
            "    ]\n}\n";
        if (!ModProject_Merge("{\"id\": \"m\", \"equips\": [{\"card\": 5, \"bonus\": 1, \"bonus_if\": {\"Dragon\": 9}, \"note\": 1}, "
                              "{\"card\": \"Six\", \"bonus_defense\": 4, \"add\": [2], \"bonus_attack\": 3}, {\"card\": 6, \"bonus\": 2}, "
                              "{\"card\": 7, \"add\": [], \"remove\": [1]}, {\"card\": 8, \"bonus\": 5}]}", &project, &out, why, sizeof why) ||
            strcmp(out.text, want)) {
            printf("FAIL an equip's bonus: %s\n--- got ---\n%s--- want ---\n%s", why, out.text ? out.text : "(null)", want);
            failures++;
        }
        JsonText_Free(&out);
        memset(&out, 0, sizeof out);
        project.equip_steps = lost;
        project.equip_step_count = 1;
        if (ModProject_Merge(NULL, &project, &out, why, sizeof why)) { printf("FAIL a bonus of no card is taken\n"); failures++; }
        JsonText_Free(&out);
    }
    {
        static const ModProjectMember edits[] = { { "limits", "{\"stats\": 5}" }, { "chest_overflow", NULL }, { "trap_thresholds", "{\"681\": 1}" }, { "starter", "[]" }, { "guardian_stars", "5" }, { "packs", "[1]" }, { "tower", "{\"floors\": []}" }, { "data", "[7]" } };
        static const ModProjectMember wrong[] = { { "cards", "[]" } }, twice[] = { { "limits", "1" }, { "limits", "2" } }, bad[] = { { "limits", "{" } };
        const struct { const ModProjectMember *members; int count; } refused[] = { { wrong, 1 }, { twice, 2 }, { bad, 1 } };
        const char *want = "{\n    \"id\": \"m\",\n    \"limits\": {\n        \"stats\": 5\n    },\n"
            "    \"limits\": {\n        \"b\": 2\n    },\n    \"trap_thresholds\": {\n        \"681\": 1\n    },\n    \"starter\": [],\n    \"guardian_stars\": 5,\n    \"packs\": [1],\n    \"tower\": {\n        \"floors\": []\n    },\n    \"data\": [7]\n}\n";
        ModProject project = { .id = "m", .members = edits, .member_count = 8 };
        JsonText out = {0};
        char why[256] = "";
        size_t i;
        if (!ModProject_Merge("{\"id\": \"m\", \"limits\": {\"a\": 1}, \"chest_overflow\": {\"limit\": 3}, \"limits\": {\"b\": 2}, \"chest_overflow\": 5}",
                              &project, &out, why, sizeof why) || strcmp(out.text, want)) {
            printf("FAIL members written whole: %s\n--- got ---\n%s--- want ---\n%s", why, out.text ? out.text : "(null)", want);
            failures++;
        }
        JsonText_Free(&out);
        for (i = 0; i < sizeof refused / sizeof refused[0]; i++) {
            memset(&out, 0, sizeof out);
            project.members = refused[i].members;
            project.member_count = refused[i].count;
            if (ModProject_Merge(NULL, &project, &out, why, sizeof why)) { printf("FAIL member %d is taken\n", (int)i); failures++; }
            JsonText_Free(&out);
        }
    }
    {
        /* A member written whole ("ui"): the writer puts the edit's ui in place of the old one, whole, in
         * the old one's place, and keeps the other members. The edit is the whole edited ui, as
         * editor/project.lua hands it (the file's ui with the change), so a key of the old ui that the edit
         * does not have goes -- here hand_cursor, which the edit dropped -- and one it has is its own --
         * title's name, not the old value. "hide": true is a boolean, not a text. The ui object is past a
         * line (json_write.c ONE_LINE_MAX, 110), so it is written a member a line; its values are short
         * enough to stay on theirs, at indent 8. */
        static const ModProjectMember ui_edit[] = {
            { "ui", "{\"title\": {\"name\": \"x\"}, \"duel\": {\"lp_player\": {\"image\": \"a.png\", \"y\": 7, "
                    "\"hide\": true}, \"field\": {\"tint\": \"#FFFFFF\"}}}" },
        };
        check_members("the edited member written whole in place, the other members kept",
                      "{\"id\": \"m\", \"ui\": {\"title\": {\"name\": \"old\"}, \"duel\": {\"lp_player\": "
                      "{\"image\": \"a.png\", \"y\": 3}, \"field\": {\"tint\": \"#FFFFFF\"}, \"hand_cursor\": "
                      "{\"x\": 4}}}, \"name\": \"M\"}",
                      ui_edit, 1,
                      "{\n    \"id\": \"m\",\n    \"ui\": {\n        \"title\": {\"name\": \"x\"},\n"
                      "        \"duel\": {\"lp_player\": {\"image\": \"a.png\", \"y\": 7, \"hide\": true}, "
                      "\"field\": {\"tint\": \"#FFFFFF\"}}\n    },\n    \"name\": \"M\"\n}\n");
    }
    check("replace by number text", "{\"cards\": [{\"replace\": \"7\", \"name\": \"x\"}]}", seven, 1, NULL,
          "{\n"
          "    \"cards\": [{\"replace\": \"7\", \"level\": 4}]\n"
          "}\n");
    check("insert card 5", "{\"cards\": [{\"replace\": 3, \"x\": 1}, {\"copy\": 4}, {\"replace\": 9, \"y\": 2}]}",
          five, 1, NULL,
          /* The copy keeps its place in the save: its old place is written as its "id". */
          "{\n"
          "    \"cards\": [\n"
          "        {\"replace\": 3, \"x\": 1},\n"
          "        {\"replace\": 5, \"name\": \"five\"},\n"
          "        {\"copy\": 4, \"id\": \"entry-1\"},\n"
          "        {\"replace\": 9, \"y\": 2}\n"
          "    ]\n"
          "}\n");
    /* A copy is made from its base as the entries before it left it: the new entry of card 5 goes before the
     * copy of 5, though it is after the last entry of a smaller number. */
    check("a new entry goes before a copy of its card",
          "{\"cards\": [{\"replace\": 3}, {\"copy\": 5, \"id\": \"c\"}, {\"replace\": 4}]}", five, 1, NULL,
          "{\n    \"cards\": [{\"replace\": 3}, {\"replace\": 5, \"name\": \"five\"}, {\"copy\": 5, \"id\": "
          "\"c\"}, {\"replace\": 4}]\n}\n");
    /* By name: the base is "Blue-Eyes", card 3. A smaller replace after the copy would put the new entry after it. */
    check("a new entry goes before a copy of its card by name",
          "{\"cards\": [{\"replace\": 1}, {\"copy\": \"Blue-Eyes\", \"id\": \"c\"}, {\"replace\": 2}, "
          "{\"replace\": 9}]}", three, 1, NULL,
          "{\n    \"cards\": [\n        {\"replace\": 1},\n        {\"replace\": 3, \"attack\": 3000},\n"
          "        {\"copy\": \"Blue-Eyes\", \"id\": \"c\"},\n        {\"replace\": 2},\n        {\"replace\": 9}\n"
          "    ]\n}\n");
    /* The copy without an id moves by it, so its old place is written as its id. */
    check("an id-less copy moved by the new entry keeps its place",
          "{\"cards\": [{\"replace\": 3}, {\"copy\": 5}, {\"replace\": 4}]}", five, 1, NULL,
          "{\n    \"cards\": [{\"replace\": 3}, {\"replace\": 5, \"name\": \"five\"}, {\"copy\": 5, \"id\": "
          "\"entry-1\"}, {\"replace\": 4}]\n}\n");
    /* An edited copy counts too, by the copy it will have. */
    static const ModProjectAdded rename_c[] = { { "c", 0, "{\"name\": \"C2\"}", 0 } };
    check_added_card("an edited copy counts as one",
                     "{\"cards\": [{\"replace\": 3}, {\"copy\": 5, \"id\": \"c\"}, {\"replace\": 4}]}", five,
                     rename_c, 1,
                     "{\n    \"cards\": [{\"replace\": 3}, {\"replace\": 5, \"name\": \"five\"}, {\"copy\": 5, "
                     "\"id\": \"c\", \"name\": \"C2\"}, {\"replace\": 4}]\n}\n");
    static const ModProjectAdded copy_five[] = { { "c", 5, "{}", 0 } };
    check_added_card("an edited copy of another card counts as its new one",
                     "{\"cards\": [{\"replace\": 3}, {\"copy\": 4, \"id\": \"c\"}, {\"replace\": 4}]}", five,
                     copy_five, 1,
                     "{\n    \"cards\": [{\"replace\": 3}, {\"replace\": 5, \"name\": \"five\"}, {\"copy\": 5, "
                     "\"id\": \"c\"}, {\"replace\": 4}]\n}\n");
    /* A copy of another card changes nothing. */
    check("a copy of another card changes nothing",
          "{\"cards\": [{\"replace\": 3}, {\"copy\": 4, \"id\": \"c\"}, {\"replace\": 9, \"y\": 2}]}", five, 1, NULL,
          "{\n    \"cards\": [{\"replace\": 3}, {\"replace\": 5, \"name\": \"five\"}, {\"copy\": 4, \"id\": \"c\"}, "
          "{\"replace\": 9, \"y\": 2}]\n}\n");
    check("no cards member", "{\"id\": \"m\", \"name\": \"M\"}", five, 1, "New",
          "{\n"
          "    \"id\": \"m\",\n"
          "    \"name\": \"New\",\n"
          "    \"cards\": [{\"replace\": 5, \"name\": \"five\"}]\n"
          "}\n");
    check("accents and quotes", "{\"name\": \"x\", \"cards\": [{\"replace\": 12, \"finish\": \"n\"}]}", twelve, 1,
          "Caf\u00e9",
          "{\n"
          "    \"name\": \"Caf\u00e9\",\n"
          "    \"cards\": [{\"replace\": 12, \"name\": \"Caf\u00e9 \\\"quoted\\\"\", \"finish\": \"n\"}]\n"
          "}\n");
    check("empty cards kept", "{\"cards\": []}", none, 0, NULL, "{\n    \"cards\": []\n}\n");
    refuse("not JSON", "{\"cards\": [", none, 0);
    refuse("not an object", "[1, 2]", none, 0);
    refuse("cards not a list", "{\"cards\": 3}", none, 0);
    refuse("unknown field", "{}", bad_field, 1);
    refuse("bad fields text", "{}", bad_json, 1);
    refuse("id out of range", "{}", bad_id, 1);
    {
        static const ModProjectCard one[] = {{5, "{\"level\": 4}"}};
        check("a second \"cards\" is kept, the first is the one read",
              "{\"cards\": [{\"replace\": 5, \"level\": 2}], \"cards\": [7]}", one, 1, NULL,
              "{\n    \"cards\": [{\"replace\": 5, \"level\": 4}],\n    \"cards\": [7]\n}\n");
    }
    {
        ModProjectPool heishin_tec[] = { pool_edit("drops", "Heishin", "tec",
                                                   "{\"Shadow Spell\": 70, \"Dark Hole\": 10}",
                                                   KEYS("Heishin"), NULL) };
        check_pools("a pool changed in place", "{\"drops\": {\"Heishin\": {\"pow\": {\"Summoned Skull\": 20}, "
                    "\"tec\": {\"Shadow Spell\": 64}}}}", heishin_tec, 1,
                    "{\n    \"drops\": {\n        \"Heishin\": {\"pow\": {\"Summoned Skull\": 20}, "
                    "\"tec\": {\"Shadow Spell\": 70, \"Dark Hole\": 10}}\n    }\n}\n");
    }
    {
        ModProjectPool new_pool[] = { pool_edit("drops", "Heishin", "bcd", "{\"Summoned Skull\": 5}", KEYS("Heishin"), NULL) };
        check_pools("a new pool goes at the end", "{\"drops\": {\"Heishin\": {\"pow\": {\"Summoned Skull\": 20}, "
                    "\"tec\": {\"Shadow Spell\": 64}}}}", new_pool, 1,
                    "{\n    \"drops\": {\n        \"Heishin\": {\"pow\": {\"Summoned Skull\": 20}, "
                    "\"tec\": {\"Shadow Spell\": 64}, \"bcd\": {\"Summoned Skull\": 5}}\n    }\n}\n");
    }
    {
        ModProjectPool new_pools[] = {
            pool_edit("drops", "Heishin", "tec", "{\"Shadow Spell\": 64}", KEYS("Heishin"), NULL),
            pool_edit("drops", "Heishin", "pow", "{\"Summoned Skull\": 20}", KEYS("Heishin"), NULL),
            pool_edit("drops", "Heishin", "bcd", "{\"Summoned Skull\": 5}", KEYS("Heishin"), NULL)
        };
        check_pools("new pools in the order pow, bcd, tec", "{\"drops\": {\"Heishin\": {\"notes\": 1}}}", new_pools,
                    3, "{\n    \"drops\": {\n        \"Heishin\": {\"notes\": 1, \"pow\": {\"Summoned Skull\": 20}, "
                    "\"bcd\": {\"Summoned Skull\": 5}, \"tec\": {\"Shadow Spell\": 64}}\n    }\n}\n");
    }
    {
        ModProjectPool away[] = { pool_edit("drops", "Heishin", "tec", "{}", KEYS("Heishin"), NULL) };
        check_pools("a pool taken away", "{\"drops\": {\"Heishin\": {\"pow\": {\"Summoned Skull\": 20}, "
                    "\"tec\": {\"Shadow Spell\": 64}}}}", away, 1,
                    "{\n    \"drops\": {\n        \"Heishin\": {\"pow\": {\"Summoned Skull\": 20}}\n    }\n}\n");
    }
    {
        ModProjectPool away[] = { pool_edit("drops", "Heishin", "pow", "{}", KEYS("Heishin"), NULL),
                                               pool_edit("drops", "Heishin", "tec", "{}", KEYS("Heishin"), NULL) };
        check_pools("a duelist with no pools is removed", "{\"id\": \"m\", \"drops\": {\"Heishin\": {\"pow\": "
                    "{\"Summoned Skull\": 20}, \"tec\": {\"Shadow Spell\": 64}}, \"Kaiba\": {\"pow\": "
                    "{\"Sonic Maid\": 40}}}}", away, 2,
                    "{\n    \"id\": \"m\",\n    \"drops\": {\n        \"Kaiba\": {\"pow\": {\"Sonic Maid\": 40}}\n"
                    "    }\n}\n");
    }
    {
        ModProjectPool away[] = { pool_edit("drops", "Heishin", "pow", "{}", KEYS("Heishin"), NULL) };
        check_pools("a table with no duelists is removed", "{\"id\": \"m\", \"drops\": {\"Heishin\": {\"pow\": "
                    "{\"Summoned Skull\": 20}}}}", away, 1, "{\n    \"id\": \"m\"\n}\n");
    }
    {
        ModProjectPool away[] = { pool_edit("drops", "Heishin", "pow", "{}", KEYS("Heishin"), NULL) };
        check_pools("an empty table that was there stays", "{\"id\": \"m\", \"drops\": {}}", away, 1,
                    "{\n    \"id\": \"m\",\n    \"drops\": {}\n}\n");
    }
    {
        ModProjectPool add[] = { pool_edit("drops", "Heishin", "pow", "{\"Summoned Skull\": 20}", KEYS("Heishin"), NULL) };
        check_pools("a missing table goes after cards", "{\"id\": \"m\", \"cards\": [], \"name\": \"M\"}", add, 1,
                    "{\n    \"id\": \"m\",\n    \"cards\": [],\n    \"drops\": {\n        \"Heishin\": {\"pow\": "
                    "{\"Summoned Skull\": 20}}\n    },\n    \"name\": \"M\"\n}\n");
        check_pools("a table after cards is not added twice", "{\"cards\": [], \"id\": \"m\", \"drops\": "
                    "{\"Kaiba\": {\"pow\": {\"Sonic Maid\": 40}}}}", add, 1,
                    "{\n    \"cards\": [],\n    \"id\": \"m\",\n    \"drops\": {\n        \"Kaiba\": {\"pow\": "
                    "{\"Sonic Maid\": 40}},\n        \"Heishin\": {\"pow\": {\"Summoned Skull\": 20}}\n    }\n}\n");
        check_pools("a missing table goes at the end without cards", "{\"id\": \"m\"}", add, 1,
                    "{\n    \"id\": \"m\",\n    \"drops\": {\n        \"Heishin\": {\"pow\": {\"Summoned Skull\": "
                    "20}}\n    }\n}\n");
        check_pools("a new mod gets its table after cards", NULL, add, 1,
                    "{\n    \"id\": \"mod\",\n    \"name\": \"\",\n    \"version\": \"1.0\",\n    \"cards\": [],\n"
                    "    \"drops\": {\n        \"Heishin\": {\"pow\": {\"Summoned Skull\": 20}}\n    }\n}\n");
    }
    {
        ModProjectPool add[] = { pool_edit("drops", "Kaiba", "pow", "{\"Sonic Maid\": 40}", KEYS("Kaiba"), NULL) };
        check_pools("a new duelist goes at the end", "{\"drops\": {\"Heishin\": {\"pow\": {\"Summoned Skull\": "
                    "20}}, \"Rex\": {\"pow\": {\"Armored Lizard\": 30}}}}", add, 1,
                    "{\n    \"drops\": {\n        \"Heishin\": {\"pow\": {\"Summoned Skull\": 20}},\n        \"Rex\": "
                    "{\"pow\": {\"Armored Lizard\": 30}},\n        \"Kaiba\": {\"pow\": {\"Sonic Maid\": 40}}\n    "
                    "}\n}\n");
    }
    {
        ModProjectPool edit[] = { pool_edit("drops", "Jono 2nd", "pow", "{\"Thousand Dragon\": 20}", KEYS("Jono 2nd"), NULL) };
        check_pools("another spelling keeps its place", "{\"drops\": {\"Heishin\": {\"pow\": {\"Summoned Skull\": "
                    "20}}, \"Jono 2nd\": {\"pow\": {\"Thousand Dragon\": 10}}, \"Kaiba\": {\"pow\": {\"Sonic Maid\": "
                    "40}}}}", edit, 1,
                    "{\n    \"drops\": {\n        \"Heishin\": {\"pow\": {\"Summoned Skull\": 20}},\n        "
                    "\"Jono 2nd\": {\"pow\": {\"Thousand Dragon\": 20}},\n        \"Kaiba\": {\"pow\": "
                    "{\"Sonic Maid\": 40}}\n    }\n}\n");
    }
    {
        ModProjectPool edit[] = { pool_edit("drops", "Jono", "pow", "{\"Winged Dragon #1\": 50}", KEYS("Jono 2nd"), NULL) };
        check_pools("the file's spelling is kept for a pool added", "{\"drops\": {\"Jono 2nd\": {\"pow\": "
                    "{\"Thousand Dragon\": 10}}}}", edit, 1,
                    "{\n    \"drops\": {\n        \"Jono 2nd\": {\"pow\": {\"Winged Dragon #1\": 50}}\n    }\n}\n");
    }
    {
        /* "pow" and "S/A-POW" are one pool to the game, applied in turn: the editor's last edit of it is what
         * the screen showed, written once, where the first spelling is. */
        ModProjectPool edit[] = { pool_edit("drops", "Jono", "pow", "{\"Winged Dragon #1\": 50}", KEYS("Jono"), NULL) };
        check_pools("two spellings of one pool are written once", "{\"drops\": {\"Jono\": {\"S/A-POW\": "
                    "{\"Thousand Dragon\": 10}, \"pow\": {\"Thousand Dragon\": 20}, \"bcd\": {\"Dark Hole\": 5}}}}",
                    edit, 1,
                    "{\n    \"drops\": {\n        \"Jono\": {\"S/A-POW\": {\"Winged Dragon #1\": 50}, \"bcd\": "
                    "{\"Dark Hole\": 5}}\n    }\n}\n");
    }
    {
        ModProjectPool edit[] = { pool_edit("decks", "Heishin", NULL, "{\"Summoned Skull\": 2}", KEYS("Heishin"), NULL) };
        check_pools("a decks body is the duelist's value", "{\"decks\": {\"Heishin\": {\"Summoned Skull\": 1, "
                    "\"Dark Hole\": 1}, \"Kaiba\": {\"Sonic Maid\": 3}}}", edit, 1,
                    "{\n    \"decks\": {\n        \"Heishin\": {\"Summoned Skull\": 2},\n        \"Kaiba\": "
                    "{\"Sonic Maid\": 3}\n    }\n}\n");
    }
    {
        ModProjectPool add[] = { pool_edit("decks", "Kaiba", NULL, "{\"Sonic Maid\": 3}", KEYS("Kaiba"), NULL) };
        check_pools("a new decks duelist", "{\"decks\": {\"Heishin\": {\"Summoned Skull\": 1}}}", add, 1,
                    "{\n    \"decks\": {\n        \"Heishin\": {\"Summoned Skull\": 1},\n        \"Kaiba\": "
                    "{\"Sonic Maid\": 3}\n    }\n}\n");
    }
    {
        ModProjectPool away[] = { pool_edit("decks", "Heishin", NULL, "{}", KEYS("Heishin"), NULL) };
        check_pools("a decks duelist taken away", "{\"decks\": {\"Heishin\": {\"Summoned Skull\": 1}, \"Kaiba\": "
                    "{\"Sonic Maid\": 3}}}", away, 1,
                    "{\n    \"decks\": {\n        \"Kaiba\": {\"Sonic Maid\": 3}\n    }\n}\n");
    }
    {
        /* A decks pool is the duelist's whole value: what the file has beside the pool (a
         * card the edit does not name) stays, and the cards the edit lists are written. */
        ModProjectPool edit[] = { pool_edit("decks", "Heishin", NULL,
                                            "{\"replace\": true, \"Summoned Skull\": 1000, \"Dark Hole\": 1048}",
                                            KEYS("Heishin"), NULL) };
        check_pools("a decks pool written with replace", "{\"decks\": {\"Heishin\": {\"Summoned Skull\": 1, "
                    "\"Dark Hole\": 1, \"notes\": 3}, \"Kaiba\": {\"Sonic Maid\": 3}}}", edit, 1,
                    "{\n    \"decks\": {\n        \"Heishin\": {\"replace\": true, \"Summoned Skull\": 1000, "
                    "\"Dark Hole\": 1048},\n        \"Kaiba\": {\"Sonic Maid\": 3}\n    }\n}\n");
    }
    {
        /* A fixed deck is kept byte for byte while the editor has nothing to say of it. */
        ModProjectPool none[] = { pool_edit(NULL, NULL, NULL, NULL, NULL, NULL) };
        check_pools("a fixed deck kept as written", "{\"decks\": {\"Heishin\": {\"fixed\": true, \"Summoned Skull\": 20, "
                    "\"Dark Hole\": 20}}}", none, 0,
                    "{\n    \"decks\": {\n        \"Heishin\": {\"fixed\": true, \"Summoned Skull\": 20, "
                    "\"Dark Hole\": 20}\n    }\n}\n");
    }
    {
        /* And it stays so when another opponent's deck is edited: the fixed entry is not a pool to merge. */
        ModProjectPool edit[] = { pool_edit("decks", "Kaiba", NULL, "{\"Sonic Maid\": 3}", KEYS("Kaiba"), NULL) };
        check_pools("a fixed deck kept while another opponent's is edited", "{\"decks\": {\"Heishin\": {\"fixed\": "
                    "true, \"Summoned Skull\": 20, \"Dark Hole\": 20}}}", edit, 1,
                    "{\n    \"decks\": {\n        \"Heishin\": {\"fixed\": true, \"Summoned Skull\": 20, "
                    "\"Dark Hole\": 20},\n        \"Kaiba\": {\"Sonic Maid\": 3}\n    }\n}\n");
    }
    {
        /* The same for a table given as a file name: it is not read, and stays the name. */
        ModProjectPool none[] = { pool_edit(NULL, NULL, NULL, NULL, NULL, NULL) };
        check_pools("a decks file name kept when untouched", "{\"decks\": \"my-decks.json\", \"id\": \"m\"}", none, 0,
                    "{\n    \"decks\": \"my-decks.json\",\n    \"id\": \"m\"\n}\n");
    }
    {
        ModProjectPool heishin[] = { pool_edit("decks", "Heishin", NULL, "{\"Summoned Skull\": 2}", KEYS("Heishin"), NULL) };
        refuse_pools("a decks edit over a table given as a file", "{\"decks\": \"my-decks.json\"}", heishin, 1);
    }
    {
        ModProjectPool replace[] = { pool_edit("drops", "Heishin", "pow", "{\"replace\": true}", KEYS("Heishin"), NULL) };
        check_pools("\"replace\" is kept", "{\"drops\": {\"Heishin\": {\"pow\": {\"Summoned Skull\": 20}}}}",
                    replace, 1,
                    "{\n    \"drops\": {\n        \"Heishin\": {\"pow\": {\"replace\": true}}\n    }\n}\n");
    }
    {
        ModProjectPool one[] = { pool_edit("drops", "Heishin", "pow", "{\"Summoned Skull\": 20}", KEYS("Heishin"), NULL) };
        check_pools("no cards with a pool edit", "{\"id\": \"m\"}", one, 1,
                    "{\n    \"id\": \"m\",\n    \"drops\": {\n        \"Heishin\": {\"pow\": {\"Summoned Skull\": "
                    "20}}\n    }\n}\n");
    }
    {
        ModProjectPool none[] = { pool_edit(NULL, NULL, NULL, NULL, NULL, NULL) };
        check_pools("a string table kept when untouched", "{\"drops\": \"drops.json\"}", none, 0,
                    "{\n    \"drops\": \"drops.json\"\n}\n");
    }
    {
        ModProjectPool bad_value[] = { pool_edit("drops", "Heishin", "pow", "{\"Summoned Skull\": -1}", KEYS("Heishin"), NULL) };
        ModProjectPool bad_frac[] = { pool_edit("drops", "Heishin", "pow", "{\"Summoned Skull\": 1.5}", KEYS("Heishin"), NULL) };
        ModProjectPool bad_text[] = { pool_edit("drops", "Heishin", "pow", "{\"Summoned Skull\": \"20\"}", KEYS("Heishin"), NULL) };
        ModProjectPool bad_replace[] = { pool_edit("drops", "Heishin", "pow", "{\"replace\": 1}", KEYS("Heishin"), NULL) };
        ModProjectPool bad_list[] = { pool_edit("drops", "Heishin", "pow", "[1]", KEYS("Heishin"), NULL) };
        ModProjectPool bad_json[] = { pool_edit("drops", "Heishin", "pow", "{", KEYS("Heishin"), NULL) };
        ModProjectPool bad_pool[] = { pool_edit("drops", "Heishin", "xyz", "{}", KEYS("Heishin"), NULL) };
        ModProjectPool decks_pool[] = { pool_edit("decks", "Heishin", "pow", "{}", KEYS("Heishin"), NULL) };
        ModProjectPool string_table[] = { pool_edit("drops", "Heishin", "pow", "{}", KEYS("Heishin"), NULL) };
        refuse_pools("a negative count", "{}", bad_value, 1);
        refuse_pools("a fraction", "{}", bad_frac, 1);
        refuse_pools("a count as text", "{}", bad_text, 1);
        refuse_pools("\"replace\" not a bool", "{}", bad_replace, 1);
        refuse_pools("a body that is not an object", "{}", bad_list, 1);
        refuse_pools("a body that is not JSON", "{}", bad_json, 1);
        refuse_pools("an unknown pool", "{}", bad_pool, 1);
        refuse_pools("a pool in decks", "{}", decks_pool, 1);
        refuse_pools("a table that names a file", "{\"drops\": \"drops.json\"}", string_table, 1);
    }
    {
        /* The fusions are the file's list with the editor's rules over it: a rule of the
         * same pair (either order) takes the file's place, and everything else -- a rule
         * the editor does not know, a remove, {"remove": "all"}, a "setting" -- stays as
         * it was. A remove only takes the disc's answer away (Tables_Fusion is asked
         * before Tables_FilterFusion), so it does not take a rule of the file's away. */
        static const ModProjectFusion set[] = { { 3, 12, 40, 0 }, { 5, 4, 0, 0 } };
        check_fusions("a pair changed, a pair forbidden",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [12, 3], \"result\": 8}, {\"with\": [1, 2], "
                      "\"result\": 9, \"setting\": \"x\"}, {\"remove\": \"all\"}]}", set, 2, NULL, 0, NULL,
                      /* Kept rules keep their places and their layout; the editor's go last, in the file's order. */
                      "{\n    \"id\": \"m\",\n    \"fusions\": [\n        {\"with\": [1, 2], \"result\": 9, "
                      "\"setting\": \"x\"},\n        {\"remove\": \"all\"},\n        {\"with\": [3, 12], \"result\": 40},\n"
                      "        {\"with\": [4, 5], \"result\": null}\n    ]\n}\n");
        static const ModProjectFusion take[] = { { 0, 0, 0, 0 } };
        static const int nine[] = { 9 };
        /* The remove is written, and the file's rules that make 9 stay: the game still
         * answers them before it looks at the disc's table. */
        check_fusions("a result taken away",
                      "{\"fusions\": [{\"with\": [1, 2], \"result\": 9}, {\"with\": [2, 9], \"result\": 10}, "
                      "{\"remove\": 3}, {\"with\": [2, 7], \"result\": 9}]}", take, 0, nine, 1, NULL,
                      "{\n    \"fusions\": [\n        {\"with\": [1, 2], \"result\": 9},\n        {\"with\": [2, 9], \"result\": 10},\n"
                      "        {\"remove\": 3},\n        {\"with\": [2, 7], \"result\": 9},\n        {\"remove\": 9}\n    ]\n}\n");
        static const ModProjectFusion all[] = { { 0, 0, 0, 0 } };
        static const int every[] = { -1 };
        check_fusions("all removed", "{\"id\": \"m\", \"fusions\": [{\"with\": [1, 2], \"result\": 9}]}", all, 0,
                      every, 1, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [1, 2], \"result\": 9}, "
                      "{\"remove\": \"all\"}]\n}\n");
        check_fusions("a new list", "{\"id\": \"m\"}", set, 2, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [3, 12], \"result\": 40}, "
                      "{\"with\": [4, 5], \"result\": null}]\n}\n");
        static const ModProjectFusion none[] = { { 0, 0, 0, 0 } };
        check_fusions("a list given as a file is kept untouched", "{\"fusions\": \"fusions.json\"}", none, 0, NULL, 0, NULL,
                      "{\n    \"fusions\": \"fusions.json\"\n}\n");
        /* An editor-made mod is {"id": .., "cards": []}: its "cards" member is there, its "fusions" is not, and
         * the fusion edits must still be written (after everything the file has). */
        static const ModProjectFusion rule[] = { { 58, 336, 1, 0 } };
        check_fusions("a fusion added to a mod that has cards", "{\"id\": \"m\", \"cards\": []}", rule, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"cards\": [],\n    \"fusions\": [{\"with\": [58, 336], "
                      "\"result\": 1}]\n}\n");
        check_fusions("fusions go before a table the file already has",
                      "{\"id\": \"m\", \"cards\": [], \"drops\": {\"Kaiba\": {\"pow\": {\"Sonic Maid\": 40}}}}",
                      rule, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"cards\": [],\n    \"drops\": {\n        \"Kaiba\": {\"pow\": "
                      "{\"Sonic Maid\": 40}}\n    },\n    \"fusions\": [{\"with\": [58, 336], \"result\": 1}]\n}\n");
        check_fusions("a fusion added to a mod that has cards and a name",
                      "{\"id\": \"m\", \"cards\": [], \"name\": \"M\"}", rule, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"cards\": [],\n    \"name\": \"M\",\n    \"fusions\": "
                      "[{\"with\": [58, 336], \"result\": 1}]\n}\n");
        /* Several removes: each written once, and one the file already has is not written twice. */
        static const int pair_removed[] = { 3, 5 };
        check_fusions("two results taken away",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [9, 9], \"result\": 4}]}", none, 0, pair_removed, 2, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [9, 9], \"result\": 4}, {\"remove\": 3}, "
                      "{\"remove\": 5}]\n}\n");
        check_fusions("a remove the file has is kept once",
                      "{\"id\": \"m\", \"fusions\": [{\"remove\": 3}, {\"with\": [1, 2], \"result\": 5}]}", none, 0,
                      pair_removed, 2, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"remove\": 3}, {\"with\": [1, 2], \"result\": 5}, "
                      "{\"remove\": 5}]\n}\n");
        /* Item 6: a mod's rule and the remove of its result, saved unchanged: the pair still
         * fuses, so it is not rewritten as {"with": [A, B], "result": null}. */
        check_fusions("a rule and the remove of its result are kept", "{\"id\": \"m\", \"fusions\": "
                      "[{\"with\": [2, 4], \"result\": 5}, {\"remove\": 5}]}", none, 0, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [2, 4], \"result\": 5}, {\"remove\": 5}]\n}\n");
        /* Item 1: a with rule with no "result" member is one the game drops (tables.c read_fusion
         * notes it and returns): Save keeps it as it is, never rewriting it as "result": null. */
        check_fusions("a rule with no result is kept as it is", "{\"id\": \"m\", \"fusions\": [{\"with\": [1, 2]}, "
                      "{\"with\": [3, 4], \"result\": null}]}", none, 0, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [1, 2]}, {\"with\": [3, 4], \"result\": null}]\n}\n");
        check_fusions("a rule with no result is not turned into a forbid by an edit",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [1, 2]}]}", rule, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [1, 2]}, {\"with\": [58, 336], "
                      "\"result\": 1}]\n}\n");
        refuse_fusions("a list given as a file, with an edit", "{\"fusions\": \"fusions.json\"}", set, 2, NULL, 0);
        /* The mod's own cards: the editor numbers them 723 up, and mod.json writes each as its text
         * ("<mod id>:<key>:1"). A rule of one is written as that text, and a rule the file has as a
         * text is the same rule. */
        static const ModProjectOwn ding[] = { { 723, "mod:ding:1" }, { 724, "mod:dong:1" } };
        static const ModProjectFusion own_rule[] = { { 723, 5, 724, 0 } };
        static const ModProjectFusion own_edit[] = { { 5, 723, 40, 0 } };
        static const int own_removed[] = { 723 };
        test_own = ding;
        test_own_count = 2;
        check_fusions("a rule with own cards, written as texts", "{\"id\": \"m\"}", own_rule, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [5, \"mod:ding:1\"], "
                      "\"result\": \"mod:dong:1\"}]\n}\n");
        check_fusions("an own card first in the file's rule is edited once",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [\"mod:ding:1\", 5], \"result\": 9}]}",
                      own_edit, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [5, \"mod:ding:1\"], \"result\": 40}]\n}\n");
        check_fusions("an own card second in the file's rule is edited once",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [5, \"mod:ding:1\"], \"result\": 9}]}",
                      own_edit, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [5, \"mod:ding:1\"], \"result\": 40}]\n}\n");
        check_fusions("a remove of an own card is written as its text", "{\"id\": \"m\"}",
                      none, 0, own_removed, 1, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"remove\": \"mod:ding:1\"}]\n}\n");
        check_fusions("a remove the file has of an own card is not written twice",
                      "{\"id\": \"m\", \"fusions\": [{\"remove\": \"mod:ding:1\"}]}", none, 0, own_removed, 1, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"remove\": \"mod:ding:1\"}]\n}\n");
        check_fusions("another mod's card and a text without \":1\" stay as they are",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [\"other:ding:1\", 5], \"result\": 9}, "
                      "{\"with\": [\"mod:ding\", 5], \"result\": 8}]}", own_edit, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [\n        {\"with\": [\"other:ding:1\", 5], \"result\": 9},\n"
                      "        {\"with\": [\"mod:ding\", 5], \"result\": 8},\n"
                      "        {\"with\": [5, \"mod:ding:1\"], \"result\": 40}\n    ]\n}\n");
        static const ModProjectFusion unknown[] = { { 725, 5, 40, 0 } };
        refuse_fusions("an own card the mod does not have", "{\"id\": \"m\"}", unknown, 1, NULL, 0);
        /* A drop: the pair's rules leave the file and none is written in their place (a null would
         * forbid the fusion a copy has from its base). */
        static const ModProjectFusion drop_own[] = { { 5, 723, 0, 1 } };
        static const ModProjectFusion drop_own_reverse[] = { { 723, 5, 0, 1 } };
        check_fusions("a drop of an own pair, the rule given as a text",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [\"mod:ding:1\", 5], \"result\": 9}, "
                      "{\"with\": [1, 2], \"result\": 3}]}",
                      drop_own, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [1, 2], \"result\": 3}]\n}\n");
        check_fusions("a drop of an own pair, the other way round, among several",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [1, 2], \"result\": 5}, "
                      "{\"with\": [5, \"mod:ding:1\"], \"result\": 9}]}", drop_own_reverse, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [1, 2], \"result\": 5}]\n}\n");
        check_fusions("a drop of a pair the file has twice",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [5, \"mod:ding:1\"], \"result\": 9}, "
                      "{\"with\": [1, 2], \"result\": 4}, "
                      "{\"with\": [\"mod:ding:1\", 5], \"result\": 3}]}", drop_own, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [1, 2], \"result\": 4}]\n}\n");
        static const ModProjectFusion drop_empty[] = { { 5, 723, 0, 1 } };
        check_fusions("a drop that leaves the list empty writes an empty list",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [5, \"mod:ding:1\"], \"result\": 9}, "
                      "{\"with\": [1, 2], \"result\": 4}]}", drop_empty, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [1, 2], \"result\": 4}]\n}\n");
        check_fusions("a drop of a pair the file has not leaves it as it is",
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [1, 2], \"result\": 5}]\n}\n",
                      drop_own, 1, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [1, 2], \"result\": 5}]\n}\n");
        check_fusions("a drop and a remove of an own card only own still knows",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [1, 2], \"result\": 5}]}",
                      drop_own, 1, own_removed, 1, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [1, 2], \"result\": 5}, "
                      "{\"remove\": \"mod:ding:1\"}]\n}\n");
        test_own = NULL;
        test_own_count = 0;
        check_fusions("a file without own cards is kept as it is",
                      "{\"id\": \"m\", \"fusions\": [{\"with\": [2, 4], \"result\": 5}]}", none, 0, NULL, 0, NULL,
                      "{\n    \"id\": \"m\",\n    \"fusions\": [{\"with\": [2, 4], \"result\": 5}]\n}\n");
    }
    {
        /* Rituals: the file's entries stay as they are (a "setting" one too, and one the editor
         * does not know); the editor's entry for a ritual card goes last, its card and EVERY
         * key of its body (tributes, tributes_from, result). */
        static const ModProjectRitual changed[] = { { 10, "{\"tributes\": [2, {\"type\": \"Dragon\"}], "
                                                       "\"tributes_from\": \"hand\", \"result\": 5}", 1 } };
        check_rituals("an entry changed, every key written",
                      "{\"id\": \"m\", \"rituals\": [{\"card\": 10, \"tributes\": [1, 2, 3], \"result\": 4}, "
                      "{\"card\": 11, \"tributes\": [1], \"result\": 7, \"setting\": \"x\"}, {\"card\": 12}]}",
                      changed, 1,
                      "{\n    \"id\": \"m\",\n    \"rituals\": [\n        {\"card\": 11, \"tributes\": [1], "
                      "\"result\": 7, \"setting\": \"x\"},\n        {\"card\": 12},\n        {\"card\": 10, "
                      "\"tributes\": [2, {\"type\": \"Dragon\"}], \"tributes_from\": \"hand\", \"result\": 5}\n    ]\n}\n");
        /* A new list, and a body that takes the ritual away ("result": null is written). */
        static const ModProjectRitual gone[] = { { 20, "{\"result\": null}", 0 } };
        check_rituals("a new list, a ritual taken away", "{\"id\": \"m\"}", gone, 1,
                      "{\n    \"id\": \"m\",\n    \"rituals\": [{\"card\": 20, \"result\": null}]\n}\n");
        /* A card written by name in the file is the same ritual as its number: it is not the
         * editor's own entry (the script decides that: its own entries are card numbers), so it
         * stays as it is, and the editor's entry goes after it. */
        static const ModProjectRitual by_name[] = { { 3, "{\"tributes\": [1], \"result\": 2}", 0 } };
        check_rituals("a card named in the file is kept, the editor's entry after it",
                      "{\"id\": \"m\", \"rituals\": [{\"card\": \"Blue-Eyes\", \"tributes\": [1], \"result\": 9}]}",
                      by_name, 1,
                      "{\n    \"id\": \"m\",\n    \"rituals\": [{\"card\": \"Blue-Eyes\", \"tributes\": [1], "
                      "\"result\": 9}, {\"card\": 3, \"tributes\": [1], \"result\": 2}]\n}\n");
        /* A list given as a file is kept untouched when nothing is edited. */
        check_rituals("a list given as a file is kept untouched", "{\"rituals\": \"rituals.json\"}", NULL, 0,
                      "{\n    \"rituals\": \"rituals.json\"\n}\n");
        static const ModProjectRitual bad_card[] = { { 0, "{}", 0 } };
        static const ModProjectRitual bad_body[] = { { 5, "[1]", 0 } };
        refuse_rituals("a ritual with no card", "{}", bad_card, 1);
        refuse_rituals("a body that is not an object", "{}", bad_body, 1);
        refuse_rituals("a list given as a file, with an edit", "{\"rituals\": \"rituals.json\"}", changed, 1);
    }
    {
        /* A card the disc does not have, kept by name (editor/project.lua kept_cards): the written pool
         * keeps it, as "New Card": 100, beside the weights the editor gives. */
        ModProjectPool kept[] = { pool_edit("drops", "Heishin", "pow", "{\"2\": 512, \"New Card\": 100}", KEYS("Heishin"), NULL) };
        check_written_pool("a card kept by name is written by name",
                           "{\"drops\": {\"Heishin\": {\"pow\": {\"New Card\": 100, \"2\": 512}}}}", kept, 1,
                           "drops", "Heishin", "pow", "{\"2\": 512, \"New Card\": 100}");
    }
    {
        /* The edited duelist's entry goes last of the entries that apply to it: an "all" after it in
         * the file would apply over it, so the file's one is moved before it, keeping the others' order. */
        ModProjectPool edit[] = { pool_edit("drops", "Heishin", "pow",
                                            "{\"replace\": true, \"Summoned Skull\": 100}",
                                            KEYS("Heishin"), KEYS("all")) };
        check_written_pool("the edited entry goes after \"all\"",
                           "{\"drops\": {\"Heishin\": {\"pow\": {\"Summoned Skull\": 20}}, \"all\": {\"pow\": "
                           "{\"Dark Hole\": 10}}, \"Kaiba\": {\"pow\": {\"Sonic Maid\": 40}}}}", edit, 1,
                           "drops", "Heishin", "pow", "{\"replace\": true, \"Summoned Skull\": 100}");
        check_pools("and the others keep their order",
                    "{\"drops\": {\"Heishin\": {\"pow\": {\"Summoned Skull\": 20}}, \"all\": {\"pow\": "
                    "{\"Dark Hole\": 10}}, \"Kaiba\": {\"pow\": {\"Sonic Maid\": 40}}}}", edit, 1,
                    "{\n    \"drops\": {\n        \"all\": {\"pow\": {\"Dark Hole\": 10}},\n        \"Kaiba\": "
                    "{\"pow\": {\"Sonic Maid\": 40}},\n        \"Heishin\": {\"pow\": {\"replace\": true, "
                    "\"Summoned Skull\": 100}}\n    }\n}\n");
    }
    {
        /* The same for a deck: a later "all" is moved before the edited duelist's entry. */
        ModProjectPool edit[] = { pool_edit("decks", "Kaiba", NULL, "{\"replace\": true, \"Sonic Maid\": 100}", KEYS("Kaiba"), KEYS("all")) };
        check_pools("a deck's entry goes after \"all\" too",
                    "{\"decks\": {\"Kaiba\": {\"Sonic Maid\": 30}, \"all\": {\"Summoned Skull\": 10}}}", edit, 1,
                    "{\n    \"decks\": {\n        \"all\": {\"Summoned Skull\": 10},\n        \"Kaiba\": "
                    "{\"replace\": true, \"Sonic Maid\": 100}\n    }\n}\n");
    }
    {
        /* The equips are the file's list with the editor's entries after it: an entry the editor does
         * not know, a "setting", a bare bonus entry, a type entry -- all stay as they were -- and the
         * editor's entry of a card goes last, where the game reads it after them. */
        static const ModProjectEquip set[] = {
            { 20, 1, "{\"add\": [12], \"remove\": [13]}", 0 },
            { 21, 0, "{}", 0 },
        };
        /* "Dark Energy" is card 21 on this test's disc names. */
        check_equips("the file's entries kept, the editor's after them",
                     "{\"id\": \"m\", \"equips\": [{\"card\": 20, \"add\": [5], \"setting\": \"x\"}, "
                     "{\"card\": 21, \"add\": [6]}, {\"bonus_if\": {\"Dragon\": 300}}]}",
                     set, 2,
                     /* Not one line: the list is past json_write.c's ONE_LINE_MAX (110 code points), so it is
                      * written a member a line, as any long array is. */
                     "{\n    \"id\": \"m\",\n    \"equips\": [\n        {\"card\": 20, \"add\": [5], \"setting\": \"x\"},\n"
                     "        {\"card\": 21, \"add\": [6]},\n        {\"bonus_if\": {\"Dragon\": 300}},\n"
                     "        {\"card\": 20, \"add\": [12], \"remove\": [13]}\n    ]\n}\n");
        /* Its own entry -- the one the script names by own_at (the 1st of the list) -- is left out, and the
         * editor's is written at the end, not twice. */
        static const ModProjectEquip own_first[] = { { 20, 1, "{\"add\": [12], \"remove\": [13]}", 1 } };
        check_equips("the editor's entry is replaced, not duplicated",
                     "{\"id\": \"m\", \"equips\": [{\"card\": 20, \"add\": [7], \"remove\": []}, "
                     "{\"card\": 20, \"add\": [5]}]}",
                     own_first, 1,
                     "{\n    \"id\": \"m\",\n    \"equips\": [{\"card\": 20, \"add\": [5]}, "
                     "{\"card\": 20, \"add\": [12], \"remove\": [13]}]\n}\n");
        /* And one of a card with no edit now is the file's: it stays, as it was. */
        static const ModProjectEquip no_edits[] = { { 0, 0, NULL, 0 } };
        check_equips("the editor's entry of a card no longer edited stays",
                     "{\"id\": \"m\", \"equips\": [{\"card\": 20, \"add\": [7], \"remove\": []}]}",
                     no_edits, 0,
                     "{\n    \"id\": \"m\",\n    \"equips\": [{\"card\": 20, \"add\": [7], \"remove\": []}]\n}\n");
        /* A hand-written entry that is only a card add is not the editor's: it stays. */
        check_equips("a hand-written add alone stays",
                     "{\"id\": \"m\", \"equips\": [{\"card\": 20, \"add\": [5]}]}",
                     set, 1,
                     "{\n    \"id\": \"m\",\n    \"equips\": [{\"card\": 20, \"add\": [5]}, "
                     "{\"card\": 20, \"add\": [12], \"remove\": [13]}]\n}\n");
        static const ModProjectEquip new_list[] = { { 20, 1, "{\"add\": [\"Dragon\"], \"remove\": []}", 0 } };
        check_equips("a new list", "{\"id\": \"m\"}", new_list, 1,
                     "{\n    \"id\": \"m\",\n    \"equips\": [{\"card\": 20, \"add\": [\"Dragon\"], \"remove\": []}]\n}\n");
        check_equips("an equip added to a mod that has cards", "{\"id\": \"m\", \"cards\": []}", new_list, 1,
                     "{\n    \"id\": \"m\",\n    \"cards\": [],\n    \"equips\": [{\"card\": 20, \"add\": [\"Dragon\"], "
                     "\"remove\": []}]\n}\n");
        /* The entries the editor did not change stay byte for byte, a setting among them. */
        static const ModProjectEquip none[] = { { 0, 0, NULL, 0 } };
        check_equips("a list given as a file is kept untouched", "{\"equips\": \"equips.json\"}", none, 0,
                     "{\n    \"equips\": \"equips.json\"\n}\n");
        check_equips("a second list is kept as it is",
                     "{\"equips\": [{\"card\": 20, \"add\": [5]}], \"equips\": [{\"card\": 20, \"add\": [6]}]}",
                     none, 0,
                     "{\n    \"equips\": [{\"card\": 20, \"add\": [5]}],\n    \"equips\": [{\"card\": 20, \"add\": [6]}]\n}\n");
        refuse_equips("a list given as a file, with an edit", "{\"equips\": \"equips.json\"}", new_list, 1);
        /* The body collect_equips (editor_data.c) builds for an equip the screen changed:
         * {"add": [...], "remove": [...]}, the card the entry's own. It was once written
         * without the members' names ({[12], [13]}), and the save failed: what the merge
         * makes of that text is checked too, so it is never accepted again. */
        static const ModProjectEquip screen_body[] = { { 20, 1, "{\"add\": [12], \"remove\": [13]}", 0 } };
        check_equips("the body the editor's save builds", "{\"id\": \"m\"}", screen_body, 1,
                     "{\n    \"id\": \"m\",\n    \"equips\": [{\"card\": 20, \"add\": [12], \"remove\": [13]}]\n}\n");
        static const ModProjectEquip keyless[] = { { 20, 1, "{[12], [13]}", 0 } };
        refuse_equips("an entry body without its members' names", "{}", keyless, 1);
        static const ModProjectEquip bad_body[] = { { 20, 1, "[1]", 0 } };
        refuse_equips("a body that is not an object", "{}", bad_body, 1);
        static const ModProjectEquip bad_card[] = { { 723, 1, "{}", 0 } };
        refuse_equips("a card past the disc's", "{}", bad_card, 1);
        static const ModProjectEquip none_card[] = { { 0, 1, "{}", 0 } };
        refuse_equips("no card", "{}", none_card, 1);
        static const ModProjectEquip bad_json[] = { { 20, 1, "{", 0 } };
        refuse_equips("a body that is not JSON", "{}", bad_json, 1);
        /* The mod's own cards: an equip of one is written as its text ("<mod id>:<key>:1"), and the
         * file's entry at own_at whose card is that text is the editor's own, replaced once. */
        static const ModProjectOwn own_cards[] = { { 723, "mod:ding:1" }, { 724, "mod:dong:1" } };
        static const ModProjectEquip own_card[] = { { 723, 1, "{\"add\": [12], \"remove\": []}", 0 } };
        static const ModProjectEquip own_replaced[] = { { 723, 1, "{\"add\": [12], \"remove\": [13]}", 2 } };
        static const ModProjectEquip own_unknown[] = { { 725, 1, "{}", 0 } };
        test_own = own_cards;
        test_own_count = 2;
        check_equips("an own equip card is written as its text", "{\"id\": \"m\"}", own_card, 1,
                     "{\n    \"id\": \"m\",\n    \"equips\": [{\"card\": \"mod:ding:1\", \"add\": [12], "
                     "\"remove\": []}]\n}\n");
        check_equips("the file's own entry of an own card is replaced once",
                     "{\"id\": \"m\", \"equips\": [{\"card\": 5, \"add\": [7]}, "
                     "{\"card\": \"mod:ding:1\", \"add\": [1], \"remove\": []}]}",
                     own_replaced, 1,
                     "{\n    \"id\": \"m\",\n    \"equips\": [{\"card\": 5, \"add\": [7]}, "
                     "{\"card\": \"mod:ding:1\", \"add\": [12], \"remove\": [13]}]\n}\n");
        refuse_equips("an own card the mod does not have", "{}", own_unknown, 1);
        /* The same for rituals: an own card as the rule's card, a plain tribute, a requirement's
         * "card" (with a second condition) and the result, written by the writer as the texts the
         * body already has; and a card above the disc's that own has not, refused. */
        static const ModProjectRitual own_ritual[] = { { 723, "{\"tributes\": [\"mod:ding:1\", "
            "{\"card\": \"mod:ding:1\", \"type\": \"Dragon\", \"max_level\": 4}], \"result\": \"mod:ding:1\"}", 0 } };
        static const ModProjectRitual own_rule_unknown[] = { { 725, "{}", 0 } };
        check_rituals("an own card in a ritual's card, tribute, requirement and result", "{\"id\": \"m\"}",
                      own_ritual, 1,
                      "{\n    \"id\": \"m\",\n    \"rituals\": [\n        {\n            \"card\": \"mod:ding:1\",\n"
                      "            \"tributes\": [\"mod:ding:1\", {\"card\": \"mod:ding:1\", \"type\": \"Dragon\", "
                      "\"max_level\": 4}],\n            \"result\": \"mod:ding:1\"\n        }\n    ]\n}\n");
        refuse_rituals("an own card the mod does not have", "{\"id\": \"m\"}", own_rule_unknown, 1);
        test_own = NULL;
        test_own_count = 0;
        check_equips("a file without own cards is kept as it is",
                     "{\"id\": \"m\", \"equips\": [{\"card\": 20, \"add\": [5]}, {\"card\": \"Six\", \"remove\": [7]}]}",
                     none, 0,
                     "{\n    \"id\": \"m\",\n    \"equips\": [{\"card\": 20, \"add\": [5]}, "
                     "{\"card\": \"Six\", \"remove\": [7]}]\n}\n");
    }
    {
        /* A duelist's face: "portrait" set in its place, last when there was none, or taken away; the name with it,
         * or as it was; an entry that goes takes it along. */
        static const ModProjectFace faces[] = {{1, "images/new.png"}, {2, "images/new.png"}, {3, NULL}, {4, "images/new.png"}, {5, "x.png"}};
        static const ModProjectDuelist edits[] = {{4, 1, "Tea", NULL}, {5, 0, NULL, NULL}};
        ModProject project = {.id = "mod", .duelists = edits, .duelist_count = 2, .faces = faces, .face_count = 5};
        JsonText out = {0};
        char why[256] = "";
        const char *want = "{\"replace\": \"Jono\", \"portrait\": \"images/new.png\", \"name\": 7}";
        if (!ModProject_Merge("{\"id\": \"m\", \"duelists\": [{\"replace\": \"Jono\", \"portrait\": \"old.png\", \"name\": 7, "
                              "\"portrait\": \"twice.png\"}, {\"id\": \"b\", \"copy\": \"2\", \"name\": \"B\"}, "
                              "{\"portrait\": \"c.png\", \"id\": \"c\", \"copy\": \"3\"}, {\"id\": \"d\", \"copy\": \"4\"}, "
                              "{\"id\": \"e\", \"copy\": \"5\"}, {\"id\": \"f\", \"copy\": \"6\", \"portrait\": \"f.png\"}]}",
                              &project, &out, why, sizeof why) ||
            !strstr(out.text, want) || strstr(out.text, "twice") || strstr(out.text, "c.png") || strstr(out.text, "\"e\"") ||
            !strstr(out.text, "{\"id\": \"b\", \"copy\": \"2\", \"name\": \"B\", \"portrait\": \"images/new.png\"}") ||
            !strstr(out.text, "{\"id\": \"c\", \"copy\": \"3\"}") ||
            !strstr(out.text, "{\"id\": \"d\", \"copy\": \"4\", \"name\": \"Tea\", \"portrait\": \"images/new.png\"}") ||
            !strstr(out.text, "{\"id\": \"f\", \"copy\": \"6\", \"portrait\": \"f.png\"}")) {
            printf("FAIL the duelists' faces: %s\n%s\n", why, out.text ? out.text : "(nothing)");
            failures++;
        }
        JsonText_Free(&out);
    }
    {
        /* The duelists: the file's list, the editor's edits of it.
         *   - an entry it did not touch is the file's, byte for byte, a non-object and a refused one too;
         *   - a renamed entry keeps its members and their order, only "name" changed;
         *   - a removed entry is left out; an added one goes last;
         *   - a "duelists" that is a file's name is left as it is;
         *   - every other member of mod.json is kept. */
        static const ModProjectDuelist untouched[] = { { 2, 1, "Tea", NULL } };
        check_duelists("an untouched entry is the file's, a renamed one keeps its order",
                       "{\"id\": \"m\", \"duelists\": [7, {\"id\": \"a\", \"unlock\": {\"wins\": 2}, \"copy\": \"1\"}, "
                       "{\"id\": \"b\", \"copy\": \"2\", \"name\": \"Old\"}], \"cards\": []}",
                       untouched, 1,
                       "{\n    \"id\": \"m\",\n    \"duelists\": [\n        7,\n        {\"id\": \"a\", \"unlock\": "
                       "{\"wins\": 2}, \"copy\": \"1\", \"name\": \"Tea\"},\n        {\"id\": \"b\", \"copy\": "
                       "\"2\", \"name\": \"Old\"}\n    ],\n    \"cards\": []\n}\n");
        static const ModProjectDuelist gone[] = { { 1, 0, NULL, NULL } };
        check_duelists("a removed entry is left out", "{\"id\": \"m\", \"duelists\": [{\"id\": \"a\"}, {\"id\": \"b\"}]}",
                       gone, 1, "{\n    \"id\": \"m\",\n    \"duelists\": [{\"id\": \"b\"}]\n}\n");
        static const ModProjectDuelist gone_all[] = { { 1, 0, NULL, NULL } };
        check_duelists("a list emptied by removals is written empty, as the equips and rituals are",
                       "{\"id\": \"m\", \"duelists\": [{\"id\": \"a\"}], \"extra\": {\"a\": 1}}",
                       gone_all, 1,
                       "{\n    \"id\": \"m\",\n    \"duelists\": [],\n    \"extra\": {\n        \"a\": 1\n    }\n}\n");
        static const ModProjectDuelist added[] = { { 0, 1, NULL, "{\"id\": \"n\", \"copy\": \"1\", \"name\": \"New\"}" } };
        check_duelists("an added entry goes last", "{\"id\": \"m\", \"duelists\": [{\"id\": \"a\"}]}", added, 1,
                       "{\n    \"id\": \"m\",\n    \"duelists\": [{\"id\": \"a\"}, {\"id\": \"n\", \"copy\": \"1\", "
                       "\"name\": \"New\"}]\n}\n");
        check_duelists("a new list", "{\"id\": \"m\"}", added, 1,
                       "{\n    \"id\": \"m\",\n    \"duelists\": [{\"id\": \"n\", \"copy\": \"1\", \"name\": \"New\"}]\n}\n");
        static const ModProjectDuelist none[] = { { 0, 1, NULL, NULL } };
        check_duelists("a list given as a file is left as it is", "{\"id\": \"m\", \"duelists\": \"d.json\", \"name\": \"M\"}",
                       none, 0, "{\n    \"id\": \"m\",\n    \"duelists\": \"d.json\",\n    \"name\": \"M\"\n}\n");
        /* An edit of a "duelists" that is not a list cannot be applied: the Save fails, it never says
         * it wrote what the old member still says. */
        static const ModProjectDuelist rename_one[] = { { 1, 1, "Tea", NULL } };
        refuse_duelists("an object given as duelists", "{\"id\": \"m\", \"duelists\": {\"a\": {\"id\": \"a\"}}}",
                        rename_one, 1);
        refuse_duelists("a file given as duelists", "{\"id\": \"m\", \"duelists\": \"d.json\"}", rename_one, 1);
        static const ModProjectDuelist add_one[] = { { 0, 1, NULL, "{\"id\": \"n\", \"copy\": \"1\"}" } };
        refuse_duelists("an object given as duelists, an entry added", "{\"id\": \"m\", \"duelists\": {\"a\": {\"id\": \"a\"}}}",
                        add_one, 1);
        static const ModProjectDuelist refuse_bad[] = { { 0, 1, NULL, "[1]" } };
        ModProject project = {0};
        JsonText out = {0};
        char why[256] = "";
        project.id = "mod";
        project.duelists = refuse_bad;
        project.duelist_count = 1;
        if (ModProject_Merge("{}", &project, &out, why, sizeof why)) {
            printf("FAIL an added duelist that is not an object: accepted\n");
            failures++;
        }
        JsonText_Free(&out);
    }
    added_tests();
    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("all tests pass\n");
    return 0;
}
