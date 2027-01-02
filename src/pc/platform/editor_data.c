/* yfm.cards and yfm.project (editor_data.h). */
#include "editor_data.h"
#include "paths.h"
#include "platform.h"
#include "pc/cards/cards.h"
#include "pc/cards/cards_on_screen.h"
#include "pc/cards/disc_equips.h"
#include "pc/cards/disc_fusions.h"
#include "pc/cards/disc_rituals.h"
#include "pc/cards/disc_map.h"
#include "pc/cards/disc_pools.h"
#include "pc/cards/passwords.h"
#include "pc/cards/tables.h"
#include "pc/compat/fs.h"
#include "pc/compat/posix.h" /* fsync, and a rename() that replaces, on Windows too */
#include "pc/debug/log.h"
#include "pc/debug/recorder.h"
#include "pc/free_duel/duelists.h"
#include "pc/cards/stars.h"
#include "pc/mods/json.h"
#include "pc/mods/json_write.h"
#include "pc/mods/mod_project.h"
#include "pc/mods/mods.h"
#include "settings.h"
#include "ui_config.h"
#include "pc/third_party/lua/lauxlib.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FOLDER_MAX 64
#define MODS_LISTED 1000
#define PATH_SIZE 1200
/* The fusion rules one Save writes: a pair at most per card of the disc. */
#define FUSION_EDITS_MAX DISC_FUSION_LIST_MAX
/* The equip entries one Save writes: an entry at most per equip card of the disc. */
#define EQUIP_EDITS_MAX CARD_COUNT
#define DUELIST_EDITS_MAX 256
/* The arguments project_save takes from the script: folder, name, cards, drops, fusions, equips,
 * rituals, duelists, info, passwords. */
#define SAVE_ARGS 10 /* and the members, the added cards and the own cards, which may be left out */
/* duelists.c's DUELIST_NAME_MAX: the bytes the game keeps of a name, its end included. */
#define DUELIST_NAME_BYTES 32
/* The ritual rules one Save writes: one per ritual card the editor changed. */
#define RITUAL_EDITS_MAX CARD_COUNT

/* --- yfm.cards --------------------------------------------------------- */

/* The running game's tables the editor reads the card's current numbers from. */
extern int gDuel_adwCardStats[];
extern unsigned char gDuel_abCardLevelAttr[];

/* yfm.cards.edit_now is a one-shot flag: Platform_EditCard sets it before its panel opens, and
 * EditorData_Install reads it here, clearing it as it is read. */
static int edit_now_flag = 0;
void DuelUi_Refresh(void); /* duel_ui.h, which brings the game's types: this file builds without them in tests */
const char *PackShop_OnScreen(void); /* pack_shop.h: this file builds without game headers in tests */
const char *Tower_OnScreen(void); /* tower.h, as the pack's */
int Tower_ScreenCanRefresh(char *why, size_t size);
void Tower_ScreenRefresh(void);
int PackShop_CanRefresh(char *why, size_t size);
void PackShop_Refresh(void);

static int clicked_ui = -1;

void EditorData_SetEditNow(int on) { edit_now_flag = on; }
void EditorData_SetClickedUi(int element) { clicked_ui = element; }
int EditorData_TakeEditNow(void)
{
    int flag = edit_now_flag;
    edit_now_flag = 0;
    return flag;
}
static int take_clicked_ui(void)
{
    int ui = clicked_ui;
    clicked_ui = -1;
    return ui;
}

static void set_integer(lua_State *L, const char *name, int value)
{
    lua_pushinteger(L, value);
    lua_setfield(L, -2, name);
}

/* yfm.cards.game(card): the card's name and numbers as the running game holds them, read
 * from its own tables (card_storage.c), where a mod's changes live. `card` is a
 * disc card id (1..722) or a card identity (cards.h Cards_FindIdentity); nil when
 * there is no such card. The editor's own facts (yfm.cards.disc) come from the
 * mod being edited, not the mods this run has on. */
static int cards_game(lua_State *L)
{
    char name[256];
    int id;
    unsigned v;
    if (lua_type(L, 1) == LUA_TSTRING) {
        id = Cards_FindIdentity(lua_tostring(L, 1));
        if (id <= 0) return 0;
    } else {
        id = (int)luaL_checkinteger(L, 1);
        if (id < CARD_ID_FIRST || id > CARD_COUNT) return 0;
    }
    /* No such card: outside what this run has (Cards_Valid, cards.h). */
    if (!Cards_Valid(id)) return 0;
    v = (unsigned)gDuel_adwCardStats[id - 1];
    lua_createtable(L, 0, 4);
    if (Cards_NameUtf8(id, name, sizeof(name))) {
        lua_pushstring(L, name);
        lua_setfield(L, -2, "name");
    }
    set_integer(L, "attack", (int)((v & 0x1FF) * 10));
    set_integer(L, "defense", (int)(((v >> 9) & 0x1FF) * 10));
    set_integer(L, "level", gDuel_abCardLevelAttr[id] & 0xF);
    return 1;
}

static int cards_disc(lua_State *L)
{
    int id = (int)luaL_checkinteger(L, 1);
    CardDiscFacts facts;
    char name[256], text[1024];
    if (!Cards_DiscFacts(id, &facts) || !Cards_DiscNameUtf8(id, name, sizeof(name)) ||
        !Cards_DiscDescriptionUtf8(id, text, sizeof(text)))
        return 0;
    lua_createtable(L, 0, 14);
    set_integer(L, "id", id);
    lua_pushstring(L, name);
    lua_setfield(L, -2, "name");
    lua_pushstring(L, text);
    lua_setfield(L, -2, "description");
    set_integer(L, "attack", facts.attack);
    set_integer(L, "defense", facts.defense);
    set_integer(L, "level", facts.level);
    set_integer(L, "type", facts.type);
    set_integer(L, "attribute", facts.attribute);
    set_integer(L, "star1", facts.star1);
    set_integer(L, "star2", facts.star2);
    /* The ids a card's rules may be written for too (tables.c Tables_Equip): a replaced card's
     * base, and the card it plays as. The disc's own cards are their own: gCard_awBaseId and
     * effect_ids hold what the mods on in this run say (cards.c), and a mod active must not leak
     * into the mod being edited. */
    set_integer(L, "base", id);
    set_integer(L, "effect", id);
    /* The disc's password and price (the Password screen's table), not what a mod of this run makes
     * them: the editor edits the mod, so it shows the disc. A password is eight digits, or "" for
     * none, as the FM Editor writes it (manifest.py build_passwords). */
    {
        unsigned password, price;
        char digits[9];
        if (!CardPassword_DiscValues(id, &password, &price) || password == CARD_PASSWORD_NONE) *digits = '\0';
        else snprintf(digits, sizeof(digits), "%08X", password);
        lua_pushstring(L, digits);
        lua_setfield(L, -2, "password");
        set_integer(L, "price", (int)price);
    }
    return 1;
}

/* --- yfm.pools --------------------------------------------------------- */

/* The disc's pool names as mods write them, in the disc's order. */
static const struct {
    const char *name;
    int pool;
} pool_names[] = {{"pow", DISC_POOL_POW}, {"bcd", DISC_POOL_BCD}, {"tec", DISC_POOL_TEC}, {"deck", DISC_POOL_DECK}};

static int pool_of(const char *name)
{
    for (size_t i = 0; i < sizeof(pool_names) / sizeof(pool_names[0]); i++) {
        if (strcmp(name, pool_names[i].name) == 0) return pool_names[i].pool;
    }
    return -1;
}

/* The disc's pool of an opponent: {[card id] = weight}, no zeros, or nil. */
static int pools_disc(lua_State *L)
{
    int duelist = (int)luaL_checkinteger(L, 1);
    int pool = pool_of(luaL_checkstring(L, 2));
    const unsigned short *row = pool < 0 ? NULL : DiscPools_OriginalRow(duelist, pool);
    if (!row) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 32);
    for (int id = 1; id <= CARD_COUNT; id++) {
        if (row[id - 1]) {
            lua_pushinteger(L, row[id - 1]);
            lua_rawseti(L, -2, id);
        }
    }
    return 1;
}

/* --- yfm.cards.fusions ------------------------------------------------- */

/* The disc's fusion table: a list of {low, high, result}, `limit` rows at most (all when nil),
 * as DiscFusions_List gives them. Empty when the disc cannot be read. The buffer is made for
 * the rows the disc has, not for the limit: the most (DISC_FUSION_LIST_MAX rows) is 3 MB for
 * the disc's few thousand. */
static int fusions_disc(lua_State *L)
{
    lua_Integer limit = luaL_optinteger(L, 1, DISC_FUSION_LIST_MAX);
    int have = DiscFusions_Count();
    int max = limit < 0 ? 0 : limit > have ? have : (int)limit;
    /* The buffer is a userdata of Lua's, so that it is freed even if Lua raises while the table is
     * made (a table over a megabyte). The table comes after it, and is what is returned: the top. */
    int *rows = max > 0 ? lua_newuserdatauv(L, (size_t)max * 3 * sizeof(*rows), 0) : NULL;
    int count = 0;
    lua_newtable(L);
    if (rows) {
        count = DiscFusions_List(rows, max);
        for (int i = 0; i < count; i++) {
            lua_createtable(L, 3, 0);
            for (int j = 0; j < 3; j++) {
                lua_pushinteger(L, rows[i * 3 + j]);
                lua_rawseti(L, -2, j + 1);
            }
            lua_rawseti(L, -2, i + 1);
        }
    }
    return 1;
}

/* --- yfm.cards.equips -------------------------------------------------- */

/* The disc's equip table: a list of {equip, monster}, `limit` rows at most (all when nil),
 * as DiscEquips_List gives them. Empty when the disc cannot be read. */
static int equips_disc(lua_State *L)
{
    lua_Integer limit = luaL_optinteger(L, 1, DISC_EQUIP_LIST_MAX);
    int have = DiscEquips_Count();
    int max = limit < 0 ? 0 : limit > have ? have : (int)limit;
    /* A userdata of Lua's, as in fusions_disc: nothing leaks if Lua raises. */
    int *rows = max > 0 ? lua_newuserdatauv(L, (size_t)max * 2 * sizeof(*rows), 0) : NULL;
    int count = 0;
    lua_newtable(L);
    if (rows) {
        count = DiscEquips_List(rows, max);
        for (int i = 0; i < count; i++) {
            lua_createtable(L, 2, 0);
            for (int j = 0; j < 2; j++) {
                lua_pushinteger(L, rows[i * 2 + j]);
                lua_rawseti(L, -2, j + 1);
            }
            lua_rawseti(L, -2, i + 1);
        }
    }
    return 1;
}

/* --- yfm.cards.rituals ------------------------------------------------- */

/* The disc's ritual table: a list of {ritual, tribute 1-3, result}, `limit` records at most
 * (all when nil), as DiscRituals_List gives them, in the table's order. Empty when the disc
 * cannot be read. The table is one sector (204 bytes of records at most). */
static int rituals_disc(lua_State *L)
{
    lua_Integer limit = luaL_optinteger(L, 1, DISC_RITUAL_MAX);
    int have = DiscRituals_Count();
    int max = limit < 0 ? 0 : limit > have ? have : (int)limit;
    /* The records' buffer is Lua's own userdata: if building the list raises (no memory for a
     * table), Lua frees it with the state, and nothing leaks.
     */
    int *rows = max > 0 ? lua_newuserdatauv(L, (size_t)max * DISC_RITUAL_WORDS * sizeof(*rows), 0) : NULL;
    int count = 0;
    lua_newtable(L);
    if (rows) {
        count = DiscRituals_List(rows, max);
        for (int i = 0; i < count; i++) {
            lua_createtable(L, DISC_RITUAL_WORDS, 0);
            for (int j = 0; j < DISC_RITUAL_WORDS; j++) {
                lua_pushinteger(L, rows[i * DISC_RITUAL_WORDS + j]);
                lua_rawseti(L, -2, j + 1);
            }
            lua_rawseti(L, -2, i + 1);
        }
    }
    return 1;
}

/* The disc's campaign map: {before = the table's bytes, after = the same}, or
 * nil when the disc cannot be read or is another. */
static int map_disc(lua_State *L)
{
    static const char *const names[DISC_MAP_PACKAGES] = {"before", "after"};
    if (!DiscMap_Table(0)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, DISC_MAP_PACKAGES);
    for (int i = 0; i < DISC_MAP_PACKAGES; i++) {
        lua_pushlstring(L, (const char *)DiscMap_Table(i), DISC_MAP_BYTES);
        lua_setfield(L, -2, names[i]);
    }
    return 1;
}

/* --- JSON and Lua ------------------------------------------------------ */

/* A null is false, in an object as in a list: a member the game reads as there, with no value (tables.c read_fusion
 * reads a rule's "result": null as the one that forbids the pair, where no "result" member at all is a rule it drops).
 * An object's members keep their file order in its metatable's `__order` (a list of their names): Lua's table does
 * not, and the game reads them in that order (tables.c read_pool_table, Json_At). The names whose value was a null
 * are in its metatable's `__null` (a set), since false is also how JSON false reaches Lua, and the game reads the
 * two differently (tables.c read_deck_entry: "fixed": false is a pool, a null drops the entry). Both are read by
 * editor/project.lua. A member written twice keeps the first one's value and null mark, as Json_Member gives the
 * first; `__order` lists the name each time it is written, and `__again` has the later ones' values by their place
 * in it, for what the game reads every one of (tables.c read_pool_table). */
static void push_json(lua_State *L, const JsonValue *value)
{
    const JsonValue *child;
    lua_Integer at = 0;
    luaL_checkstack(L, 8, "mod.json is nested too deep");
    switch (Json_TypeOf(value)) {
    case JSON_STRING: lua_pushstring(L, Json_String(value, "")); return;
    case JSON_NUMBER: lua_pushinteger(L, Json_Number(value, 0)); return;
    case JSON_BOOL: lua_pushboolean(L, Json_Bool(value, 0)); return;
    case JSON_NULL: lua_pushboolean(L, 0); return;
    default: break;
    }
    lua_newtable(L);
    for (child = Json_At(value, 0); child; child = Json_Next(child)) {
        if (Json_TypeOf(value) == JSON_ARRAY) {
            push_json(L, child);
            lua_rawseti(L, -2, ++at);
        } else {
            /* A member written twice: the game's Json_Member gives the FIRST one, so the later
             * ones are not put over it. */
            lua_pushstring(L, Json_Name(child));
            lua_rawget(L, -2);
            if (lua_isnil(L, -1)) {
                lua_pop(L, 1);
                push_json(L, child);
                lua_setfield(L, -2, Json_Name(child));
            } else {
                lua_pop(L, 1);
            }
        }
    }
    if (Json_TypeOf(value) == JSON_ARRAY) {
        /* __list: a list is no object of cards 1, 2, 3... to the game, as the table would look. */
        lua_createtable(L, 0, 2);
        lua_pushboolean(L, 1);
        lua_setfield(L, -2, "__list");
        lua_newtable(L); /* __null: the places of its nulls, as an object's names */
        at = 0;
        for (child = Json_At(value, 0); child; child = Json_Next(child)) {
            at++;
            if (Json_TypeOf(child) != JSON_NULL) continue;
            lua_pushboolean(L, 1);
            lua_rawseti(L, -2, at);
        }
        lua_setfield(L, -2, "__null");
        lua_setmetatable(L, -2);
    } else { /* an empty one too: with no metatable it would be written back as a list */
        lua_newtable(L); /* the metatable */
        lua_newtable(L); /* __order: the names, in the file's order, a repeated one too */
        at = 0;
        for (child = Json_At(value, 0); child; child = Json_Next(child)) {
            lua_pushstring(L, Json_Name(child));
            lua_rawseti(L, -2, ++at);
        }
        lua_setfield(L, -2, "__order");
        lua_newtable(L); /* __again: the later values of a name written twice, by their place in __order */
        lua_newtable(L); /* __null: the names whose value is a null */
        lua_newtable(L); /* the names put already: the first one of a name is the game's */
        at = 0;
        for (child = Json_At(value, 0); child; child = Json_Next(child)) {
            at++;
            lua_pushstring(L, Json_Name(child));
            if (lua_rawget(L, -2) != LUA_TNIL) {
                lua_pop(L, 1);
                push_json(L, child);
                lua_rawseti(L, -4, at);
                continue;
            }
            lua_pop(L, 1);
            lua_pushboolean(L, 1);
            lua_setfield(L, -2, Json_Name(child)); /* put[name] = true */
            if (Json_TypeOf(child) != JSON_NULL) continue;
            lua_pushboolean(L, 1);
            lua_setfield(L, -3, Json_Name(child)); /* __null[name] = true */
        }
        lua_pop(L, 1); /* put */
        lua_setfield(L, -3, "__null");
        lua_setfield(L, -2, "__again");
        lua_setmetatable(L, -2);
    }
}

static int push_document(lua_State *L)
{
    push_json(L, lua_touserdata(L, 1));
    return 1;
}

static void add_value(lua_State *L, JsonText *out, int index, const char *field);

/* The value on the top of the stack, whose key in the table at `table` is under it: a false there is a null when the table's
 * `__null` has the key, or it has no `__null`. */
static void add_member_value(lua_State *L, JsonText *out, int table, const char *field)
{
    if (lua_isboolean(L, -1) && !lua_toboolean(L, -1) && luaL_getmetafield(L, table, "__null") == LUA_TTABLE) {
        lua_pushvalue(L, -3);
        JsonText_Add(out, lua_rawget(L, -2) == LUA_TNIL ? "false" : "null");
        lua_pop(L, 2);
    } else add_value(L, out, -1, field);
}

/* An object as push_json gives one: its members in the metatable's `__order`, those that are there no more left out, then
 * the ones `__order` does not name, by their names. */
static void add_object(lua_State *L, JsonText *out, int index, const char *field)
{
    const int table = index, base = lua_gettop(L);
    lua_Integer count = 0, i;
    int first = 1;
    lua_newtable(L); /* base + 1: the names, in order */
    lua_newtable(L); /* base + 2: the names put */
    lua_newtable(L); /* base + 3: for a name written twice, the place of its later value in `__again` */
    if (luaL_getmetafield(L, table, "__order") == LUA_TTABLE) {
        for (i = 1; i <= (lua_Integer)lua_rawlen(L, -1); i++) {
            if (lua_rawgeti(L, -1, i) != LUA_TSTRING) luaL_error(L, "a card's \"%s\" has a member with no name", field);
            lua_pushvalue(L, -1);
            if (lua_rawget(L, base + 2) == LUA_TNIL) {
                lua_pushvalue(L, -2);
                lua_pushboolean(L, 1);
                lua_rawset(L, base + 2);
                lua_pushvalue(L, -2);
                lua_rawseti(L, base + 1, ++count);
            } else if (luaL_getmetafield(L, table, "__again") == LUA_TTABLE) {
                if (lua_rawgeti(L, -1, i) != LUA_TNIL) {
                    lua_pushvalue(L, -4);
                    lua_rawseti(L, base + 1, ++count);
                    lua_pushinteger(L, i);
                    lua_rawseti(L, base + 3, count);
                }
                lua_pop(L, 2);
            }
            lua_settop(L, base + 4); /* the three tables and `__order` */
        }
    }
    lua_settop(L, base + 3);
    for (lua_pushnil(L); lua_next(L, table); lua_pop(L, 1)) {
        lua_Integer at;
        if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "a card's \"%s\" has a member with no name", field);
        lua_pushvalue(L, -2);
        if (lua_rawget(L, base + 2) != LUA_TNIL) { lua_pop(L, 1); continue; }
        lua_pop(L, 1);
        for (at = ++count; at > 1; at--) { /* into its place among those that have none */
            int before;
            lua_rawgeti(L, base + 1, at - 1);
            lua_pushvalue(L, -1);
            before = lua_rawget(L, base + 2) == LUA_TNIL && strcmp(lua_tostring(L, -2), lua_tostring(L, -4)) > 0;
            lua_pop(L, 1);
            if (!before) { lua_pop(L, 1); break; }
            lua_rawseti(L, base + 1, at);
        }
        lua_pushvalue(L, -2);
        lua_rawseti(L, base + 1, at);
    }
    JsonText_Add(out, "{");
    for (i = 1; i <= count; i++) {
        lua_rawgeti(L, base + 1, i);
        if (lua_rawgeti(L, base + 3, i) != LUA_TNIL) {
            luaL_getmetafield(L, table, "__again");
            lua_rawgeti(L, -1, lua_tointeger(L, -2));
            lua_replace(L, -3);
            lua_pop(L, 1);
        } else {
            lua_pop(L, 1);
            lua_pushvalue(L, -1);
            lua_rawget(L, table);
        }
        if (!lua_isnil(L, -1)) {
            if (!first) JsonText_Add(out, ", ");
            first = 0;
            JsonText_String(out, lua_tostring(L, -2));
            JsonText_Add(out, ": ");
            add_member_value(L, out, table, field);
        }
        lua_pop(L, 2);
    }
    JsonText_Add(out, "}");
    lua_settop(L, base);
}

/* A field's value as JSON: a number, a text, a list (the stars) or an object (a monster's effect). A table is an object when
 * it has a member with a name, or push_json made it from one. */
static void add_value(lua_State *L, JsonText *out, int index, const char *field)
{
    index = lua_absindex(L, index);
    luaL_checkstack(L, 12, "a card's field is nested too deep");
    if (lua_isinteger(L, index)) JsonText_Number(out, (long)lua_tointeger(L, index));
    else if (lua_type(L, index) == LUA_TSTRING) JsonText_String(out, lua_tostring(L, index));
    else if (lua_istable(L, index)) {
        lua_Integer count = (lua_Integer)lua_rawlen(L, index);
        int object = luaL_getmetafield(L, index, "__order") != LUA_TNIL;
        if (object) lua_pop(L, 1);
        else {
            for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
                if (lua_type(L, -2) == LUA_TSTRING) { object = 1; lua_pop(L, 2); break; }
            }
        }
        if (object) { add_object(L, out, index, field); return; }
        JsonText_Add(out, "[");
        for (lua_Integer i = 1; i <= count; i++) {
            if (i > 1) JsonText_Add(out, ", ");
            lua_pushinteger(L, i);
            lua_rawgeti(L, index, i);
            add_member_value(L, out, index, field);
            lua_pop(L, 2);
        }
        JsonText_Add(out, "]");
    } else if (lua_isboolean(L, index)) JsonText_Add(out, lua_toboolean(L, index) ? "true" : "null"); /* as push_json gives one */
    else luaL_error(L, "a card's \"%s\" is a number, a text, a list or an object", field);
}

/* --- yfm.project -------------------------------------------------------- */

static int folder_valid(const char *folder)
{
    size_t length = strlen(folder);
    return length && length < FOLDER_MAX &&
           strspn(folder, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") == length;
}

/* mods/<folder>/mod.json in the player's own folder: 1, or 0 with nil and why for the script. */
static int manifest_path(lua_State *L, char *out, const char *folder)
{
    char relative[FOLDER_MAX + 32];
    if (folder_valid(folder)) {
        snprintf(relative, sizeof(relative), "mods/%s/mod.json", folder);
        if (!Paths_User(out, PATH_SIZE, relative)) return 1;
    }
    lua_pushnil(L);
    lua_pushstring(L, folder_valid(folder) ? "the mods folder cannot be used"
                                           : "a mod's folder is letters, digits, - and _, at most 63");
    return 0;
}

static int project_list(lua_State *L)
{
    typedef struct Found { char id[200], name[200], folder[FOLDER_MAX]; int cards; } Found;
    char root[PATH_SIZE], path[PATH_SIZE], error[200];
    struct dirent *entry;
    int count = 0;
    DIR *directory;
    Found *found = lua_newuserdatauv(L, MODS_LISTED * sizeof(*found), 0); /* Lua may raise: nothing is C's then */
    lua_newtable(L);
    if (Paths_User(root, sizeof(root), "mods") || !(directory = opendir(root))) return 1;
    while (count < MODS_LISTED && (entry = readdir(directory)) != NULL) {
        JsonDocument *document;
        const JsonValue *manifest;
        Found *mod = &found[count];
        if (!folder_valid(entry->d_name) ||
            snprintf(path, sizeof(path), "%s/%s/mod.json", root, entry->d_name) >= (int)sizeof(path) ||
            !(document = Json_ParseFile(path, error, sizeof(error))))
            continue;
        manifest = Json_Root(document);
        if (Json_TypeOf(manifest) == JSON_OBJECT) {
            snprintf(mod->id, sizeof(mod->id), "%s", Json_String(Json_Member(manifest, "id"), entry->d_name));
            snprintf(mod->name, sizeof(mod->name), "%s", Json_String(Json_Member(manifest, "name"), mod->id));
            snprintf(mod->folder, sizeof(mod->folder), "%s", entry->d_name);
            mod->cards = Json_Count(Json_Member(manifest, "cards")) > 0;
            count++;
        }
        Json_Free(document);
    }
    closedir(directory);
    for (int i = 0; i < count; i++) {
        lua_createtable(L, 0, 6);
        lua_pushstring(L, found[i].id);
        lua_setfield(L, -2, "id");
        lua_pushstring(L, found[i].name);
        lua_setfield(L, -2, "name");
        lua_pushstring(L, found[i].folder);
        lua_setfield(L, -2, "folder");
        /* on: whether the mod with this id is active in this run; changed: its mod.json st_mtime. */
        {
            int j;
            int on = 0, changed = 0;
            struct stat st;
            for (j = 0; j < Mods_Count(); j++)
                if (!strcmp(Mods_Id(j), found[i].id)) {
                    on = Mods_Active(j);
                    break;
                }
            snprintf(path, sizeof(path), "%s/%s/mod.json", root, found[i].folder);
            if (stat(path, &st) == 0) changed = (int)st.st_mtime;
            lua_pushboolean(L, on);
            lua_setfield(L, -2, "on");
            lua_pushinteger(L, changed);
            lua_setfield(L, -2, "changed");
            lua_pushboolean(L, found[i].cards);
            lua_setfield(L, -2, "cards");
        }
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

static int project_id_used(lua_State *L)
{
    const char *id = luaL_checkstring(L, 1);
    int used = 0;
    for (int i = 0; i < Mods_Count() && !used; i++) used = !strcmp(Mods_Id(i), id);
    lua_pushboolean(L, used);
    return 1;
}

static int project_read(lua_State *L)
{
    const char *folder = luaL_checkstring(L, 1);
    char path[PATH_SIZE], error[200];
    JsonDocument *document;
    int status;
    if (!manifest_path(L, path, folder)) return 2;
    document = Json_ParseFile(path, error, sizeof(error));
    if (!document) {
        lua_pushnil(L);
        lua_pushstring(L, error);
        return 2;
    }
    if (Json_TypeOf(Json_Root(document)) != JSON_OBJECT) {
        Json_Free(document);
        lua_pushnil(L);
        lua_pushstring(L, "mod.json does not hold a mod: it is not an object");
        return 2;
    }
    lua_pushcfunction(L, push_document);
    lua_pushlightuserdata(L, (void *)(uintptr_t)Json_Root(document));
    status = lua_pcall(L, 1, 1, 0);
    Json_Free(document);
    return status == LUA_OK ? 1 : lua_error(L);
}

static int card_named(const char *name)
{
    int id = Cards_Named(name);
    return id >= 1 && id <= CARD_COUNT ? id : 0;
}

static char *read_whole(const char *path)
{
    FILE *file = fopen(path, "rb");
    char *text = NULL;
    long size;
    if (!file) return NULL;
    if (!fseek(file, 0, SEEK_END) && (size = ftell(file)) >= 0 && !fseek(file, 0, SEEK_SET) &&
        (text = malloc((size_t)size + 1)) != NULL) {
        if (fread(text, 1, (size_t)size, file) == (size_t)size) text[size] = '\0';
        else {
            free(text);
            text = NULL;
        }
    }
    fclose(file);
    return text;
}

/* The whole text, or the file as it was (and why): written beside it and renamed over it. */
static int write_whole(const char *path, const JsonText *text, char *why, size_t why_size)
{
    char temporary[PATH_SIZE + 8];
    FILE *file;
    int ok;
    snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    Paths_WriteBegin();
    if (!(file = fopen(temporary, "wb"))) {
        Paths_WriteReason(why, why_size, path);
        return 0;
    }
    ok = fwrite(text->text, 1, text->length, file) == text->length;
    ok = !fflush(file) && !fsync(fileno(file)) && ok; /* on the disk before it takes the old one's place */
    ok = !fclose(file) && ok;
    if (ok && !rename(temporary, path)) {
        Paths_WriteDone(path);
        return 1;
    }
    Paths_WriteReason(why, why_size, path);
    remove(temporary);
    return 0;
}

/* function(request, cards): each card's fields as one JSON text, into the request's list. Protected, so that what C
 * holds is freed whatever a script hands over. */
typedef struct SaveRequest {
    ModProjectCard *cards;
    JsonText *fields;
    int count, room;
} SaveRequest;

/* Four pools for every duelist there can be, the mods' own too. */
#define POOL_EDITS_MAX (256 * 4)

/* The pool edits. `texts` are their bodies and `keys` the lists of names they point to, one block each. */
typedef struct SavePools {
    ModProjectPool *edits;
    JsonText *texts;
    const char ***keys;
    int count, room;
} SavePools;

/* A drop's pools, and the deck (a "decks" entry: the duelist's whole value). */
static const char *const drop_pools[] = {"pow", "bcd", "tec", "deck"};

/* The fusion rules the script changed: {with = {A, B}, result = C or nil}, and the removes,
 * one per result the table no longer makes. */
typedef struct SaveFusions {
    ModProjectFusion *edits;
    int count, room;
    int *removed; /* the results the screen took away, -1 for every rule */
    int removed_count, removed_room;
    const ModProjectOwn *own; /* the mod's own cards, which a rule may name (collected before it) */
    int own_count;
} SaveFusions;

/* The mod's own cards the script gave: {[id] = "mod-id:key:1"}, ids above the disc's cards. */
#define OWN_EDITS_MAX 4096
typedef struct SaveOwn {
    ModProjectOwn *cards;
    int count, room;
} SaveOwn;

/* The mod's own cards, as the editor numbers them: an id a whole number above CARD_COUNT, its text not empty.
 * The texts stay Lua's: the table is an argument, and the Save ends before it does. */
static int collect_own(lua_State *L)
{
    SaveOwn *own = lua_touserdata(L, 1);
    if (!lua_istable(L, 2)) return luaL_error(L, "own is a table of the mod's own cards");
    for (lua_pushnil(L); lua_next(L, 2); lua_pop(L, 1)) {
        if (!lua_isinteger(L, -2) || lua_tointeger(L, -2) <= CARD_COUNT)
            return luaL_error(L, "an own card's id is a whole number above %d: %s", CARD_COUNT,
                              luaL_tolstring(L, -2, NULL));
        if (lua_type(L, -1) != LUA_TSTRING || !*lua_tostring(L, -1))
            return luaL_error(L, "own card %d's text is a text and not empty", (int)lua_tointeger(L, -2));
        if (own->count == own->room) return luaL_error(L, "more than %d own cards", OWN_EDITS_MAX);
        own->cards[own->count].id = (int)lua_tointeger(L, -2);
        own->cards[own->count].text = lua_tostring(L, -1);
        own->count++;
    }
    return 0;
}

/* One equip entry the script changed: its card, the place of its own entry in the file's list
 * (`own_at`, 0 for none), and the entry to write as JSON text ("{}" with `present` 0: no entry
 * for it). */
typedef struct SaveEquip {
    ModProjectEquip edit;
    JsonText body;
} SaveEquip;

typedef struct SaveEquips {
    SaveEquip *entries;
    int count, room;
    ModProjectEquipStep *steps; /* freed by the Save */
    int step_count;
    const ModProjectOwn *own; /* the mod's own cards, which an entry or its lists may name (collected before it) */
    int own_count;
} SaveEquips;

/* The list as a change of a bonus leaves it (editor/project.lua bonus_steps): {{at =, card =, points = {ATK, DEF}, false for
 * none, or nil for an entry as it was}, ...}. */
static int collect_equip_steps(lua_State *L, SaveEquips *equips)
{
    lua_Integer i, n;
    if (lua_getfield(L, 2, "steps") == LUA_TNIL) { lua_pop(L, 1); return 0; }
    luaL_checktype(L, -1, LUA_TTABLE);
    n = (lua_Integer)lua_rawlen(L, -1);
    equips->steps = calloc((size_t)n + 1, sizeof(*equips->steps));
    if (!equips->steps) return luaL_error(L, "not enough memory");
    for (i = 1; i <= n; i++) {
        ModProjectEquipStep *step = &equips->steps[equips->step_count++];
        int points;
        lua_rawgeti(L, -1, i);
        luaL_checktype(L, -1, LUA_TTABLE);
        lua_getfield(L, -1, "at"); step->at = (int)luaL_checkinteger(L, -1); lua_pop(L, 1);
        points = lua_getfield(L, -1, "points");
        step->change = points != LUA_TNIL;
        step->points = points == LUA_TTABLE;
        if (step->points) {
            lua_rawgeti(L, -1, 1); step->attack = (int)luaL_checkinteger(L, -1); lua_pop(L, 1);
            lua_rawgeti(L, -1, 2); step->defense = (int)luaL_checkinteger(L, -1); lua_pop(L, 1);
        }
        lua_pop(L, 1);
        if (step->change) { lua_getfield(L, -1, "card"); step->card = (int)luaL_checkinteger(L, -1); lua_pop(L, 1); }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return 0;
}
/* The ritual rules the script changed: one entry per ritual card, its card and
 * its whole body (tributes, tributes_from, result...) as JSON object text, every
 * key the screen has. */
typedef struct SaveRituals {
    ModProjectRitual *edits;
    JsonText *bodies;
    int count, room;
    const ModProjectOwn *own; /* the mod's own cards, which a rule may name (collected before it) */
    int own_count;
} SaveRituals;

/* One duelist edit the script changed: an old entry's place (`place`, 0 for an added one), whether it
 * stays (`present` 0: it is taken away), its new name (NULL: its old one), and for an added entry its
 * JSON text. */
typedef struct SaveDuelists {
    ModProjectDuelist *edits;
    ModProjectFace *faces; /* one per edit at most, as many as `room` */
    int face_count;
    JsonText *entries; /* one per edit: an added entry's text, built here */
    int count, room;
} SaveDuelists;

/* A value of an added duelist's entry as JSON: a number, a text, true or false, or a list or object
 * of those (json.c's depth, at most). */
#define DUELIST_VALUE_DEPTH 70
static void add_duelist_value(lua_State *L, JsonText *out, int index, int depth)
{
    index = lua_absindex(L, index);
    luaL_checkstack(L, 5, "a duelist's entry is nested too deeply");
    if (depth > DUELIST_VALUE_DEPTH) luaL_error(L, "a duelist's entry is nested too deeply");
    if (lua_isinteger(L, index)) JsonText_Number(out, (long)lua_tointeger(L, index));
    else if (lua_type(L, index) == LUA_TSTRING) JsonText_String(out, lua_tostring(L, index));
    else if (lua_type(L, index) == LUA_TBOOLEAN) JsonText_Add(out, lua_toboolean(L, index) ? "true" : "false");
    else if (lua_istable(L, index)) {
        lua_Integer count = (lua_Integer)lua_rawlen(L, index);
        int members = 0, listed;
        if (count == 0) { for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) members++; }
        listed = count > 0 || members == 0;
        if (listed) {
            JsonText_Add(out, "[");
            for (lua_Integer i = 1; i <= count; i++) {
                if (i > 1) JsonText_Add(out, ", ");
                lua_rawgeti(L, index, i);
                add_duelist_value(L, out, -1, depth + 1);
                lua_pop(L, 1);
            }
            JsonText_Add(out, "]");
        } else {
            int first = 1;
            JsonText_Add(out, "{");
            for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
                if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "a duelist's members are named by texts");
                if (!first) JsonText_Add(out, ", ");
                first = 0;
                JsonText_String(out, lua_tostring(L, -2));
                JsonText_Add(out, ": ");
                add_duelist_value(L, out, -1, depth + 1);
            }
            JsonText_Add(out, "}");
        }
    } else luaL_error(L, "a duelist's entry holds a value JSON cannot (a number, a text, true or false, or a list of them)");
}

/* The duelist edits the script changed: {{place =, name =, keep_name =, face =, present = false}|{entry = {...}}, ...} --
 * an edit of the file's entry at that place (renamed, or taken away with present false), or an added
 * entry to append. */
static int collect_duelists(lua_State *L)
{
    SaveDuelists *duelists = lua_touserdata(L, 1);
    int keep_name;
    luaL_checktype(L, 2, LUA_TTABLE);
    for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, 2); i++) {
        ModProjectDuelist *edit;
        lua_rawgeti(L, 2, i);
        if (!lua_istable(L, -1)) return luaL_error(L, "a duelist edit is a table");
        if (duelists->count == duelists->room) return luaL_error(L, "too many duelist edits");
        edit = &duelists->edits[duelists->count];
        memset(edit, 0, sizeof(*edit));
        edit->present = 1;
        lua_getfield(L, -1, "place");
        if (!lua_isnil(L, -1)) {
            if (!lua_isinteger(L, -1) || lua_tointeger(L, -1) < 1)
                return luaL_error(L, "a duelist edit's place is 1 or more");
            edit->place = (int)lua_tointeger(L, -1);
        }
        lua_pop(L, 1);
        lua_getfield(L, -1, "present");
        edit->present = lua_toboolean(L, -1) || lua_isnil(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, -1, "name");
        if (!lua_isnil(L, -1)) {
            /* A name the game can show: UTF-8, and under its 32 bytes (duelists.c DUELIST_NAME_MAX). */
            const char *name = lua_tostring(L, -1);
            if (lua_type(L, -1) != LUA_TSTRING || !name || strlen(name) >= DUELIST_NAME_BYTES)
                return luaL_error(L, "a duelist's name is a text of under %d letters", DUELIST_NAME_BYTES - 1);
            edit->name = name;
        }
        lua_pop(L, 1);
        lua_getfield(L, -1, "keep_name"); /* its name is not touched */
        keep_name = lua_toboolean(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, -1, "face"); /* its portrait's path, or false for none */
        if (!lua_isnil(L, -1)) {
            ModProjectFace *face = &duelists->faces[duelists->face_count];
            if (!edit->place || (lua_type(L, -1) != LUA_TSTRING && !(lua_isboolean(L, -1) && !lua_toboolean(L, -1))))
                return luaL_error(L, "a duelist's face is a path or false, of an entry of the file");
            face->place = edit->place;
            face->portrait = lua_tostring(L, -1); /* NULL for false */
            duelists->face_count++;
        }
        lua_pop(L, 1);
        lua_getfield(L, -1, "entry");
        if (!lua_isnil(L, -1)) {
            JsonText *text = &duelists->entries[duelists->count];
            int first = 1;
            if (edit->place) return luaL_error(L, "an added duelist has no place");
            if (!lua_istable(L, -1)) return luaL_error(L, "an added duelist is a table");
            JsonText_Add(text, "{");
            for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1)) {
                const char *key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : NULL;
                if (!key) return luaL_error(L, "a duelist's members are named by texts");
                if (!first) JsonText_Add(text, ", ");
                first = 0;
                JsonText_String(text, key);
                JsonText_Add(text, ": ");
                /* A member as mod.json may hold it: a number, a text, true or false, or a list or
                 * object of those (a field, a member of one). */
                add_duelist_value(L, text, -1, 0);
            }
            JsonText_Add(text, "}");
            if (text->failed) return luaL_error(L, "not enough memory");
            edit->entry = text->text ? text->text : "{}";
        }
        lua_pop(L, 1);
        lua_pop(L, 1);
        if (!keep_name || !edit->place || !edit->present) duelists->count++;
    }
    return 0;
}

static int fusion_card(lua_State *L, int index, const char *what, const ModProjectOwn *own_cards, int own_count)
{
    lua_Integer id = lua_isinteger(L, index) ? lua_tointeger(L, index) : 0;
    int own = 0;
    /* Above the disc's cards only one of the mod's own: the editor numbers them from CARD_COUNT + 1. */
    for (int i = 0; id > CARD_COUNT && i < own_count; i++) {
        if (own_cards[i].id == id) own = 1;
    }
    if (id < 1 || (id > CARD_COUNT && !own))
        return luaL_error(L, "%s is not a card: %s", what, luaL_tolstring(L, index, NULL));
    return (int)id;
}

static int collect_fusions(lua_State *L)
{
    SaveFusions *fusions = lua_touserdata(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, 2); i++) {
        lua_rawgeti(L, 2, i);
        if (!lua_istable(L, -1)) return luaL_error(L, "a fusion rule is a table");
        lua_getfield(L, -1, "remove");
        if (!lua_isnil(L, -1)) {
            /* Several removes: one per result the table no longer makes (project.lua). */
            if (fusions->removed_count == fusions->removed_room) return luaL_error(L, "too many fusion removes");
            fusions->removed[fusions->removed_count++] = fusion_card(L, -1, "a fusion's remove", fusions->own, fusions->own_count);
            lua_pop(L, 2);
            continue;
        }
        lua_pop(L, 1);
        lua_getfield(L, -1, "with");
        if (!lua_istable(L, -1) || (lua_Integer)lua_rawlen(L, -1) != 2) return luaL_error(L, "a fusion's \"with\" names two cards");
        lua_rawgeti(L, -1, 1);
        lua_rawgeti(L, -2, 2);
        if (fusions->count == fusions->room) return luaL_error(L, "too many fusions");
        fusions->edits[fusions->count] = (ModProjectFusion){0};
        fusions->edits[fusions->count].a = fusion_card(L, -2, "a fusion's first card", fusions->own, fusions->own_count);
        fusions->edits[fusions->count].b = fusion_card(L, -1, "a fusion's second card", fusions->own, fusions->own_count);
        lua_pop(L, 3); /* the two cards and "with": the rule is what is left */
        lua_getfield(L, -1, "result");
        fusions->edits[fusions->count].result = lua_isnil(L, -1) ? 0 : fusion_card(L, -1, "a fusion's result", fusions->own, fusions->own_count);
        lua_getfield(L, -2, "drop");
        if (lua_toboolean(L, -1)) {
            if (fusions->edits[fusions->count].result)
                return luaL_error(L, "a fusion's drop has no result: %d",
                                  fusions->edits[fusions->count].result);
            fusions->edits[fusions->count].drop = 1;
        }
        lua_pop(L, 1);
        fusions->count++;
        lua_pop(L, 2);
    }
    return 0;
}

/* The cards of a JSON-ish Lua list, one each, into `text`: "[a, b]". A card above the disc's is one of the
 * mod's own, written as its text (mod.json's "<mod id>:<key>:1"); one the own list has not is an error.
 * 0 when it is not a list. */
static int add_card_list(lua_State *L, int index, JsonText *text, const ModProjectOwn *own, int own_count)
{
    int first = 1;
    if (!lua_istable(L, index)) return 0;
    JsonText_Add(text, "[");
    for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, index); i++) {
        const char *name = NULL;
        lua_Integer card;
        lua_rawgeti(L, index, i);
        if (!lua_isinteger(L, -1)) { lua_pop(L, 1); return 0; }
        card = lua_tointeger(L, -1);
        for (int k = 0; card > CARD_COUNT && k < own_count; k++) {
            if (own[k].id == card) name = own[k].text;
        }
        if (card > CARD_COUNT && !name) return luaL_error(L, "an equip's card is not a card: %d", (int)card);
        if (!first) JsonText_Add(text, ", ");
        first = 0;
        if (name) JsonText_String(text, name);
        else JsonText_Number(text, (long)card);
        lua_pop(L, 1);
    }
    JsonText_Add(text, "]");
    return 1;
}

/* The equips the script changed: {{card =, add = {cards}, remove = {cards}}, ...}, or an entry
 * with no add and no remove (it takes the file's entry for that card away). */
static int collect_equips(lua_State *L)
{
    SaveEquips *equips = lua_touserdata(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    collect_equip_steps(L, equips);
    for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, 2); i++) {
        SaveEquip *entry;
        int present = 0;
        if (equips->count == equips->room) return luaL_error(L, "too many equips");
        entry = &equips->entries[equips->count];
        memset(entry, 0, sizeof(*entry));
        lua_rawgeti(L, 2, i);
        if (!lua_istable(L, -1)) return luaL_error(L, "an equip entry is a table");
        lua_getfield(L, -1, "card");
        entry->edit.card = fusion_card(L, -1, "an equip's card", equips->own, equips->own_count);
        lua_pop(L, 1);
        /* The place of the editor's own entry in the file's list (the script's own: it alone
         * decides which entry is its own), 0 for none. */
        lua_getfield(L, -1, "own_at");
        entry->edit.own_at = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) : 0;
        if (entry->edit.own_at < 0) entry->edit.own_at = 0;
        lua_pop(L, 1);
        JsonText_Add(&entry->body, "{");
        lua_getfield(L, -1, "add");
        int wrote = 0;
        if (!lua_isnil(L, -1)) {
            JsonText_Add(&entry->body, "\"add\": ");
            if (!add_card_list(L, -1, &entry->body, equips->own, equips->own_count))
                return luaL_error(L, "an equip's add is a list of cards");
            wrote = 1;
            present = present || lua_rawlen(L, -1) > 0;
        }
        lua_pop(L, 1);
        lua_getfield(L, -1, "remove");
        if (!lua_isnil(L, -1)) {
            if (wrote) JsonText_Add(&entry->body, ", ");
            JsonText_Add(&entry->body, "\"remove\": ");
            if (!add_card_list(L, -1, &entry->body, equips->own, equips->own_count))
                return luaL_error(L, "an equip's remove is a list of cards");
            present = present || lua_rawlen(L, -1) > 0;
        }
        lua_pop(L, 1);
        JsonText_Add(&entry->body, "}");
        lua_pop(L, 1);
        if (entry->body.failed) return luaL_error(L, "not enough memory");
        /* No card in either list: the card's own entry is taken away, not written as
         * {"card": E, "add": [], "remove": []} (mod_project.c add_equips). */
        entry->edit.present = present;
        entry->edit.body = entry->body.text ? entry->body.text : "{}";
        equips->count++;
    }
    return 0;
}

/* The keys a ritual's body may hold, as the game reads an entry (tables.c
 * read_rituals, ritual_requirement) or switches it (mods.c entry_used): each
 * is written as the screen gives it. Anything else is an error, not silently
 * left out. */
static const char *const ritual_keys[] = {"tributes", "tributes_from", "result", "setting", "value", NULL};

/* A tribute key's value as JSON: a number, a text, true or false, a list (card, type...) or an
 * object (a tribute's conditions: {"type": "Dragon", "max_level": 4}). A hand-written value may be
 * nested as deeply as the JSON reader allows (json.c DEPTH_MAX); past RITUAL_VALUE_DEPTH it is an
 * error, and each level checks the Lua stack first (it recurses once per level). */
#define RITUAL_VALUE_DEPTH 70
static void add_ritual_value(lua_State *L, JsonText *out, const char *key, int depth,
                             const ModProjectOwn *own, int own_count, int card_slot)
{
    luaL_checkstack(L, 5, "a ritual's value is nested too deeply");
    if (depth > RITUAL_VALUE_DEPTH) luaL_error(L, "a ritual's \"%s\" is nested too deeply", key);
    if (lua_isinteger(L, -1)) {
        /* A card above the disc's is one of the mod's own, written as its text (as the equips do it):
         * a plain tribute, a requirement's "card", or the result. Where a card belongs, one that is
         * neither a disc card nor the mod's own is refused; any other number is what it is. */
        lua_Integer card = lua_tointeger(L, -1);
        const char *name = NULL;
        for (int k = 0; card > CARD_COUNT && k < own_count; k++) {
            if (own[k].id == card) name = own[k].text;
        }
        if (card_slot && card > CARD_COUNT && !name)
            luaL_error(L, "a ritual's card is not a card: %d", (int)card);
        if (name) JsonText_String(out, name);
        else JsonText_Number(out, (long)card);
    }
    else if (lua_type(L, -1) == LUA_TSTRING) JsonText_String(out, lua_tostring(L, -1));
    else if (lua_type(L, -1) == LUA_TBOOLEAN) JsonText_Add(out, lua_toboolean(L, -1) ? "true" : "false");
    else if (lua_istable(L, -1)) {
        /* A list has its places 1..n; an object (a condition) has names instead. */
        lua_Integer count = (lua_Integer)lua_rawlen(L, -1);
        int listed = count > 0, members = 0;
        if (!listed) {
            for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1)) members++;
            listed = members == 0;
        }
        if (listed) {
            JsonText_Add(out, "[");
            for (lua_Integer i = 1; i <= count; i++) {
                lua_rawgeti(L, -1, i);
                if (i > 1) JsonText_Add(out, ", ");
                add_ritual_value(L, out, key, depth + 1, own, own_count, card_slot);
                lua_pop(L, 1);
            }
            JsonText_Add(out, "]");
        } else {
            int first = 1;
            JsonText_Add(out, "{");
            for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1)) {
                if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "a ritual's \"%s\" has a condition named by a text", key);
                if (!first) JsonText_Add(out, ", ");
                first = 0;
                JsonText_String(out, lua_tostring(L, -2));
                JsonText_Add(out, ": ");
                add_ritual_value(L, out, key, depth + 1, own, own_count,
                                 lua_type(L, -2) == LUA_TSTRING && strcmp(lua_tostring(L, -2), "card") == 0);
            }
            JsonText_Add(out, "}");
        }
    } else luaL_error(L, "a ritual's \"%s\" holds a value JSON cannot (a number, a text, true or false, or a list of them)", key);
}

static int collect_rituals(lua_State *L)
{
    SaveRituals *rituals = lua_touserdata(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, 2); i++) {
        JsonText *text;
        int first = 1, wrote_result = 0;
        lua_rawgeti(L, 2, i);
        if (!lua_istable(L, -1)) return luaL_error(L, "a ritual rule is a table");
        if (rituals->count == rituals->room) return luaL_error(L, "too many rituals");
        lua_getfield(L, -1, "card");
        rituals->edits[rituals->count].card = fusion_card(L, -1, "a ritual's card", rituals->own, rituals->own_count);
        lua_pop(L, 1);
        /* Where the editor's own entry of the card was in the file, so it is not written again. */
        lua_getfield(L, -1, "own_at");
        rituals->edits[rituals->count].own_at = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) : 0;
        lua_pop(L, 1);
        /* Every key the entry has, not a list of them: a body without one would
         * write a rule the screen did not show. */
        text = &rituals->bodies[rituals->count];
        JsonText_Add(text, "{");
        /* "result": null takes the ritual away (tables.c read_rituals), so a removed one writes
         * it: a nil is no key otherwise (a nil member is no value to write). */
        lua_getfield(L, -1, "removed");
        if (lua_toboolean(L, -1)) {
            JsonText_Add(text, "\"result\": null");
            first = 0;
            wrote_result = 1;
        }
        lua_pop(L, 1);
        for (int k = 0; ritual_keys[k]; k++) {
            /* A removed ritual's "result" is written above, as null. */
            if (wrote_result && k == 2) continue;
            lua_getfield(L, -1, ritual_keys[k]);
            if (!lua_isnil(L, -1)) {
                if (!first) JsonText_Add(text, ", ");
                first = 0;
                JsonText_String(text, ritual_keys[k]);
                JsonText_Add(text, ": ");
                add_ritual_value(L, text, ritual_keys[k], 0, rituals->own, rituals->own_count,
                                 strcmp(ritual_keys[k], "tributes") == 0 || strcmp(ritual_keys[k], "result") == 0);
            }
            lua_pop(L, 1);
        }
        JsonText_Add(text, "}");
        if (text->failed) return luaL_error(L, "not enough memory");
        rituals->edits[rituals->count].body = text->text;
        rituals->count++;
        lua_pop(L, 1);
    }
    return 0;
}

/* A weight written by name when the name means only this card, else by number. */
static void add_card(lua_State *L, JsonText *text, int *first, int id)
{
    char name[256], written[16];
    int only = Cards_DiscNameUtf8(id, name, sizeof(name)) && Cards_Named(name) == id;
    if (!only) snprintf(written, sizeof(written), "%d", id);
    if (!*first) JsonText_Add(text, ", ");
    *first = 0;
    JsonText_String(text, only ? name : written);
    JsonText_Add(text, ": ");
    JsonText_Number(text, (long)lua_tointeger(L, -1));
}

/* A card kept by name, which the disc does not have (a mod's card): written as it is, by name. */
static void add_named_card(lua_State *L, JsonText *text, int *first)
{
    if (!*first) JsonText_Add(text, ", ");
    *first = 0;
    JsonText_String(text, lua_tostring(L, -2));
    JsonText_Add(text, ": ");
    JsonText_Number(text, (long)lua_tointeger(L, -1));
}

/* A list of names the file has, {text, ...}, under `name` of the table on the top: into `keys`, which has `room`, when
 * it is not NULL. How many. The texts stay Lua's: the script's table has them until the Save ends. */
static int key_list(lua_State *L, const char *name, const char **keys, int room)
{
    int count;
    lua_getfield(L, -1, name);
    if (!lua_istable(L, -1)) return luaL_error(L, "a drop's \"%s\" is a list of names", name);
    count = (int)lua_rawlen(L, -1);
    if (keys && count != room) return luaL_error(L, "a drop's \"%s\" is a list of names", name);
    for (int i = 1; i <= count; i++) {
        /* Its type, not lua_isstring: that takes a number, whose text would be a copy nobody holds. */
        if (lua_rawgeti(L, -1, i) != LUA_TSTRING) return luaL_error(L, "a drop's \"%s\" is a list of names", name);
        if (keys) keys[i - 1] = lua_tostring(L, -1);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return count;
}

/* One pool edit, the table on the top: {name = what a new entry of the opponent is under, pool = "pow"|"bcd"|"tec"|"deck", body = {[card] =
 * weight, replace = true|nil}, own = {names}, also = {names}} (editor/project.lua pool_edits). */
static void collect_pool(lua_State *L, SavePools *pools)
{
    ModProjectPool *edit = &pools->edits[pools->count];
    JsonText *text = &pools->texts[pools->count];
    const char *name, **keys;
    int which = -1, first = 1;
    memset(edit, 0, sizeof(*edit));
    lua_getfield(L, -1, "name");
    if (lua_type(L, -1) != LUA_TSTRING || !*lua_tostring(L, -1)) luaL_error(L, "a drop's opponent has a name");
    edit->duelist = lua_tostring(L, -1); /* Lua's, as the keys are */
    lua_pop(L, 1);
    lua_getfield(L, -1, "pool");
    name = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
    for (int i = 0; i < 4; i++) {
        if (!strcmp(name, drop_pools[i])) which = i;
    }
    if (which < 0) luaL_error(L, "a drop is pow, bcd, tec or deck");
    lua_pop(L, 1);
    /* A deck is not a pool of "drops": a duelist's "decks" entry is its pool itself. */
    edit->key = which == 3 ? "decks" : "drops";
    edit->pool = which == 3 ? NULL : drop_pools[which];
    lua_getfield(L, -1, "body");
    if (!lua_istable(L, -1)) luaL_error(L, "a drop is a pool");
    JsonText_Add(text, "{");
    lua_getfield(L, -1, "replace");
    if (lua_toboolean(L, -1)) {
        JsonText_Add(text, "\"replace\": true");
        first = 0;
    }
    lua_pop(L, 1);
    for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1)) {
        /* An integer is a disc card; a text is a card the disc lacks, kept by its name (a mod's
         * card), which the game may know: it is written back as the file had it. */
        if (lua_type(L, -2) == LUA_TSTRING && lua_isinteger(L, -1)) {
            add_named_card(L, text, &first);
            continue;
        }
        if (lua_type(L, -2) == LUA_TSTRING && !strcmp(lua_tostring(L, -2), "replace")) continue;
        if (!lua_isinteger(L, -2) || !lua_isinteger(L, -1))
            luaL_error(L, "a card is its number or name, and a whole weight");
        if (lua_tointeger(L, -2) < 1 || lua_tointeger(L, -2) > CARD_COUNT)
            luaL_error(L, "card %d is not 1 to %d", (int)lua_tointeger(L, -2), CARD_COUNT);
        if (lua_tointeger(L, -1) < 0) luaL_error(L, "a weight is 0 or more");
        add_card(L, text, &first, (int)lua_tointeger(L, -2));
    }
    JsonText_Add(text, "}");
    lua_pop(L, 1);
    edit->own_count = key_list(L, "own", NULL, 0);
    edit->also_count = key_list(L, "also", NULL, 0);
    keys = malloc((size_t)(edit->own_count + edit->also_count + 1) * sizeof(*keys));
    if (!keys || text->failed) {
        free(keys);
        luaL_error(L, "not enough memory");
        return;
    }
    pools->keys[pools->count++] = keys; /* the Save's to free, whatever comes next */
    key_list(L, "own", keys, edit->own_count);
    key_list(L, "also", keys + edit->own_count, edit->also_count);
    edit->own = keys;
    edit->also = keys + edit->own_count;
    edit->body = text->text;
}

static int collect_pools(lua_State *L)
{
    SavePools *pools = lua_touserdata(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    for (int at = 1; at <= (int)lua_rawlen(L, 2); at++) {
        if (pools->count == pools->room) return luaL_error(L, "too many drops");
        if (lua_rawgeti(L, 2, at) != LUA_TTABLE) return luaL_error(L, "a drop is a table");
        collect_pool(L, pools);
        lua_pop(L, 1);
    }
    return 0;
}

static int collect_cards(lua_State *L)
{
    SaveRequest *request = lua_touserdata(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    for (lua_pushnil(L); lua_next(L, 2); lua_pop(L, 1)) {
        JsonText *text = &request->fields[request->count];
        int first = 1;
        if (!lua_isinteger(L, -2) || !lua_istable(L, -1)) return luaL_error(L, "cards are tables by their number");
        if (request->count == request->room) return luaL_error(L, "too many cards");
        JsonText_Add(text, "{");
        for (const char *const *field = ModProject_Fields; *field; field++) {
            lua_getfield(L, -1, *field);
            if (!lua_isnil(L, -1)) {
                if (!first) JsonText_Add(text, ", ");
                first = 0;
                JsonText_String(text, *field);
                JsonText_Add(text, ": ");
                add_value(L, text, -1, *field);
            }
            lua_pop(L, 1);
        }
        JsonText_Add(text, "}");
        request->cards[request->count].id = (int)lua_tointeger(L, -2);
        request->cards[request->count].fields = text->text;
        request->count++;
        if (text->failed) return luaL_error(L, "not enough memory");
    }
    return 0;
}


/* The cards' passwords and prices: {card =, name = the disc's, keys = {the texts the file has it under}, password = a text,
 * price = a number; false for one to take out, nil for one left}. Their texts stay: the list is an argument. */
#define PASSWORD_KEYS_MAX 8
typedef struct { ModProjectPassword *edits; const char *(*keys)[PASSWORD_KEYS_MAX + 1]; int count; } SavePasswords;
static int collect_passwords(lua_State *L)
{
    SavePasswords *list = lua_touserdata(L, 1);
    lua_Integer i, j, n = luaL_len(L, 2);
    if (n > CARD_COUNT) return luaL_error(L, "more passwords than cards");
    for (i = 1; i <= n; i++) {
        ModProjectPassword *edit = &list->edits[list->count];
        const char **keys = list->keys[list->count];
        lua_Integer named;
        memset(edit, 0, sizeof(*edit));
        lua_rawgeti(L, 2, i);
        lua_getfield(L, -1, "card"); edit->card = (int)luaL_checkinteger(L, -1);
        lua_getfield(L, -2, "keys"); named = luaL_len(L, -1);
        if (named > PASSWORD_KEYS_MAX) return luaL_error(L, "card %d is in \"passwords\" too many times", edit->card);
        for (j = 1; j <= named; j++) { lua_rawgeti(L, -1, j); keys[edit->key_count++] = luaL_checkstring(L, -1); lua_pop(L, 1); }
        lua_getfield(L, -3, "name"); keys[edit->key_count++] = luaL_checkstring(L, -1);
        edit->keys = keys;
        lua_getfield(L, -4, "password"); edit->password_set = !lua_isnil(L, -1);
        edit->password = lua_toboolean(L, -1) ? luaL_checkstring(L, -1) : NULL;
        lua_getfield(L, -5, "price"); edit->price_set = !lua_isnil(L, -1);
        edit->price = lua_toboolean(L, -1) ? (long)luaL_checkinteger(L, -1) : -1;
        lua_pop(L, 6);
        list->count++;
    }
    return 0;
}

/* The members of mod.json written whole: {name = its value, false to take it out}. */
#define MEMBERS_MAX 16
typedef struct { ModProjectMember edits[MEMBERS_MAX]; JsonText texts[MEMBERS_MAX]; int count; } SaveMembers;
static int collect_members(lua_State *L)
{
    SaveMembers *list = lua_touserdata(L, 1);
    int known = 0, i;
    luaL_checktype(L, 2, LUA_TTABLE);
    for (i = 0; ModProject_Members[i]; i++) {
        ModProjectMember *edit = &list->edits[list->count];
        JsonText *text = &list->texts[list->count];
        if (lua_getfield(L, 2, ModProject_Members[i]) != LUA_TNIL) {
            if (list->count == MEMBERS_MAX) return luaL_error(L, "too many members of mod.json");
            list->count++;
            known++;
            edit->name = ModProject_Members[i];
            if (lua_toboolean(L, -1)) {
                add_value(L, text, -1, edit->name);
                if (text->failed) return luaL_error(L, "not enough memory");
            }
            edit->json = text->text;
        }
        lua_pop(L, 1);
    }
    for (lua_pushnil(L); lua_next(L, 2); lua_pop(L, 1)) known--;
    return known ? luaL_error(L, "a member of mod.json the editor does not write") : 0;
}

/* The cards the mod adds: {key =, copy =, fields =, removed =}, their fields as one JSON text each, made as a changed
 * card's are. `texts` holds them, one per card, and the Save frees them whatever comes next. */
#define ADDED_EDITS_MAX 4096
typedef struct SaveAdded {
    ModProjectAdded *edits;
    JsonText *texts;
    int count, room;
} SaveAdded;

/* A card's fields as JSON object text: a false of its own is written false (the game reads a null as the default),
 * what is nested as add_value writes it. */
static void added_fields(lua_State *L, JsonText *text)
{
    const int table = lua_gettop(L);
    int first = 1;
    JsonText_Add(text, "{");
    for (lua_pushnil(L); lua_next(L, table); lua_pop(L, 1)) {
        if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "an added card's field has no name");
        if (!first) JsonText_Add(text, ", ");
        first = 0;
        JsonText_String(text, lua_tostring(L, -2));
        JsonText_Add(text, ": ");
        if (lua_isboolean(L, -1) && !lua_toboolean(L, -1)) {
            /* A false is false, but a null of the file is written null: its table says which names are. */
            int marked = 0, nulls = luaL_getmetafield(L, table, "__null"); /* nothing is pushed for none */
            if (nulls != LUA_TNIL) {
                if (nulls == LUA_TTABLE) {
                    lua_pushvalue(L, -3);
                    marked = lua_rawget(L, -2) != LUA_TNIL;
                    lua_pop(L, 1); /* the value got */
                }
                lua_pop(L, 1); /* __null */
            }
            JsonText_Add(text, marked ? "null" : "false");
        } else add_member_value(L, text, table, lua_tostring(L, -2));
    }
    JsonText_Add(text, "}");
}

static int collect_added(lua_State *L)
{
    SaveAdded *list = lua_touserdata(L, 1);
    if (!lua_istable(L, 2)) return luaL_error(L, "added is a list");
    for (int at = 1; at <= (int)lua_rawlen(L, 2); at++) {
        ModProjectAdded *edit = &list->edits[list->count];
        JsonText *text = &list->texts[list->count];
        if (list->count == list->room) return luaL_error(L, "more than %d added cards", ADDED_EDITS_MAX);
        if (lua_rawgeti(L, 2, at) != LUA_TTABLE) return luaL_error(L, "an added card is a table");
        if (lua_getfield(L, -1, "key") != LUA_TSTRING) return luaL_error(L, "an added card's key is a text");
        edit->key = lua_tostring(L, -1);
        lua_pop(L, 1);
        if (lua_getfield(L, -1, "copy") != LUA_TNUMBER || !lua_isinteger(L, -1))
            return luaL_error(L, "an added card's copy is a whole number");
        edit->copy = (int)lua_tointeger(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, -1, "removed");
        edit->removed = lua_toboolean(L, -1);
        lua_pop(L, 1);
        edit->fields = NULL;
        if (lua_getfield(L, -1, "fields") != LUA_TNIL) {
            if (!lua_istable(L, -1)) return luaL_error(L, "an added card's fields are a table");
            added_fields(L, text);
            if (text->failed) return luaL_error(L, "not enough memory");
            edit->fields = text->text;
        }
        lua_pop(L, 2); /* the fields and the card */
        list->count++;
    }
    return 0;
}

static int project_save(lua_State *L)
{
    const char *folder = luaL_checkstring(L, 1), *name = luaL_optstring(L, 2, NULL);
    char path[PATH_SIZE], directory[PATH_SIZE], why[256] = "not enough memory";
    static ModProjectCard cards[CARD_COUNT];
    static JsonText fields[CARD_COUNT + 1];
    static JsonText bodies[POOL_EDITS_MAX + 1];
    static ModProjectPool edits[POOL_EDITS_MAX];
    static const char **pool_keys[POOL_EDITS_MAX];
    static ModProjectFusion fusion_edits[FUSION_EDITS_MAX];
    static int fusion_removed[FUSION_EDITS_MAX];
    static ModProjectRitual ritual_edits[RITUAL_EDITS_MAX];
    static JsonText ritual_bodies[RITUAL_EDITS_MAX + 1];
    /* One more than the edits, as `fields` and `bodies`: the entry under construction on an error. */
    static SaveEquip equip_entries[EQUIP_EDITS_MAX + 1];
    static ModProjectEquip equip_edits[EQUIP_EDITS_MAX];
    /* One more than the edits, as `fields`: the entry under construction on an error. */
    static ModProjectDuelist duelist_edits[DUELIST_EDITS_MAX];
    static ModProjectFace duelist_faces[DUELIST_EDITS_MAX];
    static JsonText duelist_texts[DUELIST_EDITS_MAX + 1];
    static ModProjectPassword password_edits[CARD_COUNT];
    static const char *password_keys[CARD_COUNT][PASSWORD_KEYS_MAX + 1];
    static ModProjectAdded added_edits[ADDED_EDITS_MAX];
    static JsonText added_texts[ADDED_EDITS_MAX + 1];
    ModProjectOwn *own_cards = NULL; /* allocated once there are own cards, freed on every way out */
    SavePasswords passwords = {password_edits, password_keys, 0};
    SaveMembers members = {0};
    SaveAdded added_cards = {added_edits, added_texts, 0, ADDED_EDITS_MAX};
    SaveRequest request = {cards, fields, 0, CARD_COUNT};
    SavePools drops = {edits, bodies, pool_keys, 0, POOL_EDITS_MAX};
    SaveFusions fusions = {fusion_edits, 0, FUSION_EDITS_MAX, fusion_removed, 0, FUSION_EDITS_MAX, NULL, 0};
    SaveOwn own = {NULL, 0, OWN_EDITS_MAX};
    SaveEquips equips = {equip_entries, 0, EQUIP_EDITS_MAX, NULL, 0, NULL, 0};
    SaveRituals rituals = {ritual_edits, ritual_bodies, 0, RITUAL_EDITS_MAX};
    SaveDuelists duelists_written = {duelist_edits, duelist_faces, 0, duelist_texts, 0, DUELIST_EDITS_MAX};
    ModProject project = {.id = folder, .name = name, .cards = cards, .card_named = card_named,
                          .pools = edits,
                          .fusions = fusion_edits, .fusion_removed = fusion_removed,
                          .equips = equip_edits,
                          .rituals = ritual_edits};
    JsonText out = {0};
    JsonDocument *written = NULL; /* what the Save wrote, to hand back to the script */
    FILE *there;
    char *old = NULL;
    int status, ok = 0;
    if (!manifest_path(L, path, folder)) return 2;
    /* The script's arguments, one by one: folder, name, cards, drops, fusions, equips, rituals,
     * duelists, the mod's own texts, the members, the added cards. A count off by one is how the
     * rituals were once cut, so it is refused outright. */
    if (lua_gettop(L) < SAVE_ARGS || lua_gettop(L) > SAVE_ARGS + 3)
        return luaL_error(L, "save takes %d arguments (folder, name, cards, drops, fusions, equips, rituals, "
                          "duelists, info, passwords), not %d", SAVE_ARGS, lua_gettop(L));
    lua_settop(L, SAVE_ARGS + 3);
    lua_pushcfunction(L, collect_cards);
    lua_pushlightuserdata(L, &request);
    lua_pushvalue(L, 3);
    status = lua_pcall(L, 2, 0, 0);
    if (status == LUA_OK && !lua_isnil(L, 4)) {
        lua_pushcfunction(L, collect_pools);
        lua_pushlightuserdata(L, &drops);
        lua_pushvalue(L, 4);
        status = lua_pcall(L, 2, 0, 0);
    }
    /* The mod's own cards come before the fusions, which may name them. */
    /* Out of memory: no own cards, and a fusion naming one is refused by ModProject_Merge. */
    if (status == LUA_OK && !lua_isnoneornil(L, 13) &&
        (own_cards = malloc((size_t)OWN_EDITS_MAX * sizeof *own_cards)) != NULL) {
        own.cards = own_cards;
        lua_pushcfunction(L, collect_own);
        lua_pushlightuserdata(L, &own);
        lua_pushvalue(L, 13);
        status = lua_pcall(L, 2, 0, 0);
        fusions.own = own.cards;
        fusions.own_count = own.count;
        equips.own = own.cards;
        equips.own_count = own.count;
        rituals.own = own.cards;
        rituals.own_count = own.count;
    }
    if (status == LUA_OK && !lua_isnil(L, 5)) {
        lua_pushcfunction(L, collect_fusions);
        lua_pushlightuserdata(L, &fusions);
        lua_pushvalue(L, 5);
        status = lua_pcall(L, 2, 0, 0);
    }
    if (status == LUA_OK && !lua_isnil(L, 6)) {
        lua_pushcfunction(L, collect_equips);
        lua_pushlightuserdata(L, &equips);
        lua_pushvalue(L, 6);
        status = lua_pcall(L, 2, 0, 0);
    }
    if (status == LUA_OK && !lua_isnil(L, 7)) {
        lua_pushcfunction(L, collect_rituals);
        lua_pushlightuserdata(L, &rituals);
        lua_pushvalue(L, 7);
        status = lua_pcall(L, 2, 0, 0);
    }
    if (status == LUA_OK && !lua_isnil(L, 8)) {
        lua_pushcfunction(L, collect_duelists);
        lua_pushlightuserdata(L, &duelists_written);
        lua_pushvalue(L, 8);
        status = lua_pcall(L, 2, 0, 0);
    }
    if (status == LUA_OK && !lua_isnoneornil(L, 11)) {
        lua_pushcfunction(L, collect_members);
        lua_pushlightuserdata(L, &members);
        lua_pushvalue(L, 11);
        status = lua_pcall(L, 2, 0, 0);
        project.members = members.edits;
        project.member_count = members.count;
    }
    if (status == LUA_OK && !lua_isnil(L, 10)) {
        lua_pushcfunction(L, collect_passwords);
        lua_pushlightuserdata(L, &passwords);
        lua_pushvalue(L, 10);
        status = lua_pcall(L, 2, 0, 0);
        project.passwords = password_edits;
        project.password_count = passwords.count;
    }
    if (status == LUA_OK && !lua_isnoneornil(L, 12)) {
        lua_pushcfunction(L, collect_added);
        lua_pushlightuserdata(L, &added_cards);
        lua_pushvalue(L, 12);
        status = lua_pcall(L, 2, 0, 0);
    }
    if (status == LUA_OK && lua_istable(L, 9)) { /* its strings stay: the table is an argument */
        lua_getfield(L, 9, "author");
        lua_getfield(L, 9, "version");
        lua_getfield(L, 9, "description");
        project.author = lua_tostring(L, -3);
        project.version = lua_tostring(L, -2);
        project.description = lua_tostring(L, -1);
        lua_pop(L, 3);
    }
    if (status == LUA_OK) {
        project.count = request.count;
        project.pools = edits;
        project.pool_count = drops.count;
        project.fusions = fusions.edits;
        project.fusion_count = fusions.count;
        project.fusion_removed = fusions.removed;
        project.fusion_removed_count = fusions.removed_count;
        for (int i = 0; i < equips.count; i++) equip_edits[i] = equips.entries[i].edit;
        project.equips = equip_edits;
        project.equip_count = equips.count;
        project.equip_steps = equips.steps;
        project.equip_step_count = equips.step_count;
        project.rituals = rituals.edits;
        project.ritual_count = rituals.count;
        project.duelists = duelist_edits;
        project.duelist_count = duelists_written.count;
        project.faces = duelist_faces;
        project.face_count = duelists_written.face_count;
        project.added = added_cards.count ? added_edits : NULL;
        project.added_count = added_cards.count;
        project.own = own.count ? own.cards : NULL;
        project.own_count = own.count;
        there = fopen(path, "rb");
        if (there) fclose(there);
        if (there && !(old = read_whole(path))) snprintf(why, sizeof(why), "mod.json cannot be read");
        else if (ModProject_Merge(old, &project, &out, why, sizeof(why))) {
            snprintf(directory, sizeof(directory), "%s", path);
            *strrchr(directory, '/') = '\0';
            if (Paths_MakeDirs(directory)) snprintf(why, sizeof(why), "the mod's folder cannot be made");
            else ok = write_whole(path, &out, why, sizeof(why));
            /* The written text, read back as opening the mod reads it: the script learns the
             * "cards" list the writer really made (its snapshots). A read that fails is no
             * failure of the Save: the file is written, and the script keeps what it had. */
            if (ok) written = Json_Parse(out.text, why, sizeof(why));
        }
    }
    for (int i = 0; i <= request.count; i++) JsonText_Free(&fields[i]);
    for (int i = 0; i <= drops.count; i++) JsonText_Free(&bodies[i]);
    for (int i = 0; i < drops.count; i++) free(pool_keys[i]);
    for (int i = 0; i <= equips.count; i++) JsonText_Free(&equip_entries[i].body);
    free(equips.steps);
    for (int i = 0; i < members.count; i++) JsonText_Free(&members.texts[i]);
    for (int i = 0; i <= rituals.count; i++) JsonText_Free(&ritual_bodies[i]);
    for (int i = 0; i <= duelists_written.count; i++) JsonText_Free(&duelist_texts[i]);
    for (int i = 0; i <= added_cards.count; i++) JsonText_Free(&added_texts[i]);
    free(own_cards);
    JsonText_Free(&out);
    free(old);
    if (status != LUA_OK) return lua_error(L);
    if (ok) {
        /* true, and the written manifest as yfm.project.read gives one (nil if it could not be
         * read back): the script's write callback takes it as its second value. */
        lua_pushboolean(L, 1);
        if (written) {
            lua_pushcfunction(L, push_document);
            lua_pushlightuserdata(L, (void *)(uintptr_t)Json_Root(written));
            if (lua_pcall(L, 1, 1, 0) == LUA_OK) {
                Json_Free(written);
                return 2;
            }
            /* The file is written: a manifest that cannot be pushed is no failure of the Save
             * (the script would say "Not saved" of a saved mod). Its error goes, and true stays. */
            lua_pop(L, 1);
            Json_Free(written);
            return 1;
        }
        lua_pushnil(L);
        return 2;
    }
    lua_pushnil(L);
    lua_pushstring(L, why);
    return 2;
}

/* Whether the mod can be on with those that are on now, as the Mods window asks; one made since the start is not known
 * yet, and the next start judges it. */
static int can_turn_on(const char *id, char *why, size_t why_size)
{
    static int wanted[MODS_MAX];
    int known = 0;
    for (int i = 0; i < Mods_Count(); i++) {
        const int this_one = !strcmp(Mods_Id(i), id);
        wanted[i] = this_one || Mods_Enabled(i);
        known |= this_one;
    }
    return !known || Mods_Validate(wanted, why, why_size);
}

static int project_play(lua_State *L)
{
    const char *folder = luaL_checkstring(L, 1);
    char id[200];
    char path[PATH_SIZE], key[220], why[300] = "the game could not restart: close it and open it again to play the mod";
    JsonDocument *document;
    if (!manifest_path(L, path, folder)) return 2;
    if (Mods_ReplayHeld()) snprintf(why, sizeof(why), "%s", Mods_ReplayLockMessage());
    else if ((document = Json_ParseFile(path, why, sizeof(why))) != NULL) {
        snprintf(id, sizeof(id), "%s", Json_String(Json_Member(Json_Root(document), "id"), folder));
        Json_Free(document);
        snprintf(key, sizeof(key), "mod.%s", id);
        if (can_turn_on(id, why, sizeof(why))) {
            Recorder_HostAction("Turning a mod on or off");
            Settings_SetNamed(key, 1);
            if (!Settings_Save()) snprintf(why, sizeof(why), "the settings could not be saved");
            else {
                snprintf(why, sizeof(why), "the game could not restart: close it and open it again to play the mod");
                Platform_RestartGame();
            }
        }
    }
    lua_pushnil(L);
    lua_pushstring(L, why);
    return 2;
}

/* yfm.project.apply(folder), after a Save: the running game takes the mod's changed cards (Cards_Refresh), drops and decks,
 * or nothing changes and the reason comes back: the mod off or unknown, a replay, or a change that needs a start.
 * Recorder_HostAction only runs once Cards_RefreshCheck says the apply will go ahead, so a refused apply does not
 * end a recording. The screens already drawn keep copies of the numbers they read when they were drawn, and are
 * given the new ones around the change (cards_on_screen.h): held before it, refreshed after it. */
static int project_apply(lua_State *L)
{
    const char *folder = luaL_checkstring(L, 1);
    char id[200];
    char path[PATH_SIZE], why[300];
    JsonDocument *document;
    int i, count, found = -1;
    if (!manifest_path(L, path, folder)) return 2;
    document = Json_ParseFile(path, why, sizeof(why));
    if (!document) {
        lua_pushnil(L);
        lua_pushstring(L, why);
        return 2;
    }
    snprintf(id, sizeof(id), "%s", Json_String(Json_Member(Json_Root(document), "id"), folder));
    Json_Free(document);

    count = Mods_Count();
    for (i = 0; i < count; i++) {
        if (strcmp(Mods_Id(i), id) == 0) {
            found = i;
            break;
        }
    }
    if (found < 0) {
        lua_pushnil(L);
        lua_pushstring(L, "the game has not read this mod yet");
        return 2;
    }
    if (!Mods_Active(found)) {
        lua_pushnil(L);
        lua_pushstring(L, "the mod is off");
        return 2;
    }
    if (Mods_ReplayHeld()) {
        lua_pushnil(L);
        lua_pushstring(L, Mods_ReplayLockMessage());
        return 2;
    }
    if (!Mods_RereadCards(found, why, sizeof(why))) {
        lua_pushnil(L);
        lua_pushstring(L, why);
        return 2;
    }
    if (!Cards_RefreshCheck(why, sizeof(why)) || !PackShop_CanRefresh(why, sizeof(why)) ||
        !Tower_ScreenCanRefresh(why, sizeof(why)) || !Duelists_PortraitsCheck(why, sizeof(why))) {
        Mods_RereadUndo(found);
        lua_pushnil(L);
        lua_pushstring(L, why);
        return 2;
    }
    Recorder_HostAction("Applying an edited mod");
    if (!Mods_ReapplyMapPatches(found)) {
        Mods_RereadUndo(found);
        lua_pushnil(L);
        lua_pushstring(L, "the game could not take the map's changes");
        return 2;
    }
    /* What the screens already drawn show of their cards, before the tables change and after. */
    Cards_OnScreenHold();
    Stars_Refresh(); /* before the cards, which may name one */
    if (!Cards_Refresh(why, sizeof(why))) {
        Mods_RereadUndo(found);
        Stars_Refresh();
        Mods_ReapplyMapPatches(found);
        lua_pushnil(L);
        lua_pushstring(L, why);
        return 2;
    }
    Cards_OnScreenRefresh();
    /* After the cards, and always: a pool names its cards, and one of them may have another name now. */
    Tables_RefreshPools();
    Tables_RefreshPasswords();
    DuelUi_Refresh();
    PackShop_Refresh();
    Duelists_PortraitsRefresh();
    Tower_ScreenRefresh(); /* after the faces: it draws its floor's opponent again */
    Map_Refresh();
    Mods_OnForRefresh(); /* the first "ai_levels" of all turns AI Hard Mode on */
    lua_pushboolean(L, 1);
    return 1;
}

static int install_pools(lua_State *L)
{
    static const luaL_Reg pools[] = {{"disc", pools_disc}, {NULL, NULL}};
    lua_createtable(L, 0, 1);
    lua_pushinteger(L, DUELISTS);
    lua_setfield(L, -2, "count");
    lua_newtable(L);
    for (int id = 0; id <= DUELISTS; id++) { /* 0 is no opponent, but a name of the game's all the same */
        lua_pushstring(L, Tables_DuelistNames[id]);
        lua_rawseti(L, -2, id);
    }
    lua_setfield(L, -2, "names");
    luaL_setfuncs(L, pools, 0);
    lua_setfield(L, -2, "pools");
    return 0;
}

/* A field of the table on the top of the stack, nil for none. */
static void set_text(lua_State *L, const char *key, const char *text)
{
    if (text && *text) lua_pushstring(L, text);
    else lua_pushnil(L);
    lua_setfield(L, -2, key);
}

static void set_number(lua_State *L, const char *key, int number)
{
    if (number > 0) lua_pushinteger(L, number);
    else lua_pushnil(L);
    lua_setfield(L, -2, key);
}

int EditorData_Install(lua_State *L)
{
    static const luaL_Reg cards[] = {{"disc", cards_disc}, {"fusions", fusions_disc}, {"equips", equips_disc},
                                    {"rituals", rituals_disc}, {"map", map_disc}, {"game", cards_game}, {NULL, NULL}};
    static const luaL_Reg project[] = {
        {"apply", project_apply}, {"id_used", project_id_used}, {"list", project_list}, {"play", project_play}, {"read", project_read}, {"save", project_save}, {NULL, NULL}
    };
    lua_getglobal(L, "yfm");
    luaL_newlib(L, cards);
    lua_pushinteger(L, CARD_COUNT);
    lua_setfield(L, -2, "count");
    /* Read once, as the editor opens: the screen behind it changes no more while it is up. */
    {
        /* One thing at most: the element of the duel that was clicked, the shop's pack (its cover card is not what is
         * meant), the tower's floor, a card, or a duelist (Cards_OnScreenDuelist gives none beside a card). */
        const int ui = take_clicked_ui(), edit_now = EditorData_TakeEditNow();
        const char *element = ui >= 0 && ui < UI_ELEMENTS ? UiConfig_ElementNames[ui] : NULL;
        const char *pack = element ? NULL : PackShop_OnScreen();
        const char *tower = element || pack ? NULL : Tower_OnScreen();
        const int other = element || pack || tower, id = other ? 0 : Cards_OnScreenId(), duelist = other ? 0 : Cards_OnScreenDuelist();
        const int place = (other || id || duelist) ? -1 : Cards_OnScreenPlace();
        char own[160]; /* "<mod>:<id>", whose halves the game keeps under 64 */
        if (element) LOG(LOG_MODS, "editor: duel UI element on screen %s", element);
        else if (pack) LOG(LOG_MODS, "editor: pack on screen %s", pack);
        else if (tower) LOG(LOG_MODS, "editor: tower on screen %s", tower);
        else if (place >= 0) LOG(LOG_MODS, "editor: map place on screen %d", place);
        LOG(LOG_MODS, "editor: card on screen %d", other ? 0 : Cards_OnScreen());
        LOG(LOG_MODS, "editor: duelist on screen %d", duelist);
        set_text(L, "on_screen_ui", element);
        set_text(L, "on_screen_pack", pack);
        set_text(L, "on_screen_tower", tower);
        set_number(L, "on_screen", other ? 0 : Cards_OnScreen());
        set_number(L, "on_screen_duelist", duelist);
        set_text(L, "on_screen_duelist_own", duelist > 0 && Duelists_OwnIdentity(duelist, own, sizeof own) ? own : NULL);
        set_number(L, "on_screen_place", place >= 0 ? place + 1 : 0);
        /* The card's own id, when the screen holds a mod's card: its identity, not its base. */
        set_text(L, "on_screen_own", id > CARD_COUNT ? Cards_Identity(id) : NULL);
        /* A one-shot: Platform_EditCard set the flag before the editor's panel opened; a click on an element is one too. */
        if (edit_now || element) lua_pushboolean(L, 1);
        else lua_pushnil(L);
        lua_setfield(L, -2, "edit_now");
    }
    lua_setfield(L, -2, "cards");
    install_pools(L);
    luaL_newlib(L, project);
    lua_setfield(L, -2, "project");
    return 0;
}
