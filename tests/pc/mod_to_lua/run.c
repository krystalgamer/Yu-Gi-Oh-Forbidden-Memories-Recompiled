/* A mod in C and what tools/pc/mod_to_lua.py made of it, side by side in one process: the same calls to both, and every result, line of
 * the log and byte of the "game" has to be the same. The C is tests/pc/mod_to_lua/pieces, linked in; the script runs in the game's own
 * runtime (src/pc/mods/lua_*.c), so yfm.game here is the real one.
 *   run DIRECTORY [ROUNDS]     DIRECTORY has the converted main.lua
 * Prints a line for each piece that differs, "numbers 3 (-7, 2): C -3, Lua -4", and ends with 1 when there is one. */
#include "pieces/pieces.h"
#include "pc/mods/modapi.h"
#include "pc/mods/lua_game.h"
#include "pc/mods/lua_runtime.h"
#include "pc/mods/lua_yfm.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef s32 (*Piece)(s32, s32, s32);
#define FILES 5
extern const int piece_counts[FILES]; /* how many each file of the pieces has: pieces.c */
static Piece pieces[2][FILES];
static int script;   /* whose turn it is */

/* --- the game ------------------------------------------------------------ */

TestRecord gTest_aRecords[RECORDS];
TestRecord *G32 gTest_pFirst;
u16 gTest_wFlags;
s8 gTest_bSigned;
s32 gTest_adwNumbers[8];
u8 gTest_abText[32];

s32 Ai_FindFavorableFieldTarget(TestRect *rect) { return rect->x * 3 + rect->y * 5 + rect->w * 7 + rect->h; }
/* These two take and give an address, and can be replaced, by each side for itself. */
static TestRecord *(*coefficients[2])(s32);
static void (*adders[2])(TestRecord *, s32);
static TestRecord *coefficient_itself(s32 index) { return &gTest_aRecords[index]; }
static void add_itself(TestRecord *record, s32 amount) { record->a = (s16)amount; record->d++; }
TestRecord *ModelEffect_GetCoefficient(s32 index) { return (coefficients[script] ? coefficients[script] : coefficient_itself)(index); }
void BuildDeck_AddCard(TestRecord *record, s32 amount) { (adders[script] ? adders[script] : add_itself)(record, amount); }
int Cards_MonsterEffects(int id, const TestRecord **out) { *out = &gTest_aRecords[id]; return RECORDS - 1 - id; }
s32 MonsterEffects_AiBattleEdge(s32 a, s32 b, s32 c) { return (s32)((u32)a * 3u ^ (u32)b) + c; }
s32 Color_HslToBgr555Pixel(s32 which, s32 a, s32 b) { return which + a + b; }
s32 DisplayObject_StepToward(s32 which, s32 a, s32 b) { return which + a + b; }
s32 Model_SeparateViewFromSlots(s32 which, s32 a, s32 b) { return (which & 0xFFFF) * 3 + (a & 0xFFFF) - b; }
s32 SD_EnqueueCdFade(s32 which, s32 a, s32 b) { return which + a + b; }
static s32 pitch_itself(s32 which, s32 a, s32 b, s32 depth) { return (a & 0xFFFF) - b % 1000 + depth + which; }
s32 SD_PitchFromNote(s32 which, s32 a, s32 b, s32 depth) /* as the game calls it: whatever is in its place now */
{
    return (pieces[script][4] ? (s32 (*)(s32, s32, s32, s32))pieces[script][4] : pitch_itself)(which, a, b, depth);
}

static const struct { const char *name; void *at; } names[] = {
    {"gTest_aRecords", gTest_aRecords}, {"gTest_pFirst", &gTest_pFirst}, {"gTest_wFlags", &gTest_wFlags}, {"gTest_bSigned", &gTest_bSigned},
    {"gTest_adwNumbers", gTest_adwNumbers}, {"gTest_abText", gTest_abText},
    {"Ai_FindFavorableFieldTarget", (void *)Ai_FindFavorableFieldTarget}, {"ModelEffect_GetCoefficient", (void *)ModelEffect_GetCoefficient},
    {"BuildDeck_AddCard", (void *)BuildDeck_AddCard}, {"Cards_MonsterEffects", (void *)Cards_MonsterEffects},
    {"MonsterEffects_AiBattleEdge", (void *)MonsterEffects_AiBattleEdge}, {"Color_HslToBgr555Pixel", (void *)Color_HslToBgr555Pixel},
    {"DisplayObject_StepToward", (void *)DisplayObject_StepToward}, {"Model_SeparateViewFromSlots", (void *)Model_SeparateViewFromSlots},
    {"SD_EnqueueCdFade", (void *)SD_EnqueueCdFade}, {"SD_PitchFromNote", (void *)SD_PitchFromNote},
};
static void *lookup(const char *name)
{
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (!strcmp(names[i].name, name)) return names[i].at;
    return NULL;
}

typedef struct {
    TestRecord records[RECORDS];
    u32 first, flags, sign;
    s32 numbers[8];
    u8 text[32];
} Memory;
static Memory look(void)
{
    Memory now;
    memset(&now, 0, sizeof now);
    memcpy(now.records, gTest_aRecords, sizeof now.records);
    now.first = (u32)(uintptr_t)gTest_pFirst, now.flags = gTest_wFlags, now.sign = (u8)gTest_bSigned;
    memcpy(now.numbers, gTest_adwNumbers, sizeof now.numbers);
    memcpy(now.text, gTest_abText, sizeof now.text);
    return now;
}
static void put_back(const Memory *was)
{
    memcpy(gTest_aRecords, was->records, sizeof was->records);
    gTest_pFirst = (TestRecord *)(uintptr_t)was->first, gTest_wFlags = (u16)was->flags, gTest_bSigned = (s8)was->sign;
    memcpy(gTest_adwNumbers, was->numbers, sizeof was->numbers);
    memcpy(gTest_abText, was->text, sizeof was->text);
}

/* --- both hosts ------------------------------------------------------------- */

static char logged[2][4096];
static void say(const char *text)
{
    size_t used = strlen(logged[script]);
    snprintf(logged[script] + used, sizeof logged[0] - used, "%s\n", text);
}
static const char *const files[FILES] = {"numbers", "memory", "control", "texts", "review"};
static Piece const hooked[FILES] = {Color_HslToBgr555Pixel, DisplayObject_StepToward, Model_SeparateViewFromSlots, SD_EnqueueCdFade, (Piece)SD_PitchFromNote};
static int take(void *function, void *replacement, void **original)
{
    if (function == (void *)BuildDeck_AddCard) {
        adders[script] = (void (*)(TestRecord *, s32))replacement;
        if (original) *original = (void *)add_itself;
        return FILES + 1;
    }
    if (function == (void *)ModelEffect_GetCoefficient) {
        coefficients[script] = (TestRecord *(*)(s32))replacement;
        if (original) *original = (void *)coefficient_itself;
        return FILES + 2;
    }
    for (int i = 0; i < FILES; i++) {
        if ((void *)hooked[i] != function) continue;
        pieces[script][i] = (Piece)replacement;
        if (original) *original = i == 4 ? (void *)pitch_itself : function;
        return i + 1;
    }
    return 0;
}

static MemoriesModCallback events[2];
static void *kept_state;
static size_t kept_size;
static void c_log(const MemoriesModHost *host, const char *format, ...)
{
    char line[512];
    va_list arguments;
    (void)host;
    va_start(arguments, format);
    vsnprintf(line, sizeof line, format, arguments);
    va_end(arguments);
    say(line);
}
static long c_limit(const MemoriesModHost *host, const char *name) { (void)host; return !strcmp(name, "attack") ? 9999 : -1; }
static long lua_limit(void *context, const char *name) { (void)context; return !strcmp(name, "attack") ? 9999 : -1; }
static int c_setting(const MemoriesModHost *host, const char *key, int fallback) { (void)host; (void)key; return fallback; }
/* Each side's own folder of files. */
static const char *folder;
static void *open_file(const char *name, const char *mode)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s-%s", folder, script ? "lua" : "c", name);
    return fopen(path, mode);
}
static FILE *c_open_data(const MemoriesModHost *host, const char *name, const char *mode) { (void)host; return open_file(name, mode); }
static void *lua_open_data(void *context, const char *name, const char *mode) { (void)context; return open_file(name, mode); }
static int lua_close_data(void *context, void *file) { (void)context; return fclose(file); }
static size_t lua_read_data(void *context, void *file, void *out, size_t size) { (void)context; return fread(out, 1, size, file); }
static size_t lua_write_data(void *context, void *file, const void *data, size_t size) { (void)context; return fwrite(data, 1, size, file); }
static int c_hook(const MemoriesModHost *host, void *function, void *replacement, void **original) { (void)host; return take(function, replacement, original); }
static int c_state(const MemoriesModHost *host, void *data, size_t size, unsigned version) { (void)host; (void)version; kept_state = data; kept_size = size; return 1; }
static int c_subscribe(const MemoriesModHost *host, unsigned event, int priority, MemoriesModCallback callback)
{
    (void)host;
    (void)priority;
    events[event == MEMORIES_EVENT_FUSION] = callback;
    return 1;
}

static int handlers[2][2];
static void lua_log(void *context, const char *text) { (void)context; say(text); }
static int lua_log_enabled(void *context) { (void)context; return 1; }
/* As Mods_Setting: the default that the mod.json declares, before the script's own. The new one has the C's. */
static int declared_other = 3;
static int lua_setting(void *context, const char *key, int fallback) { (void)context; return !strcmp(key, "same") ? 12 : !strcmp(key, "other") ? declared_other : fallback; }
static int lua_subscribe(void *context, unsigned event, int phase, int priority, int handler)
{
    (void)context;
    (void)priority;
    handlers[event == MEMORIES_EVENT_FUSION][phase] = handler;
    return 1;
}
static int game_hook(MemoriesLua *lua, void *function, void *replacement, void **original) { (void)lua; return take(function, replacement, original); }
static void game_unhook(MemoriesLua *lua, int token) { (void)lua; (void)token; }
static int game_allowed(MemoriesLua *lua) { (void)lua; return 1; }
static int game_no_frame(void) { return 0; }
static void game_failed(MemoriesLua *lua) { printf("the script ended: %s\n", MemoriesLua_Status(lua)->why); }

/* --- the calls ------------------------------------------------------------------ */

static unsigned long long seed = 1;
static u32 draw(void)
{
    seed = seed * 6364136223846793005ull + 1442695040888963407ull;
    return (u32)(seed >> 32);
}
/* Any number, and the ones at the edges of a type more often. */
static s32 any(void)
{
    static const s32 edges[] = {0, 1, -1, 2, -2, 7, -7, 8, 127, 128, -128, -129, 255, 256, 32767, 32768, -32768, -32769, 65535, 65536, 70000,
                                0x7FFFFFFF, -0x7FFFFFFF - 1, -0x7FFFFFFF, 0x40000000, -0x40000000};
    const u32 way = draw() % 4;
    if (way == 0) return edges[draw() % (sizeof edges / sizeof *edges)];
    if (way == 1) return (s32)(draw() % 401) - 200;
    if (way == 2) return (s32)(draw() % 200001) - 100000;
    return (s32)draw();
}

static int wrong[FILES][33]; /* the last: the wrapped original, which is called as 100 */
static int row(int which) { return which < 32 ? which : 32; }
static void differ(int file, int which, s32 a, s32 b, const char *what, long c, long lua)
{
    if (wrong[file][row(which)]++) return;
    printf("%s %d (%d, %d): %s C %ld, Lua %ld\n", files[file], which, a, b, what, c, lua);
}

static int check_events(MemoriesLua *lua)
{
    int bad = 0;
    for (int i = 0; i < 300; i++) {
        MemoriesModEvent c = {MEMORIES_EVENT_DAMAGE, MEMORIES_BEFORE, i & 1, (int)(draw() % 9000), 0, 8000, 0}, other = c;
        script = 0, events[0](&c);
        script = 1;
        if (!MemoriesLuaYfm_Event(lua, handlers[0][MEMORIES_BEFORE], &other)) return 1;
        if (c.b != other.b || c.handled != other.handled || c.result != other.result)
            bad = 1, printf("event damage: C %d %d %d, Lua %d %d %d\n", c.b, c.handled, c.result, other.b, other.handled, other.result);
        c = (MemoriesModEvent){MEMORIES_EVENT_FUSION, MEMORIES_AFTER, 1 + i, 2, 0, i * 3, 0}, other = c;
        script = 0, logged[0][0] = 0, events[1](&c);
        script = 1, logged[1][0] = 0;
        if (!MemoriesLuaYfm_Event(lua, handlers[1][MEMORIES_AFTER], &other)) return 1;
        if (strcmp(logged[0], logged[1])) bad = 1, printf("event fusion: C \"%s\", Lua \"%s\"\n", logged[0], logged[1]);
        if (bad) return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    static const LuaGameHost game = {lookup, game_hook, game_unhook, game_allowed, game_failed, game_no_frame};
    static MemoriesModHost host;
    static MemoriesMod mod;
    MemoriesLuaHost lua_host;
    MemoriesLua *lua;
    const int rounds = argc > 2 ? atoi(argv[2]) : 400;
    static unsigned char kept[2][65536];
    int bad = 0;
    memset(&lua_host, 0, sizeof lua_host);
    if (argc < 2) return 2;
    host.api = MEMORIES_MOD_API, host.id = "pieces", host.log = c_log, host.setting = c_setting, host.hook = c_hook, host.subscribe = c_subscribe;
    host.register_state = c_state, host.limit = c_limit, lua_host.limit = lua_limit, host.open_data = c_open_data, folder = argv[1];
    lua_host.open_data = lua_open_data, lua_host.close_data = lua_close_data, lua_host.read_data = lua_read_data, lua_host.write_data = lua_write_data;
    if (!MemoriesModInit(&host, &mod)) return 2;
    lua_host.mod_id = "pieces", lua_host.mod_directory = argv[1], lua_host.log = lua_log, lua_host.log_enabled = lua_log_enabled;
    lua_host.setting = lua_setting, lua_host.subscribe = lua_subscribe;
    if (getenv("PIECES_OTHER")) declared_other = atoi(getenv("PIECES_OTHER"));
    LuaGame_SetHost(&game);
    for (script = 0; script < 2; script++) { /* a run before this one's */
        FILE *old = open_file("notes.txt", "w");
        if (old) fclose(old);
    }
    script = 1;
    lua = MemoriesLua_New(&lua_host, 0);
    if (!MemoriesLua_Load(lua, "main.lua", MEMORIES_LUA_LOAD_BUDGET)) {
        printf("the script ended: %s\n", MemoriesLua_Status(lua)->why);
        return 1;
    }
    for (int i = 0; i < RECORDS; i++) {
        TestRecord *r = &gTest_aRecords[i];
        r->a = (s16)draw(), r->b = (u8)draw(), r->c = (s8)draw(), r->d = (s32)draw(), r->low = draw(), r->middle = draw(), r->high = draw();
        r->next = i + 1 < RECORDS ? r + 1 : NULL;
        for (int k = 0; k < 4; k++) r->list[k] = (u16)draw(), r->at[k & 1].x = (s16)draw(), r->at[k & 1].y = (s16)draw();
    }
    gTest_pFirst = gTest_aRecords;
    strcpy((char *)gTest_abText, "A text in the game");
    for (int round = 0; round < rounds; round++) {
        if (round == rounds / 2 && kept_state) { /* a save state of now, other calls, and back */
            memcpy(kept[0], kept_state, kept_size);
            if (!MemoriesLuaYfm_PackState(lua, kept[1], sizeof kept[1])) return printf("the script's state cannot be kept\n"), 1;
        }
        if (round == rounds / 2 + 20 && kept_state) {
            memcpy(kept_state, kept[0], kept_size);
            MemoriesLuaYfm_UnpackState(lua, kept[1], sizeof kept[1]);
            script = 0;
            if (mod.reset) mod.reset();
            script = 1;
            MemoriesLua_Call(lua, "reset", MEMORIES_LUA_CALLBACK_BUDGET);
        }
        script = 0;
        if (mod.frame) mod.frame();
        script = 1;
        if (!MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET)) return printf("the script ended: %s\n", MemoriesLua_Status(lua)->why), 1;
        for (int file = 0; file < FILES; file++) for (int which = 0; which <= piece_counts[file]; which++) {
            if (file == 3 && which == 7 && round % 50) continue; /* the piece with files: a busy disk is slow */
            if (!pieces[0][file]) continue; /* random_c.py has one file */
            if (which == piece_counts[file] && !events[0]) continue;
            const s32 a = any(), b = any(), w = which < piece_counts[file] ? which : 100;
            const Memory before = look();
            Memory after[2];
            s32 result[2];
            for (script = 0; script < 2; script++) {
                put_back(&before);
                logged[script][0] = '\0';
                result[script] = file == 4 ? ((s32 (*)(s32, s32, s32, s32))pieces[script][4])(w, a, b, 0) : pieces[script][file](w, a, b);
                after[script] = look();
            }
            if (!MemoriesLua_State(lua)) return printf("%s %d (%d, %d): it ended there\n", files[file], w, a, b), 1;
            if (result[0] != result[1]) differ(file, w, a, b, "gives", result[0], result[1]);
            else if (memcmp(&after[0], &after[1], sizeof after[0])) differ(file, w, a, b, "the game's memory:", 0, 1);
            else if (strcmp(logged[0], logged[1])) printf("%s %d (%d, %d): the log\n  C   %s  Lua %s", files[file], w, a, b, logged[0], logged[1]), wrong[file][row(w)]++;
            put_back(&after[0]);
        }
    }
    bad = events[0] ? check_events(lua) : 0;
    for (int file = 0; file < FILES; file++) for (int which = 0; which < 33; which++) bad |= wrong[file][which] != 0;
    printf("%d rounds: %s\n", rounds, bad ? "NOT the same" : "the same");
    return bad;
}
