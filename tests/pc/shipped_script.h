#ifndef TESTS_SHIPPED_SCRIPT_H
#define TESTS_SHIPPED_SCRIPT_H
/* A mod's script as it ships, in the port's own script runtime, over a test's stand-ins of the game: yfm.game's functions and
 * variables are the test's, by name (`script_names`), so the script's offsets are held to the game's own structures. The game's
 * calls go through CALL, which finds the function that a script put in a stand-in's place.
 *
 * Included by one file of a program, which links the runtime (src/pc/mods/lua_*.c, CMakeLists.txt). */
#include "pc/mods/lua_game.h"
#include "pc/mods/lua_runtime.h"
#include "pc/mods/lua_yfm.h"
#include "pc/third_party/lua/lauxlib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *name; void *at; } ScriptName;
/* The test's own, up to one without a name. A name that is not there stops the script, as in the game. */
static const ScriptName *script_names;
#define FUNCTION_NAME(name) {#name, (void *)name}
#define VARIABLE_NAME(name) {#name, (void *)&name}

static void *script_lookup(const char *name)
{
    static int nothing; /* a test with no names: of a script's part that asks nothing of the game */
    if (!script_names) return &nothing;
    for (const ScriptName *one = script_names; one->name; one++) if (!strcmp(one->name, name)) return one->at;
    return NULL;
}

static struct { void *function, *replacement; } script_hooks[32];
static int script_hook_count;
static int script_hook(MemoriesLua *lua, void *function, void *replacement, void **original)
{
    (void)lua;
    if (script_hook_count == 32) return 0;
    script_hooks[script_hook_count].function = function;
    script_hooks[script_hook_count].replacement = replacement;
    *original = function;
    return ++script_hook_count;
}
static void script_unhook(MemoriesLua *lua, int token) { (void)lua, (void)token; }
static void *script_hooked(void *function)
{
    for (int i = 0; i < script_hook_count; i++) if (script_hooks[i].function == function) return script_hooks[i].replacement;
    return function;
}
#define CALL(function) ((__typeof__(&function))script_hooked((void *)function))

static void script_failed(MemoriesLua *lua)
{
    fprintf(stderr, "script error: %s\n", MemoriesLua_Status(lua)->why);
    abort();
}
static int script_allowed(MemoriesLua *lua) { (void)lua; return 1; }
static int script_no_frame(void) { return 0; }

#define SCRIPT_BUDGET 2000000000L /* a whole plan at once, which the game spreads over frames */

/* The script loaded as the game does, and what it returned as the global `shipped`. */
static int script_body(lua_State *L)
{
    const char *const *text = lua_touserdata(L, 1);
    if (luaL_loadbuffer(L, text[0], strlen(text[0]), text[1])) return lua_error(L);
    lua_call(L, 0, 1);
    lua_setglobal(L, "shipped");
    return 0;
}
static MemoriesLua *script_start(const MemoriesLuaHost *host)
{
    static const LuaGameHost game = {script_lookup, script_hook, script_unhook, script_allowed, script_failed, script_no_frame};
    char why[256];
    char *text = MemoriesLua_ReadScript(host->mod_directory, "main.lua", NULL, why, sizeof(why));
    const char *given[2] = {text, "@main.lua"};
    MemoriesLua *lua;
    if (!text) {
        fprintf(stderr, "%s/main.lua: %s\n", host->mod_directory, why);
        abort();
    }
    LuaGame_SetHost(&game);
    lua = MemoriesLua_New(host, 64u << 20);
    if (!lua) abort();
    if (!MemoriesLua_Run(lua, script_body, given, "the script", SCRIPT_BUDGET)) script_failed(lua);
    free(text);
    return lua;
}

/* A piece of Lua in the script's own state, which has to run. */
static int script_text(lua_State *L)
{
    if (luaL_loadstring(L, lua_touserdata(L, 1))) return lua_error(L);
    lua_call(L, 0, 0);
    return 0;
}
__attribute__((unused)) static void script_run(MemoriesLua *lua, const char *text)
{
    union { const char *text; void *pointer; } body = {text};
    if (MemoriesLua_Run(lua, script_text, body.pointer, "test", SCRIPT_BUDGET)) return;
    fprintf(stderr, "in: %s\n", text);
    script_failed(lua);
}
#endif
