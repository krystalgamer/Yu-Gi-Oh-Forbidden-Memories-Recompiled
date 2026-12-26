/* lua_library.h: the library functions that a work (yfm.work, lua_runtime.c) needs otherwise than Lua ships them. */
#include "lua_library.h"
#include "lua_runtime.h"
#include "pc/third_party/lua/lauxlib.h"
#include "pc/third_party/lua/lualib.h"
#include <limits.h>
#include <string.h>

/* --- functions that call the script back ---------------------------------- */

/* table.sort and string.gsub with a function as Lua: a work is suspended in them as anywhere, which in the C ones it
 * cannot be. The same comparisons, reads and writes in the same order as ltablib.c's, so equals are left as it leaves them; the same matches
 * as lstrlib.c's, found by string.find. Given arguments that are right (below). */
static const char *const in_lua =
    "local find, sub, concat, select, type, error = string.find, string.sub, table.concat, select, type, error\n"
    "local function sort(a, lo, up, less)\n"
    "  while lo < up do\n"
    "    local x, y = a[lo], a[up]\n"
    "    if less(y, x) then a[lo] = y a[up] = x end\n"
    "    if up - lo == 1 then return end\n"
    "    local p = (lo + up) // 2\n"
    "    x, y = a[p], a[lo]\n"
    "    if less(x, y) then a[p] = y a[lo] = x\n"
    "    else\n"
    "      y = a[up]\n"
    "      if less(y, x) then a[p] = y a[up] = x end\n"
    "    end\n"
    "    if up - lo == 2 then return end\n"
    "    local pivot, i, j = a[p], lo, up - 1\n"
    "    x = a[j] a[p] = x a[j] = pivot\n"
    "    while true do\n"
    "      i = i + 1 x = a[i]\n"
    "      while less(x, pivot) do\n"
    "        if i == up - 1 then error('invalid order function for sorting') end\n"
    "        i = i + 1 x = a[i]\n"
    "      end\n"
    "      j = j - 1 y = a[j]\n"
    "      while less(pivot, y) do\n"
    "        if j < i then error('invalid order function for sorting') end\n"
    "        j = j - 1 y = a[j]\n"
    "      end\n"
    "      if j < i then break end\n"
    "      a[i] = y a[j] = x\n"
    "    end\n"
    "    a[up - 1] = x a[i] = pivot\n"
    "    if i - lo < up - i then sort(a, lo, i - 1, less) lo = i + 1\n"
    "    else sort(a, i + 1, up, less) up = i - 1 end\n"
    "  end\n"
    "end\n"
    "local function less(x, y) return x < y end\n"
    "local function value(s, from, to, f, ...)\n"
    "  local v\n"
    "  if select('#', ...) == 0 then v = f(sub(s, from, to)) else v = f(...) end\n"
    "  if not v then return sub(s, from, to) end\n"
    "  if type(v) ~= 'string' and type(v) ~= 'number' then error('invalid replacement value (a ' .. type(v) .. ')') end\n"
    "  return v\n"
    "end\n"
    "return function(a, f, n) sort(a, 1, n, f or less) end, function(s, p, f, most)\n"
    "  local out, n, count, at, last, once = {}, 0, 0, 1, 0, sub(p, 1, 1) == '^'\n"
    "  local function one(from, to, ...)\n"
    "    if not from then return false end\n"
    "    if to + 1 == last then\n" /* nothing, right behind the last one */
    "      if at > #s then return false end\n"
    "      n = n + 1 out[n] = sub(s, at, at) at = at + 1\n"
    "      return true\n"
    "    end\n"
    "    count = count + 1\n"
    "    if from > at then n = n + 1 out[n] = sub(s, at, from - 1) end\n"
    "    n = n + 1 out[n] = value(s, from, to, f, ...)\n"
    "    at = to + 1 last = at\n"
    "    return true\n"
    "  end\n"
    "  while count < (most or #s + 1) and one(find(s, p, at)) and not once do end\n"
    "  n = n + 1 out[n] = sub(s, at)\n"
    "  return concat(out), count\n"
    "end\n";

/* Errors of the text above are told as the C functions': at the line that called them. The script's own go on as they are. */
#define HERE "\1"
static int ours_is_done(lua_State *L, int status, lua_KContext context)
{
    const char *told;
    (void)context;
    if (status == LUA_OK || status == LUA_YIELD) return lua_gettop(L);
    told = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
    if (!strncmp(told, HERE ":", 2) && (told = strstr(told, ": "))) {
        if (strncmp(told + 2, "attempt to compare", 18)) luaL_where(L, 1);
        else lua_pushliteral(L, ""); /* which a C function tells without one */
        lua_pushlstring(L, told + 2, strlen(told + 2)); /* not lua_pushstring: charge_object, lua_runtime.c */
        lua_concat(L, 2);
    }
    return lua_error(L);
}
/* Upvalues: Lua's own function, and ours, which is given arguments that are right; else Lua's says what is wrong. */
static int call_ours(lua_State *L, int arguments)
{
    lua_settop(L, arguments);
    lua_pushvalue(L, lua_upvalueindex(2));
    lua_insert(L, 1);
    return ours_is_done(L, lua_pcallk(L, arguments, LUA_MULTRET, 0, 0, ours_is_done), 0);
}
static int our_sort(lua_State *L)
{
    lua_Integer length = lua_istable(L, 1) ? (lua_Integer)lua_rawlen(L, 1) : 0;
    long cost = 10;
    if (lua_istable(L, 1) && (lua_isnoneornil(L, 2) || lua_isfunction(L, 2)) && MemoriesLua_CanSuspend(L)) {
        length = luaL_len(L, 1);
        if (length < 2) return 0;
        luaL_argcheck(L, length < INT_MAX, 1, "array too big");
        lua_settop(L, 2);
        lua_pushinteger(L, length);
        return call_ours(L, 3);
    }
    for (lua_Integer n = length; n > 1; n /= 2) cost += (long)length * 3;
    MemoriesLua_Count(L, cost);
    return lua_tocfunction(L, lua_upvalueindex(1))(L);
}
static int our_gsub(lua_State *L)
{
    if (lua_type(L, 1) == LUA_TSTRING && lua_type(L, 2) == LUA_TSTRING && lua_isfunction(L, 3) &&
        (lua_isnoneornil(L, 4) || lua_isinteger(L, 4)) && MemoriesLua_CanSuspend(L))
        return call_ours(L, 4);
    MemoriesLua_Count(L, 10 + (lua_type(L, 1) == LUA_TSTRING ? (long)(lua_rawlen(L, 1) / 2) : 0));
    return lua_tocfunction(L, lua_upvalueindex(1))(L);
}

/* --- coroutines of a work's ------------------------------------------------ */

/* coroutine.resume and wrap as lcorolib.c's, but that the port can suspend a work inside them: the coroutine is stopped, and
 * so is each that resumed it, down to the work's own; in the next frame each goes on where it was. The script sees none of it. */
static int resumed(lua_State *L, int status, lua_KContext wrap)
{
    lua_State *co = wrap ? lua_tothread(L, lua_upvalueindex(1)) : lua_tothread(L, 1);
    int given = status == LUA_YIELD ? 0 : lua_gettop(L) - !wrap, results = 0, fine = 0;
    void *cut;
    if (!lua_checkstack(co, given)) {
        lua_pushliteral(L, "too many arguments to resume");
    } else {
        lua_xmove(L, co, given);
        cut = MemoriesLua_Resuming(L, co);
        status = lua_resume(co, L, given, &results);
        if (MemoriesLua_Resumed(L, cut) && status == LUA_YIELD) return lua_yieldk(L, 0, wrap, resumed);
        fine = status == LUA_OK || status == LUA_YIELD;
        if (!fine) {
            lua_xmove(co, L, 1);
        } else if (lua_checkstack(L, results + 1)) {
            lua_xmove(co, L, results);
        } else {
            lua_pop(co, results);
            lua_pushliteral(L, "too many results to resume");
            fine = 0;
        }
    }
    if (fine) {
        if (wrap) return results;
        lua_pushboolean(L, 1);
        lua_insert(L, -(results + 1));
        return results + 1;
    }
    if (!wrap) {
        lua_pushboolean(L, 0);
        lua_insert(L, -2);
        return 2;
    }
    status = lua_status(co);
    if (status != LUA_OK && status != LUA_YIELD) { /* an error in it: its variables to be closed are */
        status = lua_closethread(co, L);
        lua_xmove(co, L, 1);
    }
    if (status != LUA_ERRMEM && lua_type(L, -1) == LUA_TSTRING) {
        luaL_where(L, 1);
        lua_insert(L, -2);
        lua_concat(L, 2);
    }
    return lua_error(L);
}
static int our_resume(lua_State *L)
{
    if (!lua_isthread(L, 1)) luaL_typeerror(L, 1, "thread");
    return resumed(L, LUA_OK, 0);
}
static int wrapped(lua_State *L) { return resumed(L, LUA_OK, 1); }
/* A new thread's hook counts from 0, so each is charged what it may run before the hook first fires: many short ones
 * would otherwise cost nothing. */
static int our_create(lua_State *L)
{
    lua_State *co;
    luaL_checktype(L, 1, LUA_TFUNCTION);
    MemoriesLua_Charge(L);
    co = lua_newthread(L);
    lua_pushvalue(L, 1);
    lua_xmove(L, co, 1);
    return 1;
}
static int our_wrap(lua_State *L)
{
    our_create(L);
    lua_pushcclosure(L, wrapped, 1);
    return 1;
}

/* --- what a call costs ------------------------------------------------------ */

/* A C function is one instruction, however much it does. In a work, whose share is there to keep a frame short, it counts
 * by what it is given: the same on every system, as no time is measured. Around the plain function, in its place, so that
 * its errors are as they were. A long text that one makes counts as it is made (lua_runtime.c, charge_object). What a pattern
 * goes back over is not known, and not in it.
 * SEARCH: the places looked at, up to the match or to the end. LETTERS: the text's length. SHIFT: the elements moved. RANGE: from
 * the number `at` to the one behind it, else from 1 to the length. RESULTS: how many it gives. */
enum { FLAT, SEARCH, LETTERS, SHIFT, RANGE, RESULTS };
static const struct { const char *library, *name; int kind, cost, at, each, of; } costs[] = { /* `each` for `of` of them */
    {LUA_GNAME, "load", LETTERS, 50, 0, 1, 1},
    {LUA_GNAME, "tostring", FLAT, 8, 0, 0, 1},
    {LUA_STRLIBNAME, "byte", RESULTS, 3, 0, 1, 2},
    {LUA_STRLIBNAME, "char", FLAT, 4, 0, 0, 1},
    {LUA_STRLIBNAME, "find", SEARCH, 6, 3, 1, 2},
    {LUA_STRLIBNAME, "format", FLAT, 25, 0, 0, 1},
    {LUA_STRLIBNAME, "lower", LETTERS, 4, 0, 1, 4},
    {LUA_STRLIBNAME, "match", SEARCH, 8, 3, 1, 2},
    {LUA_STRLIBNAME, "pack", FLAT, 10, 0, 0, 1},
    {LUA_STRLIBNAME, "rep", FLAT, 5, 0, 0, 1},
    {LUA_STRLIBNAME, "reverse", LETTERS, 4, 0, 1, 4},
    {LUA_STRLIBNAME, "sub", FLAT, 4, 0, 0, 1},
    {LUA_STRLIBNAME, "unpack", RESULTS, 5, 0, 1, 1},
    {LUA_STRLIBNAME, "upper", LETTERS, 4, 0, 1, 4},
    {LUA_TABLIBNAME, "concat", RANGE, 5, 3, 2, 1},
    {LUA_TABLIBNAME, "insert", SHIFT, 4, 3, 1, 1},
    {LUA_TABLIBNAME, "move", RANGE, 5, 2, 2, 1},
    {LUA_TABLIBNAME, "pack", RANGE, 5, 0, 1, 1},
    {LUA_TABLIBNAME, "remove", SHIFT, 4, 2, 1, 1},
    {LUA_TABLIBNAME, "unpack", RESULTS, 5, 0, 1, 1},
    {LUA_UTF8LIBNAME, "char", FLAT, 8, 0, 0, 1},
    {LUA_UTF8LIBNAME, "codepoint", RESULTS, 5, 0, 1, 2},
    {LUA_UTF8LIBNAME, "len", LETTERS, 5, 0, 1, 4},
    {LUA_UTF8LIBNAME, "offset", LETTERS, 5, 0, 1, 16},
};

static lua_Integer number_or(lua_State *L, int index, lua_Integer otherwise)
{
    return index && lua_isinteger(L, index) ? lua_tointeger(L, index) : otherwise;
}
static int counted(lua_State *L)
{
    const int which = (int)lua_tointeger(L, lua_upvalueindex(2)), kind = costs[which].kind, at = costs[which].at;
    const lua_CFunction plain = lua_tocfunction(L, lua_upvalueindex(1));
    lua_Integer more = 0, from = 1, length;
    int results;
    if (!MemoriesLua_InWork(*(MemoriesLua **)lua_getextraspace(L))) return plain(L);
    length = lua_type(L, 1) == LUA_TSTRING || lua_istable(L, 1) ? (lua_Integer)lua_rawlen(L, 1) : 0;
    if (kind == SEARCH && (from = number_or(L, at, 1)) < 1) from = 1;
    if (kind == LETTERS) more = length;
    if (kind == SHIFT) more = lua_gettop(L) == at ? length - number_or(L, 2, length) : 0; /* insert(t, at, value), remove(t, at) */
    if (kind == RANGE) {
        const lua_Integer first = number_or(L, at, 1), last = number_or(L, at ? at + 1 : 0, at ? length : lua_gettop(L));
        more = last < first ? 0 : (lua_Integer)((lua_Unsigned)last - (lua_Unsigned)first) + 1;
    }
    results = plain(L);
    if (kind == RESULTS) more = results;
    /* where a match was it does not say, only that there is none */
    if (kind == SEARCH && lua_isnil(L, -1)) more = length - from;
    else if (kind == SEARCH && results >= 2 && lua_isinteger(L, -results)) more = lua_tointeger(L, -results) - from;
    if (more < 0) more = 0;
    if (more > 100000000) more = 100000000;
    MemoriesLua_Count(L, costs[which].cost + (long)more * costs[which].each / costs[which].of);
    return results;
}

/* string.gmatch's function: what it looks at is counted once it is through, a call for itself. Upvalues: Lua's, and the length. */
static int each_match(lua_State *L)
{
    int fine;
    lua_settop(L, 0);
    lua_pushvalue(L, lua_upvalueindex(1));
    fine = lua_pcall(L, 0, LUA_MULTRET, 0) == LUA_OK;
    MemoriesLua_Count(L, 12 + (long)(fine && !lua_toboolean(L, 1) ? lua_tointeger(L, lua_upvalueindex(2)) / 2 : 0));
    if (fine) return lua_gettop(L);
    luaL_where(L, 1);
    lua_insert(L, -2);
    lua_concat(L, 2);
    return lua_error(L);
}
static int our_gmatch(lua_State *L)
{
    const lua_Integer length = lua_type(L, 1) == LUA_TSTRING ? (lua_Integer)lua_rawlen(L, 1) : 0;
    const int results = lua_tocfunction(L, lua_upvalueindex(1))(L);
    if (!MemoriesLua_InWork(*(MemoriesLua **)lua_getextraspace(L))) return results;
    MemoriesLua_Count(L, 10);
    lua_pushinteger(L, length);
    lua_pushcclosure(L, each_match, 2);
    return 1;
}

/* --- into the state ------------------------------------------------------- */

/* library.name becomes `ours`, with what it was as its first upvalue and the value on the stack, which is taken, as its second. */
static void replace(lua_State *L, const char *library, const char *name, lua_CFunction ours)
{
    const int second = lua_gettop(L);
    lua_getglobal(L, library);
    lua_getfield(L, -1, name);
    lua_pushvalue(L, second);
    lua_pushcclosure(L, ours, 2);
    lua_setfield(L, -2, name);
    lua_settop(L, second - 1);
}

void MemoriesLuaLibrary_Open(lua_State *L)
{
    for (size_t i = 0; i < sizeof(costs) / sizeof(costs[0]); i++) {
        lua_pushinteger(L, (lua_Integer)i);
        replace(L, costs[i].library, costs[i].name, counted);
    }
    lua_pushnil(L);
    replace(L, LUA_STRLIBNAME, "gmatch", our_gmatch);
    lua_pushnil(L);
    replace(L, LUA_COLIBNAME, "create", our_create);
    lua_pushnil(L);
    replace(L, LUA_COLIBNAME, "wrap", our_wrap);
    lua_pushnil(L);
    replace(L, LUA_COLIBNAME, "resume", our_resume);
    if (luaL_loadbufferx(L, in_lua, strlen(in_lua), "=" HERE, "t") != LUA_OK) lua_error(L);
    lua_call(L, 0, 2);
    replace(L, LUA_STRLIBNAME, "gsub", our_gsub);
    replace(L, LUA_TABLIBNAME, "sort", our_sort);
}
