/* The in-game editor's Drops and Decks tabs, end to end: editor/project.lua reading a mod.json,
 * changing stock opponents' pools and saving, through yfm.project.save (src/pc/platform/editor_data.c,
 * the real C writer) and ModProject_Merge (src/pc/mods/mod_project.c). The game's data and the
 * player's folder are stand-ins: the disc's cards are named "Card N", its pools are one row per
 * opponent (each opponent a different pow, bcd, tec and deck), and MEMORIES_USER_DIR is a folder
 * made here.
 *
 *     memories_editor_pools_save_test editor/ tests/pc/editor_pools_save_test.lua
 *
 * The script (tests/pc/editor_pools_save_test.lua) writes the mod.json of the mod "pools-mod" and
 * reads it back, with mod_write(text) and mod_read() -- the only two functions this harness adds to
 * the editor's Lua. */
#include "pc/platform/ui_config.h"
#include "pc/compat/fs.h" /* mkdir takes a mode on POSIX and not on Windows */
#include "pc/cards/disc_equips.h"
#include "pc/cards/disc_fusions.h"
#include "pc/cards/disc_pools.h"
#include "pc/cards/disc_rituals.h"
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

/* 0 is no opponent, 1 to 39 the opponents (disc_pools.h DUELISTS is 39), in the disc's order. */
const char *const Tables_DuelistNames[TABLES_DUELIST_COUNT] = {
    [0] = "Unused",
    [1] = "Simon Muran", [2] = "Teana",        [3] = "Jono",       [4] = "Seto",     [5] = "Heishin",
    [6] = "Pegasus",     [7] = "Weevil",       [8] = "Rex",        [9] = "Mai",      [10] = "Mako",
    [11] = "Keith",      [12] = "Bakura",      [13] = "Yugi",      [14] = "Kaiba",   [15] = "Joey",
    [16] = "Tristan",    [17] = "Tea",         [18] = "Duke",      [19] = "Mokuba",  [20] = "Ishizu",
    [21] = "Odion",      [22] = "Marik",       [23] = "Pandora",   [24] = "Strings", [25] = "Umbra",
    [26] = "Lumis",      [27] = "Rare Hunter", [28] = "Seeker",    [29] = "Bonz",    [30] = "Espa",
    [31] = "Necromancer", [32] = "Hobson",     [33] = "Solomon",   [34] = "Arthur",  [35] = "Shadi",
    [36] = "Gandora",    [37] = "Dark Bakura", [38] = "Dark Yugi", [39] = "Dark Kaiba",
};

#define CARDS 722 /* the disc's cards (card_constants.h), which yfm.cards.count is */

int Cards_Named(const char *text)
{
    int id;
    if (!text || strncmp(text, "Card ", 5) != 0) return -1;
    id = atoi(text + 5);
    return id >= 1 && id <= CARDS ? id : -1;
}

/* The disc's cards are named "Card 1" to "Card 722" (but 14, which has 13's name), and Cards_Named knows those names only: "New
 * Card" is a mod's card, which the game knows when that mod is on and this editor never does. */
int Cards_DiscNameUtf8(int id, char *out, size_t size)
{
    if (id < 1 || id > CARDS) return 0;
    if (id == 14) id = 13; /* two cards of one name: the second can only be written by its number */
    snprintf(out, size, "Card %d", id);
    return 1;
}

int Cards_DiscDescriptionUtf8(int id, char *out, size_t size)
{
    if (id < 1 || id > CARDS) return 0;
    snprintf(out, size, "The text\nof card %d", id);
    return 1;
}

typedef struct CardDiscFacts {
    int attack, defense, level, type, attribute, star1, star2;
} CardDiscFacts;

int Cards_DiscFacts(int id, CardDiscFacts *facts)
{
    if (id < 1 || id > CARDS) return 0;
    memset(facts, 0, sizeof *facts);
    facts->attack = id * 10;
    facts->defense = id * 5;
    facts->level = 4;
    facts->type = 1; /* a monster */
    return 1;
}

int Cards_OnScreen(void) { return 0; }

/* The disc's password and price table: card N's password is the eight digits of 10000000 + N,
 * packed BCD, and its price N * 3. Nothing past the disc's cards. */
int CardPassword_DiscValues(int id, unsigned *password, unsigned *price)
{
    unsigned number, at;
    if (id < 1 || id > CARDS) return 0;
    *price = (unsigned)id * 3;
    *password = 0; /* a nibble a digit, as the disc has it */
    for (number = 10000000u + (unsigned)id, at = 0; number > 0; number /= 10, at += 4) *password |= number % 10 << at;
    return 1;
}

/* The base and effect ids of a card (tables.c Tables_Equip reads a card rule for them too): in this
 * test every card is its own, as the disc has them (a mod's replace may give another). */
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

/* No disc table this test uses: no fusion, no equip, no ritual. */
/* The editor reads the disc itself, never through the mods of the run: these would be a defect. */
int Memories_DiscFileInfo(const char *path, int *lba, unsigned *size) { (void)path; (void)lba; (void)size; abort(); }
int Memories_DiscReadSectors(int lba, int sectors, void *out) { (void)lba; (void)sectors; (void)out; abort(); }
int Memories_DiscOriginalFileInfo(const char *path, int *lba, unsigned *size)
{
    (void)path, (void)lba, (void)size;
    return -1;
}
int Memories_DiscReadOriginal(int lba, int sectors, void *out)
{
    (void)lba, (void)sectors, (void)out;
    return 0;
}
int Memories_DiscReadSectorsUntracked(int lba, int sectors, void *out)
{
    return Memories_DiscReadSectors(lba, sectors, out);
}

/* The disc's pools: every opponent a different pow, bcd, tec and deck. Each pool is eight cards of
 * 256 (a deck sixteen of 128), so each adds up to 2048, but opponent 3's to 2000; and the deck has the
 * fourteen different cards the game deals one from. */
#define DISC_CARDS 722
const unsigned short *DiscPools_OriginalRow(int duelist, int pool)
{
    static unsigned short rows[DUELISTS + 1][DISC_POOL_COUNT][DISC_CARDS];
    static int made;
    if (!made) {
        int id, which, at;
        memset(rows, 0, sizeof rows);
        for (id = 1; id <= DUELISTS; id++) {
            for (which = 0; which < DISC_POOL_COUNT; which++) {
                int cards = which == DISC_POOL_DECK ? 16 : 8;
                int weight = (id == 3 ? 2000 : 2048) / cards; /* one whose pools are short of it */
                for (at = 0; at < cards; at++) {
                    /* Different cards for every opponent and pool: 13 * id + 29 * which + 47 * at,
                     * taken modulo the disc's cards, with 47 coprime and cards < the count. */
                    int card = (13 * id + 29 * which + 47 * at) % DISC_CARDS + 1;
                    rows[id][which][card - 1] = (unsigned short)weight;
                }
            }
        }
        made = 1;
    }
    if (duelist < 1 || duelist > DUELISTS || pool < 0 || pool >= DISC_POOL_COUNT) return NULL;
    return rows[duelist][pool];
}

/* The running game's list, as the real one answers (duelists.c): the stock opponents only -- this
 * test has no added duelists. The names are the disc's, all different. */
int Duelists_Named(const char *name)
{
    int id;
    if (!name || !*name) return -1;
    if (strspn(name, "0123456789") == strlen(name)) {
        id = atoi(name);
        return id >= 1 && id < TABLES_DUELIST_COUNT ? id : -1;
    }
    for (id = 1; id < TABLES_DUELIST_COUNT; id++) {
        const char *each = Tables_DuelistNames[id];
        const char *a = name, *b = each;
        /* duelists.c same_letters: letters and digits only, either case. */
        while (*a && *b) {
            while (*a && !((*a >= '0' && *a <= '9') || (*a >= 'a' && *a <= 'z') || (*a >= 'A' && *a <= 'Z'))) a++;
            while (*b && !((*b >= '0' && *b <= '9') || (*b >= 'a' && *b <= 'z') || (*b >= 'A' && *b <= 'Z'))) b++;
            if (!*a || !*b) break;
            if ((*a >= 'A' && *a <= 'Z' ? *a - 'A' + 'a' : *a) != (*b >= 'A' && *b <= 'Z' ? *b - 'A' + 'a' : *b)) break;
            a++, b++;
        }
        while (*a && !((*a >= '0' && *a <= '9') || (*a >= 'a' && *a <= 'z') || (*a >= 'A' && *a <= 'Z'))) a++;
        while (*b && !((*b >= '0' && *b <= '9') || (*b >= 'a' && *b <= 'z') || (*b >= 'A' && *b <= 'Z'))) b++;
        if (!*a && !*b) return id;
    }
    return -1;
}
const char *Duelists_Name(int duelist)
{
    return duelist >= 1 && duelist < TABLES_DUELIST_COUNT ? Tables_DuelistNames[duelist] : "?";
}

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

/* --- the mod.json the script writes and reads -------------------------------- */

static const char *mod_path(void)
{
    static char path[4096];
    if (!path[0])
        snprintf(path, sizeof path, "%s/mods/pools-mod/mod.json", getenv("MEMORIES_USER_DIR") ? getenv("MEMORIES_USER_DIR") : ".");
    return path;
}

/* mod_write(text): the whole mod.json of "pools-mod", as text. */
static int mod_write(lua_State *L)
{
    size_t size;
    const char *text = luaL_checklstring(L, 1, &size);
    FILE *file = fopen(mod_path(), "wb");
    if (!file) { lua_pushnil(L); lua_pushstring(L, "the mod.json cannot be written"); return 2; }
    if (fwrite(text, 1, size, file) != size || fclose(file)) {
        lua_pushnil(L);
        lua_pushstring(L, "the mod.json cannot be written");
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

/* mod_read(): the whole mod.json of "pools-mod", as text (nil when it is not there). */
static int mod_read(lua_State *L)
{
    FILE *file = fopen(mod_path(), "rb");
    char *text;
    long size;
    if (!file) { lua_pushnil(L); return 1; }
    fseek(file, 0, SEEK_END);
    size = ftell(file);
    fseek(file, 0, SEEK_SET);
    text = malloc((size_t)size + 1);
    if (text && fread(text, 1, (size_t)size, file) != (size_t)size) { free(text); text = NULL; }
    if (text) text[size] = '\0';
    fclose(file);
    if (!text) { lua_pushnil(L); return 1; }
    lua_pushlstring(L, text, (size_t)size);
    free(text);
    return 1;
}

/* --- the test --------------------------------------------------------------- */

static int traceback(lua_State *L)
{
    /* A check that fails says all there is to say (a text with "mod "): only an error has a traceback. */
    const char *text = luaL_tolstring(L, 1, NULL);
    if (strncmp(text, "mod ", 4) != 0) luaL_traceback(L, L, text, 1);
    return 1;
}

int main(int argc, char **argv)
{
    lua_State *L;
    char mods[4096], folder[4096];
    int failed, handler;
    if (argc < 3) {
        fprintf(stderr, "usage: %s <the editor's Lua folder> <the script>\n", argv[0]);
        return 2;
    }
    snprintf(mods, sizeof mods, "%.4000s/mods", getenv("MEMORIES_USER_DIR") ? getenv("MEMORIES_USER_DIR") : ".");
    snprintf(folder, sizeof folder, "%.4000s/pools-mod", mods);
    mkdir(getenv("MEMORIES_USER_DIR") ? getenv("MEMORIES_USER_DIR") : "", 0777);
    mkdir(mods, 0777);
    mkdir(folder, 0777);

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
    lua_pushcfunction(L, mod_write);
    lua_setglobal(L, "mod_write");
    lua_pushcfunction(L, mod_read);
    lua_setglobal(L, "mod_read");

    lua_pushcfunction(L, traceback);
    handler = lua_gettop(L);
    failed = luaL_loadfile(L, argv[2]) != LUA_OK;
    if (!failed) {
        /* The script's `...`: the editor's folder, and what follows the script on the command line. */
        lua_pushstring(L, argv[1]);
        for (int i = 3; i < argc; i++) lua_pushstring(L, argv[i]);
        failed = lua_pcall(L, argc - 2, 0, handler) != LUA_OK;
    }
    if (failed) fprintf(stderr, "%s\n", lua_tostring(L, -1));
    lua_close(L);
    return failed;
}
