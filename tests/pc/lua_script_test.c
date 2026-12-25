/* Runs a Lua test script with the port's Lua library (src/pc/third_party/lua)
 * and Lua's own functions: lua_script_test SCRIPT [ARGUMENT...]. The
 * arguments are the script's `...`. An error fails the test, with a
 * traceback. For the parts of the in-game editor that are plain Lua
 * (editor/, notes/in-game-editor.md), tested without the game. */
#include "pc/third_party/lua/lauxlib.h"
#include "pc/third_party/lua/lua.h"
#include "pc/third_party/lua/lualib.h"
#include <stdio.h>

/* The libraries the port ships (it leaves out linit.c, and io, os, package and debug). */
static const luaL_Reg libraries[] = {
    {LUA_GNAME, luaopen_base},          {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
    {LUA_MATHLIBNAME, luaopen_math},    {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine},
};

static int traceback(lua_State *L)
{
    luaL_traceback(L, L, luaL_tolstring(L, 1, NULL), 1);
    return 1;
}

/* counted(f, ...): the Lua instructions f(...) runs, to the next COUNT_STEP: what the game holds a script to
 * (src/pc/mods/lua_runtime.c budget_hook, the editor's CALL_BUDGET). */
#define COUNT_STEP 1000
static long counted_steps;
static void count_hook(lua_State *L, lua_Debug *debug)
{
    (void)L;
    (void)debug;
    counted_steps++;
}
static int counted(lua_State *L)
{
    counted_steps = 0;
    lua_sethook(L, count_hook, LUA_MASKCOUNT, COUNT_STEP);
    lua_call(L, lua_gettop(L) - 1, 0);
    lua_sethook(L, NULL, 0, 0);
    lua_pushinteger(L, (lua_Integer)counted_steps * COUNT_STEP);
    return 1;
}

int main(int argc, char **argv)
{
    lua_State *L = luaL_newstate();
    int failed;
    if (!L || argc < 2) {
        fprintf(stderr, "usage: lua_script_test SCRIPT [ARGUMENT...]\n");
        return 2;
    }
    for (size_t i = 0; i < sizeof(libraries) / sizeof(libraries[0]); i++) {
        luaL_requiref(L, libraries[i].name, libraries[i].func, 1);
        lua_pop(L, 1);
    }
    lua_pushcfunction(L, counted);
    lua_setglobal(L, "counted");
    lua_pushcfunction(L, traceback);
    failed = luaL_loadfile(L, argv[1]) != LUA_OK;
    if (!failed) {
        for (int i = 2; i < argc; i++) lua_pushstring(L, argv[i]);
        failed = lua_pcall(L, argc - 2, 0, 1) != LUA_OK;
    }
    if (failed) fprintf(stderr, "%s\n", lua_tostring(L, -1));
    lua_close(L);
    return failed;
}
