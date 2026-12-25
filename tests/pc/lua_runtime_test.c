/* Script mods (src/pc/mods/lua_runtime.c, lua_sandbox.c, lua_yfm.c): the
 * sandbox, the budgets, the save files and the random sequence, against a
 * stand-in host. No SDL and no game: the Lua library is the game's own
 * (src/pc/third_party/lua) and the host functions are the few below. */
#define _POSIX_C_SOURCE 200809L
#include "pc/compat/fs.h"
#include "pc/mods/lua_runtime.h"
#include "pc/platform/paths.h"
#include "pc/third_party/lua/lua.h"
#include "scratch.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- a stand-in host (MemoriesLuaHost) -------------------------------- */

static char mod_directory[SCRATCH_MAX];
static char logged[4096];
static int drawn[4];        /* text, fill, size, width */
static char last_text[128];
static int last_text_x;
static int outside_asked;   /* open_data was handed a name outside the mod */
static unsigned pad_asked[8];
static unsigned random_seed = 1;

static void fake_log(void *context, const char *text)
{
    size_t used = strlen(logged);
    (void)context;
    snprintf(logged + used, sizeof(logged) - used, "%s\n", text);
}
static int fake_log_enabled(void *context) { (void)context; return 1; }
static int fake_setting(void *context, const char *key, int fallback)
{
    (void)context;
    if (!strcmp(key, "damage_percent")) return 250;
    if (!strcmp(key, "fusion")) return 1;
    return fallback;
}
static void fake_set_setting(void *context, const char *key, int value)
{
    char text[64];
    (void)context;
    snprintf(text, sizeof(text), "set %s=%d", key, value);
    fake_log(NULL, text);
}
static void *fake_open_data(void *context, const char *relative, const char *mode)
{
    char path[1024];
    (void)context;
    if (!Paths_Contained(relative)) outside_asked = 1; /* the runtime's to refuse */
    if (snprintf(path, sizeof(path), "%s/%s", mod_directory, relative) >= (int)sizeof(path)) return NULL;
    return fopen(path, mode);
}
static int closed;
static int fake_close_data(void *context, void *file) { (void)context; closed++; return fclose(file); }
static size_t fake_read_data(void *context, void *file, void *out, size_t size)
{
    (void)context;
    return fread(out, 1, size, file);
}
static size_t fake_write_data(void *context, void *file, const void *data, size_t size)
{
    (void)context;
    return fwrite(data, 1, size, file);
}
/* The mods' generator, exactly mod_libc.c's LibcRand: one sequence for every
 * mod, the one a save state carries in its "mod-rng" chunk. */
static int fake_rand(void *context)
{
    (void)context;
    random_seed = random_seed * 1103515245u + 12345u;
    return (int)(random_seed / 65536u % 32768u);
}
static unsigned short fake_pad(void *context, int port)
{
    (void)context;
    if (port < 0 || port >= (int)(sizeof(pad_asked) / sizeof(pad_asked[0]))) return 0;
    pad_asked[port]++;
    return (unsigned short)(0x1000u << port);
}
static void fake_overlay_size(void *context, int *width, int *height, int *scale)
{
    (void)context;
    drawn[2]++;
    if (width) *width = 640;
    if (height) *height = 480;
    if (scale) *scale = 2;
}
static void fake_draw_text(void *context, int x, int middle, const char *text, unsigned long rgb, int scale)
{
    (void)context;
    (void)middle;
    (void)rgb;
    (void)scale;
    drawn[0]++;
    last_text_x = x;
    snprintf(last_text, sizeof(last_text), "%s", text);
}
static int fake_text_width(void *context, const char *text, int scale)
{
    (void)context;
    drawn[3]++;
    return (int)strlen(text) * 6 * scale;
}
static void fake_fill(void *context, int x, int y, int w, int h, unsigned long rgb, unsigned alpha)
{
    (void)context;
    (void)x; (void)y; (void)w; (void)h; (void)rgb; (void)alpha;
    drawn[1]++;
}

static MemoriesLuaHost fake_host(void)
{
    MemoriesLuaHost host;
    memset(&host, 0, sizeof(host));
    host.mod_id = "test-mod";
    host.mod_directory = mod_directory;
    host.log = fake_log;
    host.log_enabled = fake_log_enabled;
    host.setting = fake_setting;
    host.set_setting = fake_set_setting;
    host.open_data = fake_open_data;
    host.close_data = fake_close_data;
    host.read_data = fake_read_data;
    host.write_data = fake_write_data;
    host.pad = fake_pad;
    host.rand = fake_rand;
    host.overlay_size = fake_overlay_size;
    host.draw_text = fake_draw_text;
    host.text_width = fake_text_width;
    host.fill = fake_fill;
    return host;
}

/* --- the scratch mod folder ------------------------------------------ */

static void write_file(const char *name, const void *data, size_t size)
{
    char path[1024];
    FILE *file;
    snprintf(path, sizeof(path), "%s/%s", mod_directory, name);
    assert((file = fopen(path, "wb")) != NULL);
    assert(fwrite(data, 1, size, file) == size);
    assert(!fclose(file));
}

static void script(const char *name, const char *text) { write_file(name, text, strlen(text)); }

static void clear(void)
{
    logged[0] = '\0';
    memset(drawn, 0, sizeof(drawn));
    last_text[0] = '\0';
    outside_asked = 0;
    memset(pad_asked, 0, sizeof(pad_asked));
}

static MemoriesLua *start_with(const MemoriesLuaHost *host, size_t limit)
{
    MemoriesLua *lua = MemoriesLua_New(host, limit);
    assert(lua != NULL);
    assert(MemoriesLua_Bytes(lua) > 0 && MemoriesLua_Bytes(lua) <= MemoriesLua_Limit(lua));
    return lua;
}

static MemoriesLua *start(size_t limit) { MemoriesLuaHost host = fake_host(); return start_with(&host, limit); }

/* Load main.lua and run it: 1 when it ran. */
static int run(MemoriesLua *lua) { return MemoriesLua_Load(lua, "main.lua", MEMORIES_LUA_LOAD_BUDGET); }

static int disabled(MemoriesLua *lua) { return MemoriesLua_Status(lua)->disabled; }
static const char *why(MemoriesLua *lua) { return MemoriesLua_Status(lua)->why; }

static int contains(const char *text, const char *part) { return strstr(text, part) != NULL; }

/* --- the cases ------------------------------------------------------- */

/* A script that runs to its end, and one that calls nothing it did not define. */
static void script_returns(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua", "local x = 1 + 1\n");
    lua = start(0);
    assert(run(lua));
    assert(!disabled(lua) && !why(lua)[0]);
    /* A callback it did not define is not a failure. */
    assert(MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET));
    MemoriesLua_Free(lua);
}

/* A syntax error: the script does not start, and the message names the file. */
static void syntax_error(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua", "local x = \n");
    lua = start(0);
    assert(!run(lua));
    assert(disabled(lua));
    assert(contains(why(lua), "mods/test-mod/main.lua"));
    assert(contains(logged, "main.lua"));
    /* Nothing runs after it. */
    assert(!MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET));
    assert(MemoriesLua_State(lua) == NULL);
    MemoriesLua_Free(lua);
}

/* A runtime error, at the top level and in a callback: the script is disabled
 * with the message, and the game goes on. */
static void runtime_error(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua", "error('boom')\n");
    lua = start(0);
    assert(!run(lua));
    assert(disabled(lua) && contains(why(lua), "boom"));
    MemoriesLua_Free(lua);

    clear();
    script("main.lua", "function frame()\n  local t = nil\n  return t.x\nend\n");
    lua = start(0);
    assert(run(lua));
    assert(!MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET));
    assert(disabled(lua));
    assert(contains(why(lua), "frame: mods/test-mod/main.lua"));
    assert(contains(logged, "frame: mods/test-mod/main.lua"));
    MemoriesLua_Free(lua);
}

/* The memory limit: a script that asks for more gets "not enough memory" as
 * an error, and the state never holds more than its limit. */
static void memory_limit(void)
{
    MemoriesLua *lua;
    size_t limit = 256u << 10;
    clear();
    script("main.lua",
           "local keep = {}\n"
           "for i = 1, 100000 do keep[i] = string.rep('x', 1000) end\n");
    lua = start(limit);
    assert(MemoriesLua_Limit(lua) == limit);
    assert(!run(lua));
    assert(disabled(lua) && contains(why(lua), "memory"));
    assert(MemoriesLua_Bytes(lua) <= limit);
    MemoriesLua_Free(lua);
    /* The default limit is the environment's when it names one. */
    assert(!setenv("MEMORIES_LUA_MEMORY_MB", "12", 1));
    assert(MemoriesLua_DefaultLimit() == 12u << 20);
    assert(!setenv("MEMORIES_LUA_MEMORY_MB", "0", 1));
    assert(MemoriesLua_DefaultLimit() == 8u << 20);
    assert(!setenv("MEMORIES_LUA_MEMORY_MB", "lots", 1));
    assert(MemoriesLua_DefaultLimit() == 8u << 20);
    assert(!setenv("MEMORIES_LUA_MEMORY_MB", "", 1));
}

/* A callback is looked for without running anything of the script's: a strict
 * _G raises on a name it has not, and a full memory has no room for one. And a
 * limit too small for the libraries makes no state, not a crash. */
static void callback_lookup(void)
{
    MemoriesLuaHost host = fake_host();
    MemoriesLua *lua;
    size_t limit;
    clear();
    script("main.lua",
           "setmetatable(_G, {__index = function(_, name) error('no ' .. tostring(name)) end})\n"
           "function frame() end\n");
    lua = start(0);
    assert(run(lua) && MemoriesLua_Defines(lua, "frame") && !MemoriesLua_Defines(lua, "reset"));
    assert(MemoriesLua_Call(lua, "reset", MEMORIES_LUA_CALLBACK_BUDGET));
    assert(MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET) && !disabled(lua));
    MemoriesLua_Free(lua);
    clear();
    script("main.lua",
           "keep = {}\n"
           "assert(not pcall(function() while true do keep[#keep + 1] = {} end end))\n");
    lua = start(128u << 10);
    assert(run(lua)); /* it filled its memory and went on */
    assert(MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET) && !disabled(lua));
    MemoriesLua_Free(lua);
    for (limit = 64; limit < 64u << 10; limit += 509) MemoriesLua_Free(MemoriesLua_New(&host, limit));
}

/* An endless loop: the instruction budget stops it, as an error. */
static void endless_loop(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua", "function frame()\n  while true do end\nend\n");
    lua = start(0);
    assert(run(lua));
    assert(!MemoriesLua_Call(lua, "frame", 50000));
    assert(disabled(lua) && contains(why(lua), "script used more than 50000 instructions"));
    MemoriesLua_Free(lua);

    /* The same loop in the top level, with the load's budget. */
    clear();
    script("main.lua", "while true do end\n");
    lua = start(0);
    assert(!MemoriesLua_Load(lua, "main.lua", 50000));
    assert(disabled(lua) && contains(why(lua), "50000 instructions"));
    MemoriesLua_Free(lua);

    /* Catching the error does not give a second budget. */
    clear();
    script("main.lua",
           "function frame()\n"
           "  local done = 0\n"
           "  while true do pcall(function() while true do end end) done = done + 1 end\n"
           "end\n");
    lua = start(0);
    assert(run(lua));
    assert(!MemoriesLua_Call(lua, "frame", 20000));
    MemoriesLua_Free(lua);
}

/* load is the base library's, for text only; an environment goes on only when
 * the caller gave one (a nil one is none at all). */
static void load_wrapper(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua",
           /* No environment at all: the chunk runs in the script's. */
           "assert(load('return tostring(1)')() == '1', 'load without an env')\n"
           "assert(load('x = 1')() == nil, 'load returns nothing')\n"
           "assert(x == 1, 'load assigns in the global table')\n"
           /* An explicit nil is Lua's own: no environment, so 'x' is not found. */
           "local f = load('return x', 'c', 't', nil)\n"
           "assert(f ~= nil)\n"
           "local ok, why = pcall(f)\n"
           "assert(not ok and tostring(why):find('x'), 'a nil env has no globals')\n"
           /* A given environment is the chunk's. */
           "local env = { x = 5 }\n"
           "assert(load('return x', 'c', 't', env)() == 5, 'load with an env')\n"
           "env.tostring = tostring\n"
           "assert(load('return tostring(1)', 'c', 't', env)() == '1', 'the env is the chunk environment')\n"
           /* Bytecode is refused, by mode and by its signature. */
           "local ok2, refused = pcall(load, 'return 1', 'x', 'b')\n"
           "assert(not ok2 and refused:find('bytecode'), 'a b mode was taken')\n"
           "local chunk = string.char(27) .. 'Lua'\n"
           "local bad, why2 = load(chunk)\n"
           "assert(bad == nil and why2, 'bytecode loaded')\n");
    lua = start(0);
    assert(run(lua));
    assert(!disabled(lua) && !why(lua)[0]);
    MemoriesLua_Free(lua);
}

/* What would run with no budget: many coroutines too short for the hook, and a
 * finalizer. And a file larger than the script's memory is closed. */
static void no_way_round(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua",
           "function frame()\n"
           "  local function f(depth)\n"
           "    if depth == 0 then return end\n"
           "    for i = 1, 20 do coroutine.resume(coroutine.create(f), depth - 1) end\n"
           "  end\n"
           "  f(12)\n"
           "end\n");
    lua = start(0);
    assert(run(lua) && !MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET));
    assert(contains(why(lua), "200000 instructions"));
    MemoriesLua_Free(lua);
    clear();
    script("main.lua",
           "assert(not pcall(setmetatable, {}, {__gc = function() while true do end end}))\n"
           "assert(getmetatable(setmetatable({}, {__index = {a = 1}})).__index.a == 1)\n"
           "local late = {}\n"
           "setmetatable({}, late)\n"
           "late.__gc = function() while true do end end\n");
    lua = start(0);
    assert(run(lua));
    MemoriesLua_Free(lua); /* ends */
    clear();
    {
        static char big[300u << 10];
        memset(big, 'x', sizeof(big));
        write_file("big.txt", big, sizeof(big));
    }
    script("main.lua", "assert(not pcall(yfm.save.read, 'big.txt'))\nassert(yfm.save.read('main.lua'):sub(1, 6) == 'assert')\n");
    lua = start(256u << 10);
    closed = 0;
    assert(run(lua) && closed == 2);
    MemoriesLua_Free(lua);
}

/* Everything the sandbox leaves out is absent, and bytecode is refused. */
static void forbidden_absent(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua",
           "local gone = {'io', 'os', 'package', 'debug', 'require', 'dofile', 'loadfile',\n"
           "              'collectgarbage'}\n"
           "for _, name in ipairs(gone) do\n"
           "  assert(_G[name] == nil, name .. ' is there')\n"
           "end\n"
           "assert(string.dump == nil, 'string.dump')\n"
           "assert(math.random == nil and math.randomseed == nil, 'math.random')\n"
           "assert(debug == nil and io == nil and os == nil, 'a library')\n");
    lua = start(0);
    assert(run(lua));
    assert(!disabled(lua) && !why(lua)[0]);
    MemoriesLua_Free(lua);

    /* A bytecode file is refused by its signature, before the loader sees it. */
    clear();
    {
        static const char chunk[] = "\033Lua\124\000\031\147\r\n\032\nreturn 1";
        write_file("main.lua", chunk, sizeof(chunk) - 1);
    }
    lua = start(0);
    assert(!run(lua));
    assert(disabled(lua) && contains(why(lua), "compiled bytecode"));
    MemoriesLua_Free(lua);
}

/* Files: only the mod's own data folder, by a contained name. */
static void save_files(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua",
           "assert(yfm.save.write('notes.txt', 'hello') == true)\n"
           "assert(yfm.save.read('notes.txt') == 'hello')\n"
           "assert(yfm.save.read('missing.txt') == nil)\n"
           "assert(yfm.save.write('../outside.txt', 'no') == false)\n"
           "assert(yfm.save.read('../outside.txt') == nil)\n"
           "assert(yfm.save.write('/absolute.txt', 'no') == false)\n");
    lua = start(0);
    assert(run(lua));
    assert(!outside_asked);
    MemoriesLua_Free(lua);
}

/* The random sequence: the mods' generator, the same numbers for the same
 * seed, and a range that stays inside its bounds. */
static void random_sequence(void)
{
    MemoriesLua *lua;
    /* What mod_libc.c's generator gives from seed 1: the C mods' sequence,
     * which yfm.random must follow. */
    static const int expected[] = {16838, 5758, 10113, 17515, 31051, 5627, 23010, 7419, 16212, 4086};
    char text[512];
    size_t used = 0;
    int i;
    random_seed = 1;
    clear();
    used += (size_t)snprintf(text + used, sizeof(text) - used, "local got = {}\nfor i = 1, %d do got[i] = yfm.random() end\n",
                            (int)(sizeof(expected) / sizeof(expected[0])));
    used += (size_t)snprintf(text + used, sizeof(text) - used, "local want = {");
    for (i = 0; i < (int)(sizeof(expected) / sizeof(expected[0])); i++)
        used += (size_t)snprintf(text + used, sizeof(text) - used, "%s%d", i ? ", " : "", expected[i]);
    snprintf(text + used, sizeof(text) - used,
             "}\n"
             "for i = 1, #want do assert(got[i] == want[i], i .. ': ' .. got[i] .. ' not ' .. want[i]) end\n"
             "yfm.random(math.mininteger, math.maxinteger)\n"
             "assert(yfm.random(5, 2) == 5 and not pcall(yfm.random, 'x'))\n"
             "for i = 1, 1000 do\n"
             "  local v = yfm.random(6, 10)\n"
             "  assert(v >= 6 and v <= 10, v)\n"
             "  v = yfm.random(3)\n"
             "  assert(v >= 1 and v <= 3, v)\n"
             "end\n");
    script("main.lua", text);
    lua = start(0);
    assert(run(lua));
    MemoriesLua_Free(lua);
    /* The same seed, the same sequence: a replay's. */
    random_seed = 1;
    assert(fake_rand(NULL) == expected[0]);
    assert(fake_rand(NULL) == expected[1]);
    random_seed = 7;
    {
        int first = fake_rand(NULL);
        random_seed = 7;
        assert(fake_rand(NULL) == first);
    }
}

/* yfm: the settings, the log and its format, the pad, and the overlay's
 * drawing, which works only in the overlay callback. */
static void yfm_module(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua",
           "assert(yfm.version == 2)\n"
           "assert(type(yfm.api) == 'number')\n"
           "assert(yfm.id == 'test-mod')\n"
           "assert(yfm.setting('damage_percent', 100) == 250)\n"
           "assert(yfm.setting('unknown', 42) == 42)\n"
           "yfm.set_setting('fusion', 0)\n"
           "assert(yfm.log_enabled() == true)\n"
           "yfm.log('%d %s %x %5.1f %%', 10, 'hi', 255, 2.5)\n"
           "assert(yfm.input.pad(0) == 0x1000)\n"
           "assert(yfm.input.pad(1) == 0x2000)\n"
           "assert(yfm.input.pad(9) == 0x1000)\n"
           /* Outside the overlay, the drawing does nothing. */
           "yfm.draw.fill(1, 2, 3, 4, 0xFFFFFF, 255)\n"
           "yfm.draw.text(10, 20, 'no')\n"
           "assert(yfm.draw.text_width('no') == 0)\n"
           "local w, h, s = yfm.draw.size()\n"
           "assert(w == 0 and h == 0)\n"
           "function overlay()\n"
           "  yfm.draw.fill(1, 2, 3, 4, 0xFFFFFF, 255)\n"
           "  yfm.draw.text(11, 20, 'yes')\n"
           "  assert(yfm.draw.text_width('yes', 2) == 36)\n"
           "  local ow, oh, os = yfm.draw.size()\n"
           "  assert(ow == 640 and oh == 480 and os == 2)\n"
           "end\n");
    lua = start(0);
    assert(run(lua));
    assert(!drawn[0] && !drawn[1] && !drawn[2]);
    assert(MemoriesLua_Call(lua, "overlay", MEMORIES_LUA_CALLBACK_BUDGET));
    assert(drawn[0] == 1 && drawn[1] == 1 && drawn[2] == 1 && drawn[3] == 1);
    assert(!strcmp(last_text, "yes") && last_text_x == 11);
    assert(contains(logged, "10 hi ff   2.5 %"));
    assert(pad_asked[0] == 2 && pad_asked[1] == 1);   /* port 9 was read as 0 */
    MemoriesLua_Free(lua);
    /* yfm.log refuses what string.format does: %n, and too few values. */
    clear();
    script("main.lua",
           "assert(not pcall(yfm.log, '%n'))\n"
           "assert(not pcall(yfm.log, '%d %d', 1))\n"
           "string.format = nil\n" /* its own copy: the log goes on */
           "yfm.log('plain')\n");
    lua = start(0);
    assert(run(lua));
    assert(contains(logged, "plain"));
    MemoriesLua_Free(lua);
}

/* A line of any length reaches the host whole, and one with a zero in it ends
 * there, as the host's text does. */
static void log_long_string(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua",
           "yfm.log('%s', string.rep('a', 1999) .. 'b')\n"
           "yfm.log('zero:%s', 'c\\0d')\n");
    lua = start(0);
    assert(run(lua));
    MemoriesLua_Free(lua);
    assert(strspn(logged, "a") == 1999 && !strcmp(logged + 1999, "b\nzero:c\n"));
}

/* The budget is one count for the whole call, not one per coroutine: a loop
 * that makes coroutines which each burn all they can ends with the call's. */
static void coroutine_budget(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua",
           "function frame()\n"
           "  local n = 0\n"
           "  pcall(function()\n"
           "    while true do\n"
           "      local co = coroutine.wrap(function() while true do end end)\n"
           "      co()\n"
           "      n = n + 1\n"
           "    end\n"
           "  end)\n"
           "  assert(n < 100, n)\n"
           "end\n");
    lua = start(0);
    assert(run(lua));
    assert(!MemoriesLua_Call(lua, "frame", 50000));
    assert(disabled(lua) && contains(why(lua), "50000 instructions"));
    MemoriesLua_Free(lua);

    /* A coroutine kept from one call, resumed in the next, is counted against
     * the next call's budget too: its own thread has the hook, and spends the
     * shared count. */
    clear();
    script("main.lua",
           "saved = coroutine.create(function() while true do end end)\n"
           "function frame()\n"
           "  local n = 0\n"
           "  pcall(function()\n"
           "    while true do\n"
           "      coroutine.resume(saved)\n"
           "      n = n + 1\n"
           "    end\n"
           "  end)\n"
           "  assert(n < 100, n)\n"
           "end\n");
    lua = start(0);
    assert(run(lua));
    assert(!MemoriesLua_Call(lua, "frame", 50000));
    assert(disabled(lua) && contains(why(lua), "50000 instructions"));
    MemoriesLua_Free(lua);
}

/* The script file is the mod's: a name that leaves it is refused. */
static void script_outside(void)
{
    MemoriesLua *lua;
    char reason[256];
    clear();
    assert(MemoriesLua_ReadScript(mod_directory, "../main.lua", NULL, reason, sizeof(reason)) == NULL);
    assert(contains(reason, "outside the mod"));
    lua = start(0);
    assert(!MemoriesLua_Load(lua, "../main.lua", MEMORIES_LUA_LOAD_BUDGET));
    assert(disabled(lua) && contains(why(lua), "outside the mod"));
    MemoriesLua_Free(lua);
}

/* The libraries the sandbox opens work as Lua's do: the wrapper of load
 * takes an environment and a text mode, coroutines resume and return, and
 * string, table, math, utf8 and the base functions are the standard ones. */
static void libraries(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua",
           "local env = { x = 5 }\n"
           "local f = load('return x', 'chunk', 't', env)\n"
           "assert(f() == 5, 'load with an environment')\n"
           "local co = coroutine.create(function(a) local b = coroutine.yield(a + 1) return b end)\n"
           "local ok, first = coroutine.resume(co, 1)\n"
           "assert(ok and first == 2, 'coroutine resume')\n"
           "ok, second = coroutine.resume(co, 10)\n"
           "assert(ok and second == 10, 'coroutine returned')\n"
           "assert(string.format('%5.2f|%d|%s', 3.14159, 42, 'x') == ' 3.14|42|x', 'string.format')\n"
           "assert(table.concat({1, 2, 3}, '-') == '1-2-3', 'table.concat')\n"
           "assert(math.type(1 // 7) == 'integer' and 1 // 7 == 0, 'integer division')\n"
           "assert(select('#', 1, 2) == 2, 'select')\n"
           "assert(rawlen('abc') == 3 and rawequal(1, 1), 'raw')\n"
           "assert(tonumber('0x10') == 16, 'tonumber')\n"
           /* The utf8 library is opened (lutf8lib.c is in the build):
            * a two-byte character is one code point, two bytes. */
           "assert(utf8 ~= nil, 'utf8')\n"
           "assert(utf8.len('h\\xc3\\xa9') == 2, 'utf8.len')\n"
           "local points = {}\n"
           "for _, code in utf8.codes('h\\xc3\\xa9') do points[#points + 1] = code end\n"
           "assert(#points == 2 and points[2] == 0xE9, 'utf8.codes')\n"
           "assert(utf8.char(0xE9) == '\\xc3\\xa9', 'utf8.char')\n"
           "assert(utf8.offset('h\\xc3\\xa9', 2) == 2, 'utf8.offset')\n");
    lua = start(0);
    assert(run(lua));
    MemoriesLua_Free(lua);
}

/* --- calls with arguments (MemoriesLua_CallWith) ---------------------- */

/* What the script saw, as push left it. */
static char seen[256];

/* Two integers and a table, in that order; their types as they sit on the
 * stack (1 and 2 are the request and the callback: the arguments start at 3). */
static int push_three(lua_State *L, void *context)
{
    (void)context;
    lua_pushinteger(L, 40);
    lua_pushinteger(L, 2);
    lua_createtable(L, 0, 1);
    lua_pushinteger(L, 2);
    lua_setfield(L, -2, "two");
    snprintf(seen, sizeof(seen), "%s %s %s", lua_typename(L, lua_type(L, 3)),
             lua_typename(L, lua_type(L, 4)), lua_typename(L, lua_type(L, 5)));
    return 3;
}

/* A push that fills the memory: tables until the limit refuses one. */
static int push_tables(lua_State *L, void *context)
{
    int kept = 0;
    (void)context;
    lua_newtable(L); /* the pile holds every table, so none is collected */
    for (;;) {
        lua_createtable(L, 8, 8);
        lua_rawseti(L, -2, ++kept);
    }
    return 0; /* never reached: the limit raises */
}

static int twice(lua_State *L)
{
    lua_pushinteger(L, lua_tointeger(L, 1) * 2);
    return 1;
}

/* An install function: yfm.extra.twice(n) for the script. */
static int install_extra(lua_State *L)
{
    lua_getglobal(L, "yfm");
    lua_newtable(L);
    lua_pushcfunction(L, twice);
    lua_setfield(L, -2, "twice");
    lua_setfield(L, -2, "extra");
    lua_pop(L, 1);
    return 0;
}

/* An install function that raises. */
static int install_raises(lua_State *L)
{
    lua_pushliteral(L, "install failed");
    return lua_error(L);
}

static void call_with(void)
{
    MemoriesLua *lua;
    int answer;
    clear();
    script("main.lua",
           "function add(a, b, t) assert(t.two == 2) return a + b + t.two end\n"
           "function yes() return true end\n"
           "function no() return false end\n"
           "function nothing() end\n"
           "function nilly() return nil end\n"
           "function word() return 'text' end\n");
    lua = start(0);
    assert(run(lua));
    answer = -1;
    seen[0] = '\0';
    assert(MemoriesLua_CallWith(lua, "add", push_three, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer));
    assert(answer == 44);
    assert(!strcmp(seen, "number number table"));
    answer = -1;
    assert(MemoriesLua_CallWith(lua, "yes", NULL, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer) && answer == 1);
    answer = -1;
    assert(MemoriesLua_CallWith(lua, "no", NULL, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer) && answer == 0);
    answer = -1;
    assert(MemoriesLua_CallWith(lua, "nilly", NULL, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer) && answer == 0);
    answer = -1;
    assert(MemoriesLua_CallWith(lua, "nothing", NULL, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer) && answer == 0);
    answer = -1;
    assert(MemoriesLua_CallWith(lua, "word", NULL, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer) && answer == 1);
    /* No such function: nothing ran, and the answer is the caller's. */
    answer = 7;
    assert(MemoriesLua_CallWith(lua, "absent", NULL, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer));
    assert(answer == 7);
    assert(MemoriesLua_CallWith(lua, "absent", push_three, NULL, MEMORIES_LUA_CALLBACK_BUDGET, NULL));
    assert(!disabled(lua));
    MemoriesLua_Free(lua);
}

/* The stack is level after a call that ran, and after one with no function. */
static void call_with_stack(void)
{
    MemoriesLua *lua;
    lua_State *L;
    int before, answer;
    clear();
    script("main.lua", "function add(a, b, t) return a + b + t.two end\n");
    lua = start(0);
    assert(run(lua));
    L = MemoriesLua_State(lua);
    assert(L != NULL);
    before = lua_gettop(L);
    assert(MemoriesLua_CallWith(lua, "add", push_three, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer));
    assert(lua_gettop(L) == before);
    assert(MemoriesLua_CallWith(lua, "absent", push_three, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer));
    assert(lua_gettop(L) == before);
    assert(MemoriesLua_Call(lua, "absent", MEMORIES_LUA_CALLBACK_BUDGET));
    assert(lua_gettop(L) == before);
    MemoriesLua_Free(lua);
}

/* An error in a callback given to CallWith: the state is disabled with the
 * callback's name and the message, and the next call does nothing. */
static void call_with_error(void)
{
    MemoriesLua *lua;
    int answer = 5;
    clear();
    script("main.lua", "function boom(a) error('kaboom ' .. a) end\n");
    lua = start(0);
    assert(run(lua));
    assert(!MemoriesLua_CallWith(lua, "boom", push_three, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer));
    assert(disabled(lua));
    assert(contains(why(lua), "boom"));
    assert(contains(why(lua), "kaboom"));
    assert(!MemoriesLua_CallWith(lua, "boom", push_three, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer));
    assert(answer == 5);
    MemoriesLua_Free(lua);
}

/* An endless loop in the callback: its budget stops it. */
static void call_with_endless(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua", "function spin() while true do end end\n");
    lua = start(0);
    assert(run(lua));
    assert(!MemoriesLua_CallWith(lua, "spin", NULL, NULL, 50000, NULL));
    assert(disabled(lua) && contains(why(lua), "50000 instructions"));
    MemoriesLua_Free(lua);
}

/* push running out of memory: the call fails, the state is disabled, no crash. */
static void call_with_no_memory(void)
{
    MemoriesLua *lua;
    int answer = 0;
    clear();
    script("main.lua", "function take(...) return 1 end\n");
    lua = start(128u << 10);
    assert(run(lua));
    assert(!MemoriesLua_CallWith(lua, "take", push_tables, NULL, MEMORIES_LUA_CALLBACK_BUDGET, &answer));
    assert(disabled(lua) && contains(why(lua), "memory"));
    MemoriesLua_Free(lua);
}

/* --- extending a state (MemoriesLua_Extend) --------------------------- */

static void extend(void)
{
    MemoriesLua *lua;
    MemoriesLuaHost host = fake_host();
    clear();
    script("main.lua", "assert(yfm.extra.twice(21) == 42)\nfunction frame() return yfm.extra.twice(2) end\n");
    lua = start(0);
    assert(MemoriesLua_Extend(lua, install_extra, NULL));
    assert(run(lua));
    assert(MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET));
    MemoriesLua_Free(lua);
    /* A state made without Extend has no yfm.extra. */
    clear();
    script("main.lua", "assert(yfm.extra == nil)\n");
    lua = start(0);
    assert(run(lua));
    MemoriesLua_Free(lua);
    /* An install function that raises: 0, and the state is disabled. */
    clear();
    script("main.lua", "frame = 1\n");
    lua = MemoriesLua_New(&host, 0);
    assert(lua != NULL);
    assert(!MemoriesLua_Extend(lua, install_raises, NULL));
    assert(disabled(lua) && contains(why(lua), "install failed"));
    assert(!run(lua));
    MemoriesLua_Free(lua);
}

/* A host without a mod_id: the chunk is "main.lua", not "mods/...". */
static void no_mod_id(void)
{
    MemoriesLuaHost host = fake_host();
    MemoriesLua *lua;
    host.mod_id = NULL;
    clear();
    script("main.lua", "\n\nerror('here')\n");
    lua = start_with(&host, 0);
    assert(!run(lua));
    assert(disabled(lua));
    assert(contains(why(lua), "main.lua:3"));
    assert(!contains(why(lua), "mods/"));
    MemoriesLua_Free(lua);
}

/* The same script does the same in every run: the order of pairs() and what table.sort does with equals are the very
 * ones written here, whatever the clock and the addresses are. */
static void same_every_run(void)
{
    MemoriesLua *lua;
    script("main.lua", "local t, s = {}, '' for w in ('alpha beta gamma delta epsilon zeta eta theta'):gmatch('%a+') do t[w] = 1 end\n"
                       "for k in pairs(t) do s = s .. k:sub(1, 2) end\n"
                       "local many, sum = {}, 0 for i = 1, 500 do many[i] = i end\n"
                       "table.sort(many, function(a, b) return a % 3 < b % 3 end)\n"
                       "for i, v in ipairs(many) do sum = (sum * 31 + v) % 1000003 end\n"
                       "yfm.log('order %s %d', s, sum)");
    clear();
    lua = start(0);
    assert(run(lua));
    assert(strstr(logged, "order thetalzeepbegade 139647"));
    MemoriesLua_Free(lua);
}

int main(void)
{
    assert(scratch_dir(mod_directory, sizeof(mod_directory), "memories-lua"));
    script_returns();
    syntax_error();
    runtime_error();
    memory_limit();
    callback_lookup();
    endless_loop();
    coroutine_budget();
    no_way_round();
    forbidden_absent();
    load_wrapper();
    save_files();
    random_sequence();
    yfm_module();
    log_long_string();
    libraries();
    script_outside();
    call_with();
    call_with_stack();
    call_with_error();
    call_with_endless();
    call_with_no_memory();
    extend();
    no_mod_id();
    same_every_run();
    puts("lua runtime: sandbox, budgets, files, random");
    return 0;
}
