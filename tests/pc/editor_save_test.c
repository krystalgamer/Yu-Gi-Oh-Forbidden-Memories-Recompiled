/* The in-game editor's Save, end to end: editor/project.lua reading a mod.json, changing a pool and
 * saving, through yfm.project.save (src/pc/platform/editor_data.c, the real C writer) and
 * ModProject_Merge (src/pc/mods/mod_project.c). The game's data and the player's folder are
 * stand-ins: the disc's cards are a few, and MEMORIES_USER_DIR is a folder made here.
 *
 *     memories_editor_save_test tests/pc/editor_save_test.c ... editor/   (the folder of the Lua) */
#include "pc/platform/ui_config.h"
#include "pc/compat/fs.h" /* mkdir takes a mode on POSIX and not on Windows */
#include "pc/cards/cards.h" /* CardDiscFacts, CARD_PASSWORD_NONE */
#include "pc/cards/disc_equips.h"
#include "pc/cards/disc_fusions.h"
#include "pc/mods/json.h"
#include "pc/mods/json_write.h"
#include "pc/mods/mod_project.h"
#include "pc/platform/editor_data.h"
#include "pc/third_party/lua/lauxlib.h"
#include "pc/third_party/lua/lua.h"
#include "pc/third_party/lua/lualib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <sys/stat.h>

/* --- the game, as far as the editor reads it --------------------------------- */

#define CARDS 722 /* the disc's cards (card_constants.h), which yfm.cards.count is */

int Cards_Named(const char *text)
{
    int id;
    if (!text || strncmp(text, "Card ", 5) != 0) return -1;
    id = atoi(text + 5);
    return id >= 1 && id <= CARDS ? id : -1;
}

/* The disc's cards are named "Card 1" to "Card 722", and Cards_Named knows those names only: "New
 * Card" is a mod's card, which the game knows when that mod is on and this editor never does. */
int Cards_DiscNameUtf8(int id, char *out, size_t size)
{
    if (id < 1 || id > CARDS) return 0;
    snprintf(out, size, "Card %d", id);
    return 1;
}

int Cards_DiscDescriptionUtf8(int id, char *out, size_t size)
{
    if (id < 1 || id > CARDS) return 0;
    snprintf(out, size, "The text\nof card %d", id);
    return 1;
}

/* This test's equip card: the only card the disc stub below has as an equip. */
#define EQUIP_CARD 4

int Cards_DiscFacts(int id, CardDiscFacts *facts)
{
    if (id < 1 || id > CARDS) return 0;
    memset(facts, 0, sizeof *facts);
    facts->attack = 1000;
    /* The ritual cards this test uses (5, 10, 11, 12, 20): a "rituals" entry counts only for a
     * card the disc types Ritual (tables.c read_rituals). 10 and 20 also have a ritual record. */
    if (id == 5 || id == 10 || id == 11 || id == 12 || id == 20) facts->type = 22;
    else facts->type = id == EQUIP_CARD ? 23 : 1; /* an equip card (names.lua equip_type), or a monster */
    return 1;
}

/* The disc's password and price table, as password_data.c reads it: card N's password is the
 * eight digits of 10000000 + N (a leading zero too), packed BCD as the disc's table keeps it, and
 * every tenth card has none; its price is N * 3. Nothing past the disc's cards. */
int CardPassword_DiscValues(int id, unsigned *password, unsigned *price)
{
    unsigned number, at;
    if (id < 1 || id > CARDS) return 0;
    *price = (unsigned)id * 3;
    *password = 0xFFFFFFFEu; /* CARD_PASSWORD_NONE */
    if (id % 10 == 0) return 1;
    *password = 0; /* a nibble a digit, as the disc has it */
    for (number = 10000000u + (unsigned)id, at = 0; number > 0; number /= 10, at += 4) *password |= number % 10 << at;
    return 1;
}

int Cards_OnScreen(void) { return 0; }

/* The base and effect ids of a card (tables.c Tables_Equip reads a card rule for them too): in this test
 * every card is its own, as the disc has them (a mod's replace may give another). */
int Cards_BaseId(int id) { return id; }
int Cards_EffectId(int id) { return id; }

/* Stand-ins for cards_on_screen.c Cards_OnScreenId / Cards_OnScreenDuelist and cards.h Cards_Identity / Cards_FindIdentity. */
int Cards_OnScreenId(void) { return 0; }
int Cards_OnScreenDuelist(void) { return 0; }
/* Stand-in for duelists.h Duelists_OwnIdentity. */
int Duelists_OwnIdentity(int duelist, char *out, size_t size) { (void)duelist; (void)out; (void)size; return 0; }
int Cards_Valid(int id) { return id >= 1 && id <= CARDS; }
const char *Cards_Identity(int id) { (void)id; return NULL; }
int Cards_FindIdentity(const char *identity) { (void)identity; return 0; }

/* The running game's tables for yfm.cards.game (cards.h): attack/defense packed in gDuel_adwCardStats
 * (attack = (v & 0x1FF) * 10, defense = ((v >> 9) & 0x1FF) * 10), level/attribute in gDuel_abCardLevelAttr
 * (level = low nibble). */
int gDuel_adwCardStats[CARDS] = {0};
unsigned char gDuel_abCardLevelAttr[CARDS + 1] = {0};

/* The disc, as far as disc_fusions.c, disc_equips.c and disc_rituals.c ask for it (linked in for
 * editor_data.c's yfm.cards.fusions, equips and rituals). The fusion table has one group; the equip
 * table one record, Dark Hole (EQUIP_CARD) fitting monster 1; and the ritual table, one sector of
 * records at (0xB63000 + 0x34800) / 2048 = 5935 of WA_MRG (disc_rituals.h): card 10 takes 1, 2, 3
 * and makes 4; card 20 takes 1, 2, 3 and makes 9 (a later record of 20 with a tribute of 0 is
 * dropped). The equip and ritual tables share WA_MRG, so one file, big enough for both, and each
 * table's read told apart by its sector count.
 */
#define RITUAL_SECTOR 5935
#define RITUAL_WORDS 5
static unsigned char ritual_block[2048];
static void ritual_record(int at, int ritual, int t1, int t2, int t3, int result)
{
    int value[RITUAL_WORDS], i;
    value[0] = ritual, value[1] = t1, value[2] = t2, value[3] = t3, value[4] = result;
    for (i = 0; i < RITUAL_WORDS; i++) {
        int word = at + i * 2;
        ritual_block[word] = (unsigned char)(value[i] & 0xFF);
        ritual_block[word + 1] = (unsigned char)((value[i] >> 8) & 0xFF);
    }
}
/* The editor reads the disc itself, never through the mods of the run: these would be a defect. */
int Memories_DiscFileInfo(const char *path, int *lba, unsigned *size) { (void)path; (void)lba; (void)size; abort(); }
int Memories_DiscReadSectors(int lba, int sectors, void *out) { (void)lba; (void)sectors; (void)out; abort(); }
int Memories_DiscOriginalFileInfo(const char *path, int *lba, unsigned *size)
{
    if (strstr(path, "FUSION"))
    {
        /* The fusion table: one group, so that the disc has one pair (1 + 2 = 3), see below. */
        *lba = 0;
        *size = (unsigned)(DISC_FUSION_SECTOR + DISC_FUSION_SECTORS) * 2048u;
        return 0;
    }
    if (strcmp(path, DISC_EQUIP_WA_PATH) == 0)
    {
        /* WA_MRG holds both tables: the equips' sectors and the ritual sector after them. */
        *lba = 0;
        *size = (unsigned)(RITUAL_SECTOR + 1) * 2048u;
        return 0;
    }
    (void)lba, (void)size;
    return -1;
}
int Memories_DiscReadOriginal(int lba, int sectors, void *out)
{
    unsigned char *block = out;
    (void)lba;
    memset(block, 0, (size_t)sectors * 2048u);
    if (sectors == DISC_FUSION_SECTORS)
    {
        /* The fusion table: card 1's record at 0x100, one pair: 2 + 1 = 3. */
        block[1 * 2] = 0x00;
        block[1 * 2 + 1] = 0x01;
        block[0x100] = 1;    /* one group */
        block[0x101] = 2;    /* partner */
        block[0x102] = 3;    /* result */
        return sectors;
    }
    if (sectors == DISC_EQUIP_SECTORS)
    {
        /* {u16 equip, u16 count, u16 monsters[count]}, then an equip of 0 ends the table. */
        block[0] = EQUIP_CARD;
        block[2] = 1;
        block[4] = 1;
        return sectors;
    }
    /* The ritual table: its one sector. */
    memcpy(block, ritual_block, sizeof ritual_block);
    return sectors;
}
int Memories_DiscReadSectorsUntracked(int lba, int sectors, void *out) { return Memories_DiscReadSectors(lba, sectors, out); }

const unsigned short *DiscPools_OriginalRow(int duelist, int pool)
{
    static unsigned short row[722]; /* the disc's CARD_COUNT weights, as the game reads it */
    (void)pool;
    if (duelist != 1) return NULL;
    memset(row, 0, sizeof row);
    /* 16 cards: a deck the game deals (under 14 it would refuse an edit whole). */
    for (int id = 1; id <= 16; id++) row[id - 1] = 128;
    return row;
}

/* The running game's list, as the real one answers (duelists.c): a mod's duelist "my-mod:dark"
 * was added as a copy of Simon Muran with no name of its own, so it shows its base's; and stock
 * Teana was renamed "Dark Teana" by a mod, while the disc's name still answers to Duelists_Named. */
int Duelists_Named(const char *name)
{
    if (!name) return -1;
    if (strcmp(name, "my-mod:dark") == 0) return 41;
    if (strcmp(name, "Simon Muran") == 0) return 1;
    if (strcmp(name, "Teana") == 0 || strcmp(name, "Dark Teana") == 0) return 2;
    return -1;
}
const char *Duelists_Name(int duelist)
{
    if (duelist == 41) return "Simon Muran"; /* a copy of 1, unnamed: its base's name */
    if (duelist == 2) return "Dark Teana";   /* renamed by a mod */
    return duelist == 1 ? "Simon Muran" : "?";
}
/* 0 is no opponent, 1 to 39 the opponents (disc_pools.h DUELISTS is 39). */
const char *const Tables_DuelistNames[TABLES_DUELIST_COUNT] = { [1] = "Simon Muran", [2] = "Teana" };

int Mods_Count(void) { return 0; }
const char *Mods_Id(int mod) { (void)mod; return ""; }
int Mods_Enabled(int mod) { (void)mod; return 0; }
int Mods_Active(int index) { (void)index; return 0; }
int Mods_RereadCards(int index, char *why, size_t size) { (void)index; snprintf(why, size, "test"); return 0; }
int Mods_ReapplyMapPatches(int index) { (void)index; return 1; }
void Mods_OnForRefresh(void) {}
void Map_Refresh(void) {}
void Mods_RereadUndo(int index) { (void)index; }
int Cards_RefreshCheck(char *why, size_t size) { snprintf(why, size, "test"); return 0; }
int Cards_Refresh(char *why, size_t size) { snprintf(why, size, "test"); return 0; }
/* The screens already drawn: nothing is drawn in a test. */
void Cards_OnScreenHold(void) {}
void Tables_RefreshPools(void) {}
void Tables_RefreshPasswords(void) {}
const char *const UiConfig_ElementNames[UI_ELEMENTS] = {"lp_opponent", "lp_player", "field"};
void DuelUi_Refresh(void) {}
int PackShop_CanRefresh(char *why, size_t size) { (void)why; (void)size; return 1; }
void PackShop_Refresh(void) {}
const char *PackShop_OnScreen(void) { return NULL; }
const char *Tower_OnScreen(void) { return NULL; }
int Tower_ScreenCanRefresh(char *why, size_t size) { (void)why; (void)size; return 1; }
void Tower_ScreenRefresh(void) {}
int Duelists_PortraitsCheck(char *why, size_t size) { (void)why; (void)size; return 1; }
void Duelists_PortraitsRefresh(void) {}
void Stars_Refresh(void) {}
int Cards_OnScreenPlace(void) { return -1; }
int Cards_NameUtf8(int id, char *out, size_t size) { snprintf(out, size, "Card %d", id); return 1; }
void Cards_OnScreenRefresh(void) {}
int Mods_Validate(const int *enabled, char *why, size_t size) { (void)enabled, (void)why, (void)size; return 1; }
int Mods_ReplayHeld(void) { return 0; }
const char *Mods_ReplayLockMessage(void) { return ""; }
void Settings_SetNamed(const char *key, int value) { (void)key, (void)value; }
int Settings_Save(void) { return 1; }
void Platform_RestartGame(void) {}
void Recorder_HostAction(const char *action) { (void)action; }
int Log_Wanted(int category) { (void)category; return 0; }
void Log_Printf(int category, const char *format, ...) { (void)category, (void)format; }

/* --- the test --------------------------------------------------------------- */

static int failures;

static void fail(const char *what, const char *why)
{
    printf("FAIL %s: %s\n", what, why ? why : "");
    failures++;
}

/* The whole text of a file, or NULL. */
static char *whole(const char *path)
{
    FILE *file = fopen(path, "rb");
    char *text;
    long size;
    if (!file) return NULL;
    fseek(file, 0, SEEK_END);
    size = ftell(file);
    fseek(file, 0, SEEK_SET);
    text = malloc((size_t)size + 1);
    if (text && fread(text, 1, (size_t)size, file) != (size_t)size) { free(text); text = NULL; }
    if (text) text[size] = '\0';
    fclose(file);
    return text;
}

static void write_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "wb");
    if (!file) { perror(path); exit(2); }
    fputs(text, file);
    fclose(file);
}

/* Runs `script` with the editor's Lua installed over the real yfm (EditorData_Install), and says
 * whether it went through: on failure `what` and why are printed. */
static int run_script(const char *what, const char *script)
{
    lua_State *L = luaL_newstate();
    /* The libraries the port ships (it leaves out linit.c), as the editor's own state has them. */
    static const luaL_Reg libraries[] = {
        {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
        {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
    };
    int ok;
    for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
        luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
        lua_pop(L, 1);
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    ok = luaL_dostring(L, script) == LUA_OK;
    if (!ok) fail(what, lua_tostring(L, -1));
    lua_close(L);
    return ok;
}

/* The entries of the saved file's "equips", parsed (the caller frees it); NULL for none. */
static const JsonValue *equips_in(const char *manifest, JsonDocument **keep)
{
    char error[256];
    *keep = Json_Parse(manifest, error, sizeof error);
    if (!*keep) { printf("the saved file does not parse: %s\n", error); return NULL; }
    return Json_Member(Json_Root(*keep), "equips");
}

/* A file's text parsed, or NULL: the same stand-in for the game's read of it as pool_in's. */
static JsonDocument *parse_json(const char *text)
{
    char error[256];
    return Json_Parse(text, error, sizeof error);
}

/* Whether two values are the same: a type, its value, and for an object or a list its members in order. */
static int same_json(const JsonValue *a, const JsonValue *b)
{
    const JsonValue *one, *other;
    if (Json_TypeOf(a) != Json_TypeOf(b)) return 0;
    switch (Json_TypeOf(a)) {
    case JSON_NULL: return 1;
    case JSON_BOOL: return Json_Bool(a, 0) == Json_Bool(b, 0);
    case JSON_NUMBER: return Json_Number(a, 0) == Json_Number(b, 0);
    case JSON_STRING: return strcmp(Json_String(a, ""), Json_String(b, "")) == 0;
    default: break;
    }
    if (Json_Count(a) != Json_Count(b)) return 0;
    for (one = Json_At(a, 0), other = Json_At(b, 0); one && other; one = Json_Next(one), other = Json_Next(other)) {
        const char *name = Json_Name(one), *other_name = Json_Name(other);
        if ((name == NULL) != (other_name == NULL)) return 0;
        if (name && strcmp(name, other_name) != 0) return 0;
        if (!same_json(one, other)) return 0;
    }
    return 1;
}

/* The pool `duelist` has in `table` of the saved file, parsed (the caller frees it); NULL for none. */
static const JsonValue *pool_in(const char *manifest, const char *table, const char *duelist, const char *pool,
                                JsonDocument **keep)
{
    char error[256];
    const JsonValue *written, *body;
    *keep = Json_Parse(manifest, error, sizeof error);
    if (!*keep) { printf("the saved file does not parse: %s\n", error); return NULL; }
    written = Json_Member(Json_Root(*keep), table);
    body = written ? Json_Member(written, duelist) : NULL;
    if (body && pool) body = Json_Member(body, pool);
    return body;
}

/* A script opened with the editor's Lua installed (`body` runs with `open` and `pools` in scope), or
 * `what` and why printed. `body` is the lines after the mod's own ones. */
static int equip_script(int argc, char **argv, const char *what, const char *body)
{
    char script[8192];
    lua_State *L;
    (void)argc;
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open()\n"
             "    return Project.new(yfm.cards, Names, \"test-mod\", \"Test\", yfm.project.read('test-mod'), pools)\n"
             "end\n"
             "%s", argv[1], body);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail(what, lua_tostring(L, -1));
    else { lua_close(L); return 1; }
    lua_close(L);
    return 0;
}

/* Runs `body` on a mod.json written from `manifest`, with `open`, `state` and `check` in scope: after every
 * Save, `check` compares the project with a freshly opened one -- the rows, the "mod" marks, the file's places
 * and the own entry of each equip, and the unsaved flag -- so that a Save leaves what closing and reopening
 * gives. */
static int equip_session(int argc, char **argv, const char *what, const char *path, const char *manifest,
                         const char *body)
{
    char script[16384];
    (void)argc;
    write_file(path, manifest);
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open()\n"
             "    return Project.new(yfm.cards, Names, 'test-mod', 'Test', yfm.project.read('test-mod'), pools)\n"
             "end\n"
             "local function dump(t, seen) seen = seen or {} if seen[t] then return '{...}' end seen[t] = true "
             "if type(t) ~= 'table' then return tostring(t) end "
             "local keys = {} for k in pairs(t) do keys[#keys + 1] = k end "
             "table.sort(keys, function(a, b) return tostring(a) < tostring(b) end) "
             "local parts = {} for _, k in ipairs(keys) do parts[#parts + 1] = tostring(k) .. '=' .. dump(t[k], seen) end "
             "return '{' .. table.concat(parts, ', ') .. '}' end\n"
             "-- What a project shows: its rows with their mod marks, the file's entries at their places, the own\n"
             "-- entry of each equip, and the unsaved flag.\n"
             "local function state(p)\n"
             "    local out = {rows = {}, file = {}, own = {}, unsaved = p:unsaved()}\n"
             "    for _, row in ipairs(p:equip_rows()) do\n"
             "        out.rows[#out.rows + 1] = dump({equip = row.equip, monster = row.monster, mod = row.mod})\n"
             "    end\n"
             "    for _, read in ipairs(p.equip_file) do\n"
             "        out.file[#out.file + 1] = read.at .. ':' .. tostring(read.card) .. ':' .. tostring(read.replace) ..\n"
             "            ':' .. #(read.targets or {}) .. ':' .. tostring(read.setting)\n"
             "    end\n"
             "    for _, card in ipairs(p:equip_cards()) do out.own[#out.own + 1] = card .. ':' .. tostring(p:written_equip(card)) end\n"
             "    return dump(out)\n"
             "end\n"
             "-- The rows and their mod marks, as the Equips screen shows them.\n"
             "local function shown(p)\n"
             "    local out = {}\n"
             "    for _, row in ipairs(p:equip_rows()) do\n"
             "        out[#out + 1] = dump({equip = row.equip, monster = row.monster, mod = row.mod})\n"
             "    end\n"
             "    return table.concat(out, ' ')\n"
             "end\n"
             "local function check(p, what)\n"
             "    local fresh = open()\n"
             "    assert(state(p) == state(fresh), what .. ': Save leaves what opening gives -- saved: ' .. state(p) ..\n"
             "           ' -- opened: ' .. state(fresh))\n"
             "    assert(not p:unsaved(), what .. ': nothing is unsaved after it')\n"
             "end\n"
             "%s", argv[1], body);
    return run_script(what, script);
}

/* Runs `body` on a mod.json written from `manifest`, with `open`, `dump`, `rows` and `check` in scope: the
 * Duelists tab's own Lua (Project), through the real yfm.project.save. `open` reads the mod from the file;
 * `rows(p)` is what its rows say; `check(p, what)` compares the project after a Save with a freshly opened one
 * -- the rows and the unsaved flag -- so that a Save leaves what closing and reopening gives. */
static int duel_session(int argc, char **argv, const char *what, const char *path, const char *manifest,
                        const char *body)
{
    char script[16384];
    (void)argc;
    write_file(path, manifest);
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open()\n"
             "    return Project.new(yfm.cards, Names, 'test-mod', 'Test', yfm.project.read('test-mod'), pools)\n"
             "end\n"
             "-- A value as text: an object's members in the file's order (its metatable's __order), a table a\n"
             "-- script made sorted, so that an entry read back can be compared with the one written.\n"
             "local function dump(v, seen)\n"
             "    if type(v) ~= 'table' then return tostring(v) end\n"
             "    seen = seen or {}\n"
             "    if seen[v] then return '{...}' end\n"
             "    seen[v] = true\n"
             "    local names, meta = {}, getmetatable(v)\n"
             "    if type(meta) == 'table' and type(meta.__order) == 'table' then\n"
             "        local had = {}\n"
             "        for _, name in ipairs(meta.__order) do\n"
             "            if v[name] ~= nil and not had[name] then names[#names + 1] = name; had[name] = true end\n"
             "        end\n"
             "        for name in pairs(v) do if not had[name] then names[#names + 1] = name end end\n"
             "    else\n"
             "        for name in pairs(v) do names[#names + 1] = name end\n"
             "        table.sort(names, function(a, b) return tostring(a) < tostring(b) end)\n"
             "    end\n"
             "    local parts = {}\n"
             "    for _, name in ipairs(names) do parts[#parts + 1] = tostring(name) .. '=' .. dump(v[name], seen) end\n"
             "    return '{' .. table.concat(parts, ',') .. '}'\n"
             "end\n"
             "local function rows(p)\n"
             "    local out = {}\n"
             "    for _, row in ipairs(p:duelist_rows()) do\n"
             "        out[#out + 1] = tostring(row.identity) .. ':' .. tostring(row.name) .. ':' .. tostring(row.base) ..\n"
             "                        ':' .. tostring(row.kind) .. ':' .. tostring(row.added)\n"
             "    end\n"
             "    return table.concat(out, ' ')\n"
             "end\n"
             "local function check(p, what)\n"
             "    local fresh = open()\n"
             "    assert(rows(p) == rows(fresh), what .. ': Save leaves what opening gives -- saved: ' .. rows(p) ..\n"
             "           ' -- opened: ' .. rows(fresh))\n"
             "    assert(not p:unsaved(), what .. ': nothing is unsaved after it')\n"
             "end\n"
             "%s", argv[1], body);
    return run_script(what, script);
}

/* Runs `body` on a mod.json written from `manifest`, with `open`, `names_of`, `count_of` and `same` in scope:
 * the drops/decks writer through the editor's own Lua (Project), yfm.project.save and ModProject_Merge.
 * `open()` reads the mod `id` from the file; `names_of(t)` is an object's member names in the file's order, a
 * repeated name each time it is written; `count_of(t, name)` how many times; `same(a, b)` a deep compare. */
static int pool_session(int argc, char **argv, const char *what, const char *path, const char *manifest,
                        const char *id, const char *body)
{
    char script[16384];
    (void)argc;
    write_file(path, manifest);
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local id = '%s'\n"
             "local function open()\n"
             "    return Project.new(yfm.cards, Names, id, 'Test', yfm.project.read(id), pools)\n"
             "end\n"
             "-- An object's member names in the file's order (a repeated name each time it is written).\n"
             "local function names_of(t)\n"
             "    local out, meta = {}, getmetatable(t)\n"
             "    for _, name in ipairs(type(meta) == 'table' and meta.__order or {}) do out[#out + 1] = name end\n"
             "    return table.concat(out, ',')\n"
             "end\n"
             "-- How many members of an object have a name.\n"
             "local function count_of(t, name)\n"
             "    local n = 0\n"
             "    for _, each in ipairs(type(getmetatable(t)) == 'table' and getmetatable(t).__order or {}) do\n"
             "        if each == name then n = n + 1 end\n"
             "    end\n"
             "    return n\n"
             "end\n"
             "-- A value as text (an object's members sorted, as dump in the other scripts).\n"
             "local function dump(t)\n"
             "    if type(t) ~= 'table' then return tostring(t) end\n"
             "    local names = {}\n"
             "    for name in pairs(t) do names[#names + 1] = name end\n"
             "    table.sort(names, function(a, b) return tostring(a) < tostring(b) end)\n"
             "    local parts = {}\n"
             "    for _, name in ipairs(names) do parts[#parts + 1] = tostring(name) .. '=' .. dump(t[name]) end\n"
             "    return '{' .. table.concat(parts, ',') .. '}'\n"
             "end\n"
             "-- Two values the same: every member, by name, however deep.\n"
             "local function same(a, b)\n"
             "    if type(a) ~= type(b) then return false end\n"
             "    if type(a) ~= 'table' then return a == b end\n"
             "    for k, v in pairs(a) do if not same(v, b[k]) then return false end end\n"
             "    for k in pairs(b) do if a[k] == nil then return false end end\n"
             "    return true\n"
             "end\n"
             "%s", argv[1], id, body);
    return run_script(what, script);
}

/* The Duelists tab's mod.json: four entries -- one of them a replacement -- and members of other kinds,
 * which a Save must keep. */
#define DUEL_MANIFEST                                                                                  \
    "{\n"                                                                                              \
    "    \"id\": \"test-mod\",\n"                                                                       \
    "    \"name\": \"Test\",\n"                                                                         \
    "    \"version\": \"1.0\",\n"                                                                       \
    "    \"cards\": [],\n"                                                                              \
    "    \"extra\": {\"a\": 1},\n"                                                                      \
    "    \"duelists\": [\n"                                                                             \
    "        {\"id\": \"keep\", \"copy\": \"1\", \"unlock\": {\"wins\": 2}},\n"                          \
    "        {\"id\": \"mid\", \"copy\": \"2\", \"ai\": {\"search\": 10}},\n"                            \
    "        {\"id\": \"last\", \"copy\": \"1\"},\n"                                                     \
    "        {\"id\": \"tail\", \"replace\": \"2\"}\n"                                                   \
    "    ]\n"                                                                                          \
    "}\n"

/* The "rituals" list of the saved file, parsed (the caller frees it); NULL for none. */
static const JsonValue *rituals_in(const char *manifest, JsonDocument **keep)
{
    char error[256];
    *keep = Json_Parse(manifest, error, sizeof error);
    if (!*keep) { printf("the saved file does not parse: %s\n", error); return NULL; }
    return Json_Member(Json_Root(*keep), "rituals");
}

int main(int argc, char **argv)
{
    char path[4096], mods[4096], folder[4096], script[8192], fusion_script[8192], nulls_script[8192];
    char ritual_script[8192], own_script[8192], gate_script[8192], after_script[16384], strict_script[16384];
    char strict2_script[16384], duplicate_script[16384], password_script[24576];
    char gate_folder[4096], gate_path[4096];
    char password_folder[4096], password_path[4096];
    char fusion_folder[4096], fusion_path[4096];
    char null_folder[4096], null_path[4096];
    char deck_folder[4096], deck_path[4096], *deck_before;
    char *after, *before;
    char duplicate_folder[4096], duplicate_path[4096];
    char ritual_folder[4096], ritual_path[4096];
    char strict_folder[4096], strict_path[4096], one_folder[4096], one_path[4096];
    JsonDocument *keep;
    lua_State *L;
    const JsonValue *pool;

    if (argc < 2) {
        fprintf(stderr, "usage: %s <the editor's Lua folder>\n", argv[0]);
        return 2;
    }
    snprintf(mods, sizeof mods, "%.4000s/mods", getenv("MEMORIES_USER_DIR") ? getenv("MEMORIES_USER_DIR") : ".");
    snprintf(folder, sizeof folder, "%.4000s/test-mod", mods);
    snprintf(path, sizeof path, "%.4000s/mod.json", folder);
    snprintf(fusion_folder, sizeof fusion_folder, "%.4000s/fusion-mod", mods);
    snprintf(fusion_path, sizeof fusion_path, "%.4000s/mod.json", fusion_folder);
    snprintf(null_folder, sizeof null_folder, "%.4000s/null-mod", mods);
    snprintf(null_path, sizeof null_path, "%.4000s/mod.json", null_folder);
    snprintf(deck_folder, sizeof deck_folder, "%.4000s/deck-mod", mods);
    snprintf(deck_path, sizeof deck_path, "%.4000s/mod.json", deck_folder);
    snprintf(duplicate_folder, sizeof duplicate_folder, "%.4000s/duplicate-mod", mods);
    snprintf(duplicate_path, sizeof duplicate_path, "%.4000s/mod.json", duplicate_folder);
    snprintf(ritual_folder, sizeof ritual_folder, "%.4000s/ritual-mod", mods);
    snprintf(ritual_path, sizeof ritual_path, "%.4000s/mod.json", ritual_folder);
    snprintf(strict_folder, sizeof strict_folder, "%.4000s/strict-mod", mods);
    snprintf(strict_path, sizeof strict_path, "%.4000s/mod.json", strict_folder);
    snprintf(one_folder, sizeof one_folder, "%.4000s/one-mod", mods);
    snprintf(one_path, sizeof one_path, "%.4000s/mod.json", one_folder);
    snprintf(gate_folder, sizeof gate_folder, "%.4000s/gate-mod", mods);
    snprintf(gate_path, sizeof gate_path, "%.4000s/mod.json", gate_folder);
    snprintf(password_folder, sizeof password_folder, "%.4000s/password-mod", mods);
    snprintf(password_path, sizeof password_path, "%.4000s/mod.json", password_folder);
    remove(path); /* each run starts from the mod.json written below */
    remove(fusion_path);
    remove(null_path);
    remove(deck_path);
    remove(duplicate_path);
    remove(ritual_path);
    remove(strict_path);
    remove(one_path);
    remove(gate_path);
    remove(password_path);
    mkdir(getenv("MEMORIES_USER_DIR") ? getenv("MEMORIES_USER_DIR") : "", 0777);
    mkdir(mods, 0777);
    mkdir(folder, 0777);
    mkdir(fusion_folder, 0777);
    mkdir(null_folder, 0777);
    mkdir(deck_folder, 0777);
    mkdir(duplicate_folder, 0777);
    mkdir(ritual_folder, 0777);
    mkdir(strict_folder, 0777);
    mkdir(one_folder, 0777);
    mkdir(gate_folder, 0777);
    mkdir(password_folder, 0777);

    /* The disc's ritual table: card 10 takes 1, 2, 3 and makes 4; card 20 takes 1, 2, 3 and makes
     * 9. A record naming no tribute (0) is no rule: the reader drops it, as the game never
     * matches it. */
    ritual_record(0, 10, 1, 2, 3, 4);
    ritual_record(10, 20, 1, 2, 3, 9);
    ritual_record(20, 20, 1, 2, 0, 9);

    /* The Rituals tab's file: the disc's ritual 10 taken out as the game writes it (a null result), an
     * entry for 20 whose "result" is a JSON false, and one for 10 with tributes but no "result" at all --
     * one for 10 the editor cannot read (the game drops it: a tribute 0 is no card), which stays -- and
     * three for 11 under a mod setting ("setting"/"value"), hand-written rules: they stay too. The first
     * is a gate the game reads as one (the setting is declared here, its "value" a number), the second a
     * setting the mod does not declare, the third a "value" that is not a number: the game warns of the
     * last two and uses the entries. */
    write_file(ritual_path,
               "{\n"
               "    \"id\": \"ritual-mod\",\n"
               "    \"name\": \"Ritual\",\n"
               "    \"settings\": [{\"key\": \"hard_only\", \"type\": \"bool\"}],\n"
               "    \"rituals\": [\n"
               "        {\"card\": 10, \"result\": null},\n"
               "        {\"card\": 20, \"tributes\": [1, 2], \"result\": false},\n"
               "        {\"card\": 10, \"tributes\": [1, 2]},\n"
               "        {\"card\": 10, \"tributes\": [0], \"result\": 4},\n"
               "        {\"card\": 11, \"tributes\": [1], \"result\": 5, \"setting\": \"hard_only\", \"value\": 1},\n"
               "        {\"card\": 11, \"tributes\": [2], \"result\": 6, \"setting\": \"undeclared\", \"value\": 1},\n"
               "        {\"card\": 11, \"tributes\": [3], \"result\": 7, \"setting\": \"hard_only\", \"value\": true}\n"
               "    ]\n"
               "}\n");

    /* The Fusions tab's file: a forbidden pair, as it writes it (result: null), a pair the
     * file makes 5, which the disc makes 3 too, and one whose result is false, which the game
     * drops (tables.c read_fusion: card() fails on a boolean), so the disc's 5 stands. */
    write_file(fusion_path,
               "{\n"
               "    \"id\": \"fusion-mod\",\n"
               "    \"name\": \"Fusion\",\n"
               "    \"fusions\": [{\"with\": [1, 2], \"result\": null}, {\"with\": [2, 4], \"result\": 5},"
               " {\"with\": [2, 4], \"result\": false}]\n"
               "}\n");

    /* The strict own-entry rule's file: a hand-written entry of card 10 for each form that is
     * NOT the editor's own (a name, a string number, a mod's card, a false, a setting, duplicated
     * keys, an unreadable tribute, ...), then one the editor did write (card 10, [2, 3] -> 5). The
     * last entry of a card is the own one only if it is the editor's. */
    write_file(strict_path,
               "{\n"
               "    \"id\": \"strict-mod\",\n"
               "    \"name\": \"Strict\",\n"
               "    \"rituals\": [\n"
               "        {\"card\": 10, \"tributes\": [1, 2, 3], \"result\": 4, \"result\": 5},\n"
               "        {\"card\": 10, \"tributes\": [1, 2, 3], \"result\": null},\n"
               "        {\"card\": \"Card 10\", \"tributes\": [1], \"result\": 2},\n"
               "        {\"card\": \"10\", \"tributes\": [1], \"result\": 2},\n"
               "        {\"card\": 723, \"tributes\": [1], \"result\": 2},\n"
               "        {\"card\": 11, \"tributes\": [1], \"result\": 723},\n"
               "        {\"card\": 10, \"tributes\": [1], \"result\": false},\n"
               "        {\"card\": 10, \"tributes\": [1], \"result\": 2, \"setting\": \"hard_only\"},\n"
               "        {\"card\": 10, \"tributes\": [{\"card\": 1, \"bogus\": 512}], \"result\": 4},\n"
               "        {\"card\": 10, \"tributes\": [1], \"result\": 2, \"type\": \"Ritual\"},\n"
               "        {\"card\": 10, \"tributes\": [1, 2, 3, 4, 5, 6], \"result\": 2},\n"
               "        {\"card\": 10, \"tributes\": [1], \"result\": 2, \"tributes_from\": \"deck\"},\n"
               "        {\"card\": 10, \"tributes\": [2, 3], \"result\": 5},\n"
               "        {\"card\": 12, \"tributes\": [1], \"result\": 2}\n"
               "    ]\n"
               "}\n");
    write_file(one_path,
               "{\n"
               "    \"id\": \"one-mod\",\n"
               "    \"name\": \"One\",\n"
               "    \"rituals\": [{\"card\": 10, \"tributes\": [2, 3], \"result\": 5}]\n"
               "}\n");
    /* A card's password and price, as yfm.cards.disc gives them: the disc's table, card N's password
     * the eight digits of 10000000 + N (none every tenth), its price N * 3. */
    {
        lua_State *L = luaL_newstate();
        luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
        lua_pop(L, 1);
        lua_newtable(L);
        lua_setglobal(L, "yfm");
        EditorData_Install(L);
        if (luaL_dostring(L, "local card = yfm.cards.disc(1)\n"
                             "assert(card.password == '10000001' and card.price == 3, 'card 1: ' .. tostring(card.password))\n"
                             "local none = yfm.cards.disc(10)\n"
                             "assert(none.password == '' and none.price == 30, 'card 10 has none: ' .. tostring(none.password))\n"
                             "assert(yfm.cards.disc(1000) == nil, 'past the disc there is nothing')\n") != LUA_OK)
            fail("a card's password and price", lua_tostring(L, -1));
        lua_close(L);
    }

    /* The gate script's file, in a folder of its own (it saves into it): a declared setting, and
     * three hand-written entries of 11 under a "setting"/"value" -- a gate the game reads as one
     * (declared, a number), one under a setting the mod does not declare, and one whose "value" is
     * not a number (mods.c entry_used: the game warns of the last two and uses them). */
    write_file(gate_path,
               "{\n"
               "    \"id\": \"gate-mod\",\n"
               "    \"name\": \"Gate\",\n"
               "    \"settings\": [{\"key\": \"hard_only\", \"type\": \"bool\"}],\n"
               "    \"rituals\": [\n"
               "        {\"card\": 11, \"tributes\": [1], \"result\": 5, \"setting\": \"hard_only\", \"value\": 1},\n"
               "        {\"card\": 11, \"tributes\": [2], \"result\": 6, \"setting\": \"undeclared\", \"value\": 1},\n"
               "        {\"card\": 11, \"tributes\": [3], \"result\": 7, \"setting\": \"hard_only\", \"value\": true}\n"
               "    ]\n"
               "}\n");

    /* Decks entries the game leaves out whole: a "fixed" that is null, and one in quotes
     * (tables.c read_deck_entry: neither a bool nor a number, so its cards go too). */
    write_file(deck_path,
               "{\n"
               "    \"id\": \"deck-mod\",\n"
               "    \"name\": \"Deck\",\n"
               "    \"decks\": {\"Teana\": {\"fixed\": null, \"4\": 512}, \"Simon Muran\": {\"fixed\": \"true\", \"4\": 512}}\n"
               "}\n");
    deck_before = whole(deck_path);

    /* Members written twice, as a hand-edited file may have them: the game reads the first of a
     * name (Json_Member), so the editor must too. */
    write_file(duplicate_path,
               "{\n"
               "    \"id\": \"duplicate-mod\",\n"
               "    \"name\": \"Duplicate\",\n"
               "    \"decks\": {\"Teana\": {\"fixed\": false, \"fixed\": null, \"4\": 512}},\n"
               "    \"fusions\": [{\"with\": [1, 2], \"result\": 5, \"result\": 9},\n"
               "                 {\"with\": [1, 2], \"result\": null, \"result\": 5}]\n"
               "}\n");

    /* Nulls in an object, as a modder may write them: a pool with a null weight, a deck whose
     * "fixed" is null, a card entry with null fields, an opponent with a null pools object. */
    write_file(null_path,
               "{\n"
               "    \"id\": \"null-mod\",\n"
               "    \"name\": \"Nulls\",\n"
               "    \"cards\": [{\"replace\": 1, \"attack\": null, \"name\": null}],\n"
               "    \"drops\": {\n"
               "        \"Simon Muran\": {\"pow\": {\"3\": 512, \"4\": null}, \"bcd\": null},\n"
               "        \"Teana\": null\n"
               "    },\n"
               "    \"decks\": {\"Teana\": {\"fixed\": null, \"4\": 512}}\n"
               "}\n");

    /* A mod whose S/A-POW pool has a card the disc lacks, by name, and a disc card; and a
     * "rituals" entry for card 10 with a "setting" (a rule under a mod setting: never the editor's
     * own, so it is kept and an own entry with no gate follows it) and one for card 5 (kept as
     * written). */
    write_file(path,
               "{\n"
               "    \"id\": \"test-mod\",\n"
               "    \"name\": \"Test\",\n"
               "    \"drops\": {\n"
               "        \"Simon Muran\": {\"pow\": {\"New Card\": 100, \"3\": 512}}\n"
               "    },\n"
               "    \"rituals\": [\n"
               "        {\"card\": 10, \"tributes\": [1, 2, 3], \"result\": 4, \"setting\": \"hard_only\"},\n"
               "        {\"card\": 5, \"tributes\": [1], \"result\": 9}\n"
               "    ]\n"
               "}\n");

    /* The editor's own Lua: open the mod, change card 3's weight and ritual 5's recipe, save
     * through yfm.project.save (the real C writer). */
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local function dump(t, seen) seen = seen or {} if seen[t] then return '{...}' end seen[t] = true "
             "if type(t) ~= 'table' then return tostring(t) end "
             "local keys = {} for k in pairs(t) do keys[#keys + 1] = k end "
             "table.sort(keys, function(a, b) return tostring(a) < tostring(b) end) "
             "local parts = {} for _, k in ipairs(keys) do parts[#parts + 1] = tostring(k) .. '=' .. dump(t[k], seen) end "
             "return '{' .. table.concat(parts, ', ') .. '}' end "
             "local manifest = yfm.project.read('test-mod')\n"
             "assert(manifest, 'the mod.json is read')\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local p = Project.new(yfm.cards, Names, \"test-mod\", \"Test\", manifest, pools)\n"
             "p:set_weight(1, \"pow\", 3, 700)\n"
             "p:set_ritual(5, {2, {type = \"Dragon\"}}, \"hand\", 7)\n"
             "p:set_ritual(10, {5, 2, 3}, nil, 4)\n"
             "p:set_art(1, \"art\", \"a.png\")\n"
             "p:set(1, \"attack\", 1234)\n"
             "assert(p:unsaved(), \"the change is unsaved\")\n"
             "local ok, why = p:save(yfm.project.save)\n"
             "if not ok then error('SAVE ' .. tostring(why) .. ' POOLS ' .. dump(p.drop_pools), 0) end\n"
             "assert(ok, \"the save writes: \" .. tostring(why))\n"
             "local saved\n"
             "for _, entry in ipairs(yfm.project.read('test-mod').cards or {}) do\n"
             "    if entry.replace == 1 then saved = entry end\n"
             "end\n"
             "assert(saved and saved.art == 'a.png' and saved.attack == 1234,\n"
             "       'the saved card has its picture and its edited ATK: ' .. dump(saved))\n"
             "assert(not p:unsaved(), \"nothing is unsaved after it\")\n",
             argv[1]);

    /* The fusions: a mod.json's {"with": [A, B], "result": null} is a forbidden pair, as the game
     * reads it (tables.c read_fusion: a null result forbids), and a rule is written only when the
     * file does not already say what the screen makes. */
    snprintf(fusion_script, sizeof fusion_script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local function dump(t, seen) seen = seen or {} if seen[t] then return '{...}' end seen[t] = true "
             "if type(t) ~= 'table' then return tostring(t) end "
             "local keys = {} for k in pairs(t) do keys[#keys + 1] = k end "
             "table.sort(keys, function(a, b) return tostring(a) < tostring(b) end) "
             "local parts = {} for _, k in ipairs(keys) do parts[#parts + 1] = tostring(k) .. '=' .. dump(t[k], seen) end "
             "return '{' .. table.concat(parts, ', ') .. '}' end "
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local fusion = yfm.project.read('fusion-mod')\n"
             "assert(fusion, 'the fusion mod.json is read')\n"
             "local game = {count = yfm.cards.count, disc = yfm.cards.disc,\n"
             "              fusions = function() return {{1, 2, 3}, {2, 4, 5}} end}\n"
             "local function pair_of(project, a, b)\n"
             "    for _, row in ipairs(project:fusion_rows()) do\n"
             "        if row.a == a and row.b == b then return row end\n"
             "    end\n"
             "end\n"
             "local f = Project.new(game, Names, 'fusion-mod', 'Fusion', fusion)\n"
             "local row = pair_of(f, 1, 2)\n"
             "assert(row and row.result == nil and row.mod, 'a null result is the forbidden pair, not the disc s')\n"
             "f:set_fusion(2, 4, nil)\n"
             "assert(f:unsaved(), 'taking a pair out is unsaved')\n"
             "local ok2, why2 = f:save(yfm.project.save)\n"
             "if not ok2 then error('SAVE FUSIONS ' .. tostring(why2) .. ' ' .. dump(f:fusion_edits()), 0) end\n"
             "local again = yfm.project.read('fusion-mod')\n"
             "assert(again, 'the saved mod.json is read')\n"
             "local g = Project.new(game, Names, 'fusion-mod', 'Fusion', again)\n"
             "assert(pair_of(g, 1, 2) and pair_of(g, 1, 2).result == nil, 're-opened: the pair is still forbidden')\n"
             "assert(pair_of(g, 2, 4) and pair_of(g, 2, 4).result == nil, 're-opened: the taken out pair is forbidden')\n"
             "assert(not g:unsaved(), 're-opened: nothing is unsaved ' .. dump(g:fusion_edits()))\n"
             "assert(#g:fusion_edits() == 0, 're-opened: nothing to write')\n"
             /* A: a rule is skipped only when the file already says what the screen makes. The
              * file forbids 1+2; the screen makes it 5: 5 must be written. */
             "local h = Project.new(game, Names, 'fusion-mod', 'Fusion', fusion)\n"
             "h:set_fusion(1, 2, 5)\n"
             "local he = h:fusion_edits()\n"
             "assert(#he == 1 and he[1].with[1] == 1 and he[1].result == 5, 'forbid -> 5 is written: ' .. dump(he))\n"
             /* The file makes 2+4 = 5; the screen forbids it: the forbid must be written. */
             "local i = Project.new(game, Names, 'fusion-mod', 'Fusion', fusion)\n"
             "i:set_fusion(2, 4, nil)\n"
             "local ie = i:fusion_edits()\n"
             "assert(#ie == 1 and ie[1].with[1] == 2 and ie[1].result == nil, '5 -> forbid is written: ' .. dump(ie))\n"
             /* The file makes 2+4 = 5; the screen makes it 7: 7 must be written. */
             "local j = Project.new(game, Names, 'fusion-mod', 'Fusion', fusion)\n"
             "j:set_fusion(2, 4, 7)\n"
             "local je = j:fusion_edits()\n"
             "assert(#je == 1 and je[1].with[1] == 2 and je[1].result == 7, '5 -> 7 is written: ' .. dump(je))\n"
             /* The same rule twice in the file: the last one is what the game reads for the pair. */
             "local twice = {fusions = {{with = {1, 2}, result = null}, {with = {1, 2}, result = 5}}}\n"
             "local k = Project.new(game, Names, 'twice-mod', 'Twice', twice)\n"
             "assert(pair_of(k, 1, 2) and pair_of(k, 1, 2).result == 5, 'the last rule of a pair wins')\n"
             "assert(#k:fusion_edits() == 0, 'so the file s last rule for it is not written again: ' .. dump(k:fusion_edits()))\n"
             /* The pair's answer is its last rule in the file's order: an unreadable one is not sticky.
              * "Other Mod Card" is no card the disc has: the rule is not shown, but the 5 after it is. */
             "local back = Project.new(game, Names, 'twice-mod', 'Twice',\n"
             "    {fusions = {{with = {1, 2}, result = 'Other Mod Card'}, {with = {1, 2}, result = 5}}})\n"
             "back:set_fusion(1, 2, 5)\n"
             "assert(#back:fusion_edits() == 0, 'unreadable then 5: nothing to write: ' .. dump(back:fusion_edits()))\n"
             "assert(back:save(yfm.project.save) == true, 'the save writes')\n"
             "assert(not back:unsaved(), 'and nothing is left unsaved')\n"
             "assert(#back:fusion_edits() == 0, 'nor written again')\n",
             argv[1]);

    /* Nulls in the file, and the decks entries the game leaves out whole. */
    snprintf(nulls_script, sizeof nulls_script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function dump(t, seen) seen = seen or {} if seen[t] then return '{...}' end seen[t] = true "
             "if type(t) ~= 'table' then return tostring(t) end "
             "local keys = {} for k in pairs(t) do keys[#keys + 1] = k end "
             "table.sort(keys, function(a, b) return tostring(a) < tostring(b) end) "
             "local parts = {} for _, k in ipairs(keys) do parts[#parts + 1] = tostring(k) .. '=' .. dump(t[k], seen) end "
             "return '{' .. table.concat(parts, ', ') .. '}' end "
             /* A mod.json with null members, as a modder may write them: each is read as the game
              * reads it (the json.h header: a null member is a member with no value). */
             "local nulls = yfm.project.read('null-mod')\n"
             "assert(nulls and nulls.drops ~= nil and nulls.decks ~= nil and nulls.cards ~= nil, 'null-mod is read')\n"
             "assert(nulls.drops.Teana == false, 'a null member is there, as false')\n"
             "assert(nulls.drops['Simon Muran'].bcd == false, 'a null pool is there, as false')\n"
             "local np = Project.new(yfm.cards, Names, 'null-mod', 'Nulls', nulls, pools)\n"
             "assert(np:opponents() == 2, 'the nulls project has the pools')\n"
             "assert(not np:unsaved(), 'nothing of it is unsaved')\n"
             "assert(np:pool(1, 'pow')[3] and np:pool(1, 'pow')[3] > 0, 'a pool with a card and a null weight: the card')\n"
             "assert(np:fixed_why(2) == '\\\"fixed\\\" is not true', 'a null \"fixed\" is not a fixed deck: ' .. tostring(np:fixed_why(2)))\n"
             "local deck = np:pool(2, 'deck')\n"
             "assert(type(deck) == 'table', 'the deck of a \"fixed\": null entry is a table')\n"
             "assert(Pools.same(deck, np:disc_pool(2, 'deck')), 'a null \"fixed\" is no weighted pool either: the disc s deck')\n"
             /* B: a "fixed" that is neither true nor false nor a number drops the whole entry in
              * the game (tables.c read_deck_entry): the editor shows the disc's deck, not its cards. */
             "local decks = yfm.project.read('deck-mod')\n"
             "assert(decks, 'the deck mod.json is read')\n"
             "local dp = Project.new(yfm.cards, Names, 'deck-mod', 'Deck', decks, pools)\n"
             "assert(dp:fixed_why(2) == '\\\"fixed\\\" is not true', 'a null \"fixed\": ' .. tostring(dp:fixed_why(2)))\n"
             /* A null reaches Lua as false, as JSON false does (editor_data.c push_json): the entry's
              * metatable keeps the null's name, and fixed_read tells it from a false. A false is read. */
             "local read = yfm.project.read('null-mod')\n"
             "assert(read.decks.Teana.fixed == false, 'the null is false to Lua')\n"
             "assert(getmetatable(read.decks.Teana).__null.fixed == true, 'and its name is kept as a null')\n"
             "assert(dp:fixed_read(read.decks.Teana) == false, 'so it is not read')\n"
             "assert(dp:fixed_read({fixed = false}) == true, 'a false is read, as a weighted pool')\n"
             "assert(dp:fixed_why(1) == '\\\"fixed\\\" is not true', 'a quoted \"fixed\": ' .. tostring(dp:fixed_why(1)))\n"
             "assert(Pools.same(dp:pool(2, 'deck'), dp:disc_pool(2, 'deck')), 'the game leaves the entry out: the disc s deck')\n"
             "assert(Pools.same(dp:pool(1, 'deck'), dp:disc_pool(1, 'deck')), 'for the quoted one too')\n"
             "assert(not dp:pool_changed(2, 'deck') and not dp:pool_changed(1, 'deck'), 'so nothing of them is changed')\n"
             "assert(not dp:unsaved(), 'and nothing is unsaved')\n"
             "assert(dp:save(yfm.project.save) == true, 'the save writes nothing of them')\n",
             argv[1]);

    /* The Rituals tab on a real file: a ritual taken out (a null result, as the game writes it) is
     * read back as removed after Save and re-open -- nothing unsaved, nothing to write, and a
     * second Take out writes nothing new; and an entry the game drops (a false result, or no
     * "result" at all) is not used, shows the disc's recipe with why, and Save keeps it. */
    snprintf(ritual_script, sizeof ritual_script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local function dump(t, seen) seen = seen or {} if seen[t] then return '{...}' end seen[t] = true "
             "if type(t) ~= 'table' then return tostring(t) end "
             "local keys = {} for k in pairs(t) do keys[#keys + 1] = k end "
             "table.sort(keys, function(a, b) return tostring(a) < tostring(b) end) "
             "local parts = {} for _, k in ipairs(keys) do parts[#parts + 1] = tostring(k) .. '=' .. dump(t[k], seen) end "
             "return '{' .. table.concat(parts, ', ') .. '}' end "
             "local function open()\n"
             "    local manifest = yfm.project.read('ritual-mod')\n"
             "    assert(manifest, 'the ritual mod.json is read')\n"
             "    return Project.new(yfm.cards, Names, 'ritual-mod', 'Ritual', manifest)\n"
             "end\n"
             "-- The disc s table reaches the editor: 10 and 20, with their recipes. \n"
             "assert(#yfm.cards.rituals() >= 2, 'the disc ritual table is read')\n"
             "local p = open()\n"
             "-- A null result is a take-out, not a false: 10 is removed, and the disc recipe is under it. \n"
             "local row = p:ritual_of(10)\n"
             "assert(row and row.removed and row.mod, 'a null result is the ritual taken out: ' .. dump(row))\n"
             "assert(#p:ritual_notes(10) == 1, 'and the entry with no result is noted: ' .. dump(p:ritual_notes(10)))\n"
             "assert(not p:ritual_of(20).removed and p:ritual_of(20).result == 9, 'a false result is not a take-out')\n"
             "assert(#p:ritual_notes(20) == 1 and p:ritual_notes(20)[1]:find('false'), 'it is noted: ' .. dump(p:ritual_notes(20)))\n"
             "assert(not p:unsaved(), 'opening it is no change')\n"
             "assert(#p:ritual_edits() == 0, 'nor anything to write')\n"
             "-- Save as it is: the entries the game drops are kept as the file has them. \n"
             "local ok, why = p:save(yfm.project.save)\n"
             "if not ok then error('SAVE ' .. tostring(why) .. ' ' .. dump(p:ritual_edits()), 0) end\n"
             "local kept = yfm.project.read('ritual-mod')\n"
             "assert(kept and #kept.rituals == 7, 'the seven entries are kept, the dropped, the unreadable and the gated ones too: ' .. (kept and #kept.rituals or -1))\n"
             "-- The kept entries are the file s, in its order: 10 s null result (a null: its metatable says so), 20 s\n"
             "-- false, and 10 s entry with tributes and no result member at all.\n"
             "local function kept_at(card, has_tributes)\n"
             "    for _, entry in ipairs(kept.rituals) do\n"
             "        if entry.card == card and (entry.tributes ~= nil) == has_tributes then return entry end\n"
             "    end\n"
             "end\n"
             "local null_entry = kept_at(10, false)\n"
             "assert(null_entry and null_entry.result == false and getmetatable(null_entry).__null.result == true, '10 s result is kept as a null')\n"
             "local no_result = kept_at(10, true)\n"
             "assert(no_result and no_result.result == nil, '10 s entry without a result is kept')\n"
             "local false_entry = kept_at(20, true)\n"
             "assert(false_entry and false_entry.result == false and getmetatable(false_entry).__null.result == nil, '20 s false result is kept as a false')\n"
             "assert(kept.rituals[1].card == 10 and kept.rituals[2].card == 20 and kept.rituals[3].card == 10 and\n"
             "       kept.rituals[4].card == 10, 'in the file s order')\n"
             "-- Take out 20 through the screen, save, and open again: removed, nothing unsaved, nothing to write. \n"
             "p:set_ritual(20, nil, nil, nil)\n"
             "assert(p:unsaved(), 'taking out is unsaved')\n"
             "assert(p:save(yfm.project.save) == true, 'the save writes')\n"
             "local q = open()\n"
             "assert(q:ritual_of(20).removed, 're-opened: 20 is removed')\n"
             "assert(not q:unsaved(), 're-opened: nothing is unsaved')\n"
             "assert(#q:ritual_edits() == 0, 're-opened: nothing to write')\n"
             "-- The false-result entry of 20 is still in the file after the take-out: kept, not replaced.\n"
             "local still = 0\n"
             "for _, entry in ipairs(yfm.project.read('ritual-mod').rituals) do\n"
             "    if entry.card == 20 and entry.result == false and getmetatable(entry).__null.result == nil then still = still + 1 end\n"
             "end\n"
             "assert(still == 1, 'the false result entry is still there after the take-out: ' .. still)\n"
             "-- A second Take out writes nothing new. \n"
             "q:set_ritual(20, nil, nil, nil)\n"
             "assert(#q:ritual_edits() == 0, 'a second Take out writes nothing new: ' .. dump(q:ritual_edits()))\n"
             "assert(not q:unsaved(), 'and it is still nothing unsaved')\n",
             argv[1]);

    /* The own entry (item 1): a ritual entry the editor cannot read (an unknown tribute key) is kept as it
     * is, and the screen's change goes into one own entry after it; a second Save merges into that one. */
    snprintf(own_script, sizeof own_script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local function dump(t, seen) seen = seen or {} if seen[t] then return '{...}' end seen[t] = true "
             "if type(t) ~= 'table' then return tostring(t) end "
             "local keys = {} for k in pairs(t) do keys[#keys + 1] = k end "
             "table.sort(keys, function(a, b) return tostring(a) < tostring(b) end) "
             "local parts = {} for _, k in ipairs(keys) do parts[#parts + 1] = tostring(k) .. '=' .. dump(t[k], seen) end "
             "return '{' .. table.concat(parts, ', ') .. '}' end "
             "local function open()\n"
             "    local manifest = yfm.project.read('ritual-mod')\n"
             "    assert(manifest, 'the ritual mod.json is read')\n"
             "    return Project.new(yfm.cards, Names, 'ritual-mod', 'Ritual', manifest)\n"
             "end\n"
             "-- The entries of the saved file: how many, the place of the unreadable one, and the own ones of 10.\n"
             "local function look()\n"
             "    local manifest = yfm.project.read('ritual-mod')\n"
             "    local out = {count = #manifest.rituals, unreadable_at = nil, own = {}}\n"
             "    for i, entry in ipairs(manifest.rituals) do\n"
             "        if entry.card == 10 and type(entry.tributes) == 'table' and entry.tributes[1] == 0 then out.unreadable_at = i end\n"
             "        if entry.card == 10 and entry.result == 4 and entry.setting == nil and entry.type == nil and\n"
             "           type(entry.tributes) == 'table' and type(entry.tributes[1]) == 'number' and entry.tributes[1] ~= 0 then\n"
             "            out.own[#out.own + 1] = {at = i, entry = entry}\n"
             "        end\n"
             "    end\n"
             "    return out\n"
             "end\n"
             "local before = look()\n"
             "assert(before.unreadable_at, 'the unreadable entry is in the file')\n"
             "local p = open()\n"
             "local read_10 = 0\n"
             "for _, read in ipairs(p.ritual_file) do if read.card == 10 then read_10 = read_10 + 1 end end\n"
             "assert(read_10 == 1, 'one entry of 10 the editor reads (the unreadable ones are not): ' .. read_10)\n"
             "p:set_ritual(10, {5, 2, 3}, nil, 4)\n"
             "-- The entry names a card the editor cannot resolve (a tribute 0: tables.c read_rituals' card()\n"
             "-- fails and it continues; the game may know it when that mod is on), so the card is LOCKED:\n"
             "-- the note says why, and Save writes and removes nothing of it (ritual_lock, ritual_edits).\n"
             "assert(p:ritual_of(10) and p:ritual_of(10).locked == 'entry', 'the card is locked: ' .. dump(p:ritual_of(10)))\n"
             "assert(p:ritual_note(10) == 'An entry names a card this editor does not know: edit it in mod.json',\n"
             "       'the note says why: ' .. tostring(p:ritual_note(10)))\n"
             "local edits = p:ritual_edits()\n"
             "assert(#edits == 0, 'Save writes nothing for a locked card: ' .. dump(edits))\n"
             "assert(p:save(yfm.project.save) == true, 'the save writes')\n"
             "local first = look()\n"
             "assert(first.count == before.count, 'nothing is added, nothing dropped: ' .. before.count .. ' -> ' .. first.count)\n"
             "assert(first.unreadable_at == before.unreadable_at, 'the unreadable entry keeps its place')\n"
             "local manifest = yfm.project.read('ritual-mod')\n"
             "local unreadable = manifest.rituals[first.unreadable_at]\n"
             "assert(unreadable.card == 10 and unreadable.tributes[1] == 0 and unreadable.result == 4,\n"
             "       'the unreadable entry is kept, with its keys and values: ' .. dump(unreadable))\n"
             "assert(#first.own == 0, 'no own entry is written: ' .. dump(first.own))\n"
             "-- Saving again writes nothing either.\n"
             "local reopened = open()\n"
             "reopened:set_ritual(10, {7}, nil, 4)\n"
             "assert(reopened:save(yfm.project.save) == true, 'the second save writes')\n"
             "local second = look()\n"
             "assert(second.count == first.count, 'no own entry: ' .. first.count .. ' -> ' .. second.count)\n"
             "assert(second.unreadable_at == first.unreadable_at, 'the unreadable entry is still there')\n"
             "assert(#second.own == 0, 'and no own entry after it: ' .. dump(second.own))\n",
             argv[1]);
    L = luaL_newstate();
    {
        /* The libraries the port ships (it leaves out linit.c), as the editor's own state has them. */
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("the editor's Save", lua_tostring(L, -1));
    if (luaL_dostring(L, fusion_script) != LUA_OK) fail("the editor's fusions", lua_tostring(L, -1));
    if (luaL_dostring(L, nulls_script) != LUA_OK) fail("the editor's nulls and decks", lua_tostring(L, -1));
    if (luaL_dostring(L, ritual_script) != LUA_OK) fail("the editor's rituals", lua_tostring(L, -1));
    if (luaL_dostring(L, own_script) != LUA_OK) fail("the editor's own ritual entry", lua_tostring(L, -1));
    /* A gated entry (a rule under a mod setting, "setting"/"value") is never the editor's own: it stays
     * verbatim, and the screen's change goes into an own entry after it, with no setting or value. */
    snprintf(gate_script, sizeof gate_script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local function dump(t, seen) seen = seen or {} if seen[t] then return '{...}' end seen[t] = true "
             "if type(t) ~= 'table' then return tostring(t) end "
             "local keys = {} for k in pairs(t) do keys[#keys + 1] = k end "
             "table.sort(keys, function(a, b) return tostring(a) < tostring(b) end) "
             "local parts = {} for _, k in ipairs(keys) do parts[#parts + 1] = tostring(k) .. '=' .. dump(t[k], seen) end "
             "return '{' .. table.concat(parts, ', ') .. '}' end "
             "local function open()\n"
             "    local manifest = yfm.project.read('gate-mod')\n"
             "    assert(manifest, 'the ritual mod.json is read')\n"
             "    return Project.new(yfm.cards, Names, 'gate-mod', 'Gate', manifest)\n"
             "end\n"
             "local gated_at, undeclared_at, true_at\n"
             "for i, entry in ipairs(yfm.project.read('gate-mod').rituals) do\n"
             "    if entry.card == 11 and entry.result == 5 then gated_at = i end\n"
             "    if entry.card == 11 and entry.result == 6 then undeclared_at = i end\n"
             "    if entry.card == 11 and entry.result == 7 then true_at = i end\n"
             "end\n"
             "assert(gated_at and undeclared_at and true_at, 'the three entries of 11 are in the file')\n"
             "-- The entries are read in file order and the LAST read one is the answer: the two after the gate are no gate,\n"
             "-- so 7 is shown whether the setting is on or off, and no note says another rule may take over.\n"
             "-- (tables.c read_rituals: an entry whose setting is not active is skipped; the last one read wins.)\n"
             "local g = open()\n"
             "assert(g:ritual_of(11) and g:ritual_of(11).result == 7, 'the last read entry of 11 is the answer: ' .. dump(g:ritual_of(11)))\n"
             "assert(g:ritual_note(11) == nil, 'and no gated note: the later no-gate entries win: ' .. tostring(g:ritual_note(11)))\n"
             "-- The other two are no gate: the game warns and uses them, the last one being the answer.\n"
             "assert(g:ritual_of(11) ~= nil and g:entry_gated({setting = 'hard_only', value = 1}) and\n"
             "       not g:entry_gated({setting = 'undeclared', value = 1}) and not g:entry_gated({setting = 'hard_only', value = true}),\n"
             "       'a gate is a declared setting with no value or a number')\n"
             "g:set_ritual(11, {2, 3}, 'hand', 8)\n"
             "assert(g:save(yfm.project.save) == true, 'the save of 11 writes')\n"
             "local after_11 = yfm.project.read('gate-mod').rituals\n"
             "local gate, undeclared, not_a_value = after_11[gated_at], after_11[undeclared_at], after_11[true_at]\n"
             "local own_11, own_entries = nil, 0\n"
             "for i = true_at + 1, #after_11 do\n"
             "    if after_11[i].card == 11 then own_11, own_entries = after_11[i], own_entries + 1 end\n"
             "end\n"
             "assert(own_entries == 1, 'one own entry after the file s: ' .. own_entries)\n"
             "assert(gate and gate.card == 11 and gate.setting == 'hard_only' and gate.value == 1 and gate.result == 5,\n"
             "       'the gated entry is kept, with its keys and values: ' .. dump(gate))\n"
             "assert(undeclared and undeclared.setting == 'undeclared' and undeclared.result == 6,\n"
             "       'the one under a setting the mod does not declare too: ' .. dump(undeclared))\n"
             "assert(not_a_value and not_a_value.setting == 'hard_only' and not_a_value.value == true and not_a_value.result == 7,\n"
             "       'and the one whose value is not a number: ' .. dump(not_a_value))\n"
             /* The screen's rule is what the editor's own entry says: 8, the last read entry of 11 being the answer. */
             "assert(own_11 and own_11.result == 8 and own_11.tributes_from == 'hand' and own_11.tributes[1] == 2,\n"
             "       'one own entry after it has the screen s rule: ' .. dump(own_11))\n"
             "assert(own_11.setting == nil and own_11.value == nil, 'and no setting or value: ' .. dump(own_11))\n"
             "local own_count = 0\n"
             /* One own entry of 11: the file's entries stay, and the screen's change is written once. */
             "for _, entry in ipairs(after_11) do if entry.card == 11 and entry.result == 8 then own_count = own_count + 1 end end\n"
             "assert(own_count == 1, 'one own entry of 11: ' .. own_count)\n",
             argv[1]);
    if (luaL_dostring(L, gate_script) != LUA_OK) fail("a gated ritual entry", lua_tostring(L, -1));

    /* Every Save in the rituals cases: after it the project equals one freshly opened on the saved
     * mod.json -- the same rows, notes and warnings -- and nothing is unsaved; and three Saves in a
     * row in one session do the same, each writing only what the last left. */
    snprintf(after_script, sizeof after_script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local function dump(t, seen) seen = seen or {} if seen[t] then return '{...}' end seen[t] = true "
             "if type(t) ~= 'table' then return tostring(t) end "
             "local keys = {} for k in pairs(t) do keys[#keys + 1] = k end "
             "table.sort(keys, function(a, b) return tostring(a) < tostring(b) end) "
             "local parts = {} for _, k in ipairs(keys) do parts[#parts + 1] = tostring(k) .. '=' .. dump(t[k], seen) end "
             "return '{' .. table.concat(parts, ', ') .. '}' end "
             "local function open(where)\n"
             "    local manifest = yfm.project.read(where)\n"
             "    assert(manifest, where .. ' is read')\n"
             "    return Project.new(yfm.cards, Names, where, 'Ritual', manifest)\n"
             "end\n"
             "-- What a project shows: its rows, the notes and warnings of each, and the own marks.\n"
             "local function state(p)\n"
             "    local out = {rows = {}, notes = {}, warnings = {}, own = {}, unsaved = p:unsaved()}\n"
             "    for _, row in ipairs(p:ritual_rows()) do\n"
             "        local at = #out.rows + 1\n"
             "        out.rows[at] = dump({ritual = row.ritual, tributes = row.tributes, from = row.from, result = row.result,\n"
             "                             removed = row.removed, mod = row.mod, gated = row.gated})\n"
             "        out.notes[at] = tostring(p:ritual_note(row.ritual))\n"
             "        out.warnings[at] = table.concat(p:ritual_notes(row.ritual), '; ')\n"
             "    end\n"
             "    for _, read in ipairs(p.ritual_file) do\n"
             "        if read.own then out.own[#out.own + 1] = read.at .. ':' .. read.card end\n"
             "    end\n"
             "    return dump(out)\n"
             "end\n"
             "local function check(p, what)\n"
             "    local fresh = open('ritual-mod')\n"
             "    assert(state(p) == state(fresh), what .. ': Save leaves what opening gives\\n  saved: ' .. state(p) ..\n"
             "           '\\n  opened: ' .. state(fresh))\n"
             "    assert(not p:unsaved(), what .. ': nothing is unsaved after it')\n"
             "end\n"
             "local p = open('ritual-mod')\n"
             "p:set_ritual(10, {5, 2, 3}, nil, 6)\n"
             "assert(p:save(yfm.project.save), 'save 1')\n"
             "check(p, 'save 1')\n"
             "p:set_ritual(20, {4, 4}, 'hand', 8)\n"
             "assert(p:save(yfm.project.save), 'save 2')\n"
             "check(p, 'save 2')\n"
             "p:set_ritual(11, {2, 4}, nil, 6)\n"
             "assert(p:save(yfm.project.save), 'save 3')\n"
             "check(p, 'save 3')\n"
             "assert(#p:ritual_edits() == 0, 'and nothing more to write: ' .. dump(p:ritual_edits()))\n",
             argv[1]);
    if (luaL_dostring(L, after_script) != LUA_OK) fail("the rituals after Save", lua_tostring(L, -1));

    /* The strict own-entry rule: an entry is the editor's own only if its keys (duplicates
     * included) are exactly card+result (a null) or card+tributes+result with an optional
     * tributes_from, its values are the game's, and it is the LAST entry of its card. Every other
     * entry of the file stays byte for byte, and the screen's change goes into a NEW own entry at
     * the end -- or, when there is nothing left to say, no entry at all (not {"card": C}). */
    snprintf(strict_script, sizeof strict_script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local function open()\n"
             "    local manifest = yfm.project.read('strict-mod')\n"
             "    assert(manifest, 'strict-mod is read')\n"
             "    return Project.new(yfm.cards, Names, 'strict-mod', 'Strict', manifest), manifest\n"
             "end\n"
             "-- The own entries of card 10 in the file: their places.\n"
             "local function owns(p)\n"
             "    local out = {}\n"
             "    for _, read in ipairs(p.ritual_file) do if read.card == 10 and read.own then out[#out + 1] = read.at end end\n"
             "    return table.concat(out, ',')\n"
             "end\n"
             "local p, manifest = open()\n"
             "assert(#manifest.rituals == 14, 'the file has 14 entries: ' .. #manifest.rituals)\n"
             "assert(owns(p) == '13', 'only the last entry of card 10 that is strict is the own one: ' .. owns(p))\n"
             "-- A strict entry with a later entry of its card (even an unreadable one) is not own.\n"
             "local pair = Project.new(yfm.cards, Names, 'pair-mod', 'Pair', {rituals = {\n"
             "    {card = 10, tributes = {7}, result = 8}, {card = 10, tributes = {9}, result = 1, type = 'Ritual'}}})\n"
             "assert(owns(pair) == '', 'a strict entry followed by one of its card is not own: ' .. owns(pair))\n"
             "-- Every entry but the own one has its real place kept.\n"
             "local places = {}\n"
             "for _, read in ipairs(p.ritual_file) do places[#places + 1] = read.at end\n"
             "-- 6 is 11's entry with a result of a mod card: it is read and kept (unread), as the game may read it.\n"
             "-- Its card 11 is LOCKED for it: read_rituals' result card() fails (723 is past the disc's 722), so\n"
             "-- the game may still read the entry when that mod is on, and this tab cannot say what it answers.\n"
             "assert(table.concat(places, ',') == '1,2,3,4,6,8,9,10,13,14', 'the places of the readable ones: ' .. table.concat(places, ','))\n"
             "assert(p:ritual_of(11) and p:ritual_of(11).locked == 'entry', '11 is locked by the entry')\n"
             "assert(p:ritual_note(11) == 'An entry names a card this editor does not know: edit it in mod.json',\n"
             "       'with the note: ' .. tostring(p:ritual_note(11)))\n"
             "-- A requirement with a key the game ignores (\"bogus\") is read and shown -- the game uses\n"
             "-- the entry -- but it is never the editor's own: it stays in the file byte for byte.\n"
             "local ignored\n"
             "for _, read in ipairs(p.ritual_file) do if read.at == 9 then ignored = read end end\n"
             "assert(ignored and ignored.card == 10 and ignored.tributes[1].card == 1 and\n"
             "       type(ignored.tributes[1]) == 'table' and ignored.tributes[1].bogus == nil,\n"
             "       'the key the game ignores is left out of the read requirement')\n"
             "assert(not ignored.own, 'and the entry is not the editor s own')\n"
             "-- An edit of 10: a new own entry at the end, every other entry kept byte for byte.\n"
             "p:set_ritual(10, {4, 4}, nil, 6)\n"
             "local edits = p:ritual_edits()\n"
             "assert(#edits == 1 and edits[1].own_at == 13, 'the edit names the own entry s place: ' .. #edits .. ' ' .. tostring(edits[1] and edits[1].own_at))\n"
             "assert(p:save(yfm.project.save), 'the save writes')\n"
             "local q, again = open()\n"
             "assert(#again.rituals == 14, 'still 14 entries: the own one replaced, not added: ' .. #again.rituals)\n"
             "-- A member written twice is the first one, as the game's Json_Member reads it (editor_data.c push_json).\n"
             "assert(again.rituals[1].result == 4 and again.rituals[2].result == false and\n"
             "       again.rituals[3].card == 'Card 10' and again.rituals[5].card == 723 and again.rituals[8].setting == 'hard_only',\n"
             "       'the hand-written ones are kept as they were: 1 ' .. tostring(again.rituals[1].result) .. ' 2 ' .. tostring(again.rituals[2].result) .. ' 3 ' .. tostring(again.rituals[3].card) .. ' 5 ' .. tostring(again.rituals[5].card) .. ' 8 ' .. tostring(again.rituals[8].setting))\n"
             "assert(again.rituals[9].tributes[1].bogus == 512, 'the unreadable one too')\n"
             "assert(again.rituals[14].tributes[1] == 4 and again.rituals[14].tributes[2] == 4 and again.rituals[14].result == 6,\n"
             "       'the own entry has the new recipe')\n"
             "assert(owns(q) == '14', 'and it is the own one: ' .. owns(q))\n",
             argv[1]);
    if (luaL_dostring(L, strict_script) != LUA_OK) fail("the strict own ritual entry", lua_tostring(L, -1));
    snprintf(strict2_script, sizeof strict2_script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local function dump(t, seen) seen = seen or {} if seen[t] then return '{...}' end seen[t] = true "
             "if type(t) ~= 'table' then return tostring(t) end "
             "local keys = {} for k in pairs(t) do keys[#keys + 1] = k end "
             "table.sort(keys, function(a, b) return tostring(a) < tostring(b) end) "
             "local parts = {} for _, k in ipairs(keys) do parts[#parts + 1] = tostring(k) .. '=' .. dump(t[k], seen) end "
             "return '{' .. table.concat(parts, ', ') .. '}' end "
             "local function open(where)\n"
             "    local manifest = yfm.project.read(where)\n"
             "    assert(manifest, where .. ' is read')\n"
             "    return Project.new(yfm.cards, Names, where, 'Strict', manifest), manifest\n"
             "end\n"
             "local function owns(p)\n"
             "    local out = {}\n"
             "    for _, read in ipairs(p.ritual_file) do if read.card == 10 and read.own then out[#out + 1] = read.at end end\n"
             "    return table.concat(out, ',')\n"
             "end\n"
             "-- Take out: an own entry written as a null result is not removed again (nothing to say).\n"
             "local r = open('strict-mod')\n"
             "r:set_ritual(10, nil, nil, nil)\n"
             "assert(r:save(yfm.project.save), 'the take out writes')\n"
             "local _, third = open('strict-mod')\n"
             "assert(third.rituals[14].result == false and getmetatable(third.rituals[14]).__null.result == true,\n"
             "       'the own entry is a null result')\n"
             "r:set_ritual(10, nil, nil, nil)\n"
             "assert(#r:ritual_edits() == 0, 'a second take out writes nothing: ' .. #r:ritual_edits())\n"
             "-- As on the disc: what the file's other entries still say is written after the own entry,\n"
             "-- never an entry with a card only (the defect: {\"card\": 10}). The own entry is card 10's\n"
             "-- last (14) and strict, so it is the own one.\n"
             "assert(owns(r) == '14', 'the null own entry is the own one: ' .. owns(r))\n"
             "r:set_ritual(10, nil, nil, 'disc')\n"
             "assert(r:save(yfm.project.save), 'the disc save writes')\n"
             "local s, fourth = open('strict-mod')\n"
             "for _, entry in ipairs(fourth.rituals) do\n"
             "    assert(not (entry.card == 10 and entry.tributes == nil and entry.result == nil), 'no {card: 10} entry')\n"
             "end\n"
             "assert(fourth.rituals[13].card == 12 and fourth.rituals[13].result == 2, 'the entries after it in the file are kept')\n"
             "assert(#s:ritual_edits() == 0, 'and nothing more to write: ' .. #s:ritual_edits())\n"
             "-- A file with only a strict own entry: As on the disc leaves nothing of it, and no entry is\n"
             "-- written in its place.\n"
             "local e, one = open('one-mod')\n"
             "assert(#one.rituals == 1, 'the one-entry mod has one entry: ' .. #one.rituals)\n"
             "e:set_ritual(10, nil, nil, 'disc')\n"
             "local last = e:ritual_edits()\n"
             "assert(#last == 1 and last[1].tributes == nil and last[1].result == nil and last[1].own_at == 1,\n"
             "       'the rule has no body: ' .. dump(last))\n"
             "assert(e:save(yfm.project.save), 'the one-entry save writes')\n"
             "local _, emptied = open('one-mod')\n"
             "assert(#emptied.rituals == 0, 'the own entry is gone, nothing written for it: ' .. #emptied.rituals)\n",
             argv[1]);
    if (luaL_dostring(L, strict2_script) != LUA_OK) fail("the strict own ritual entry after Save", lua_tostring(L, -1));
    /* A member written twice: the game's Json_Member gives the FIRST, so the editor's Lua has the
     * first's value and null mark, while `__order` lists the name every time it is written (it is
     * the file's members, duplicates too). */
    snprintf(duplicate_script, sizeof duplicate_script,
             "local folder = '%s'" "\n"
             "local function two() return yfm.project.read('duplicate-mod') end\n"
             "local mod = two()\n"
             "assert(mod, 'duplicate-mod is read')\n"
             "local deck = mod.decks.Teana\n"
             "local n = getmetatable(deck).__null\n"
             "assert(deck.fixed == false and n.fixed == nil,\n"
             "       'a name twice, false then null: the first is the game s, a false: ' .. tostring(deck.fixed))\n"
             "local order = table.concat(getmetatable(deck).__order, ',')\n"
             "assert(order == 'fixed,fixed,4', 'the order lists the repeated name too: ' .. order)\n"
             "local pair = mod.fusions[1]\n"
             "assert(pair.result == 5, 'a name twice, 5 then 9: the first: ' .. tostring(pair.result))\n"
             "assert(getmetatable(pair).__null.result == nil, 'and no null mark from the later one')\n"
             "local twice = mod.fusions[2]\n"
             "assert(twice.result == false and getmetatable(twice).__null.result == true,\n"
             "       'a name twice, null then 5: the first, a null: ' .. tostring(twice.result))\n"
             "local order2 = table.concat(getmetatable(twice).__order, ',')\n"
             "assert(order2 == 'with,result,result', 'its order too: ' .. order2)\n",
             argv[1]);
    if (luaL_dostring(L, duplicate_script) != LUA_OK) fail("a member written twice", lua_tostring(L, -1));
    /* A hand-written value nested as deep as the JSON reader allows is written by Save, and one
     * nested deeper than the writer recurses (a value a script makes, not the file) is an error, not
     * a crash of the Lua C stack. one-mod's folder is used: strict2 has done with it. */
    if (luaL_dostring(L,
                      "local deep, value = {}, 1\n"
                      "for i = 1, 20 do deep, value = {deep}, {value} end\n"
                      "local ok_deep, why_deep = yfm.project.save('one-mod', 'Deep', {}, {}, {}, {}, {{card = 10, tributes = {deep, 7},\n"
                      "    result = 4}}, {}, nil, nil)\n"
                      "assert(ok_deep, 'the deep value is written: ' .. tostring(why_deep))\n"
                      "assert(yfm.project.read('one-mod'), 'and the file is read')\n"
                      "local too, node = {}, 1\n"
                      "for i = 1, 500 do too, node = {too}, {node} end\n"
                      "local ok, why = pcall(yfm.project.save, 'one-mod', 'Deep', {}, {}, {}, {},\n"
                      "    {{card = 10, tributes = {too, 7}, result = 4}}, {}, nil, nil)\n"
                      "assert(not ok and tostring(why):find('nested too deeply'), 'a value nested past the limit is an error: ' .. tostring(why))\n") != LUA_OK)
        fail("a deeply nested ritual value", lua_tostring(L, -1));
    lua_close(L);
    after = whole(path);
    if (!after) fail("the saved file", "it is gone");
    else {
        pool = pool_in(after, "drops", "Simon Muran", "pow", &keep);
        if (!pool) fail("the saved pool", "there is none");
        else {
            /* The card the disc lacks kept by name, and card 3's new weight, which 2048 is scaled from. */
            if (Json_Number(Json_Member(pool, "New Card"), -1) != 100)
                fail("the saved pool keeps the card the disc lacks", "New Card is not 100");
            if (Json_Number(Json_Member(pool, "Card 3"), -1) != 700)
                fail("the saved pool has the new weight", "Card 3 is not 700");
        }
        if (keep) Json_Free(keep);
        /* The rituals: card 10's gated entry is kept as it is, and the screen's change is an own
         * entry after it, with no "setting" (else it would only apply while that setting is on);
         * card 5's changed one is written with every key of its body. */
        {
            const JsonValue *list = rituals_in(after, &keep), *entry, *last;
            int kept = 0, changed = 0, gated = 0;
            if (Json_TypeOf(list) != JSON_ARRAY) fail("the saved rituals", "there is none");
            else {
                for (entry = Json_At(list, 0); entry; entry = Json_Next(entry)) {
                    int card = (int)Json_Number(Json_Member(entry, "card"), -1);
                    const JsonValue *tributes = Json_Member(entry, "tributes");
                    if (card == 10) {
                        const JsonValue *setting = Json_Member(entry, "setting");
                        if (setting) {
                            /* The hand-written gated rule: kept verbatim. */
                            gated++;
                            if (Json_TypeOf(setting) != JSON_STRING ||
                                strcmp(Json_String(setting, ""), "hard_only"))
                                fail("the gated ritual keeps its setting", "not hard_only");
                            if (Json_Count(tributes) != 3 || Json_Number(Json_At(tributes, 0), -1) != 1)
                                fail("the gated ritual keeps its tributes", "not [1, 2, 3]");
                            if (Json_Number(Json_Member(entry, "result"), -1) != 4)
                                fail("the gated ritual keeps its result", "not 4");
                        } else {
                            kept++;
                            if (Json_Count(tributes) != 3 || Json_Number(Json_At(tributes, 0), -1) != 5)
                                fail("the edited ritual has its tributes", "not [5, 2, 3]");
                            if (Json_Number(Json_Member(entry, "result"), -1) != 4)
                                fail("the edited ritual has its result", "not 4");
                        }
                    } else if (card == 5) {
                        changed++;
                        if (Json_Count(tributes) != 2 || Json_Number(Json_At(tributes, 0), -1) != 2)
                            fail("the saved ritual has its tributes", "not [2, {...}]");
                        else if (Json_TypeOf(Json_Member(Json_At(tributes, 1), "type")) != JSON_STRING)
                            fail("the saved ritual has its condition", "the second tribute is not {type = ...}");
                        if (Json_TypeOf(Json_Member(entry, "tributes_from")) != JSON_STRING)
                            fail("the saved ritual has tributes_from", "none");
                        if (Json_Number(Json_Member(entry, "result"), -1) != 7)
                            fail("the saved ritual has its result", "not 7");
                    }
                }
                last = Json_At(list, Json_Count(list) - 1);
                if (!last || Json_Number(Json_Member(last, "card"), -1) != 10)
                    fail("the edited rituals go last", "the last entry is not card 10's");
                if (kept != 1 || changed != 1 || gated != 1)
                    fail("the saved rituals", "one edited entry for each of the two cards, and the gated one, is not there");
            }
            if (keep) Json_Free(keep);
        }
    }
    /* B: the entries the game leaves out are kept as the file had them (Save writes nothing of them:
     * their cards are not the game's pools), value for value. Not byte for byte: the writer lays a
     * whole file out as _format does (json_write.c), and "decks" here is over 110 characters, so
     * it goes one entry a line. */
    free(after);
    after = whole(deck_path);
    if (!after || !deck_before) fail("the deck file", "it is gone");
    else {
        JsonDocument *was = parse_json(deck_before), *is = parse_json(after);
        if (!was || !is) fail("the deck mod.json", "it does not parse");
        else {
            const JsonValue *old_decks = Json_Member(Json_Root(was), "decks");
            const JsonValue *new_decks = Json_Member(Json_Root(is), "decks");
            if (!old_decks || !new_decks) fail("the deck mod.json", "there is no \"decks\"");
            else {
                if (Json_Count(new_decks) != Json_Count(old_decks))
                    fail("the deck mod.json", "an entry was dropped or added");
                for (const JsonValue *entry = Json_At(old_decks, 0); entry; entry = Json_Next(entry)) {
                    const JsonValue *kept = Json_Member(new_decks, Json_Name(entry));
                    if (!kept || !same_json(entry, kept)) fail("the deck mod.json", Json_Name(entry));
                }
            }
            Json_Free(is);
            Json_Free(was);
        }
    }
    free(deck_before);
    free(after);

    /* --- equips: the editor's equips through the real writer ------------------- */
    /* The disc has Dark Hole (4) fitting monster 1 only. The editor adds it to 2 and takes it from 1. */
    before = whole(path);
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local manifest = yfm.project.read('test-mod')\n"
             "assert(manifest, 'the mod.json is read')\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local p = Project.new(yfm.cards, Names, \"test-mod\", \"Test\", manifest, pools)\n"
             "p:set_equip(%d, 2, true)\n"
             "p:set_equip(%d, 1, false)\n"
             "assert(p:equip_changed(%d, 2) and p:equip_changed(%d, 1), \"the pairs are changed\")\n"
             "local edits = p:equip_edits()\n"
             "assert(#edits == 1 and edits[1].card == %d, \"one entry, of the equip card\")\n"
             /* The C writer hands the written manifest back as its second value (editor_data.h): kept here. */
             "local handed\n"
             "local written, why = p:save(function(...) local ok, m = yfm.project.save(...) handed = m return ok, m end)\n"
             "assert(written, \"the save writes: \" .. tostring(why))\n"
             "assert(type(handed) == 'table' and type(handed.equips) == 'table', 'the written manifest is handed back')\n"
             "local own_entry = 0\n"
             "for _, entry in ipairs(handed.equips) do if entry.card == %d and entry.add then own_entry = own_entry + 1 end end\n"
             "assert(own_entry == 1, 'its \"equips\" is the written list, with the equip entry: ' .. own_entry)\n"
             "assert(#p:equip_edits() == 0, \"nothing of the equips is written again\")\n"
             "assert(not p:unsaved(), \"nothing is unsaved after the equips are saved\")\n"
             "local again = Project.new(yfm.cards, Names, \"test-mod\", \"Test\", yfm.project.read('test-mod'), pools)\n"
             "local edits_again = again:equip_edits()\n"
             "local function dump_entry(e) return '{card=' .. tostring(e.card) .. ' add=' .. table.concat(e.add or {}, ',') ..\n"
             "    ' remove=' .. table.concat(e.remove or {}, ',') .. '}' end\n"
             "local said = {}\n"
             "for _, e in ipairs(edits_again) do said[#said + 1] = dump_entry(e) end\n"
             "assert(#edits_again == 0, \"the saved mod, opened again, has nothing of the equips to write: \" .. table.concat(said, ' '))\n"
             "assert(not again:unsaved(), \"and nothing unsaved\")\n",
             argv[1], EQUIP_CARD, EQUIP_CARD, EQUIP_CARD, EQUIP_CARD, EQUIP_CARD, EQUIP_CARD);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("the editor's Save of an equip", lua_tostring(L, -1));
    lua_close(L);

    after = whole(path);
    if (!after) fail("the saved file after the equips", "it is gone");
    else {
        char error[256];
        JsonDocument *document = Json_Parse(after, error, sizeof error);
        const JsonValue *equips = document ? Json_Member(Json_Root(document), "equips") : NULL;
        const JsonValue *entry = equips ? Json_At(equips, 0) : NULL;
        const JsonValue *add = entry ? Json_Member(entry, "add") : NULL;
        const JsonValue *remove = entry ? Json_Member(entry, "remove") : NULL;
        if (!document) fail("the saved file parses after the equips", error);
        else if (!entry) fail("the saved equips", "there is no entry");
        else {
            if (Json_Number(Json_Member(entry, "card"), -1) != EQUIP_CARD)
                fail("the entry names its equip card", "the card is not Dark Hole's");
            if (Json_Number(Json_At(add, 0), -1) != 2 || Json_At(add, 1))
                fail("the added monster", "add is not [2]");
            if (Json_Number(Json_At(remove, 0), -1) != 1 || Json_At(remove, 1))
                fail("the removed monster", "remove is not [1]");
        }
        if (document) Json_Free(document);
    }
    free(before);
    free(after);

    /* --- equips: the own entry is merged, not replaced whole (defect 1) -------- */
    /* Save adds 6 for Dark Hole; opened again, only 1 is taken out; Save. 6 must still fit (the own entry
     * kept it, and only the pair the screen changed is overridden), and 1 must not -- in one session too. */
    write_file(path,
               "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n    \"equips\": []\n}\n");
    if (equip_script(argc, argv, "the own entry is merged, not replaced",
                     "local p = open()\n"
                     "p:set_equip(4, 6, true)\n"
                     "assert(p:save(yfm.project.save), 'the first save writes')\n"
                     "local q = open()\n"
                     "assert(q:equip_table()[4][6] == true, '6 fits after the first Save')\n"
                     "q:set_equip(4, 1, false)\n"
                     "assert(q:save(yfm.project.save), 'the second save writes')\n"
                     "local r = open()\n"
                     "assert(r:equip_table()[4][6] == true, '6 still fits after the second Save')\n"
                     "assert(r:equip_table()[4][1] == false, 'and 1 does not')\n"
                     "r:set_equip(4, 2, true)\n"
                     "assert(r:save(yfm.project.save), 'a third save')\n"
                     "r:set_equip(4, 1, true)\n"
                     "assert(r:save(yfm.project.save), 'the second save of one session')\n"
                     "assert(r:equip_table()[4][2] == true and r:equip_table()[4][1] == true,\n"
                     "       'both Saves of the session are kept')\n"
                     "local s = open()\n"
                     "assert(s:equip_table()[4][6] == true and s:equip_table()[4][1] == true and\n"
                     "       s:equip_table()[4][2] == true, 'and re-opened they are all there')\n")) {
        after = whole(path);
        if (!after) fail("the saved file after the merge", "it is gone");
        else if (!equips_in(after, &keep)) fail("the saved equips after the merge", "there are none");
        else {
            const JsonValue *entries = Json_Member(Json_Root(keep), "equips"), *entry = Json_At(entries, 0);
            if (!entry || Json_Number(Json_Member(entry, "card"), -1) != EQUIP_CARD || Json_At(entries, 1))
                fail("one own entry of the card", "the file is not one entry of Dark Hole");
            else if (Json_Number(Json_At(Json_Member(entry, "add"), 0), -1) != 2 ||
                     Json_Number(Json_At(Json_Member(entry, "add"), 1), -1) != 6 || Json_At(Json_Member(entry, "add"), 2))
                fail("the own entry's adds", "add is not [2, 6]");
            else if (Json_At(Json_Member(entry, "remove"), 0)) fail("the own entry's removes", "remove is not empty");
            Json_Free(keep);
        }
        free(after);
    }

    /* --- equips: a hand-written own entry is merged too (defect 2) ------------ */
    /* The file ends with {"card": 4, "add": [6], "remove": [7]}, written by hand; the screen changes only 4-1.
     * After Save and re-open 6 fits, 7 does not (the disc's answer, since the own entry's remove of 7 is now
     * what the disc says), and 1 is changed. */
    write_file(path,
               "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
               "    \"equips\": [{\"card\": 4, \"add\": [6], \"remove\": [7]}]\n}\n");
    if (equip_script(argc, argv, "a hand-written own entry is merged",
                     "local p = open()\n"
                     "assert(p:equip_table()[4][6] == true and p:equip_table()[4][7] == false,\n"
                     "       'the hand-written entry decides')\n"
                     "p:set_equip(4, 1, false)\n"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "local q = open()\n"
                     "assert(q:equip_table()[4][6] == true, '6 still fits')\n"
                     "assert(q:equip_table()[4][7] ~= true, '7 does not')\n"
                     "assert(q:equip_table()[4][1] == false, 'and 1 is changed')\n")) {
        after = whole(path);
        if (!after) fail("the saved file after the hand-written entry", "it is gone");
        else if (!equips_in(after, &keep)) fail("the saved equips after the hand-written entry", "there are none");
        else {
            const JsonValue *entries = Json_Member(Json_Root(keep), "equips"), *entry = Json_At(entries, 0);
            if (!entry || Json_At(entries, 1) ||
                Json_Number(Json_At(Json_Member(entry, "add"), 0), -1) != 6 ||
                Json_Number(Json_At(Json_Member(entry, "remove"), 0), -1) != 1 ||
                Json_At(Json_Member(entry, "remove"), 1))
                fail("the merged entry", "the file is not one entry of 4, add [6], remove [1]");
            Json_Free(keep);
        }
        free(after);
    }

    /* --- equips: a type entry is not the editor's own (fix 1) ------------------ */
    /* The file's entry {"card": 4, "add": ["Warrior"], "remove": []} is hand-written: the editor's changes
     * go in a new own entry after it, and it stays byte for byte -- never read as a card 3 add. */
    write_file(path,
               "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
               "    \"equips\": [{\"card\": 4, \"add\": [\"Warrior\"], \"remove\": []}]\n}\n");
    if (equip_script(argc, argv, "a type entry is not the editor's own",
                     "local p = open()\n"
                     "p:set_equip(4, 6, true)\n"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "local q = open()\n"
                     "assert(#q:equip_edits() == 0 and not q:unsaved(), 'nothing more is written')\n")) {
        after = whole(path);
        if (!after) fail("the saved file after the type entry", "it is gone");
        else if (!equips_in(after, &keep)) fail("the saved equips after the type entry", "there are none");
        else {
            const JsonValue *entries = Json_Member(Json_Root(keep), "equips");
            const JsonValue *type_entry = Json_At(entries, 0), *own = Json_At(entries, 1);
            const JsonValue *type_add = type_entry ? Json_Member(type_entry, "add") : NULL;
            if (!type_entry || Json_Number(Json_Member(type_entry, "card"), -1) != EQUIP_CARD ||
                strcmp(Json_String(Json_At(type_add, 0), ""), "Warrior") != 0 || Json_At(type_add, 1) ||
                Json_Member(type_entry, "remove") == NULL || Json_At(Json_Member(type_entry, "remove"), 0))
                fail("the type entry stays byte for byte", "the first entry is not {\"card\": 4, \"add\": [\"Warrior\"], "
                     "\"remove\": []}");
            if (!own || Json_Number(Json_Member(own, "card"), -1) != EQUIP_CARD ||
                Json_Number(Json_At(Json_Member(own, "add"), 0), -1) != 6 || Json_At(Json_Member(own, "add"), 1) ||
                Json_At(entries, 2))
                fail("the editor's entry after it", "there is no last entry of Dark Hole adding 6");
            Json_Free(keep);
        }
        free(after);
    }

    /* --- equips: an entry with nothing left is taken away (defect 3) ---------- */
    /* A change undone leaves the own entry empty: it is removed from the file, not left as
     * {"card": 4, "add": [], "remove": []} -- the file's existing empty entry too. */
    write_file(path,
               "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
               "    \"equips\": [{\"card\": 4, \"add\": [], \"remove\": []}]\n}\n");
    if (equip_script(argc, argv, "an emptied own entry is taken away",
                     "local p = open()\n"
                     "p:set_equip(4, 6, true)\n"
                     "assert(p:save(yfm.project.save), 'the change is saved')\n"
                     "local q = open()\n"
                     "assert(q:equip_table()[4][6] == true, 'the change is the file\\'s')\n"
                     "q:set_equip(4, 6, nil)\n"
                     "assert(q:save(yfm.project.save), 'the undo is saved')\n"
                     "local r = open()\n"
                     "assert(r:written_equip(4) == nil, 'no own entry of 4 is left')\n"
                     "assert(r:equip_table()[4][6] ~= true, 'and 6 is the disc\\'s answer again')\n")) {
        after = whole(path);
        if (!after) fail("the saved file after the undo", "it is gone");
        else {
            JsonDocument *document = parse_json(after);
            const JsonValue *entries = document ? Json_Member(Json_Root(document), "equips") : NULL;
            if (!document) fail("the saved file parses after the undo", "it does not");
            else if (entries && Json_At(entries, 0)) fail("the emptied entry is gone", "an entry of 4 is left");
            if (document) Json_Free(document);
        }
        free(after);
    }

    /* The saved mod.json now has the editor's entry for Dark Hole (add [2], remove [1]). A mod.json with
     * entries the editor does not own is written over it, and each check below saves once through the
     * real writer (editor/project.lua -> editor_data.c -> mod_project.c) and reads the file back. */
    write_file(path,
               "{\n"
               "    \"id\": \"test-mod\",\n"
               "    \"name\": \"Test\",\n"
               "    \"equips\": [\n"
               "        {\"card\": 4, \"add\": [\"Dragon\"]},\n"
               "        {\"card\": 5, \"bonus\": 300}\n"
               "    ]\n"
               "}\n");
    /* A type entry is not the editor's own: a Save that changes nothing writes nothing, and the
     * entry is the file's byte for byte. The editor's own entry of Dark Hole is written after it. */
    before = whole(path);
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open()\n"
             "    return Project.new(yfm.cards, Names, \"test-mod\", \"Test\", yfm.project.read('test-mod'), pools)\n"
             "end\n"
             "local p = open()\n"
             "assert(#p:equip_edits() == 0, 'a type entry is no edit')\n"
             "p:set_equip(%d, 2, true)\n"
             "local ok, why = p:save(yfm.project.save)\n"
             "assert(ok, 'the save writes: ' .. tostring(why))\n"
             "local again = open()\n"
             "assert(#again:equip_edits() == 0 and not again:unsaved(), 'the saved entry is not written again')\n",
             argv[1], EQUIP_CARD);
    if (run_script("the editor's Save with a type entry", script)) {
        after = whole(path);
        if (!after) fail("the saved file after the type entry", "it is gone");
        else if (!equips_in(after, &keep)) fail("the saved equips after the type entry", "there are none");
        else {
            const JsonValue *entries = Json_Member(Json_Root(keep), "equips");
            const JsonValue *type = Json_At(entries, 0), *bonus = Json_At(entries, 1), *own = Json_At(entries, 2);
            if (!type || Json_Number(Json_Member(type, "card"), -1) != EQUIP_CARD ||
                !Json_Member(type, "add") || Json_Member(type, "remove"))
                fail("a type entry stays byte for byte", "the first entry is not {\"card\": 4, \"add\": [\"Dragon\"]}");
            if (!bonus || Json_Number(Json_Member(bonus, "bonus"), -1) != 300)
                fail("and the bonus entry", "the second entry is not {\"card\": 5, \"bonus\": 300}");
            if (!own || Json_Number(Json_Member(own, "card"), -1) != EQUIP_CARD || Json_At(entries, 3))
                fail("the editor's entry after them", "there is no last entry of Dark Hole");
            Json_Free(keep);
        }
        free(after);
    }
    free(before);

    /* Taking out a pair only the file added: the file's add stays, and the editor's remove after it takes
     * the pair away -- after Save and re-open the pair does not fit. */
    write_file(path,
               "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
               "    \"equips\": [{\"card\": 4, \"add\": [2]}]\n}\n");
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open()\n"
             "    return Project.new(yfm.cards, Names, \"test-mod\", \"Test\", yfm.project.read('test-mod'), pools)\n"
             "end\n"
             "local p = open()\n"
             "assert(p:equip_table()[%d][2] == true, 'the file adds 2')\n"
             "p:set_equip(%d, 2, false)\n"
             "local edits = p:equip_edits()\n"
             "assert(#edits == 1 and #edits[1].add == 0 and edits[1].remove[1] == 2, 'written as a remove of 2')\n"
             "local ok, why = p:save(yfm.project.save)\n"
             "assert(ok, 'the save writes: ' .. tostring(why))\n"
             "local again = open()\n"
             "assert(again:equip_table()[%d][2] == false, 'after Save and re-open the pair does not fit')\n",
             argv[1], EQUIP_CARD, EQUIP_CARD, EQUIP_CARD);
    run_script("the editor's Save of a pair taken out", script);

    /* As on the disc of a pair the file changed: the disc's answer is written back, and is the answer
     * after re-open. */
    write_file(path,
               "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
               "    \"equips\": [{\"card\": 4, \"remove\": [1]}]\n}\n");
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open()\n"
             "    return Project.new(yfm.cards, Names, \"test-mod\", \"Test\", yfm.project.read('test-mod'), pools)\n"
             "end\n"
             "local p = open()\n"
             "assert(p:equip_table()[%d][1] == false, 'the file removes 1, which the disc fits')\n"
             "p:set_equip(%d, 1, nil)\n"
             "assert(p:equip_table()[%d][1] == true, 'the screen puts it back')\n"
             "local edits = p:equip_edits()\n"
             "assert(#edits == 1 and edits[1].add[1] == 1 and #edits[1].remove == 0, 'written as an add of 1')\n"
             "local ok, why = p:save(yfm.project.save)\n"
             "assert(ok, 'the save writes: ' .. tostring(why))\n"
             "local again = open()\n"
             "assert(again:equip_table()[%d][1] == true, 'after Save and re-open the disc answer')\n",
             argv[1], EQUIP_CARD, EQUIP_CARD, EQUIP_CARD, EQUIP_CARD);
    run_script("the editor's Save of a pair put back", script);

    /* A bonus entry is kept when its card is edited, and Save twice writes the same bytes. */
    write_file(path,
               "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
               "    \"equips\": [{\"card\": 4, \"bonus\": 300}]\n}\n");
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open()\n"
             "    return Project.new(yfm.cards, Names, \"test-mod\", \"Test\", yfm.project.read('test-mod'), pools)\n"
             "end\n"
             "local p = open()\n"
             "p:set_equip(%d, 2, true)\n"
             "local ok, why = p:save(yfm.project.save)\n"
             "assert(ok, 'the save writes: ' .. tostring(why))\n"
             "local ok2, why2 = p:save(yfm.project.save)\n"
             "assert(ok2, 'the second save writes: ' .. tostring(why2))\n",
             argv[1], EQUIP_CARD);
    if (run_script("the editor's Save twice", script)) {
        after = whole(path);
        if (!after) fail("the saved file after a second Save", "it is gone");
        else if (!equips_in(after, &keep)) fail("the saved equips after a second Save", "there are none");
        else {
            const JsonValue *entries = Json_Member(Json_Root(keep), "equips");
            const JsonValue *bonus = Json_At(entries, 0), *own = Json_At(entries, 1);
            if (!bonus || Json_Number(Json_Member(bonus, "bonus"), -1) != 300 ||
                Json_Number(Json_Member(bonus, "card"), -1) != EQUIP_CARD)
                fail("the bonus entry of the edited card is kept",
                     "the first entry is not {\"card\": 4, \"bonus\": 300}");
            if (!own || Json_Number(Json_Member(own, "card"), -1) != EQUIP_CARD)
                fail("and the editor's after it", "there is no entry of Dark Hole after it");
            if (Json_At(entries, 2)) fail("Save twice writes one entry", "there is more than the file's and the editor's");
            Json_Free(keep);
        }
        free(after);
    }

    /* --- equips: the own entry is the latest that can speak for the card (own_at) --- */
    /* A file entry adds 7 for Dark Hole, and an entry after it removes 7; the screen makes 4/2 fit. 7 must
     * still not fit after Save and reopen: the own entry is the card's latest (a later entry of the card is no
     * own entry), and the editor's entry goes last, after both. */
    if (equip_session(argc, argv, "the own entry is the latest, not the first",
                      path, "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
                      "    \"equips\": [{\"card\": 4, \"add\": [7], \"remove\": []}, {\"card\": 4, \"remove\": [7]}]\n}\n",
                      "local p = open()\n"
                      "assert(p:equip_table()[4][7] ~= true, 'the file removes 7 after it adds it')\n"
                      "p:set_equip(4, 2, true)\n"
                      "assert(p:save(yfm.project.save), 'the save writes')\n"
                      "check(p, 'save 1')\n"
                      "local q = open()\n"
                      "assert(q:equip_table()[4][7] ~= true, 'after Save and re-open 7 does not fit')\n"
                      "assert(q:equip_table()[4][2] == true, 'and 2 fits')\n"
                      "local file = yfm.project.read('test-mod').equips\n"
                      "assert(#file == 3, 'the two old entries and the editor\\'s: ' .. #file)\n"
                      "assert(#(file[1].add or {}) == 1 and file[1].add[1] == 7, 'the old add of 7 is still there: ' .. dump(file[1]))\n"
                      "assert(#(file[2].remove or {}) == 1 and file[2].remove[1] == 7, 'and the old remove of 7: ' .. dump(file[2]))\n"
                      "assert(p:written_equip(4) == #file, 'the own entry is the last: ' .. tostring(p:written_equip(4)))\n"))

    /* The same, the file's second entry under a setting: a gated entry is no answer, but it is an entry of the
     * card after the first, so the first is no own entry either. The mod declares the setting: a "setting" it
     * does not declare (or a "value" that is not a number) is warned of and the entry used (mods.c entry_used),
     * so it is no gate. */
    if (equip_session(argc, argv, "a gated later entry is no own entry",
                      path, "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
                      "    \"settings\": [{\"key\": \"hard_only\", \"type\": \"bool\"}],\n"
                      "    \"equips\": [{\"card\": 4, \"add\": [7], \"remove\": []}, "
                      "{\"card\": 4, \"remove\": [7], \"setting\": \"hard_only\", \"value\": 1}]\n}\n",
                      "local p = open()\n"
                      "p:set_equip(4, 2, true)\n"
                      "assert(p:save(yfm.project.save), 'the save writes')\n"
                      "check(p, 'save 1')\n"
                      "local q = open()\n"
                      "assert(q:equip_table()[4][7] == true, 'after Save and re-open 7 still fits: the first entry stayed')\n"
                      "local file = yfm.project.read('test-mod').equips\n"
                      "assert(#(file[2].remove or {}) == 1 and file[2].setting == 'hard_only',\n"
                      "       'the gated entry is kept: ' .. dump(file[2]))\n"
                      "assert(p:written_equip(4) == #file, 'the own entry is the last: ' .. tostring(p:written_equip(4)))\n"))

    /* And with the file's second entry a "replace": no own entry is merged into, the replace stays before the
     * editor's entry, and after Save and reopen it says what it said (1 does not fit), the own entry after it. */
    if (equip_session(argc, argv, "a later replace entry is no own entry",
                      path, "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
                      "    \"equips\": [{\"card\": 4, \"add\": [7], \"remove\": []}, {\"card\": 4, \"replace\": true}]\n}\n",
                      "local p = open()\n"
                      "assert(p:written_equip(4) == nil, 'no own entry before the replace')\n"
                      "p:set_equip(4, 2, true)\n"
                      "assert(p:save(yfm.project.save), 'the save writes')\n"
                      "check(p, 'save 1')\n"
                      "local q = open()\n"
                      "assert(q:equip_table()[4][1] ~= true, 'after Save and re-open 1 does not fit: the replace came first')\n"
                      "assert(q:equip_table()[4][2] == true, 'and 2 fits: the own entry is after it')\n"
                      "local file = yfm.project.read('test-mod').equips\n"
                      "assert(file[2].replace == true, 'the replace entry is kept: ' .. dump(file[2]))\n"
                      "assert(p:written_equip(4) == #file, 'the own entry is the last: ' .. tostring(p:written_equip(4)))\n"))

    /* A key written twice is never the editor's own entry: the game reads one, the screen another. The entry
     * stays in the file as it was (both "add"s are there), and the edit is a new own entry after it. */
    if (equip_session(argc, argv, "a key written twice is no own entry",
                      path, "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
                      "    \"equips\": [{\"card\": 4, \"add\": [2], \"add\": [3], \"remove\": []}]\n}\n",
                      "local p = open()\n"
                      "assert(p:written_equip(4) == nil, 'the doubled entry is not the own one')\n"
                      "p:set_equip(4, 6, true)\n"
                      "assert(p:save(yfm.project.save), 'the save writes')\n"
                      "check(p, 'save 1')\n"
                      "local file = yfm.project.read('test-mod').equips\n"
                      "assert(#file == 2 and file[1].card == 4, 'the doubled entry is still first: ' .. dump(file))\n"
                      "local order = getmetatable(file[1]).__order\n"
                      "local adds = 0 for _, name in ipairs(order or {}) do if name == 'add' then adds = adds + 1 end end\n"
                      "assert(adds == 2, 'with both of its adds, as the file has them: ' .. tostring(adds))\n"
                      "assert(p:written_equip(4) == 2, 'the own entry is the last: ' .. tostring(p:written_equip(4)))\n"))

    /* Three Saves in a row in one session, an unreadable entry first: it keeps its place, and after each Save
     * the project is what opening gives -- with one own entry at the end, no more. */
    if (equip_session(argc, argv, "three Saves in one session",
                      path, "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
                      "    \"equips\": [{\"bogus\": 1, \"card\": 4}, {\"card\": 4, \"add\": [5], \"remove\": []}]\n}\n",
                      "local p = open()\n"
                      "for i, change in ipairs({{4, 2, true}, {4, 1, false}, {4, 3, true}}) do\n"
                      "    p:set_equip(change[1], change[2], change[3])\n"
                      "    assert(p:save(yfm.project.save), 'save ' .. i)\n"
                      "    check(p, 'save ' .. i)\n"
                      "    local file = yfm.project.read('test-mod').equips\n"
                      "    assert(file[1].bogus == 1, 'the unreadable entry is first: ' .. dump(file[1]))\n"
                      "    local own = 0\n"
                      "    for _, entry in ipairs(file) do\n"
                      "        if entry.card == 4 and entry.add and entry.remove and not entry.setting then own = own + 1 end\n"
                      "    end\n"
                      "    assert(own == 1, 'one own entry of the editor, the hand-written one replaced: ' .. own)\n"
                      "    assert(p:written_equip(4) == #file, 'the own entry is the last: ' .. tostring(p:written_equip(4)))\n"
                      "end\n"
                      "assert(#p:equip_edits() == 0, 'and nothing more to write')\n"))

    /* Undo everything and Save: the own entry is gone, and nothing is written in its place. */
    if (equip_session(argc, argv, "undoing everything takes the own entry away",
                      path, "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n    \"equips\": []\n}\n",
                      "local p = open()\n"
                      "p:set_equip(4, 6, true)\n"
                      "assert(p:save(yfm.project.save), 'the change is saved')\n"
                      "check(p, 'save 1')\n"
                      "assert(p:written_equip(4) ~= nil, 'the own entry is there')\n"
                      "p:set_equip(4, 6, nil)\n"
                      "assert(p:save(yfm.project.save), 'the undo is saved')\n"
                      "check(p, 'save 2')\n"
                      "assert(p:written_equip(4) == nil, 'no own entry of 4 is left')\n"
                      "local file = yfm.project.read('test-mod').equips\n"
                      "assert(file == nil or #file == 0, 'and nothing is written in its place: ' .. dump(file or {}))\n"))

    /* --- the screen shows what Save writes ------------------------------------ */
    /* For a set of mod files and clicks: the rows and their "mod" marks before Save are what Save leaves (and
     * what a freshly opened mod shows: check); nothing is unsaved after Save; a second Save writes the same
     * file. The clicks put the screen's answer back to what the disc says of a pair the own entry changed, so
     * the own entry is dropped and written no more -- yet before Save the old own entry still decided it. */
    if (equip_session(argc, argv, "the screen shows what Save writes",
                      path, "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
                      "    \"equips\": [{\"card\": 4, \"add\": [6], \"remove\": [1]}]\n}\n",
                      "local p = open()\n"
                      "assert(p:equip_table()[4][1] == false and p:equip_table()[4][6] == true, 'the own entry decides')\n"
                      "p:set_equip(4, 1, nil)\n"
                      "local before = shown(p)\n"
                      "assert(p:save(yfm.project.save), 'the save writes')\n"
                      "check(p, 'save 1')\n"
                      "assert(shown(p) == before, 'the rows before Save are what Save leaves: before ' .. before ..\n"
                      "       ' after ' .. shown(p))\n"
                      "local file = dump(yfm.project.read('test-mod'))\n"
                      "assert(p:save(yfm.project.save), 'a second save writes')\n"
                      "assert(dump(yfm.project.read('test-mod')) == file, 'and writes the same file')\n"
                      "check(p, 'save 2')\n"
                      "assert(#p:equip_edits() == 0 and not p:unsaved(), 'nothing more is written')\n"))

    /* An entry with nothing left and no own entry is not emitted: a screen edit that ends where the
     * disc already is leaves no entry. */
    if (equip_session(argc, argv, "a screen edit that changes nothing writes no entry",
                      path, "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n    \"equips\": []\n}\n",
                      "local p = open()\n"
                      "p:set_equip(4, 1, false)\n"
                      "assert(p:equip_table()[4][1] == false, 'the screen takes 1 out')\n"
                      "p:set_equip(4, 1, true)\n"
                      "assert(p:equip_table()[4][1] == true, 'and puts it back')\n"
                      "local edits = p:equip_edits()\n"
                      "assert(#edits == 0, 'no entry with nothing left: ' .. dump(edits))\n"
                      "assert(p:save(yfm.project.save), 'the save writes')\n"
                      "check(p, 'save 1')\n"))

    /* --- fusions: the editor's fusions through the real writer ----------------- */
    /* The disc fuses 1 + 2 = 3. The editor takes that away and fuses 1 + 3 = 5. */
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local manifest = yfm.project.read('test-mod')\n"
             "assert(manifest, 'the mod.json is read')\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local p = Project.new(yfm.cards, Names, \"test-mod\", \"Test\", manifest, pools)\n"
             "p:set_fusion(1, 2, nil)\n"
             "p:set_fusion(1, 3, 5)\n"
             "local edits = p:fusion_edits()\n"
             "assert(#edits > 0, \"the fusions are changed\")\n"
             "assert(p:unsaved(), \"the change is unsaved\")\n"
             "local ok, why = p:save(yfm.project.save)\n"
             "assert(ok, \"the save writes: \" .. tostring(why))\n"
             "assert(#p:fusion_edits() == 0, \"nothing of the fusions is written again\")\n"
             "assert(not p:unsaved(), \"nothing is unsaved after the fusions are saved\")\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("the editor's Save of a fusion", lua_tostring(L, -1));
    lua_close(L);

    /* Re-opened: the saved file's entries are the mod's now, and nothing of them is written again. */
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local p = Project.new(yfm.cards, Names, \"test-mod\", \"Test\", yfm.project.read('test-mod'), pools)\n"
             "assert(#p:fusion_edits() == 0, \"the saved fusions are the file's, not written again\")\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("the editor's Save of a fusion, opened again", lua_tostring(L, -1));
    lua_close(L);

    /* --- equips with the mod's own cards --------------------------------------- */
    /* An own card is a "cards" entry with an "id": the editor numbers it from the disc's count up
     * (723 here), and mod.json writes it as "test-mod:<key>:1". An equip paired with an own monster
     * goes through the Lua project, the C writer and the file: both are texts there. */
    write_file(path, "{\n"
                     "    \"id\": \"test-mod\",\n"
                     "    \"name\": \"Test\"\n"
                     "}\n");
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
             "(assert(yfm.project.read('test-mod'))), pools) end\n"
             "local function disc_cards(p)\n"
             "    local equip\n"
             "    for card = 1, yfm.cards.count do if p:type_of(card) == p.names.equip_type then equip = equip or card end end\n"
             "    local monster\n"
             "    for card = 1, yfm.cards.count do\n"
             "        if p:type_of(card) ~= p.names.equip_type and p:disc_equips(equip, card) ~= true then monster = monster or card end\n"
             "    end\n"
             "    assert(equip and monster, 'the disc has an Equip and a monster it does not fit')\n"
             "    return equip, monster\n"
             "end\n"
             "local p = open()\n"
             "local equip, monster = disc_cards(p)\n"
             "local own_equip = p:new_card(equip, 'Ding').id\n"
             "local own_monster = p:new_card(monster, 'Dong').id\n"
             "assert(own_equip and own_monster, 'the own cards are made')\n"
             "p:set_equip(own_equip, 3, true)\n"
             "p:set_equip(equip, own_monster, true)\n"
             "assert(p:save(yfm.project.save), 'the save writes')\n"
             "local manifest = yfm.project.read('test-mod')\n"
             "assert(manifest and manifest.equips, 'the file has equips')\n"
             "local saved = manifest.equips\n"
             "assert(#saved == 2, 'two entries: ' .. #saved)\n"
             "local own_card, own_add = 0, 0\n"
             "for _, entry in ipairs(saved) do\n"
             "    if entry.card == 'test-mod:ding:1' then own_card = own_card + 1 end\n"
             "    for _, value in ipairs(entry.add or {}) do if value == 'test-mod:dong:1' then own_add = own_add + 1 end end\n"
             "end\n"
             "assert(own_card == 1, 'the own equip as a card: ' .. own_card)\n"
             "assert(own_add == 1, 'the own monster in one add: ' .. own_add)\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("equips with the mod's own cards", lua_tostring(L, -1));
    lua_close(L);

    /* Opened again, the entries are the file's, and a Save with nothing changed leaves the file as it was. */
    {
        char *mine_was = whole(path), *mine_now;
        snprintf(script, sizeof script,
                 "local folder = '%s'" "\n"
                 "local Project = dofile(folder .. 'project.lua')" "\n"
                 "local Names = dofile(folder .. 'names.lua')" "\n"
                 "local Pools = dofile(folder .. 'pools.lua')" "\n"
                 "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
                 "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
                 "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
                 "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
                 "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
                 "(assert(yfm.project.read('test-mod'))), pools) end\n"
                 "local q = open()\n"
                 "local edits = q:equip_edits()\n"
                 "assert(edits and #edits == 0, 'the saved equips are the file\\'s: ' .. tostring(edits and #edits))\n"
                 "assert(q:save(yfm.project.save), 'a save with nothing changed writes')\n",
                 argv[1]);
        L = luaL_newstate();
        {
            static const luaL_Reg libraries[] = {
                {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
                {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
            };
            for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
                luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
                lua_pop(L, 1);
            }
        }
        lua_getglobal(L, "yfm");
        if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
        lua_pop(L, 1);
        EditorData_Install(L);
        if (luaL_dostring(L, script) != LUA_OK) fail("equips with the mod's own cards, opened again", lua_tostring(L, -1));
        lua_close(L);
        mine_now = whole(path);
        if (!mine_was || !mine_now || strcmp(mine_was, mine_now) != 0)
            fail("equips with the mod's own cards", "the file changed with nothing changed");
        free(mine_was);
        free(mine_now);
    }

    /* One more pair of the own equip: the file's own entry is changed, not added beside (one entry of the card). */
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
             "(assert(yfm.project.read('test-mod'))), pools) end\n"
             "local own = yfm.cards.count + 1 -- the own equip, the first own card\n"
             "local q = open()\n"
             "q:set_equip(own, 2, false) -- a monster equip 4 does not fit\n"
             "assert(q:save(yfm.project.save), 'the save writes')\n"
             "local saved = assert(yfm.project.read('test-mod')).equips\n"
             "assert(saved and #saved == 2, 'the entry is changed, not added: ' .. tostring(saved and #saved))\n"
             "local named = 0\n"
             "for _, entry in ipairs(saved) do if entry.card == 'test-mod:ding:1' then named = named + 1 end end\n"
             "assert(named == 1, 'the own equip has one entry: ' .. named)\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("equips with the mod's own cards, one pair more", lua_tostring(L, -1));
    lua_close(L);

    /* The own equip's pairs taken out and the card removed before one Save: its key is nowhere in the file. */
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
             "(assert(yfm.project.read('test-mod'))), pools) end\n"
             "local own = yfm.cards.count + 1\n"
             "local q = open()\n"
             "local item\n"
             "for _, each in ipairs(q:added_cards()) do if each.id == own then item = each end end\n"
             "assert(item, 'the own equip is an added card')\n"
             /* A rule naming a card keeps it from being removed: the own equip's pairs are put back first. */
             "q:set_equip(own, 3, nil)\n"
             "q:set_equip(own, 2, nil)\n"
             "assert(q:remove_added(item), 'the own card is removed')\n"
             "assert(q:save(yfm.project.save), 'the save writes')\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("equips with the mod's own cards, the card removed", lua_tostring(L, -1));
    lua_close(L);
    {
        char *mine_file = whole(path);
        if (!mine_file || strstr(mine_file, "test-mod:ding:1"))
            fail("equips with the mod's own cards", "the removed card's key is still in the file");
        free(mine_file);
    }

    /* The same session, two Saves: a Save that removed an own equip leaves the project's list as the file's,
     * so the next Save leaves out the right entry (not the one after it). */
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
             "(assert(yfm.project.read('test-mod'))), pools) end\n"
             "local function entries(...)\n"
             "    local out = {}\n"
             "    for _, entry in ipairs(assert(yfm.project.read('test-mod')).equips or {}) do out[#out + 1] = entry.card end\n"
             "    return out\n"
             "end\n"
             "local function is(want, which)\n"
             "    local got = entries()\n"
             "    assert(#got == #want, which .. ': ' .. #got .. ' entries, not ' .. #want)\n"
             "    for i = 1, #want do assert(got[i] == want[i], which .. ': entry ' .. i .. ' is ' .. tostring(got[i]) .. ', not ' .. tostring(want[i])) end\n"
             "end\n"
             "local p = open()\n"
             "local function settled(which, count)\n"
             "    assert(not p:unsaved(), which .. ': the project has nothing unsaved')\n"
             "    assert(#p:equip_edits() == 0, which .. ': no equip edit left: ' .. #p:equip_edits())\n"
             "    assert(#p.equip_items == count, which .. ': the project has ' .. #p.equip_items .. ' entries, not ' .. count)\n"
             "end\n"
             "local a = p:new_card(4, 'Aa')\n"
             "local b = p:new_card(4, 'Bb')\n"
             "assert(a and b, 'the own cards are made')\n"
             "p:set_equip(a.id, 3, true)\n"
             "p:set_equip(b.id, 2, true)\n"
             "assert(p:save(yfm.project.save), 'the first save writes')\n"
             "is({4, 'test-mod:aa:1', 'test-mod:bb:1'}, 'the first save')\n"
             "settled('the first save', 3)\n"
             "p:set_equip(a.id, 3, nil)\n"
             "assert(p:remove_added(a), 'Aa is removed')\n"
             "assert(p:save(yfm.project.save), 'the second save writes')\n"
             "is({4, 'test-mod:bb:1'}, 'the second save')\n"
             "settled('the second save', 2)\n"
             "p:set_equip(b.id, 2, nil)\n"
             "assert(p:remove_added(b), 'Bb is removed')\n"
             "local c = p:new_card(4, 'Cc')\n"
             "assert(c, 'the third own card is made')\n"
             "p:set_equip(c.id, 5, true)\n"
             "assert(p:save(yfm.project.save), 'the third save writes')\n"
             "is({4, 'test-mod:cc:1'}, 'the third save')\n"
             "settled('the third save', 2)\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("equips with the mod's own cards, two saves in one session", lua_tostring(L, -1));
    lua_close(L);

    /* --- rituals with the mod's own cards, saves in one session ---------------- */
    /* Card 10 is the stand-in's Ritual with a recipe. Each own card is an item, and the rules written
     * name it by its text. The entries the file had stay first: n0 of them. */
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
             "(assert(yfm.project.read('test-mod'))), pools) end\n"
             "local function rituals() return assert(yfm.project.read('test-mod')).rituals or {} end\n"
             "local n0 = #rituals()\n"
             "local p = open()\n"
             "local function is(want, which)\n"
             "    local list = rituals()\n"
             "    assert(#list == n0 + #want, which .. ': ' .. #list .. ' entries, not ' .. (n0 + #want))\n"
             "    for i, each in ipairs(want) do\n"
             "        local got, tr = list[n0 + i], {}\n"
             "        for _, t in ipairs(got.tributes or {}) do tr[#tr + 1] = type(t) == 'table' and "
             "'{' .. tostring(t.card) .. ',min_attack=' .. tostring(t.min_attack) .. '}' or tostring(t) end\n"
             "        assert(tostring(got.card) == each[1], which .. ': ' .. i .. ' card ' .. tostring(got.card) .. ', not ' .. each[1])\n"
             "        assert(table.concat(tr, ',') == each[2], which .. ': ' .. i .. ' tributes ' .. table.concat(tr, ',') .. ', not ' .. each[2])\n"
             "        if each[3] == 'null' then\n"
             "            assert(got.result == nil or got.result == false, which .. ': ' .. i .. ' result ' .. tostring(got.result) .. ', not a null')\n"
             "        else assert(tostring(got.result) == each[3], which .. ': ' .. i .. ' result ' .. tostring(got.result) .. ', not ' .. each[3]) end\n"
             "    end\n"
             "end\n"
             "local function settled(which)\n"
             "    assert(not p:unsaved(), which .. ': the project has nothing unsaved')\n"
             "    assert(#p:ritual_edits() == 0, which .. ': no ritual edit left: ' .. #p:ritual_edits())\n"
             "    assert(#(p.ritual_items or {}) == #rituals(), which .. ': the project has ' .. #(p.ritual_items or {}) .. ' entries, not ' .. #rituals())\n"
             "    assert(not open():unsaved(), which .. ': opened again, nothing is unsaved')\n"
             "end\n"
             "local a = p:new_card(10, 'Ra')\n"
             "local b = p:new_card(10, 'Rb')\n"
             "local m = p:new_card(2, 'Rm')\n"
             "assert(a and b and m, 'the own cards are made')\n"
             "p:set_ritual(a.id, {m.id, 3, {card = m.id, min_attack = 100}}, 'field', 5)\n"
             "p:set_ritual(b.id, {3, 5}, 'hand', m.id)\n"
             "assert(p:save(yfm.project.save), 'the first save writes')\n"
             "is({{'test-mod:ra:1', 'test-mod:rm:1,3,{test-mod:rm:1,min_attack=100}', '5'},\n"
             "    {'test-mod:rb:1', '3,5', 'test-mod:rm:1'}}, 'the first save')\n"
             "settled('the first save')\n"
             "p:set_ritual(a.id, nil, nil, 'disc')\n"
             "assert(p:remove_added(a), 'Ra is removed')\n"
             "assert(p:save(yfm.project.save), 'the second save writes')\n"
             "is({{'test-mod:rb:1', '3,5', 'test-mod:rm:1'}}, 'the second save')\n"
             "settled('the second save')\n"
             "p:set_ritual(b.id, nil, nil, 'disc')\n"
             "assert(p:remove_added(b), 'Rb is removed')\n"
             "assert(p:remove_added(m), 'Rm is removed')\n"
             "local c = p:new_card(10, 'Rc')\n"
             "assert(c, 'the fourth own card is made')\n"
             "p:set_ritual(c.id, nil, nil, nil)\n"
             "assert(p:save(yfm.project.save), 'the third save writes')\n"
             "is({{'test-mod:rc:1', '', 'null'}}, 'the third save')\n"
             "settled('the third save')\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("rituals with the mod's own cards, saves in one session", lua_tostring(L, -1));
    lua_close(L);

    /* --- packs, starter and tower with the mod's own cards, saves in one session --- */
    /* A pack, a starter pool and a tower floor name the mod's own cards: the rules files write them by
     * their identity ("test-mod:pa:1"), never as a number above the disc's count. A card the pack and
     * the floor name cannot be removed; taken out of both (a weight and copies of 0) it can, and the
     * saved file has then none of it. */
    write_file(path, "{\n"
                     "    \"id\": \"test-mod\",\n"
                     "    \"name\": \"Test\"\n"
                     "}\n");
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Packs = dofile(folder .. 'pack_rules.lua')" "\n"
             "local Starters = dofile(folder .. 'starters.lua')" "\n"
             "local Tower = dofile(folder .. 'tower_rules.lua')" "\n"
             "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {'S', 'T'}, apply = Pools.apply, edit_for = Pools.edit_for,\n"
             "    same = Pools.same, scaled = Pools.scaled, disc = yfm.pools.disc}\n"
             "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
             "(assert(yfm.project.read('test-mod'))), pools) end\n"
             "-- Every string and number a member of the file has, however deep.\n"
             "local function walk(v, s, n)\n"
             "    if type(v) == 'table' then\n"
             "        for k, e in pairs(v) do walk(k, s, n); walk(e, s, n) end\n"
             "    elseif type(v) == 'string' then s[#s + 1] = v\n"
             "    elseif type(v) == 'number' then n[#n + 1] = v end\n"
             "end\n"
             "local function member(name)\n"
             "    local m = assert(yfm.project.read('test-mod'))\n"
             "    local s, n = {}, {}\n"
             "    walk(m[name], s, n)\n"
             "    return table.concat(s, ' '), n\n"
             "end\n"
             "local function has(t, w) return t:find(w, 1, true) ~= nil end\n"
             "local function ids(rows)\n"
             "    local out = {}\n"
             "    for _, r in ipairs(rows) do out[#out + 1] = tostring(r.id) end\n"
             "    return table.concat(out, ',')\n"
             "end\n"
             "local p = open()\n"
             "local a = p:new_card(4, 'Pa')\n"
             "local b = p:new_card(2, 'Pb')\n"
             "assert(a and b, 'the own cards are made')\n"
             "local pat = Packs.add(p)\n"
             "Packs.set_card(p, pat, Packs.tiers(p, Packs.list(p)[pat])[1], a.id, 2)\n"
             "Packs.set_card(p, pat, Packs.tiers(p, Packs.list(p)[pat])[1], 1, 1)\n"
             "local sat = Starters.add(p, 'pool')\n"
             "Starters.set_card(p, 'pool', sat, b.id, 3)\n"
             "local fat = Tower.add(p)\n"
             "Tower.set_copies(p, fat, a.id, 2)\n"
             "Tower.set_reward_card(p, fat, b.id, true)\n"
             "assert(p:save(yfm.project.save), 'save 1 writes')\n"
             "assert(not p:unsaved(), 'save 1: unsaved')\n"
             "for _, name in ipairs({'packs', 'starter_pools', 'tower'}) do\n"
             "    local _, n = member(name)\n"
             "    for _, v in ipairs(n) do assert(v <= yfm.cards.count, 'save 1: ' .. name .. ' has ' .. v .. ', above ' .. yfm.cards.count) end\n"
             "end\n"
             "local t = member('packs')\n"
             "assert(has(t, 'test-mod:pa:1'), 'save 1: packs ' .. t .. ' lacks test-mod:pa:1')\n"
             "t = member('starter_pools')\n"
             "assert(has(t, 'test-mod:pb:1'), 'save 1: starter_pools ' .. t .. ' lacks test-mod:pb:1')\n"
             "t = member('tower')\n"
             "assert(has(t, 'test-mod:pa:1') and has(t, 'test-mod:pb:1'), 'save 1: tower ' .. t .. ' lacks one')\n"
             "local q = open()\n"
             "assert(not q:unsaved(), 'opened: unsaved')\n"
             "local c = ids(Packs.cards(q, Packs.tiers(q, Packs.list(q)[pat])[1].cards))\n"
             "assert(has(c, tostring(a.id)), 'opened: pack has ' .. c .. ', not ' .. a.id)\n"
             "c = ids(Starters.cards(q, 'pool', Starters.list(q, 'pool')[sat]))\n"
             "assert(has(c, tostring(b.id)), 'opened: starter has ' .. c .. ', not ' .. b.id)\n"
             "c = ids(Tower.deck(q, Tower.floors(q)[fat]))\n"
             "assert(has(c, tostring(a.id)), 'opened: floor has ' .. c .. ', not ' .. a.id)\n"
             "local _, r = Tower.reward(q, Tower.floors(q)[fat])\n"
             "c = ids(r)\n"
             "assert(has(c, tostring(b.id)), 'opened: reward has ' .. c .. ', not ' .. b.id)\n"
             "local done = p:remove_added(a)\n"
             "assert(not done, 'still named: remove_added gave ' .. tostring(done))\n"
             "Packs.set_card(p, pat, Packs.tiers(p, Packs.list(p)[pat])[1], a.id, 0)\n"
             "Tower.set_copies(p, fat, a.id, 0)\n"
             "done = p:remove_added(a)\n"
             "assert(done, 'taken out: remove_added gave ' .. tostring(done))\n"
             "assert(p:save(yfm.project.save), 'save 2 writes')\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK)
        fail("packs, starter and tower with the mod's own cards, saves in one session", lua_tostring(L, -1));
    lua_close(L);
    {
        char *mine_file = whole(path);
        if (!mine_file) fail("the file after the second Save", "it is gone");
        else {
            if (strstr(mine_file, "test-mod:pa:1")) fail("the second Save", "the removed card's text is still in the file");
            if (!strstr(mine_file, "test-mod:pb:1")) fail("the second Save", "the other card's text is gone");
        }
        free(mine_file);
    }

    /* A ritual's card that is no card: add_ritual_value writes a card's place as a text of the mod's own
     * cards, and with none an id above the disc's is refused -- as a plain tribute, a condition's
     * "card" and the result. A condition's other values are not cards: they go as they are. */
    write_file(path, "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\"\n}\n");
    {
        char *before = whole(path), *after;
        L = luaL_newstate();
        {
            static const luaL_Reg libraries[] = {
                {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
                {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
            };
            for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
                luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
                lua_pop(L, 1);
            }
        }
        lua_getglobal(L, "yfm");
        if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
        lua_pop(L, 1);
        EditorData_Install(L);
        if (luaL_dostring(L,
                "local function attempt(rule)\n"
                "    local ok, why = pcall(yfm.project.save, 'test-mod', 'Test', {}, {}, {}, {}, {rule}, {}, {}, {},\n"
                "        nil, nil, nil)\n"
                "    return ok, tostring(why)\n"
                "end\n"
                "local ok, why = attempt({card = 10, tributes = {900}, result = 5})\n"
                "assert(not ok and why:find('not a card'), 'a tribute that is no card is refused: ' .. why)\n"
                "local ok2, why2 = attempt({card = 10, tributes = {{card = 900}}, result = 5})\n"
                "assert(not ok2 and why2:find('not a card'), 'a condition\\'s card that is no card is refused: ' .. why2)\n"
                "local ok3, why3 = attempt({card = 10, tributes = {3}, result = 900})\n"
                "assert(not ok3 and why3:find('not a card'), 'a result that is no card is refused: ' .. why3)\n") != LUA_OK)
            fail("a ritual's card that is no card", lua_tostring(L, -1));
        lua_close(L);
        after = whole(path);
        if (!before || !after || strcmp(before, after) != 0)
            fail("a ritual's card that is no card", "the file changed though the Saves failed");
        free(before);
        free(after);
    }
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L,
            "local ok, why = yfm.project.save('test-mod', 'Test', {}, {}, {}, {},\n"
            "    {{card = 10, tributes = {{min_attack = 900}}, result = 5}}, {}, {}, {}, nil, nil, nil)\n"
            "assert(ok, 'a number in a condition is no card, and is taken: ' .. tostring(why))\n"
            "local list = assert(yfm.project.read('test-mod')).rituals\n"
            "assert(list and #list == 1 and list[1].tributes[1].min_attack == 900,\n"
            "       'the condition is written as it was')") != LUA_OK)
        fail("a ritual's condition that is no card", lua_tostring(L, -1));
    lua_close(L);

    /* --- fusions with the mod's own card --------------------------------------- */
    /* A mod's own card is a "cards" entry with an "id": the editor numbers it from the disc's count up
     * (723 here), and mod.json writes it as "test-mod:ding:1". A fusion of it goes through the Lua
     * project, the C writer and the file, and comes back the same. */
    write_file(path, "{\n"
                     "    \"id\": \"test-mod\",\n"
                     "    \"name\": \"Test\",\n"
                     "    \"cards\": [\n"
                     "        {\"copy\": 7, \"id\": \"ding\", \"name\": \"Ding\"}\n"
                     "    ]\n"
                     "}\n");
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
             "(assert(yfm.project.read('test-mod'))), pools) end\n"
             "local own = yfm.cards.count + 1 -- the editor numbers the mod's own cards from the disc's up\n"
             "local p = open()\n"
             "p:set_fusion(own, 5, 9)\n"
             "p:set_fusion(1, 2, own)\n"
             "assert(p:save(yfm.project.save), 'the save writes')\n"
             "local saved = yfm.project.read('test-mod').fusions\n"
             "assert(#saved == 2, 'two rules: ' .. #saved)\n"
             "assert(saved[1].with[1] == 5 and saved[1].with[2] == 'test-mod:ding:1' and saved[1].result == 9,\n"
             "       'the own card as a material: ' .. tostring(saved[1].with[2]))\n"
             "assert(saved[2].with[1] == 1 and saved[2].with[2] == 2 and saved[2].result == 'test-mod:ding:1',\n"
             "       'the own card as a result: ' .. tostring(saved[2].result))\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("a fusion with the mod's own card", lua_tostring(L, -1));
    lua_close(L);

    /* Opened again, the rules are the file's, and a Save with nothing changed leaves the file as it was. */
    {
        char *before = whole(path), *after;
        snprintf(script, sizeof script,
                 "local folder = '%s'" "\n"
                 "local Project = dofile(folder .. 'project.lua')" "\n"
                 "local Names = dofile(folder .. 'names.lua')" "\n"
                 "local Pools = dofile(folder .. 'pools.lua')" "\n"
                 "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
                 "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
                 "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
                 "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
                 "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
                 "(assert(yfm.project.read('test-mod'))), pools) end\n"
                 "local q = open()\n"
                 "assert(#q:fusion_edits() == 0, 'the saved rules are the file\\'s')\n"
                 "assert(q:save(yfm.project.save), 'a save with nothing changed writes')\n",
                 argv[1]);
        L = luaL_newstate();
        {
            static const luaL_Reg libraries[] = {
                {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
                {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
            };
            for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
                luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
                lua_pop(L, 1);
            }
        }
        lua_getglobal(L, "yfm");
        if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
        lua_pop(L, 1);
        EditorData_Install(L);
        if (luaL_dostring(L, script) != LUA_OK) fail("a fusion with the mod's own card, opened again", lua_tostring(L, -1));
        lua_close(L);
        after = whole(path);
        if (!before || !after || strcmp(before, after) != 0) fail("a fusion with the mod's own card", "the file changed with nothing changed");
        free(before);
        free(after);
    }

    /* A rule of the own card set to another result: the file has it once. */
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
             "(assert(yfm.project.read('test-mod'))), pools) end\n"
             "local own = yfm.cards.count + 1\n"
             "local p = open()\n"
             "p:set_fusion(5, own, 12)\n"
             "assert(p:save(yfm.project.save), 'the save writes')\n"
             "local count = 0\n"
             "for _, rule in ipairs(yfm.project.read('test-mod').fusions) do\n"
             "    if rule.with and rule.with[1] == 5 and rule.with[2] == 'test-mod:ding:1' then count = count + 1 end\n"
             "end\n"
             "assert(count == 1, 'the rule is in the file once: ' .. count)\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("a fusion with the mod's own card, changed", lua_tostring(L, -1));
    lua_close(L);

    /* A new card made in the same Save, used as a material: the second own card, written as its text. */
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
             "(assert(yfm.project.read('test-mod'))), pools) end\n"
             "local own = yfm.cards.count + 1\n"
             "Project.Added = dofile(folder .. 'added_cards.lua')\n"
             "local p = open()\n"
             "local dong = p:new_card(1, 'Dong')\n"
             "assert(dong, 'a new card is made')\n"
             "p:set_fusion(6, own + 1, 7)\n"
             "assert(p:save(yfm.project.save), 'the save writes')\n"
             "local found = false\n"
             "for _, rule in ipairs(yfm.project.read('test-mod').fusions) do\n"
             "    if rule.with and rule.with[1] == 6 and rule.with[2] == 'test-mod:dong:1' then found = true end\n"
             "end\n"
             "assert(found, 'the new card is a material')\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("a fusion with a new own card", lua_tostring(L, -1));
    lua_close(L);

    /* --- fusions with the mod's own card: taking one out ---------------------- */
    /* Each of these is one Save, from a file that has the own card and a rule of it, then the file read.
     * The screen's "Take out" is set_fusion(a, b, nil) (editor/fusions.lua). */
    {
        static const struct {
            const char *what, *manifest, *body, *check;
        } cases[] = {
            { "a rule with the own card taken away",
              "{\n    \"id\": \"test-mod\",\n    \"cards\": [{\"copy\": 7, \"id\": \"ding\"}],\n"
              "    \"fusions\": [{\"with\": [\"test-mod:ding:1\", 5], \"result\": 9}]\n}\n",
              "p:set_fusion(own, 5, 'disc')\n",
              "local left = false\n"
              "for _, rule in ipairs(assert(yfm.project.read('test-mod')).fusions or {}) do\n"
              "    if rule.with and rule.result == 9 and (rule.with[1] == 'test-mod:ding:1' or rule.with[2] == 'test-mod:ding:1')\n"
              "       and (rule.with[1] == 5 or rule.with[2] == 5) then left = true end\n"
              "end\n"
              "assert(not left, 'no rule of the file makes 9 of them any more')\n" },
            { "a rule taken away and its card removed",
              "{\n    \"id\": \"test-mod\",\n    \"cards\": [{\"copy\": 7, \"id\": \"ding\"}],\n"
              "    \"fusions\": [{\"with\": [\"test-mod:ding:1\", 5], \"result\": 9}]\n}\n",
              "p:set_fusion(own, 5, 'disc')\n"
              "local card = nil\n"
              "for _, each in ipairs(p:added_cards()) do if each.key == 'ding' then card = each end end\n"
              "assert(card and p:remove_added(card), 'the own card is removed')\n",
              "local text = assert(yfm.project.read('test-mod'))\n"
              "assert(not text.cards or #text.cards == 0 or text.cards[1].id ~= 'ding', '\"ding\" is no card any more')\n"
              "local left = false\n"
              "for _, rule in ipairs(text.fusions or {}) do\n"
              "    if rule.with and (rule.with[1] == 'test-mod:ding:1' or rule.with[2] == 'test-mod:ding:1') then left = true end\n"
              "    if rule.remove == 'test-mod:ding:1' then left = true end\n"
              "end\n"
              "assert(not left, '\"ding\" is nowhere in the file')\n" },
            { "a rule with the own card as its result taken away",
              "{\n    \"id\": \"test-mod\",\n    \"cards\": [{\"copy\": 7, \"id\": \"ding\"}],\n"
              "    \"fusions\": [{\"with\": [1, 5], \"result\": \"test-mod:ding:1\"}]\n}\n",
              "p:set_fusion(1, 5, 'disc')\n",
              "local left = false\n"
              "for _, rule in ipairs(assert(yfm.project.read('test-mod')).fusions or {}) do\n"
              "    if rule.with and rule.with[1] == 1 and rule.with[2] == 5 and rule.result == 'test-mod:ding:1' then left = true end\n"
              "end\n"
              "assert(not left, 'the rule of [1, 5] making the own card is gone')\n" },
            { "a rule with the own card forbidden",
              "{\n    \"id\": \"test-mod\",\n    \"cards\": [{\"copy\": 7, \"id\": \"ding\"}],\n"
              "    \"fusions\": [{\"with\": [\"test-mod:ding:1\", 5], \"result\": 9}]\n}\n",
              "p:set_fusion(own, 5, nil)\n",
              "local n = 0\n"
              "for _, rule in ipairs(assert(yfm.project.read('test-mod')).fusions or {}) do\n"
              "    if rule.with then n = n + 1 end\n"
              "end\n"
              "assert(n == 1, 'one rule with a pair: ' .. n)\n" }
        };
        for (size_t c = 0; c < sizeof cases / sizeof cases[0]; c++) {
            char *before;
            write_file(path, cases[c].manifest);
            before = whole(path);
            snprintf(script, sizeof script,
                     "local folder = '%s'" "\n"
                     "local Project = dofile(folder .. 'project.lua')" "\n"
                     "local Names = dofile(folder .. 'names.lua')" "\n"
                     "local Pools = dofile(folder .. 'pools.lua')" "\n"
                     "Project.Added = dofile(folder .. 'added_cards.lua')" "\n"
                     "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
                     "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
                     "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
                     "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
                     "(assert(yfm.project.read('test-mod'))), pools) end\n"
                     "local own = yfm.cards.count + 1\n"
                     "local p = open()\n"
                     "%s"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "%s",
                     argv[1], cases[c].body, cases[c].check);
            L = luaL_newstate();
            {
                static const luaL_Reg libraries[] = {
                    {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
                    {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
                };
                for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
                    luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
                    lua_pop(L, 1);
                }
            }
            lua_getglobal(L, "yfm");
            if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
            lua_pop(L, 1);
            EditorData_Install(L);
            if (luaL_dostring(L, script) != LUA_OK) fail(cases[c].what, lua_tostring(L, -1));
            lua_close(L);
            free(before);
        }
        /* The forbidden pair's text, as the file's other checks of a text do: exactly once. */
        {
            const char *wanted = "{\"with\": [5, \"test-mod:ding:1\"], \"result\": null}";
            char *text = whole(path), *at;
            int count = 0;
            for (at = text; text && (at = strstr(at, wanted)) != NULL; at++) count++;
            if (!text || count != 1) fail("a rule with the own card forbidden", text ? text : "the file cannot be read");
            free(text);
        }
    }

    /* --- decks: the editor's decks through the real writer --------------------- */
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local manifest = yfm.project.read('test-mod')\n"
             "assert(manifest, 'the mod.json is read')\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local p = Project.new(yfm.cards, Names, \"test-mod\", \"Test\", manifest, pools)\n"
             "p:set_weight(1, \"deck\", 1, 64)\n"
             "assert(p:deck_changed(1), \"the deck is changed by the edit\")\n"
             "assert(p:unsaved(), \"the deck change is unsaved\")\n"
             "local ok, why = p:save(yfm.project.save)\n"
             "assert(ok, \"the save writes: \" .. tostring(why))\n"
             "assert(not p:unsaved(), \"nothing is unsaved after the deck is saved\")\n"
             "local again = Project.new(yfm.cards, Names, \"test-mod\", \"Test\", yfm.project.read('test-mod'), pools)\n"
             "assert(not again:unsaved(), \"nor when the saved mod is opened again\")\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("the editor's Save of a deck", lua_tostring(L, -1));
    lua_close(L);

    /* --- drops: a name the running game also gives another duelist ------------ */
    /* "my-mod:dark" is a mod's unnamed copy of Simon Muran (the game shows Simon Muran's name for
     * it), and the file has drops for it, as the Duelists tab tells modders to write them. Editing
     * STOCK Simon Muran's drops must not write into that entry. */
    {
        char pool_folder[4096], pool_path[4096];
        snprintf(pool_folder, sizeof pool_folder, "%.4000s/pool-mod", mods);
        snprintf(pool_path, sizeof pool_path, "%.4000s/mod.json", pool_folder);
        remove(pool_path);
        mkdir(pool_folder, 0777);
        if (pool_session(argc, argv, "drops: a mod's unnamed copy is not the stock duelist", pool_path,
                         "{\n"
                         "    \"id\": \"pool-mod\",\n"
                         "    \"name\": \"Pool\",\n"
                         "    \"drops\": {\n"
                         "        \"my-mod:dark\": {\"pow\": {\"3\": 100}},\n"
                         "        \"Simon Muran\": {\"pow\": {\"4\": 200}}\n"
                         "    }\n"
                         "}\n",
                         "pool-mod",
                         "local p = open()\n"
                         "p:set_weight(1, 'pow', 5, 300)\n"
                         "assert(p:save(yfm.project.save), 'the save writes')\n"
                         "local again = yfm.project.read('pool-mod')\n"
                         "assert(same(again.drops['my-mod:dark'], {pow = {['3'] = 100}}),\n"
                         "       'the mod duelist entry is the file: ' .. names_of(again.drops['my-mod:dark']))\n"
                         "local stock = again.drops['Simon Muran']\n"
                         "assert(count_of(again.drops, 'Simon Muran') == 1, 'one stock entry: ' .. names_of(again.drops))\n"
                         "assert(stock and stock.pow['Card 5'] == 300, 'the stock entry has the edit: ' .. names_of(stock or {}))\n"
                         "local q = open()\n"
                         "assert(q:pool(1, 'pow')[5] == 300, 're-opened: the edit is shown')\n")) {
            /* nothing else: the script's asserts are the checks */
        }
    }

    /* --- duelists: a renamed stock duelist keeps its own entry ----------------- */
    {
        char pool_folder[4096], pool_path[4096];
        snprintf(pool_folder, sizeof pool_folder, "%.4000s/rename-mod", mods);
        snprintf(pool_path, sizeof pool_path, "%.4000s/mod.json", pool_folder);
        remove(pool_path);
        mkdir(pool_folder, 0777);
        if (pool_session(argc, argv, "drops: a renamed stock duelist keeps its own entry", pool_path,
                         "{\n"
                         "    \"id\": \"rename-mod\",\n"
                         "    \"name\": \"Rename\",\n"
                         "    \"drops\": {\"Teana\": {\"pow\": {\"3\": 100}}}\n"
                         "}\n",
                         "rename-mod",
                         "local p = open()\n"
                         "p:set_weight(2, 'pow', 4, 200)\n"
                         "assert(p:save(yfm.project.save), 'the save writes')\n"
                         "local again = yfm.project.read('rename-mod')\n"
                         "assert(count_of(again.drops, 'Teana') == 1, 'one entry, not a second one: ' .. names_of(again.drops))\n"
                         "assert(count_of(again.drops.Teana.pow, 'Card 4') == 1,\n"
                         "       'the file entry is still there: ' .. names_of(again.drops.Teana.pow))\n"
                         "local q = open()\n"
                         "assert(q:pool(2, 'pow')[4] == 200 and q:pool(2, 'pow')[3] == 1848,\n"
                         "       're-opened: the edit is shown, over what the file had')\n"
                         "assert(count_of(q.drop_pools, '2/pow') == 0, 'and it is the file\\'s, not written again')\n")) {
            /* nothing else: the script's asserts are the checks */
        }
    }

    /* --- drops: one entry per duelist, not one per edited pool ----------------- */
    /* Simon Muran is not in the file: pow, bcd and tec in one Save are one entry, not three. */
    {
        char pool_folder[4096], pool_path[4096];
        snprintf(pool_folder, sizeof pool_folder, "%.4000s/once-mod", mods);
        snprintf(pool_path, sizeof pool_path, "%.4000s/mod.json", pool_folder);
        remove(pool_path);
        mkdir(pool_folder, 0777);
        if (pool_session(argc, argv, "drops: three pools of a duelist not in the file are one entry", pool_path,
                         "{\n    \"id\": \"once-mod\",\n    \"name\": \"Once\",\n    \"drops\": {\"Teana\": {\"pow\": {\"3\": 100}}}\n}\n",
                         "once-mod",
                         "local p = open()\n"
                         "p:set_weight(1, 'pow', 3, 300)\n"
                         "p:set_weight(1, 'bcd', 3, 300)\n"
                         "p:set_weight(1, 'tec', 3, 300)\n"
                         "assert(p:save(yfm.project.save), 'the save writes')\n"
                         "local again = yfm.project.read('once-mod')\n"
                         "assert(count_of(again.drops, 'Simon Muran') == 1,\n"
                         "       'one entry of Simon Muran: ' .. names_of(again.drops))\n"
                         "local mine = again.drops['Simon Muran']\n"
                         "assert(mine.pow and mine.bcd and mine.tec, 'with its three pools: ' .. names_of(mine))\n"
                         "assert(same(again.drops.Teana, {pow = {['3'] = 100}}), 'and Teana is the file\\'s')\n")) {
            /* nothing else: the script's asserts are the checks */
        }
    }
    /* Simon Muran is in the file: pow, bcd and tec in one Save are still one entry, and its other
     * entries and keys stay byte for byte. A deck in the same Save is another table. */
    {
        char pool_folder[4096], pool_path[4096];
        snprintf(pool_folder, sizeof pool_folder, "%.4000s/once2-mod", mods);
        snprintf(pool_path, sizeof pool_path, "%.4000s/mod.json", pool_folder);
        remove(pool_path);
        mkdir(pool_folder, 0777);
        if (pool_session(argc, argv, "drops: three pools of a duelist in the file are one entry", pool_path,
                         "{\n"
                         "    \"id\": \"once2-mod\",\n"
                         "    \"name\": \"Once2\",\n"
                         "    \"extra\": 7,\n"
                         "    \"drops\": {\n"
                         "        \"Simon Muran\": {\"pow\": {\"4\": 200}, \"bcd\": {\"4\": 200}, \"tec\": {\"4\": 200}},\n"
                         "        \"Teana\": {\"pow\": {\"3\": 100}}\n"
                         "    },\n"
                         "    \"decks\": {\"Teana\": {\"3\": 64}}\n"
                         "}\n",
                         "once2-mod",
                         "local p = open()\n"
                         "p:set_weight(1, 'pow', 5, 300)\n"
                         "p:set_weight(1, 'bcd', 5, 300)\n"
                         "p:set_weight(1, 'tec', 5, 300)\n"
                         "p:set_weight(2, 'deck', 5, 64)\n" /* the disc's 16 cards stay over 14 */
                         "assert(p:save(yfm.project.save), 'the save writes')\n"
                         "local again = yfm.project.read('once2-mod')\n"
                         "assert(count_of(again.drops, 'Simon Muran') == 1,\n"
                         "       'one entry of Simon Muran: ' .. names_of(again.drops))\n"
                         "local stock = again.drops['Simon Muran']\n"
                         "assert(next(stock.pow) and next(stock.bcd) and next(stock.tec), 'its pools kept: ' .. names_of(stock))\n"
                         "assert(next(stock.pow) and next(stock.bcd) and next(stock.tec), 'each with the edit')\n"
                         "assert(same(again.drops.Teana, {pow = {['3'] = 100}}), 'Teana is the file\\'s')\n"
                         "assert(again.decks.Teana['3'] == 64, 'the deck\\'s file entry is there')\n"
                         "assert(again.extra == 7, 'the other keys are the file\\'s')\n"
                         "local q = open()\n"
                         "assert(not q:unsaved(), 're-opened: nothing is unsaved')\n")) {
            /* nothing else: the script's asserts are the checks */
        }
    }
    /* A file the editor already wrote a duplicated key into: the game applies every member in order, so
     * the editor reads every copy (__again, editor_data.c push_json), and an edited pool is written in the
     * last one and taken out of the others. A duplicated key of a duelist not edited stays byte for byte. */
    {
        char pool_folder[4096], pool_path[4096];
        snprintf(pool_folder, sizeof pool_folder, "%.4000s/dup-mod", mods);
        snprintf(pool_path, sizeof pool_path, "%.4000s/mod.json", pool_folder);
        remove(pool_path);
        mkdir(pool_folder, 0777);
        if (pool_session(argc, argv, "drops: a duplicated key, edited, saved, re-opened, edited again", pool_path,
                         "{\n"
                         "    \"id\": \"dup-mod\",\n"
                         "    \"name\": \"Dup\",\n"
                         "    \"drops\": {\n"
                         "        \"Simon Muran\": {\"pow\": {\"3\": 300}, \"bcd\": {\"4\": 200}},\n"
                         "        \"Teana\": {\"pow\": {\"3\": 100}},\n"
                         "        \"Simon Muran\": {\"tec\": {\"6\": 500}},\n"
                         "        \"Jono\": {\"pow\": {\"3\": 100}},\n"
                         "        \"Jono\": {\"pow\": {\"4\": 100}}\n"
                         "    }\n"
                         "}\n",
                         "dup-mod",
                         "local p = open()\n"
                         "assert(p:pool(1, 'tec')[6] == 500, 'the second copy is read too')\n"
                         "local function copies(drops, name)\n"
                         "    local out = {}\n"
                         "    for _, member in ipairs(p:members_in_order(drops)) do\n"
                         "        if member[1] == name then out[#out + 1] = member[2] end\n"
                         "    end\n"
                         "    return out\n"
                         "end\n"
                         "local function weight(pool, card) return pool[tostring(card)] or pool['Card ' .. card] end\n"
                         "p:set_weight(1, 'pow', 7, 400)\n"
                         "local shown = p:pool(1, 'pow')\n"
                         "assert(p:save(yfm.project.save), 'the save writes')\n"
                         "local drops = yfm.project.read('dup-mod').drops\n"
                         "local simon = copies(drops, 'Simon Muran')\n"
                         "assert(#simon == 2, 'both copies stay: ' .. names_of(drops))\n"
                         "assert(simon[1].pow == nil and weight(simon[1].bcd, 4) == 200, 'the first one less its pow')\n"
                         "assert(weight(simon[2].pow, 7) == 400 and weight(simon[2].tec, 6) == 500, 'the last one has the edit')\n"
                         "assert(#copies(drops, 'Jono') == 2, 'a duplicated key not edited is the file\\'s: ' .. names_of(drops))\n"
                         "local q = open()\n"
                         "assert(q.pools.same(q:pool(1, 'pow'), shown), 're-opened: the pool is the one shown')\n"
                         "q:set_weight(1, 'pow', 8, 400)\n"
                         "shown = q:pool(1, 'pow')\n"
                         "assert(q:save(yfm.project.save), 'the second save writes')\n"
                         "simon = copies(yfm.project.read('dup-mod').drops, 'Simon Muran')\n"
                         "assert(#simon == 2 and simon[1].pow == nil and weight(simon[2].pow, 8) == 400, 'with the second edit')\n"
                         "assert(q.pools.same(open():pool(1, 'pow'), shown), 're-opened again: the pool is the one shown')\n")) {
            /* nothing else: the script's asserts are the checks */
        }
    }

    /* --- drops: a later copy keeps what the editor does not write ------------- */
    /* The same pool in both copies: the editor writes pow, so both copies' pow goes and one entry
     * has the result; the second's bcd, a pool it does not write, stays. Then a third copy and an
     * "all" between them: everything not edited stays byte for byte, in the file's order. */
    {
        char pool_folder[4096], pool_path[4096];
        snprintf(pool_folder, sizeof pool_folder, "%.4000s/dup2-mod", mods);
        snprintf(pool_path, sizeof pool_path, "%.4000s/mod.json", pool_folder);
        remove(pool_path);
        mkdir(pool_folder, 0777);
        if (pool_session(argc, argv, "drops: a later copy keeps the pools not written", pool_path,
                         "{\n"
                         "    \"id\": \"dup2-mod\",\n"
                         "    \"name\": \"Dup2\",\n"
                         "    \"drops\": {\n"
                         "        \"Teana\": {\"pow\": {\"2\": 100}},\n"
                         "        \"Simon Muran\": {\"pow\": {\"3\": 300}},\n"
                         "        \"Simon Muran\": {\"pow\": {\"4\": 100}, \"bcd\": {\"5\": 500}},\n"
                         "        \"Simon Muran\": {\"tec\": {\"6\": 600}},\n"
                         "        \"Jono\": {\"pow\": {\"2\": 100}},\n"
                         "        \"all\": {\"pow\": {\"7\": 700}},\n"
                         "        \"Jono\": {\"tec\": {\"8\": 800}}\n"
                         "    }\n"
                         "}\n",
                         "dup2-mod",
                         "local p = open()\n"
                         "p:set_weight(1, 'pow', 9, 400)\n"
                         "local before = {}\n"
                         "for _, pool in ipairs({'pow', 'bcd', 'tec'}) do before[pool] = p:pool(1, pool) end\n"
                         "assert(p:save(yfm.project.save), 'the save writes')\n"
                         "local again = yfm.project.read('dup2-mod')\n"
                         "-- The edit is in the last copy, which goes after the \"all\" that would apply over\n"
                         "-- it; the first copy had only a pow, so it is gone; the second keeps its bcd.\n"
                         "assert(names_of(again.drops) == 'Teana,Simon Muran,Jono,all,Jono,Simon Muran',\n"
                         "       'the order: ' .. names_of(again.drops))\n"
                         "assert(again.drops.Teana.pow['2'] == 100, 'Teana is the file\\'s')\n"
                         "local members = p:members_in_order(again.drops)\n"
                         "assert(same(members[2][2], {bcd = {['5'] = 500}}), 'the second copy keeps its bcd alone')\n"
                         "assert(members[6][2].pow and members[6][2].tec, 'the last one has its tec, and the edit')\n"
                         "assert(same(members[3][2], {pow = {['2'] = 100}}) and same(members[5][2], {tec = {['8'] = 800}}),\n"
                         "       'Jono keeps both copies')\n"
                         "local written = open()\n"
                         "for _, pool in ipairs({'pow', 'bcd', 'tec'}) do\n"
                         "    assert(p.pools.same(written:pool(1, pool), before[pool]), 're-opened: ' .. pool .. ' is the one shown')\n"
                         "end\n")) {
            /* nothing else: the script's asserts are the checks */
        }
    }

    /* --- drops: a written key is a number as both sides read it ---------------- */
    /* "1e300" is a double no int can hold: the range is checked before any cast. Each key: what
     * editor/project.lua's opponent_of says, and whether the C writer matched the entry (it has
     * the edit and no second entry was added). They must agree. */
    {
        static const char *const keys[] = {"07", " 5", "1.0", "0x1", "1e300", NULL};
        int k;
        for (k = 0; keys[k]; k++) {
            char pool_folder[4096], pool_path[4096], manifest[512], what[256], body[2048];
            snprintf(pool_folder, sizeof pool_folder, "%.4000s/num%d-mod", mods, k);
            snprintf(pool_path, sizeof pool_path, "%.4000s/mod.json", pool_folder);
            remove(pool_path);
            mkdir(pool_folder, 0777);
            snprintf(manifest, sizeof manifest,
                     "{\"id\": \"num%d-mod\", \"name\": \"Num\", \"drops\": {\"%s\": {\"pow\": {\"3\": 100}}}}\n",
                     k, keys[k]);
            snprintf(what, sizeof what, "a key read as a number: \"%s\"", keys[k]);
            snprintf(body, sizeof body,
                     "local p = open()\n"
                     "local lua_answer = p:opponent_of('%s')\n"
                     "p:set_weight(1, 'pow', 4, 200)\n"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "local again = yfm.project.read('num%d-mod')\n"
                     "-- What the C writer read the key as: the entry it edited is the one before its own\n"
                     "-- (the file's key is kept, only its pools change), and a fresh open matches a later\n"
                     "-- entry too, so the position, not the matching, is the answer.\n"
                     "local order = getmetatable(again.drops).__order\n"
                     "-- One entry: the file's was edited in place (its key kept). Two: a second one was\n"
                     "-- added for Simon Muran.\n"
                     "local c_answer = #order == 1\n"
                     "print(string.format('%%-8s lua=%%-5s c=%%s', '%s', tostring(lua_answer), tostring(c_answer)))\n"
                     "assert((lua_answer == 1) == c_answer, 'the two agree on %s')\n"
                     "assert(not p:unsaved(), 'nothing unsaved')\n",
                     keys[k], k, keys[k], keys[k]);
            pool_session(argc, argv, what, pool_path, manifest, pool_folder + strlen(mods) + 1, body);
        }
    }

    /* --- drops: what the screen shows, the file and a fresh open agree --------- */
    /* No duplicated key: open, edit one weight of a pool, Save, and compare the screen's pool with
     * a fresh Project's; then a second card of the same pool in the same session, Save, compare
     * again. A file pool, one the file has not, a deck, and an "all" entry before and after. */
    {
        static const struct { const char *name, *manifest; } cases[] = {
            {"a pool the file has",
             "{\"id\": \"round-mod\", \"name\": \"Round\", \"drops\": {\"Simon Muran\": {\"pow\": {\"3\": 100}}, \"Teana\": {\"bcd\": {\"2\": 50}}}}\n"},
            {"a pool the file has not",
             "{\"id\": \"round-mod\", \"name\": \"Round\", \"drops\": {\"Teana\": {\"bcd\": {\"2\": 50}}}}\n"},
            {"a deck",
             "{\"id\": \"round-mod\", \"name\": \"Round\", \"decks\": {\"Teana\": {\"3\": 64}}}\n"},
            {"an \"all\" entry before",
             "{\"id\": \"round-mod\", \"name\": \"Round\", \"drops\": {\"all\": {\"pow\": {\"6\": 300}}, \"Simon Muran\": {\"pow\": {\"3\": 100}}}}\n"},
            {"an \"all\" entry after",
             "{\"id\": \"round-mod\", \"name\": \"Round\", \"drops\": {\"Simon Muran\": {\"pow\": {\"3\": 100}}, \"all\": {\"pow\": {\"6\": 300}}}}\n"},
        };
        size_t c;
        for (c = 0; c < sizeof cases / sizeof cases[0]; c++) {
            char pool_folder[4096], pool_path[4096];
            const char *pool = strstr(cases[c].name, "deck") ? "deck" : "pow";
            snprintf(pool_folder, sizeof pool_folder, "%.4000s/round-mod", mods);
            snprintf(pool_path, sizeof pool_path, "%.4000s/mod.json", pool_folder);
            remove(pool_path);
            mkdir(pool_folder, 0777);
            char body[4096];
            snprintf(body, sizeof body,
                     "local p = open()\n"
                     "-- The screen's pool, and a fresh Project's over the saved file: they must be the same.\n"
                     "local function compare(what, opponent, pool)\n"
                     "    local shown = p:pool(opponent, pool)\n"
                     "    local reopened = open():pool(opponent, pool)\n"
                     "    local agree = same(shown, reopened)\n"
                     "    print(what .. ': screen=' .. dump(shown) .. ' file=' .. dump(reopened) ..\n"
                     "          (agree and ' agree' or ' DIFFER'))\n"
                     "    assert(agree, what .. ': the screen and a fresh open differ')\n"
                     "end\n"
                     "p:set_weight(1, '%s', 5, 400)\n"
                     "assert(p:save(yfm.project.save), 'the first save writes')\n"
                     "compare('after save 1', 1, '%s')\n"
                     "p:set_weight(1, '%s', 6, 400)\n"
                     "assert(p:save(yfm.project.save), 'the second save writes')\n"
                     "compare('after save 2', 1, '%s')\n"
                     "assert(not p:unsaved(), 'nothing unsaved')\n", pool, pool, pool, pool);
            pool_session(argc, argv, cases[c].name, pool_path, cases[c].manifest, "round-mod", body);
        }
    }

    /* --- duelists: the editor's duelists through the real writer --------------- */
    /* One mod.json with a mix the game reads unevenly: an untouched plain entry, a non-object, a
     * refused one (an id another has), the one to rename, one to remove, and keys of other kinds. */
    write_file(path,
               "{\n"
               "    \"id\": \"test-mod\",\n"
               "    \"name\": \"Test\",\n"
               "    \"duelists\": [\n"
               "        {\"id\": \"keep\", \"copy\": \"1\", \"unlock\": {\"wins\": 2}},\n"
               "        7,\n"
               "        {\"id\": \"keep\", \"copy\": \"2\"},\n"
               "        {\"id\": \"rename\", \"copy\": \"1\", \"ai\": {\"search\": 10}, \"name\": \"Old\"},\n"
               "        {\"id\": \"remove\", \"copy\": \"2\"}\n"
               "    ],\n"
               "    \"cards\": []\n"
               "}\n");
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "local manifest = yfm.project.read('test-mod')\n"
             "assert(manifest, 'the mod.json is read')\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local p = Project.new(yfm.cards, Names, \"test-mod\", \"Test\", manifest, pools)\n"
             "assert(p:set_duelist_name('rename', 'New Name'), 'the name is set')\n"
             "assert(p:remove_duelist('remove'), 'the entry is removed')\n"
             "assert(p:add_duelist(1, 'added', 'Added'), 'an entry is added')\n"
             "assert(p:save(yfm.project.save), 'the save writes')\n"
             "assert(not p:unsaved(), 'nothing is unsaved after Save')\n"
             "local q = Project.new(yfm.cards, Names, \"test-mod\", \"Test\", yfm.project.read('test-mod'), pools)\n"
             "assert(not q:unsaved(), 'the saved mod, opened again, has nothing to write')\n"
             "local listed = {}\n"
             "for _, row in ipairs(q:duelist_rows()) do listed[#listed + 1] = tostring(row.identity) end\n"
             "assert(#listed == 5, 'five entries: ' .. table.concat(listed, ' '))\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("the editor's Save of the duelists", lua_tostring(L, -1));
    lua_close(L);
    after = whole(path);
    if (!after) fail("the saved file after the duelists", "it is gone");
    else {
        char error[256];
        JsonDocument *document = Json_Parse(after, error, sizeof error);
        const JsonValue *list = document ? Json_Member(Json_Root(document), "duelists") : NULL;
        if (!document) fail("the saved file parses after the duelists", error);
        else if (Json_TypeOf(list) != JSON_ARRAY || Json_Count(list) != 5)
            fail("the saved duelists", "they are not five entries");
        else {
            const JsonValue *renamed = Json_At(list, 3), *added = Json_At(list, 4);
            if (Json_TypeOf(Json_At(list, 0)) != JSON_OBJECT || Json_Member(Json_At(list, 0), "unlock") == NULL)
                fail("the untouched entry is the file's", "it changed");
            if (Json_TypeOf(Json_At(list, 1)) != JSON_NUMBER || Json_Number(Json_At(list, 1), -1) != 7)
                fail("the non-object entry is the file's", "it is not 7");
            if (Json_TypeOf(renamed) != JSON_OBJECT || strcmp(Json_String(Json_Member(renamed, "name"), ""), "New Name") != 0 ||
                Json_Member(renamed, "ai") == NULL || strcmp(Json_String(Json_Member(renamed, "copy"), ""), "1") != 0)
                fail("the renamed entry", "its name is not New Name with its other members");
            if (!added || strcmp(Json_String(Json_Member(added, "id"), ""), "added") != 0)
                fail("the added entry", "it is not last, of id added");
            if (Json_Member(Json_Root(document), "cards") == NULL) fail("the other keys", "cards is gone");
        }
        if (document) Json_Free(document);
        free(after);
    }

    /* --- added cards: the cards a mod adds, through added_cards.lua and the real writer --- */
    /* A file of two copied cards (the first with no id, so entry-1) and one of them by id, then a
     * disc card changed, so that its entry goes in before them: the added cards' fields are
     * written where they are, in their order. Then, in the same project, a rename, a removal and
     * an added card taken away again. */
    write_file(path, "{\n"
                     "    \"id\": \"test-mod\",\n"
                     "    \"name\": \"Test\",\n"
                     "    \"cards\": [\n"
                     "        {\"replace\": 4, \"attack\": 1300},\n"
                     "        {\"copy\": 58, \"name\": \"Ding\", \"attack\": 900, \"monster_effects\": [{\"kind\": \"burn\", "
                     "\"value\": 200}], \"trap_threshold\": null, \"drops\": false, \"count\": 1, \"finish\": \"royal\"},\n"
                     "        {\"copy\": \"Card 58\", \"id\": \"two\", \"name\": \"Two\"}\n"
                     "    ]\n"
                     "}\n");
    snprintf(script, sizeof script,
             "local folder = '%s'" "\n"
             "local Project = dofile(folder .. 'project.lua')" "\n"
             "local Names = dofile(folder .. 'names.lua')" "\n"
             "local Pools = dofile(folder .. 'pools.lua')" "\n"
             "Project.Added = dofile(folder .. 'added_cards.lua')\n"
             "local pools = {count = 2, names = {[1] = \"Simon Muran\", [2] = \"Teana\"},\n"
             "               apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,\n"
             "               disc = function(opponent, pool) return yfm.pools.disc(opponent, pool) end}\n"
             "local function open() return Project.new(yfm.cards, Names, 'test-mod', 'Test', "
             "(assert(yfm.project.read('test-mod'))), pools) end\n"
             "local function entry(key)\n"
             "    for _, each in ipairs(yfm.project.read('test-mod').cards or {}) do\n"
             "        if (each.id or '') == key then return each end\n"
             "    end\n"
             "end\n"
             "local p = open()\n"
             "local cards = p:added_cards()\n"
             "assert(#cards == 2 and cards[1].key == 'entry-1' and cards[2].key == 'two', 'two added cards, read')\n"
             "assert(p:set_added(cards[1], 'attack', 1000), 'its ATK is set')\n"
             "local three = p:new_card(1, 'Three')\n"
             "assert(three and three.key == 'three', 'a new card, keyed by its name')\n"
             "assert(p:set_added(three, 'opponents', true), 'its opponents are set')\n"
             "p:set(1, 'attack', 777)\n"
             "assert(p.touched[1], 'the disc card 1 is changed')\n"
             "assert(p:save(yfm.project.save), 'the save writes')\n"
             "local list = yfm.project.read('test-mod').cards\n"
             "local there = {}\n"
             "for i, each in ipairs(list) do\n"
             "    there[#there + 1] = i .. ':' .. tostring(each.replace or each.copy) .. '/' .. tostring(each.id)\n"
             "end\n"
             "assert(#list == 5, 'five entries: ' .. table.concat(there, ' '))\n"
             "assert(list[1].replace == 1 and list[2].replace == 4, 'the disc cards first, in their order')\n"
             "assert(list[3].id == 'entry-1' and list[4].id == 'two' and list[5].id == 'three',\n"
             "       'then the added ones, in the list\\'s order')\n"
             "local one = list[3]\n"
             "assert(one.attack == 1000, 'its ATK is the new one: ' .. tostring(one.attack))\n"
             "assert(type(one.monster_effects) == 'table' and one.monster_effects[1].kind == 'burn' and\n"
             "       one.monster_effects[1].value == 200, 'its effect is kept')\n"
             "assert(one.trap_threshold == false and getmetatable(one).__null.trap_threshold, 'its null is still a null')\n"
             "assert(one.drops == false and not getmetatable(one).__null.drops, 'drops is false, not a null')\n"
             "assert(one.finish == 'royal' and one.count == 1, 'what the editor does not write is the file\\'s')\n"
             "assert(list[4].name == 'Two' and list[4].copy == 'Card 58', 'two is untouched')\n"
             "assert(list[5].copy == 1 and list[5].name == 'Three' and list[5].opponents == true, 'the new one last')\n"
             "local kept = p:added_cards()\n"
             "assert(p:set_added(kept[2], 'name', 'Renamed'), 'two is renamed')\n"
             "assert(p:remove_added(kept[3]), 'the new one is taken out')\n"
             "assert(p:save(yfm.project.save), 'the second save writes')\n"
             "list = yfm.project.read('test-mod').cards\n"
             "assert(#list == 4, 'four entries: ' .. #list)\n"
             "assert(list[4].id == 'two' and list[4].name == 'Renamed', 'two is renamed')\n"
             "for _, each in ipairs(list) do assert(each.id ~= 'three', 'three is gone') end\n"
             "assert(list[3].attack == 1000 and list[3].finish == 'royal', 'the first one is as it was')\n"
             "assert(list[3].drops == false and not getmetatable(list[3]).__null.drops, 'drops is false, not a null')\n"
             "assert(list[3].trap_threshold == false and getmetatable(list[3]).__null.trap_threshold,\n"
             "       'trap_threshold is a null')\n"
             "local fresh = open()\n"
             "local now = fresh:added_cards()\n"
             "assert(#now == 2 and now[1].key == 'entry-1' and now[2].key == 'two', 'a fresh project has the same')\n"
             "assert(now[1].given.attack == 1000 and now[1].given.finish == nil, 'its fields as the file has them')\n"
             "assert(now[1].given.drops == false, 'drops reads back false')\n",
             argv[1]);
    L = luaL_newstate();
    {
        static const luaL_Reg libraries[] = {
            {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
            {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
        };
        for (size_t i = 0; i < sizeof libraries / sizeof libraries[0]; i++) {
            luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
            lua_pop(L, 1);
        }
    }
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, script) != LUA_OK) fail("the editor's Save of an added card", lua_tostring(L, -1));
    lua_close(L);

    /* --- duelists: the Duelists tab end to end, through its own Lua and the real writer --- */
    /* Every case goes through Project's own functions, Project:save and the real yfm.project.save, then
     * opens the saved file again and compares the rows with what a fresh open gives, and the file with
     * what it must have. */
    if (duel_session(argc, argv, "duelists: a rename is saved, the other entries and keys kept", path, DUEL_MANIFEST,
                     "local p = open()\n"
                     "local before = p.duelist_items\n"
                     "assert(p:set_duelist_name('mid', 'Middle'), 'the name is set')\n"
                     "assert(p:unsaved(), 'a rename is unsaved')\n"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "check(p, 'save 1')\n"
                     "local q = open()\n"
                     "local saved = q.duelist_items\n"
                     "assert(#saved == 4, 'four entries: ' .. #saved)\n"
                     "assert(dump(saved[1]) == dump(before[1]) and dump(saved[3]) == dump(before[3]) and\n"
                     "       dump(saved[4]) == dump(before[4]), 'the untouched entries are the file\\'s')\n"
                     "assert(dump(saved[2]) == '{id=mid,copy=2,ai={search=10},name=Middle}', 'the renamed entry: ' .. dump(saved[2]))\n")) {
        after = whole(path);
        if (!after) fail("the file after a rename", "it is gone");
        else {
            JsonDocument *document = parse_json(after);
            const JsonValue *list = document ? Json_Member(Json_Root(document), "duelists") : NULL;
            if (!document) fail("the saved file parses after a rename", "it does not");
            else {
                if (Json_TypeOf(list) != JSON_ARRAY || Json_Count(list) != 4) fail("the saved duelists after a rename", "not four entries");
                else if (strcmp(Json_String(Json_Member(Json_At(list, 1), "name"), ""), "Middle") != 0 ||
                         Json_Member(Json_At(list, 1), "ai") == NULL)
                    fail("the renamed entry in the file", "its name is not Middle with its ai");
                if (Json_Member(Json_Root(document), "extra") == NULL) fail("the other keys after a rename", "extra is gone");
                if (Json_Member(Json_Root(document), "version") == NULL) fail("the other keys after a rename", "version is gone");
                Json_Free(document);
            }
            /* The untouched entries are the file's bytes, the entries around the renamed one too. */
            if (!strstr(after, "{\"id\": \"keep\", \"copy\": \"1\", \"unlock\": {\"wins\": 2}}"))
                fail("the untouched entries are byte for byte", after);
            if (!strstr(after, "{\"id\": \"last\", \"copy\": \"1\"}") || !strstr(after, "{\"id\": \"tail\", \"replace\": \"2\"}"))
                fail("the entries after the renamed one are byte for byte", after);
            free(after);
        }
    }
    if (duel_session(argc, argv, "duelists: a middle entry is removed", path, DUEL_MANIFEST,
                     "local p = open()\n"
                     "assert(p:remove_duelist('mid'), 'the middle entry is removed')\n"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "check(p, 'save 1')\n"
                     "local q = open()\n"
                     "local ids = {}\n"
                     "for _, entry in ipairs(q.duelist_items) do ids[#ids + 1] = tostring(entry.id) end\n"
                     "assert(table.concat(ids, ' ') == 'keep last tail', 'the rest, in order: ' .. table.concat(ids, ' '))\n"
                     "assert(dump(q.duelist_items[2]) == '{id=last,copy=1}', 'the entry after it is the file\\'s: ' .. dump(q.duelist_items[2]))\n"))
    if (duel_session(argc, argv, "duelists: the last entry is removed", path, DUEL_MANIFEST,
                     "local p = open()\n"
                     "assert(p:remove_duelist('tail'), 'the last entry is removed')\n"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "check(p, 'save 1')\n"
                     "assert(#open().duelist_items == 3, 'three are left')\n"))
    if (duel_session(argc, argv, "duelists: every entry is removed", path, DUEL_MANIFEST,
                     "local p = open()\n"
                     "for _, id in ipairs({'tail', 'last', 'mid', 'keep'}) do\n"
                     "    assert(p:remove_duelist(id), 'removed: ' .. id)\n"
                     "end\n"
                     "assert(#p:duelist_rows() == 0, 'no rows are left')\n"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "check(p, 'save 1')\n"
                     "assert(#open().duelist_items == 0, 'the saved list is empty')\n")) {
        after = whole(path);
        if (!after) fail("the file after every entry is removed", "it is gone");
        else {
            JsonDocument *document = parse_json(after);
            const JsonValue *list = document ? Json_Member(Json_Root(document), "duelists") : NULL;
            if (!document) fail("the saved file parses after every entry is removed", "it does not");
            else {
                if (!list || (Json_TypeOf(list) == JSON_ARRAY && Json_Count(list) != 0))
                    fail("the emptied list", "it is not an empty list");
                if (Json_Member(Json_Root(document), "extra") == NULL) fail("the other keys", "extra is gone");
                Json_Free(document);
            }
            free(after);
        }
    }
    if (duel_session(argc, argv, "duelists: an entry is added", path, DUEL_MANIFEST,
                     "local p = open()\n"
                     "assert(p:add_duelist(2, 'made', 'Made'), 'it is added')\n"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "check(p, 'save 1')\n"
                     "local q = open()\n"
                     "local list = q:duelist_rows()\n"
                     "assert(#list == 5, 'five entries')\n"
                     "local row = list[5]\n"
                     "assert(row.identity == 'made' and row.base == 2 and row.name == 'Made',\n"
                     "       'the added one is last, a copy of 2: ' .. dump(row))\n"))
    if (duel_session(argc, argv, "duelists: an added entry removed before Save is not written", path, DUEL_MANIFEST,
                     "local p = open()\n"
                     "assert(p:add_duelist(1, 'made'), 'it is added')\n"
                     "assert(p:unsaved(), 'an add is unsaved')\n"
                     "assert(p:remove_duelist('made'), 'it is removed before Save')\n"
                     "assert(not p:unsaved(), 'nothing is left to write')\n"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "check(p, 'save 1')\n"
                     "assert(#open().duelist_items == 4, 'the file is as it was')\n"))
    if (duel_session(argc, argv, "duelists: a renamed entry keeps the file's bytes around its name", path,
                     "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
                     "    \"duelists\": [{\"id\": \"a\", \"copy\": \"1\", \"unlock\": {\"wins\": 2}, \"slot\": 3}]\n}\n",
                     "local p = open()\n"
                     "assert(p:set_duelist_name('a', 'A'), 'the name is set')\n"
                     "assert(p:save(yfm.project.save), 'the save writes')\n"
                     "check(p, 'save 1')\n")) {
        after = whole(path);
        if (!after) fail("the file after a rename", "it is gone");
        else if (!strstr(after, "{\"id\": \"a\", \"copy\": \"1\", \"unlock\": {\"wins\": 2}, \"slot\": 3, \"name\": \"A\"}"))
            fail("the renamed entry keeps its members and their order", after);
        free(after);
    }

    /* A Save that fails inside collect_duelists (an edit's name past what the game shows), then a good
     * Save: the second writes valid JSON. collect_duelists runs under lua_pcall as the other collectors
     * do, and the JSON buffers it filled are freed before the error goes on. */
    write_file(path,
               "{\n    \"id\": \"test-mod\",\n    \"name\": \"Test\",\n"
               "    \"duelists\": [{\"id\": \"a\", \"copy\": \"1\"}]\n}\n");
    L = luaL_newstate();
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 1);
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, "local long = string.rep('n', 32)\n"
                         "local ok, why = pcall(yfm.project.save, 'test-mod', 'Test', {}, {}, {}, {}, {},\n"
                         "    {{place = 1, name = long}}, nil, nil)\n"
                         "assert(not ok and tostring(why):find('under 31 letters'), 'a name past the game\\'s is an error: ' .. tostring(why))\n"
                         "assert(yfm.project.read('test-mod').duelists[1].id == 'a', 'the failed Save wrote nothing')\n"
                         "local ok2, why2 = yfm.project.save('test-mod', 'Test', {}, {}, {}, {}, {},\n"
                         "    {{entry = {id = 'b', copy = '2', unlock = {wins = 1}}}}, nil, nil)\n"
                         "assert(ok2, 'the good Save after it writes: ' .. tostring(why2))\n") != LUA_OK)
        fail("a Save that fails in collect_duelists, then a good one", lua_tostring(L, -1));
    lua_close(L);
    after = whole(path);
    if (!after) fail("the file after the failed and the good Save", "it is gone");
    else {
        JsonDocument *document = parse_json(after);
        const JsonValue *list = document ? Json_Member(Json_Root(document), "duelists") : NULL;
        if (!document) fail("the good Save after a failed one writes valid JSON", after);
        else {
            if (Json_TypeOf(list) != JSON_ARRAY || Json_Count(list) != 2)
                fail("the good Save after a failed one", "the list is not the entry and the added one");
            else if (Json_Member(Json_At(list, 0), "unlock") != NULL)
                fail("the failed Save wrote nothing", "the first entry changed");
            else if (strcmp(Json_String(Json_Member(Json_At(list, 1), "id"), ""), "b") != 0)
                fail("the added entry", "it is not b");
            Json_Free(document);
        }
        free(after);
    }

    /* A Save with the wrong number of arguments is an error, not a quiet cut of a list. */
    L = luaL_newstate();
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 1);
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, "local ok, why = pcall(yfm.project.save, 'one-mod', 'X', {}, {}, {}, {}, {}, {},\n"
                         "    {author = 'Ana', description = 'a\\nb'}, nil)\n"
                         "assert(ok, 'ten arguments are taken: ' .. tostring(why))\n"
                         "local read = yfm.project.read('one-mod')\n"
                         "assert(read.author == 'Ana' and read.description == 'a\\nb' and read.name == 'X', 'what the mod says of itself is written')\n"
                         "local ok2, why2 = pcall(yfm.project.save, 'one-mod', 'X', {}, {}, {}, {}, {}, {}, {})\n"
                         "assert(not ok2 and tostring(why2):find('save takes 10 arguments'),\n"
                         "       'nine are an error: ' .. tostring(why2))\n") != LUA_OK)
        fail("a Save with the wrong argument count", lua_tostring(L, -1));
    lua_close(L);

    /* The cards' passwords and prices, read, changed, saved by C and read again: "all" first, then a card's own
     * entries in the file's order, as tables.c read_passwords takes them. The disc's: 10000000 + N (none every tenth)
     * and N * 3. */
    write_file(password_path,
               "{\n"
               "    \"id\": \"password-mod\",\n"
               "    \"name\": \"Passwords\",\n"
               "    \"passwords\": {\n"
               "        \"Card 1\": {\"password\": \"12345678\", \"starchips\": 50},\n"
               "        \"all\": {\"password\": \"11111111\", \"starchips_percent\": 50},\n"
               "        \"Card 2\": {\"password\": \"Card Number\", \"starchips\": 7},\n"
               "        \"Card 3\": {\"password\": \"999999999\", \"starchips\": -1, \"kept\": 1},\n"
               "        \"Card 4\": {\"password\": null, \"starchips\": \"8\", \"starchips_percent\": 10},\n"
               "        \"5\": {\"password\": 123, \"starchips\": 100},\n"
               "        \"Card 6\": {\"password\": \"22222222\", \"starchips\": 60},\n"
               "        \"Card 6\": {\"password\": \"33333333\"},\n"
               "        \"Card 7\": {\"password\": \"\"},\n"
               "        \"No Such Card\": {\"password\": \"1\"}\n"
               "    }\n"
               "}\n");
    snprintf(password_script, sizeof password_script,
             "local folder = '%s'\n"
             "local Project = dofile(folder .. 'project.lua')\n"
             "local Names = dofile(folder .. 'names.lua')\n"
             "local handed\n"
             "local function open() return Project.new(yfm.cards, Names, 'password-mod', 'Passwords', (assert(yfm.project.read('password-mod')))) end\n"
             "local function save(p)\n"
             "    handed = nil\n"
             "    assert(p:save(function(...) handed = select(10, ...) return yfm.project.save(...) end))\n"
             "end\n"
             "local function is(p, id, password, price, what)\n"
             "    local card = p:card(id)\n"
             "    assert(card.password == password and card.price == price, what .. ': ' .. card.password .. ' ' .. card.price)\n"
             "end\n"
             "-- The same in the project that saved and in one that reads the file again, with nothing left to save.\n"
             "local function both(p, id, password, price, what)\n"
             "    is(p, id, password, price, what)\n"
             "    is(open(), id, password, price, what .. ', read again')\n"
             "    assert(not p:unsaved(), what .. ': nothing is left to save')\n"
             "end\n"
             "local function entry(name) return yfm.project.read('password-mod').passwords[name] end\n"
             "local p = open()\n"
             "is(p, 1, '12345678', 50, 'its own entry goes after all, written before it')\n"
             "is(p, 9, '11111111', 14, 'all: a password, and half of 27 rounded')\n"
             "is(p, 10, '11111111', 15, 'all gives a password to a card with none')\n"
             "is(p, 2, '00000002', 7, 'card number')\n"
             "is(p, 3, '11111111', 5, 'what the game refuses is left out')\n"
             "is(p, 4, '', 6, 'a null is no password; a refused price hides the percent beside it, and all s stands')\n"
             "is(p, 5, '00000123', 100, 'a number')\n"
             "is(p, 6, '33333333', 60, 'named twice: each of the two gives what it has')\n"
             "is(p, 7, '', 11, 'an empty text is no password')\n"
             "assert(not p:unsaved() and #p:password_edits() == 0, 'opening it changes nothing')\n"
             "assert(p:set(1, 'password', '123456789') == false and p:set(1, 'password', '12a') == false, 'no password')\n"
             "assert(p:set(1, 'password', 'card number') == false and p:set(1, 'password', 5) == false, 'nor from the screen')\n"
             "assert(p:set(1, 'price', -1) == false and p:set(1, 'price', 1000000) == false, 'no price')\n"
             "-- Typed and typed back: nothing to write.\n"
             "p:set(1, 'password', '7')\n"
             "is(p, 1, '00000007', 50, 'its zeros')\n"
             "assert(p:unsaved(), 'a password typed')\n"
             "p:set(1, 'password', '12345678')\n"
             "assert(not p:unsaved(), 'and typed back')\n"
             "-- One member of one card.\n"
             "p:set(1, 'password', '55555555')\n"
             "save(p)\n"
             "assert(#handed == 1 and handed[1].card == 1 and handed[1].price == nil, 'one card, its password alone')\n"
             "both(p, 1, '55555555', 50, 'a password')\n"
             "is(open(), 2, '00000002', 7, 'the others stay')\n"
             "assert(entry('Card 3').kept == 1, 'and what the editor does not know')\n",
             argv[1]);
    snprintf(password_script + strlen(password_script), sizeof password_script - strlen(password_script), "%s",
             "-- Back to what all gives: taken out, and an entry with nothing left goes.\n"
             "p:set(1, 'password', '11111111')\n"
             "save(p)\n"
             "both(p, 1, '11111111', 50, 'as all gives it')\n"
             "assert(entry('Card 1').password == nil and entry('Card 1').starchips == 50, 'out of its entry')\n"
             "p:set(1, 'price', 2)\n"
             "save(p)\n"
             "both(p, 1, '11111111', 2, 'the price too')\n"
             "assert(entry('Card 1') == nil, 'and the entry with it')\n"
             "-- A card with no entry: one is made, then changed, then taken out, in the same sitting.\n"
             "p:set(9, 'price', 0)\n"
             "save(p)\n"
             "both(p, 9, '11111111', 0, 'free')\n"
             "p:set(9, 'price', 14)\n"
             "save(p)\n"
             "both(p, 9, '11111111', 14, 'and back')\n"
             "assert(entry('Card 9') == nil, 'the entry made is taken out')\n"
             "-- Named twice: the last takes the change, and the first keeps what it was not about.\n"
             "p:set(6, 'password', '')\n"
             "save(p)\n"
             "both(p, 6, '', 60, 'no password, and the price of the first')\n"
             "-- The card back as the disc has it, over what all and its own entry say.\n"
             "p:reset(2)\n"
             "is(p, 2, '10000002', 6, 'the disc s')\n"
             "save(p)\n"
             "both(p, 2, '10000002', 6, 'the disc s, written')\n"
             "-- A password in the card's own entry: passwords go over it, and the disc's needs one of its own there.\n"
             "local o = Project.new(yfm.cards, Names, 'password-own', 'Own', {name = 'Own', cards = {{replace = 11, password = '777'}, {replace = 11, notes = 'n', id = 'x'},\n"
             "    {replace = 12, password = '888'}, {replace = 12}, {replace = 13, password = 'card number'}, {replace = 14, password = 5}},\n"
             "    passwords = {['Card 14'] = {starchips = 1}}})\n"
             "is(o, 11, '00000777', 33, 'its entry s')\n"
             "is(o, 12, '10000012', 36, 'the last entry of two')\n"
             "is(o, 13, '10000013', 39, 'no card number there')\n"
             "is(o, 14, '00000005', 1, 'and the price of passwords')\n"
             "assert(not o:unsaved(), 'read, not changed')\n"
             "o:reset(11)\n"
             "is(o, 11, '10000011', 33, 'the disc s')\n"
             "local edits = o:password_edits()\n"
             "assert(#edits == 1 and edits[1].password == '10000011' and edits[1].price == nil, 'written, over the entry s')\n");
    snprintf(password_script + strlen(password_script), sizeof password_script - strlen(password_script), "%s",
             "-- A monster's effects, objects in a list: written in the file's order of their members, read again the same.\n"
             "local function eq(a, b)\n"
             "    if type(a) ~= 'table' or type(b) ~= 'table' then return a == b end\n"
             "    for k, v in pairs(a) do if not eq(v, b[k]) then return false end end\n"
             "    for k in pairs(b) do if a[k] == nil then return false end end\n"
             "    return true\n"
             "end\n"
             "local function fx(p) return Project.new(yfm.cards, Names, 'password-fx', 'Fx', (yfm.project.read('password-fx'))) end\n"
             "local list = {{when = 'face_up', ['do'] = 'boost', attack = -5, conditions = {{type = 'lower_lp', deep = {b = {}, a = {1, 'x', true}}}}}, {}, 7}\n"
             "local f = Project.new(yfm.cards, Names, 'password-fx', 'Fx', nil)\n"
             "f:set(5, 'monster_effects', list)\n"
             "save(f)\n"
             "local g = fx()\n"
             "assert(eq(g:monster_effects(5), list), 'the same')\n"
             "assert(table.concat(getmetatable(g:monster_effects(5)[1]).__order, ' ') == 'attack conditions do when', 'by their names')\n"
             "local one = setmetatable({when = 'draw', ['do'] = 'heal', amount = 5, zz = 1, kept = false, no = false},\n"
             "    {__order = {'when', 'do', 'gone', 'when', 'kept', 'amount'}, __null = {kept = true}})\n");
    snprintf(password_script + strlen(password_script), sizeof password_script - strlen(password_script), "%s",
             "-- An empty object and an empty list are two things, through a Save of something else.\n"
             "local empty = setmetatable({}, {__order = {}})\n"
             "g:set(5, 'monster_effects', {{each = empty, list = setmetatable({}, {__list = true})}})\n"
             "save(g)\n"
             "local again = fx()\n"
             "again:set(5, 'attack', 20)\n"
             "save(again)\n"
             "local e5 = fx():monster_effects(5)[1]\n"
             "assert(getmetatable(e5.each).__order and not getmetatable(e5.each).__list and getmetatable(e5.list).__list, 'empty ones')\n"
             "-- A name written twice: both values, each in its place.\n"
             "local twice = setmetatable({a = 1, b = 2}, {__order = {'a', 'b', 'a', 'a'}, __null = {}, __again = {[3] = 7, [4] = {x = 8}}})\n"
             "g:set(5, 'monster_effects', {twice})\n"
             "save(g)\n"
             "local both = fx():monster_effects(5)[1]\n"
             "local meta = getmetatable(both)\n"
             "assert(both.a == 1 and both.b == 2 and table.concat(meta.__order, ' ') == 'a b a a', 'twice')\n"
             "assert(meta.__again[3] == 7 and meta.__again[4].x == 8, 'and what it has there')\n"
             "g:set(5, 'monster_effects', {one})\n"
             "save(g)\n"
             "local back = getmetatable(fx():monster_effects(5)[1])\n"
             "assert(table.concat(back.__order, ' ') == 'when do kept amount no zz' and back.__null.kept and not back.__null.no, 'in their order')\n"
             "-- A false and a null of a list are two things, through a Save of something else.\n"
             "local nulls = setmetatable({false, false, true}, {__list = true, __null = {[2] = true}})\n"
             "g:set(5, 'monster_effects', {{odd = nulls}})\n"
             "save(g)\n"
             "local h = fx()\n"
             "h:set(5, 'attack', 10)\n"
             "save(h)\n"
             "local odd = fx():monster_effects(5)[1].odd\n"
             "assert(#odd == 3 and odd[3] == true and not getmetatable(odd).__null[1] and getmetatable(odd).__null[2], 'false, null, true')\n"
             "g:set(5, 'monster_effects', {})\n"
             "save(g)\n"
             "assert(#fx():monster_effects(5) == 0, 'none at all')\n");
    snprintf(password_script + strlen(password_script), sizeof password_script - strlen(password_script), "%s",
             "-- The members written whole: one put in, changed beside what is not known, and taken out.\n"
             "local Numbers = dofile(folder .. 'numbers.lua')\n"
             "local lp, traps = Numbers.fields(f, 1)[1], Numbers.fields(f, 4)\n"
             "local function nm() return Project.new(yfm.cards, Names, 'password-nm', 'Nm', (yfm.project.read('password-nm'))) end\n"
             "local n1 = Project.new(yfm.cards, Names, 'password-nm', 'Nm', nil)\n"
             "n1:set_member('limits', {mine = {1, {x = false}}})\n"
             "Numbers.set(n1, lp, 9)\n"
             "Numbers.set(n1, traps[2], 1200)\n"
             "save(n1)\n"
             "local n2 = nm()\n"
             "local l2 = n2:member('limits')\n"
             "assert(l2 and l2.mine and l2.mine[1] == 1, 'the rest of it')\n"
             "assert(Numbers.get(n2, lp) == 9, 'the number: ' .. tostring(Numbers.get(n2, lp)))\n"
             "assert(Numbers.get(n2, traps[2]) == 1200, traps[2].label .. ': ' .. tostring(Numbers.get(n2, traps[2])))\n"
             "assert(n2:trap_default(682) == 1200, 'and where the card shows it')\n"
             "Numbers.set(n2, traps[2], nil)\n"
             "Numbers.set(n2, lp, nil)\n"
             "save(n2)\n"
             "local back = yfm.project.read('password-nm')\n"
             "assert(back.trap_thresholds == nil and back.limits.life_points == nil and back.limits.mine, 'taken out, and the rest there')\n"
             "-- What an equip adds, written by C and read again.\n"
             "local e = Project.new(yfm.cards, Names, 'password-bonus', 'Bonus', nil)\n"
             "e:set(20, 'type', 23)\n"
             "e:set(21, 'type', 23)\n"
             "e:set_equip_bonus(20, 300, -200)\n"
             "e:set_equip_bonus(21, 800, 800)\n"
             "save(e)\n"
             "for _, each in ipairs({e, Project.new(yfm.cards, Names, 'password-bonus', 'Bonus', (yfm.project.read('password-bonus')))}) do\n"
             "    local a, d = each:equip_bonus(20)\n"
             "    assert(a == 300 and d == -200 and each:equip_bonus(21) == 800 and not each:unsaved(), 'the bonus: ' .. a .. ' ' .. d)\n"
             "end\n"
             "e:set_equip_bonus(20)\n"
             "save(e)\n"
             "assert(#yfm.project.read('password-bonus').equips == 1, 'one is left')\n"
             "-- A null of a card's entry is read, kept and written as one.\n"
             "local function nulled() return Project.new(yfm.cards, Names, 'password-null', 'Null', (yfm.project.read('password-null'))) end\n"
             "assert(yfm.project.save('password-null', 'Null', {[9] = {trap_threshold = false, notes = 'n'}}, {}, {}, {}, {}, {}, nil, nil))\n"
             "local z = nulled()\n"
             "assert(z.trap_points[9] == false and z:notes(9) == 'n', 'a null and notes: ' .. tostring(z.trap_points[9]))\n"
             "z:set(9, 'attack', 10)\n"
             "save(z)\n"
             "assert(nulled().trap_points[9] == false and nulled():card(9).attack == 10, 'still there')\n"
             "-- A mod with no passwords, and one whose passwords are no object.\n"
             "local n = Project.new(yfm.cards, Names, 'password-new', 'New', nil)\n"
             "n:set(7, 'price', 123)\n"
             "save(n)\n"
             "local made = yfm.project.read('password-new').passwords\n"
             "assert(made['Card 7'].starchips == 123 and made['Card 7'].password == nil, 'a new mod s')\n"
             "local l = Project.new(yfm.cards, Names, 'password-mod', 'Passwords', {passwords = setmetatable({1, 2}, {})})\n"
             "if l:password_locked() then assert(l:set(1, 'password', '12345678') == false and not l:unsaved(), 'locked') end\n");
    L = luaL_newstate();
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_pop(L, 1);
    lua_getglobal(L, "yfm");
    if (!lua_istable(L, -1)) { lua_newtable(L); lua_setglobal(L, "yfm"); }
    lua_pop(L, 1);
    EditorData_Install(L);
    if (luaL_dostring(L, password_script) != LUA_OK) fail("a card's password and price", lua_tostring(L, -1));
    lua_close(L);

    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("editor save: ok\n");
    return 0;
}
