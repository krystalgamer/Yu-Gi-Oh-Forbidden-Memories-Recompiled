/* yfm.game's pointers where the game's memory is translated (Android, macOS): lua_game.c built with MEMORIES_TRANSLATED over
 * the real token arena (translated_runtime.c). The game hands on a place in its memory as the console's word or as the
 * machine's pointer; a script has to see one of them only, or `==` and `-` between two of its pointers are silently wrong. */
#include "pc/guest/translated_runtime.h"
#include "pc/mods/lua_game.h"
#include "pc/third_party/lua/lauxlib.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define CHANNELS 0x801A8000u /* gText_aChannels: a variable of the game's, listed by its word */
#define BLOCK 0xD0000000u    /* a block of the port's: the arena's first word */
#define NOWHERE 0xDFFF0000u  /* in the arena, but of no block */
#define CODE 0x80012340u     /* a function's word */

static MemoriesMemory *memory;
static unsigned char *block;
static uintptr_t got, gives; /* what a function of the game's was given, and what it gives */
static struct { void *function, *replacement; } hooks[8];
static int hook_count;

/* Memory above 4 GB, as the phone's is: a lower address is taken for a word. */
static void *high_memory(size_t size)
{
#ifdef _WIN32
    return VirtualAlloc((void *)(uintptr_t)0x7000000000u, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    return calloc(1, size); /* large: of its own mapping, not beside the program */
#endif
}
static uintptr_t destroy(uintptr_t box) { got = box; return 0; }
static uintptr_t init_entry(uintptr_t a, uintptr_t b, uintptr_t c) { (void)a, (void)b, (void)c; return gives; }

static void *lookup(const char *name)
{
    union { uintptr_t (*one)(uintptr_t); uintptr_t (*three)(uintptr_t, uintptr_t, uintptr_t); void *pointer; } at;
    if (!strcmp(name, "gText_aChannels")) return (void *)(uintptr_t)CHANNELS;
    if (!strcmp(name, "gNowhere")) return (void *)(uintptr_t)NOWHERE;
    if (!strcmp(name, "block")) return block;
    if (!strcmp(name, "TextBox_Destroy")) return at.one = destroy, at.pointer;
    if (!strcmp(name, "DuelEffect_InitEntry")) return at.three = init_entry, at.pointer;
    return NULL;
}
static int hook(MemoriesLua *lua, void *function, void *replacement, void **original)
{
    (void)lua;
    hooks[hook_count].function = function, hooks[hook_count].replacement = replacement;
    *original = function;
    return ++hook_count;
}
static void unhook(MemoriesLua *lua, int token) { (void)lua, (void)token; }
static int allowed(MemoriesLua *lua) { (void)lua; return 1; }
static void failed(MemoriesLua *lua) { fprintf(stderr, "%s\n", MemoriesLua_Status(lua)->why); }
static int no_frame(void) { return 0; }

/* As the game calls a function: its replacement, if a script gave one. */
static uintptr_t game_calls(const char *name, uintptr_t argument)
{
    union { void *pointer; uintptr_t (*one)(uintptr_t); uintptr_t (*three)(uintptr_t, uintptr_t, uintptr_t); } at = {lookup(name)};
    for (int i = 0; i < hook_count; i++) if (hooks[i].function == at.pointer) at.pointer = hooks[i].replacement;
    return strcmp(name, "DuelEffect_InitEntry") ? at.one(argument) : at.three(0, 0, 0);
}

static int run_text(lua_State *L)
{
    if (luaL_loadstring(L, lua_touserdata(L, 1))) return lua_error(L);
    lua_call(L, 0, 0);
    return 0;
}
static void run(MemoriesLua *lua, const char *text)
{
    union { const char *text; void *pointer; } body = {text};
    if (!MemoriesLua_Run(lua, run_text, body.pointer, "test", MEMORIES_LUA_LOAD_BUDGET)) {
        fprintf(stderr, "%s\nin: %s\n", MemoriesLua_Status(lua)->why, text);
        abort();
    }
}
static void word_at(unsigned offset, uint32_t value) { Memories_WriteLE32(memory->ram + (CHANNELS & 0x1FFFFF) + offset, value); }

int main(void)
{
    static const LuaGameHost game = {lookup, hook, unhook, allowed, failed, no_frame};
    MemoriesLuaHost host;
    MemoriesLua *lua;
    union { uintptr_t (*function)(uintptr_t); void (*plain)(void); } code = {destroy};
    memset(&host, 0, sizeof(host));
    memory = high_memory(sizeof(*memory) + 4096);
    assert(memory && (uintptr_t)memory > UINT32_MAX);
    block = (unsigned char *)(memory + 1) + 64; /* past what the game has */
    assert(!GuestRuntime_Bind(memory) && !GuestRuntime_RegisterData(block, 64, BLOCK));
    assert(!GuestRuntime_RegisterFunction(CODE, code.plain));
    LuaGame_SetHost(&game);
    lua = MemoriesLua_New(&host, 0);
    assert(lua);

    /* The words that the game keeps: its variable's, a block's, a function's, a mark, one of nothing, a small number. */
    word_at(0, CHANNELS + 0x90), word_at(4, BLOCK + 8), word_at(8, CODE), word_at(12, 0xFFFFFFFFu), word_at(16, NOWHERE), word_at(20, 5);
    Memories_WriteLE32(block, CHANNELS + 0x90);
    run(lua, "game, base = yfm.game, yfm.game.address('gText_aChannels')\n"
             "assert(game.read(game.address('block'), 'pointer') == base + 0x90, 'the address and a pointer read')\n"
             "assert(game.read(base, 'pointer') == base + 0x90, 'a pointer read')\n"
             "assert(game.read(base, 'pointer', 4) == game.address('block') + 8)\n"
             "assert(game.read(base, 'function', 8) == game.address('TextBox_Destroy'))\n");
    /* What is no pointer stays as it is, and does not stop the game. */
    run(lua, "assert(game.read(base, 'pointer', 12) == 0xFFFFFFFF and game.read(base, 'pointer', 16) == 0xDFFF0000)\n"
             "assert(game.read(base, 'pointer', 20) == 5 and game.read(base, 'pointer', 24) == 0)\n"
             "assert(game.read(base, 'function', 16) == 0xDFFF0000 and game.read(base, 'function', 24) == 0)\n"
             "assert(game.address('gNowhere') == 0xDFFF0000)\n");
    /* Written, a pointer is the game's word again. */
    run(lua, "game.write(base, 'pointer', 28, base + 0x90) game.write(base, 'pointer', 32, game.address('block') + 8)\n"
             "assert(game.read(base, 'u32', 28) == 0x801A8090 and game.read(base, 'u32', 32) == 0xD0000008)\n");
    /* A pointer that a function wrote through a parameter, whole and in either spelling. */
    run(lua, "game.write(base, 'written', 40, 0x801A8090) assert(game.read(base, 'written', 40) == base + 0x90)\n"
             "game.write(base, 'written', 40, base + 0x90) assert(game.read(base, 'written', 40) == base + 0x90)\n");

    /* What a script hands to a function is what the game would: its memory's word. */
    run(lua, "game.call('TextBox_Destroy', base + 0x90)");
    assert(got == CHANNELS + 0x90);
    run(lua, "game.call('TextBox_Destroy', game.address('block'))");
    assert(got == (uintptr_t)block);
    gives = CHANNELS + 0x120;
    run(lua, "assert(game.call('DuelEffect_InitEntry', 0, 0, 0) == base + 0x120, 'a result')");

    /* A hook's arguments and the original's result, in either spelling; and they go on as they came. */
    run(lua, "game.hook('TextBox_Destroy', function(original, box) at = box original(box) end)\n"
             "game.hook('DuelEffect_InitEntry', function(original, ...) at = original(...) return other or at end)");
    {
        const uintptr_t channel = (uintptr_t)memory->ram + (CHANNELS & 0x1FFFFF) + 0x90;
        const uintptr_t boxes[] = {CHANNELS + 0x90, channel, (uintptr_t)(intptr_t)(int32_t)(CHANNELS + 0x90), CHANNELS + 0x90 - 0x80000000u + 0xA0000000u};
        for (size_t i = 0; i < sizeof(boxes) / sizeof(boxes[0]); i++) {
            game_calls("TextBox_Destroy", boxes[i]);
            run(lua, "assert(at - base == 0x90, 'a hook\\'s argument')");
            assert(got == boxes[i]);
            gives = boxes[i];
            assert(game_calls("DuelEffect_InitEntry", 0) == boxes[i]);
            run(lua, "assert(at - base == 0x90, 'the original\\'s result')");
        }
        game_calls("TextBox_Destroy", BLOCK + 8);
        run(lua, "assert(at == game.address('block') + 8)");
        assert(got == BLOCK + 8);
        game_calls("TextBox_Destroy", UINTPTR_MAX);
        run(lua, "assert(at == -1)");
        assert(got == UINTPTR_MAX);
        run(lua, "other = base");
        assert(game_calls("DuelEffect_InitEntry", 0) == CHANNELS);
        /* Android's heap: a tag in the top byte, a negative number to Lua. */
        gives = (uintptr_t)0xB400007812345678u;
        run(lua, "other = nil tagged = game.call('DuelEffect_InitEntry', 0, 0, 0)\n"
                 "assert(tagged < 0 and tagged == 0xB400007812345678 and tagged + 8 - tagged == 8)\n"
                 "assert(string.format('%x', tagged) == 'b400007812345678')");
        game_calls("TextBox_Destroy", gives);
        assert(got == gives);
    }
    MemoriesLua_Free(lua);
    GuestRuntime_Reset();
    return 0;
}
