/* lua_sandbox.h: the libraries a script mod gets, opened one by one.
 *
 * luaL_openlibs is never called (it opens io, os, package and debug); the
 * upstream openers are used for the libraries that are wanted whole, and
 * the entries that are not are removed from each table afterwards. The Lua
 * sources are not edited for this (src/pc/third_party/lua stays upstream's). */
#include "lua_sandbox.h"
#include "lua_library.h"
#include "lua_runtime.h"
#include "pc/third_party/lua/lauxlib.h"
#include "pc/third_party/lua/lualib.h"
#include <stddef.h>

/* A table's entries by name, one library's removals. */
static void remove_entries(lua_State *L, const char *table, const char *const *names)
{
    for (; *names; names++) {
        lua_getglobal(L, table);
        lua_pushnil(L);
        lua_setfield(L, -2, *names);
        lua_pop(L, 1);
    }
}

/* What the base library would give and a script may not have. */
static const char *const base_removed[] = {"collectgarbage", "dofile", "loadfile", NULL};
/* string.dump makes bytecode, which a script may not load either. */
static const char *const string_removed[] = {"dump", NULL};
/* The game's play must not depend on a script: Lua's random is a sequence of
 * its own, seeded from the clock and the address of its state. yfm.random is
 * the mods' one, which a replay and a save state carry (mod_libc.c). */
static const char *const math_removed[] = {"random", "randomseed", NULL};

/* load takes text only: bytecode can crash Lua. The rest of its arguments go on
 * as they came (an environment that is nil is not one that was not given). */
static const char *const load_wrapper =
    "local raw = load\n"
    "function load(chunk, name, mode, ...)\n"
    "  if type(mode) == 'string' and mode:find('b', 1, true) and not mode:find('t', 1, true) then\n"
    "    error('this script is compiled bytecode: ship its source', 2)\n"
    "  end\n"
    "  return raw(chunk, name, 't', ...)\n"
    "end\n";

/* setmetatable, but for a table with __gc: Lua runs a finalizer with its hooks
 * off, so no budget would stop one that does not end. (It takes notice of
 * __gc only here, not of one set later.) */
static int safe_setmetatable(lua_State *L)
{
    if (lua_type(L, 2) == LUA_TTABLE) {
        lua_pushliteral(L, "__gc");
        if (lua_rawget(L, 2) != LUA_TNIL) return luaL_error(L, "a metatable with __gc is not allowed in a script");
        lua_pop(L, 1);
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, 1);
    return 1;
}

/* table.name becomes `instead`, with what it was as its upvalue. */
static void wrap_function(lua_State *L, const char *table, const char *name, lua_CFunction instead)
{
    lua_getglobal(L, table);
    lua_getfield(L, -1, name);
    lua_pushcclosure(L, instead, 1);
    lua_setfield(L, -2, name);
    lua_pop(L, 1);
}

static void open_library(lua_State *L, const char *name, lua_CFunction open)
{
    luaL_requiref(L, name, open, 1);
    lua_pop(L, 1);   /* the library is in _G and in package.loaded */
}

void MemoriesLuaSandbox_Open(lua_State *L)
{
    open_library(L, LUA_GNAME, luaopen_base);
    remove_entries(L, LUA_GNAME, base_removed);
    wrap_function(L, LUA_GNAME, "setmetatable", safe_setmetatable);
    open_library(L, LUA_TABLIBNAME, luaopen_table);
    open_library(L, LUA_STRLIBNAME, luaopen_string);
    remove_entries(L, LUA_STRLIBNAME, string_removed);
    open_library(L, LUA_MATHLIBNAME, luaopen_math);
    remove_entries(L, LUA_MATHLIBNAME, math_removed);
    open_library(L, LUA_UTF8LIBNAME, luaopen_utf8);
    /* coroutine is safe and useful; no host function ever yields, so a script
     * can only yield inside its own coroutine. */
    open_library(L, LUA_COLIBNAME, luaopen_coroutine);
    MemoriesLuaLibrary_Open(L);
    if (luaL_dostring(L, load_wrapper) != LUA_OK) { /* no load at all rather than one that takes bytecode */
        lua_pop(L, 1);
        lua_pushnil(L);
        lua_setglobal(L, "load");
    }
}
