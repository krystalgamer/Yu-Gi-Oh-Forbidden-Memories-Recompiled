/* Script mods (src/pc/mods/lua_runtime.c, lua_sandbox.c, lua_yfm.c): the
 * sandbox, the budgets, the save files and the random sequence, against a
 * stand-in host. No SDL and no game: the Lua library is the game's own
 * (src/pc/third_party/lua) and the host functions are the few below. */
#define _POSIX_C_SOURCE 200809L
#include "pc/compat/fs.h"
#include "pc/mods/lua_runtime.h"
#include "pc/mods/lua_view.h"
#include "pc/platform/paths.h"
#include "pc/third_party/lua/lua.h"
#include "pc/third_party/lua/lauxlib.h"
#include "pc/third_party/lua/lualib.h"
#include "scratch.h"
#include <assert.h>
#include <setjmp.h>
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

/* What the scripts took, for the log of the frames: each call once, and nothing while nobody asks. */
static unsigned long long fake_micros;
static unsigned long long fake_clock(void) { return fake_micros += 10; }
static void script_times(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua", "function frame() end\n");
    lua = start(0);
    assert(run(lua));
    assert(MemoriesLua_TakeTime() == 0);
    MemoriesLua_Clock = fake_clock;
    assert(MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET) && MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET));
    assert(MemoriesLua_TakeTime() == 20 && MemoriesLua_TakeTime() == 0);
    MemoriesLua_Clock = NULL;
    MemoriesLua_Free(lua);
}

/* yfm: the settings, the log and its format, the pad, and the overlay's
 * drawing, which works only in the overlay callback. */
static void yfm_module(void)
{
    MemoriesLua *lua;
    clear();
    script("main.lua",
           "assert(yfm.version == 6)\n"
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

/* --- yfm.work ------------------------------------------------------------ */

/* A frame as mods.c has it: frame(), and the works' parts from one share. */
static int one_frame(MemoriesLua *lua, long share)
{
    if (!MemoriesLua_Call(lua, "frame", MEMORIES_LUA_CALLBACK_BUDGET)) return 0;
    return !MemoriesLua_Works(lua) || MemoriesLua_Work(lua, share / MemoriesLua_Works(lua));
}
static MemoriesLua *begins(const char *text)
{
    MemoriesLua *lua;
    clear();
    script("main.lua", text);
    lua = start(0);
    if (!run(lua)) fprintf(stderr, "%s\n", why(lua));
    assert(!disabled(lua));
    return lua;
}
/* Frames until no work is left; the script is well all along. */
static int frames_of(MemoriesLua *lua, long share)
{
    int frames = 0;
    while (MemoriesLua_Works(lua)) {
        if (!one_frame(lua, share)) fprintf(stderr, "%s\n", why(lua));
        assert(!disabled(lua) && ++frames < 10000);
    }
    return frames;
}
/* In a script: calls f where a work cannot be suspended, inside a C function of Lua's. */
#define STUCK "local function stuck(f) return tostring(setmetatable({}, {__tostring = function() f() return 'x' end})) end "
/* The script that `text` begins ends with `reason` in its reason. */
static void work_fails(const char *text, const char *reason)
{
    MemoriesLua *lua = begins(text);
    int frames = 0;
    while (one_frame(lua, 50000)) if (++frames == 1000) fprintf(stderr, "goes on: %s\n", text), assert(0);
    if (!contains(why(lua), reason)) fprintf(stderr, "%s\n", why(lua));
    assert(disabled(lua) && !strncmp(why(lua), "work: ", 6) && contains(why(lua), reason));
    assert(!MemoriesLua_Work(lua, 50000) && MemoriesLua_Works(lua) <= 1);
    MemoriesLua_Free(lua);
}

/* The places where a work is suspended are the same numbers here on every system, and whatever else ran in between: how
 * often an overlay is drawn is the player's screen's, and a replay's is another. */
static void work_is_the_same(void)
{
    static const char *const expected = "6665 13332 19998 26665 33332 39998 46665 done 50000 1250025000 x ";
    for (int way = 0; way < 4; way++) {
        MemoriesLua *lua = begins("at, over = 0, 0\n"
                                  "function frame() for i = 1, 10 do over = over + 1 end end\n"
                                  "function overlay() for i = 1, 333 do over = over + 1 end end\n"
                                  "function where() yfm.log('%d', at) end\n"
                                  "yfm.work(function() local sum = 0 for i = 1, 50000 do at = i sum = sum + i end return at, sum, 'x' end,\n"
                                  "  function(...) yfm.log('done %d %d %s', ...) end)\n");
        while (one_frame(lua, 20000) && MemoriesLua_Works(lua)) {
            assert(MemoriesLua_Call(lua, "where", MEMORIES_LUA_CALLBACK_BUDGET));
            for (int k = 0; k < way * 7; k++) assert(MemoriesLua_Call(lua, "overlay", MEMORIES_LUA_CALLBACK_BUDGET));
        }
        for (char *c = logged; *c; c++) if (*c == '\n') *c = ' ';
        if (strcmp(logged, expected)) fprintf(stderr, "%s\n", logged);
        assert(!disabled(lua) && !strcmp(logged, expected));
        MemoriesLua_Free(lua);
    }
}

/* yfm.worked: what a work ran, in whole frames or in small parts, is the same within a part; a frame left early counts for what it
 * took, and other calls for nothing. */
static void work_is_counted(void)
{
    static const long shares[] = {20000, 7000};
    for (int i = 0; i < 2; i++) {
        MemoriesLua *lua = begins("yfm.work(function() for i = 1, 100000 do end end) function where() yfm.log('%d', yfm.worked()) end");
        int frames = 0;
        assert(MemoriesLua_Worked(lua) == 0);
        while (MemoriesLua_Works(lua)) {
            assert(one_frame(lua, shares[i]) && MemoriesLua_Call(lua, "where", MEMORIES_LUA_CALLBACK_BUDGET));
            frames++;
            if (MemoriesLua_Works(lua)) assert(MemoriesLua_Worked(lua) >= frames * shares[i] && MemoriesLua_Worked(lua) < frames * shares[i] + 1100);
        }
        if (MemoriesLua_Worked(lua) < 99000 || MemoriesLua_Worked(lua) > 102000) fprintf(stderr, "%lld\n", MemoriesLua_Worked(lua));
        assert(MemoriesLua_Worked(lua) >= 99000 && MemoriesLua_Worked(lua) <= 102000);
        MemoriesLua_Free(lua);
    }
    MemoriesLua *lua = begins("yfm.work(function() while true do coroutine.yield() end end)");
    for (int i = 0; i < 20; i++) assert(one_frame(lua, 25000));
    assert(MemoriesLua_Worked(lua) < 20 * 1100);
    MemoriesLua_Free(lua);
}

/* What a callback may not do in one call, a work may: today's error, and then the same loop to its end. */
static void work_is_long(void)
{
    static const char *const loop = "local n = 0 for i = 1, 2000000 do n = n + i % 7 end";
    char text[400];
    MemoriesLua *lua;
    snprintf(text, sizeof(text), "function frame() %s end", loop);
    lua = begins(text);
    assert(!one_frame(lua, 50000) && contains(why(lua), "more than 200000 instructions"));
    MemoriesLua_Free(lua);
    snprintf(text, sizeof(text), "yfm.work(function() %s return n end, function(n) yfm.log('sum %%d', n) end)", loop);
    lua = begins(text);
    assert(frames_of(lua, 50000) == 121 && contains(logged, "sum 5999997"));
    MemoriesLua_Free(lua);
}

/* Where it cannot be suspended it goes on, and its results are right; what it took more is paid by the next frames. */
static void work_not_suspended(void)
{
    MemoriesLua *lua = begins(
        "local words = {} for i = 1, 4000 do words[i] = (i * 7919) % 4001 end\n"
        "local function gen(n) return coroutine.wrap(function() for i = 1, n do for k = 1, 20 do end coroutine.yield(i) end end) end\n"
        "yfm.work(function()\n"
        "  table.sort(words, function(a, b) return a > b end) for i = 2, 4000 do assert(words[i - 1] >= words[i]) end yfm.log('sorted')\n"
        "  local n = 0 for i in gen(3000) do assert(type(i) == 'number') n = n + i end assert(n == 4501500, n) yfm.log('made')\n"
        "  local ok, why = pcall(function() for i = 1, 50000 do n = n + 1 end error('mine', 0) end) assert(not ok and why == 'mine' and n == 4551500)\n"
        "  local t = setmetatable({}, {__index = function(_, k) for i = 1, 3000 do end return k end}) for i = 1, 100 do assert(t[i] == i) end\n"
        "  local s = (('a'):rep(3000)):gsub('a', function(c) for i = 1, 5 do end return 'b' end) assert(s == ('b'):rep(3000))\n"
        "  for i = 1, 3 do assert(coroutine.resume(coroutine.create(function() for k = 1, 60000 do end end))) end\n"
        "  return 'all'\n"
        "end, function(v) yfm.log('%s', v) end)");
    assert(frames_of(lua, 20000) > 20 && !strcmp(logged, "sorted\nmade\nall\n"));
    MemoriesLua_Free(lua);
    /* Paid: 150,000 instructions in one go, at 10,000 a frame, and what comes after it waits 15 frames. */
    lua = begins("frames = 0 function frame() frames = frames + 1 end\n"
                 STUCK "yfm.work(function() stuck(function() for i = 1, 150000 do end end) for i = 1, 1000 do end return frames end,\n"
                 "  function(f) yfm.log('from %d to %d', f, frames) end)");
    frames_of(lua, 10000);
    if (!contains(logged, "from 16 to 16")) fprintf(stderr, "%s", logged);
    assert(contains(logged, "from 16 to 16"));
    MemoriesLua_Free(lua);
    work_fails(STUCK "yfm.work(function() stuck(function() while true do end end) end)", "cannot be suspended");
    work_fails(STUCK "yfm.work(function() pcall(stuck, function() while true do end end) yfm.log('caught') end)", "cannot be suspended");
    work_fails(STUCK "yfm.work(function() while true do pcall(function() stuck(function() while true do end end) end) end end)", "cannot be suspended");
    work_fails(STUCK "yfm.work(function() stuck(function() coroutine.wrap(function() while true do end end)() end) end)", "cannot be suspended");
    work_fails(STUCK "yfm.work(function() coroutine.resume(coroutine.create(function() stuck(function() while true do end end) end)) return 1 end, function() yfm.log('caught') end)", "cannot be suspended");
    assert(!contains(logged, "caught"));
}

/* A host function that counts as instructions gives what it gives, whatever is left, and is what the frame stops at. */
static void work_reads(void)
{
    MemoriesLua *lua;
    static char big[100000];
    memset(big, 'q', sizeof(big));
    write_file("big.txt", big, sizeof(big));
    lua = begins("yfm.work(function()\n"
                 "  for i = 1, 60 do local t = yfm.save.read('big.txt') assert(t and #t == 100000 and t:sub(-1) == 'q', i) reads = i end\n"
                 "  for i = 1, 300 do assert(type(coroutine.create(print)) == 'thread', i) end\n"
                 "  for i = 1, 300 do local f = coroutine.wrap(function(a) return a end) assert(f(i) == i) end\n"
                 "  for i = 1, 40 do yfm.share('v', ('s'):rep(60000)) assert(#yfm.shared('test-mod:v') == 60000) end\n"
                 "  yfm.save.read('big.txt') yfm.save.read('big.txt') yfm.save.read('big.txt') yfm.save.read('big.txt')\n"
                 "  local a = yfm.left() for i = 1, 20 do end assert(yfm.left() == a or yfm.left() == a - 1000)\n" /* counted by the thousand again */
                 "  yfm.log('read') end)\n"
                 "last = 0 function frame() assert(reads == nil or reads - last <= 4, reads) last = reads or 0 end");
    assert(frames_of(lua, 20000) > 60 && contains(logged, "read"));
    MemoriesLua_Free(lua);
}

/* Several take turns in the order they were begun; one begun by another, or by a done, starts in the next frame. */
static void work_several(void)
{
    MemoriesLua *lua = begins(
        "local function w(name, n) yfm.work(function() yfm.log(name) for i = 1, n do end return name end, function(v) yfm.log('-%s', v)\n"
        "  if v == 'a' then w2() end end) end\n"
        "function w2() yfm.work(function() yfm.log('c') yfm.work(function() yfm.log('d') end) end) end\n"
        "function frame() yfm.log('.') end w('a', 10) w('b', 60000)");
    frames_of(lua, 20000);
    for (char *c = logged; *c; c++) if (*c == '\n') *c = ' ';
    if (strncmp(logged, ". a -a b . b", 0) || strncmp(logged, ". a -a b . c . d . ", 19)) fprintf(stderr, "%s\n", logged);
    assert(!strncmp(logged, ". a -a b . c . d . ", 19) && contains(logged, ". -b"));
    MemoriesLua_Free(lua);
    lua = begins("for i = 1, 16 do yfm.work(function() end) end local ok, why = pcall(yfm.work, function() end) assert(not ok and why:find('16 works'))\n"
                 "assert(not pcall(yfm.work)) assert(not pcall(yfm.work, 1)) assert(not pcall(yfm.work, print, 1))\n"
                 "function overlay() local ok, why = pcall(yfm.work, print) assert(not ok and why:find('overlay')) end");
    assert(MemoriesLua_Works(lua) == 16 && MemoriesLua_Call(lua, "overlay", 10000));
    assert(frames_of(lua, 50000) == 1);
    MemoriesLua_Free(lua);
}

/* What yfm.work returns ends it: from outside, from inside, in its done, and after. A yield is the rest of the frame. */
static void work_ended(void)
{
    MemoriesLua *lua = begins(
        "n, told = 0, 0 local off = yfm.work(function() while true do n = n + 1 end end, function() told = 1 end)\n"
        "local inside inside = yfm.work(function() pcall(function() inside() while true do m = (m or 0) + 1 end end) told = 2 end, function() told = 3 end)\n"
        "local late late = yfm.work(function() return 1 end, function() late() late() ok = true end)\n"
        "yfm.work(function() for i = 1, 5 do coroutine.yield(i, i) y = i end end)\n"
        "f = 0 function frame() f = f + 1 if f > 1 and f < 7 then assert(y == (f > 2 and f - 2 or nil), y) end if f == 3 then assert(n > 1000 and not m and ok) last = n off() off() end\n"
        "  collectgarbage = nil if f > 3 then assert(n == last and told == 0) end end");
    assert(frames_of(lua, 40000) == 6);
    assert(one_frame(lua, 40000));
    MemoriesLua_Free(lua);
    lua = begins("local off off = yfm.work(coroutine.wrap(function() off() end), function() error('told') end)"); /* its last word */
    assert(frames_of(lua, 50000) == 1 && one_frame(lua, 50000));
    MemoriesLua_Free(lua);
    /* Its thread is the script's to see, and to spoil: no more than an error. */
    work_fails("yfm.work(function() me = coroutine.running() while true do end end) function frame() if me then coroutine.close(me) end end", "dead coroutine");
    work_fails("yfm.work(function() me = coroutine.running() coroutine.yield() end) function frame() if me then assert(coroutine.resume(me)) end end", "dead coroutine");
    /* A state was loaded: they are gone, and their dones with them. */
    lua = begins("yfm.work(function() while true do end end, print) yfm.work(function() end, function() error('told') end)");
    MemoriesLua_EndWorks(lua);
    assert(!MemoriesLua_Works(lua) && contains(logged, "begin it again in reset()") && one_frame(lua, 50000));
    MemoriesLua_EndWorks(lua);
    MemoriesLua_Free(lua);
    lua = begins("function begin() yfm.work(function() while true do end end) end begin() function reset() begin() end");
    assert(one_frame(lua, 50000));
    MemoriesLua_EndWorks(lua);
    assert(!logged[0] && !MemoriesLua_Works(lua) && MemoriesLua_Call(lua, "reset", 200000) && MemoriesLua_Works(lua) == 1);
    MemoriesLua_Free(lua);
}

/* An error in it or in its done ends the script, with the place; done has a callback's budget; memory is the script's. */
static void work_errors(void)
{
    MemoriesLua *lua;
    work_fails("yfm.work(function()\n for i = 1, 100000 do end\n error('boom') end)", "main.lua:3: boom");
    work_fails("yfm.work(function() error({}) end)", "not a string");
    work_fails("yfm.work(function() end, function()\n error('told') end)", "main.lua:2: told");
    work_fails("yfm.work(function() end, function() while true do end end)", "more than 200000 instructions");
    work_fails("yfm.work(function() local t = {} while true do t[#t + 1] = ('x'):rep(1000) .. #t end end)", "not enough memory");
    work_fails("yfm.work(function() return table.unpack({}, 1, 900000) end, print)", "too many results");
    /* yfm.left() is what is left of its share. */
    lua = begins("yfm.work(function() local a = yfm.left() assert(a == 20000, a) while yfm.left() > 1000 do end for i = 1, 1000 do end assert(yfm.left() == 20000) end, function() yfm.log('fresh') end)");
    assert(frames_of(lua, 20000) == 2 && contains(logged, "fresh"));
    MemoriesLua_Free(lua);
}

/* What a script's call can bring about in the game, here as functions of the test's: a handler of the script's own, a frame
 * that is drawn meanwhile, and a state that is loaded from that frame, which never comes back. */
static MemoriesLua *inside;
static jmp_buf loaded;
static int native_handler(lua_State *L)
{
    lua_settop(L, 1);
    lua_setglobal(L, "handler");
    lua_pushboolean(L, MemoriesLua_Call(inside, "handler", MEMORIES_LUA_CALLBACK_BUDGET));
    return 1;
}
static int native_frame(lua_State *L) { lua_pushboolean(L, one_frame(inside, 25000)); return 1; }
static int native_load(lua_State *L) { (void)L; MemoriesLua_EndWorks(inside); longjmp(loaded, 1); }
static int install_natives(lua_State *L)
{
    lua_register(L, "through", native_handler);
    lua_register(L, "draw_frame", native_frame);
    lua_register(L, "load_state", native_load);
    return 0;
}
static MemoriesLua *begins_inside(const char *text)
{
    clear();
    script("main.lua", text);
    inside = start(0);
    assert(MemoriesLua_Extend(inside, install_natives, NULL) && run(inside));
    return inside;
}

/* It stops at the first place where it can, however little of its own there is between the places where it cannot. */
static void work_stops_where_it_can(void)
{
    char text[400];
    MemoriesLua *lua = begins("yfm.work(function() local n = 0\n"
                              "  for v in coroutine.wrap(function() for i = 1, 1000 do for k = 1, 2500 do end coroutine.yield(i) end end) do n = n + v end\n"
                              "  return n end, function(n) yfm.log('%d', n) end)");
    assert(frames_of(lua, 25000) == 101 && !strcmp(logged, "500500\n"));
    MemoriesLua_Free(lua);
    for (int length = 0; length < 60; length++) { /* some make a round that divides 1,000 */
        snprintf(text, sizeof(text), STUCK "local function f() for q = 1, %d do end end yfm.work(function() for i = 1, 20000 do stuck(f) end end)", length);
        lua = begins(text);
        frames_of(lua, 25000);
        MemoriesLua_Free(lua);
    }
    lua = begins(STUCK "local function f() coroutine.wrap(function() for k = 1, 20000 do end end)() end yfm.work(function() for i = 1, 100 do stuck(f) end end)");
    frames_of(lua, 25000); /* spent in a coroutine that cannot be suspended either */
    MemoriesLua_Free(lua);
    /* What yfm takes through counts there too, but for the piece that ends the share. */
    lua = begins("yfm.save.write('big.txt', ('q'):rep(1000000)) " STUCK "yfm.work(function() stuck(function() for i = 1, 3 do assert(#yfm.save.read('big.txt') == 1000000) end end) yfm.log('read') end)");
    frames_of(lua, 25000);
    assert(!strcmp(logged, "read\n"));
    MemoriesLua_Free(lua);
    {   /* one that is longer than a whole stay */
        MemoriesLuaHost host = fake_host();
        FILE *file;
        char path[SCRATCH_MAX + 16];
        snprintf(path, sizeof(path), "%s/huge.txt", mod_directory);
        assert((file = fopen(path, "wb")) && !fseek(file, 3999999, SEEK_SET) && fputc('q', file) == 'q' && !fclose(file));
        clear();
        script("main.lua", STUCK "yfm.work(function() stuck(function() assert(#yfm.save.read('huge.txt') == 4000000) end) yfm.log('read') end)");
        lua = start_with(&host, 64u << 20);
        assert(run(lua));
        frames_of(lua, 25000);
        assert(!strcmp(logged, "read\n"));
        MemoriesLua_Free(lua);
        remove(path);
    }
    /* A coroutine of its own whose making took the last of a share counts by the thousand in the next, as any other. */
    lua = begins("yfm.work(function() for i = 1, 60 do coroutine.wrap(function() local a = yfm.left() for k = 1, 20 do end\n"
                 "  assert(yfm.left() == a or yfm.left() == a - 1000) end)() end yfm.log('fine') end)");
    frames_of(lua, 25000);
    assert(!strcmp(logged, "fine\n"));
    MemoriesLua_Free(lua);
    work_fails(STUCK "yfm.work(function() stuck(function() for i = 1, 300 do coroutine.wrap(function() for k = 1, 900 do end end)() end end) end)", "cannot be suspended");
    work_fails(STUCK "yfm.work(function() stuck(function() for i = 1, 10 do yfm.save.read('big.txt') end end) end)", "cannot be suspended");
}

/* The same bytes are the same number everywhere: the C library's pieces are half as long on 32 bits. */
static void work_reads_the_same(void)
{
    static char big[100000];
    MemoriesLua *lua;
    write_file("big.txt", big, sizeof(big));
    lua = begins("yfm.work(function() for i = 1, 400 do yfm.save.read('big.txt') end end)");
    {
        const int frames = frames_of(lua, 25000);
        if (frames != 126) fprintf(stderr, "%d frames\n", frames);
        assert(frames == 126);
    }
    MemoriesLua_Free(lua);
}

/* Where yfm.left() steps down in a done, a callback and a handler inside one is the same however often overlay() ran. */
static void left_is_the_same(void)
{
    char first[sizeof(logged)] = "";
    for (int way = 0; way < 4; way++) {
        MemoriesLua *lua = begins_inside(
            "function overlay() for i = 1, 111 do end end\n"
            "local function step(name) local a, n = yfm.left(), 0 while yfm.left() == a do n = n + 1 end yfm.log('%s %d', name, n) end\n"
            "yfm.work(function() end, function() step('done') step('done') end)\n"
            "function frame() step('frame') through(function() for i = 1, 50 do end step('handler') end) step('frame') end");
        for (int i = 0; i < 2; i++) {
            for (int k = 0; k < way; k++) assert(MemoriesLua_Call(lua, "overlay", 200000));
            assert(one_frame(lua, 25000));
        }
        if (!way) snprintf(first, sizeof(first), "%s", logged);
        if (strcmp(first, logged)) fprintf(stderr, "%s--\n%s", first, logged);
        assert(!strcmp(first, logged) && contains(logged, "done") && contains(logged, "handler"));
        MemoriesLua_Free(lua);
    }
    /* A handler in between does not give its caller more. */
    inside = begins_inside("function frame() while true do through(function() end) end end");
    assert(!MemoriesLua_Call(inside, "frame", 50000) && contains(why(inside), "50000 instructions"));
    MemoriesLua_Free(inside);
}

static void work_from_inside(void)
{
    MemoriesLua *lua;
    /* A frame drawn by a handler that its call reached: its turn comes when that is back, and other works wait with it. */
    lua = begins_inside("yfm.work(function() assert(through(function() assert(draw_frame()) end)) assert(draw_frame()) yfm.log('back') end, function() yfm.log('done') end)");
    assert(frames_of(lua, 25000) == 1 && !strcmp(logged, "back\ndone\n"));
    MemoriesLua_Free(lua);
    /* What the handler makes into text is not the work's. */
    lua = begins_inside("yfm.work(function() local a = yfm.left() through(function() for i = 1, 200 do local s = 'a' .. i / 8 end end) for i = 1, 1000 do end assert(yfm.left() >= a - 1100, 'left ' .. yfm.left()) end)");
    assert(frames_of(lua, 25000) == 1);
    MemoriesLua_Free(lua);
    /* Ended by such a handler, and by a coroutine of its own, inside a sort too: it goes no further. */
    lua = begins_inside("n = 0 local off off = yfm.work(function() through(function() off() end) while true do n = n + 1 end end, error)\n"
                        "local co co = yfm.work(function() coroutine.wrap(function() co() while true do n = n + 1 end end)() n = n + 1 end, error)\n"
                        "local so so = yfm.work(function() pcall(table.sort, {1, 2, 3}, function() so() while true do n = n + 1 end end) while true do n = n + 1 end end, error)\n"
                        STUCK "local st st = yfm.work(function() stuck(function() pcall(coroutine.wrap(function() st() end)) n = n + 1 end) n = n + 1 end, error)\n"
                        "function frame() assert(n == 0, n) end");
    assert(one_frame(lua, 75000) && !MemoriesLua_Works(lua) && one_frame(lua, 75000));
    MemoriesLua_Free(lua);
    lua = begins_inside("local off off = yfm.work(coroutine.wrap(function() through(function() off() end) end), error)"); /* its last word */
    assert(frames_of(lua, 25000) == 1 && one_frame(lua, 25000));
    MemoriesLua_Free(lua);
    /* A state is loaded from such a frame. What was begun is over, and what is begun then goes its way. */
    lua = begins_inside("yfm.work(function() load_state() end, error) yfm.work(function() while true do end end)\n"
                        "function reset() yfm.work(function() for i = 1, 100000 do end end, function() yfm.log('second') end) end\n"
                        "function overlay() for i = 1, 111 do end end function where() yfm.log('%d', yfm.left()) end");
    if (!setjmp(loaded)) {
        (void)one_frame(lua, 25000);
        assert(0);
    }
    lua = inside;
    assert(!MemoriesLua_Works(lua) && !MemoriesLua_InWork(lua) && MemoriesLua_Call(lua, "reset", 200000));
    assert(frames_of(lua, 25000) == 5 && contains(logged, "second"));
    MemoriesLua_Free(lua); /* its call was never over: it is not freed, but for what it shared */
}

/* A script in a state of Lua's own, with its own libraries: what is in `result` after. */
static void plain_lua(const char *text, char *result, size_t size)
{
    static const luaL_Reg libraries[] = {{LUA_GNAME, luaopen_base}, {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string},
                                         {LUA_MATHLIBNAME, luaopen_math}, {LUA_COLIBNAME, luaopen_coroutine}, {LUA_UTF8LIBNAME, luaopen_utf8}};
    lua_State *L = luaL_newstate();
    assert(L);
    for (size_t i = 0; i < sizeof(libraries) / sizeof(libraries[0]); i++) luaL_requiref(L, libraries[i].name, libraries[i].func, 1), lua_pop(L, 1);
    assert(luaL_dostring(L, "yfm = {work = function(f, done) done(f()) end, log = function(...) result = string.format(...) end}") == LUA_OK);
    if (luaL_loadbuffer(L, text, strlen(text), "@mods/test-mod/main.lua") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK) fprintf(stderr, "%s\n", lua_tostring(L, -1)), assert(0);
    lua_getglobal(L, "result");
    snprintf(result, size, "%s\n", lua_tostring(L, -1));
    lua_close(L);
}

/* Lua's functions in a work (lua_library.c) are the ones a script has elsewhere: the same calls back in the same order, the same
 * results and errors, however often the work is suspended inside. `all` is worked out at the script's top level, by Lua's own,
 * in a work with a small share, and by a Lua that the
 * port has not touched. */
static void library_is_the_same(void)
{
    static char text[8192];
    static const char *const first =
        "local function all()\n"
        "  local sum, seed, trace = 0, 7, {}\n"
        "  local function R(n) seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF return (seed >> 8) % n end\n"
        "  local function add(v) for i = 1, #v do sum = (sum * 31 + v:byte(i)) % 1000000007 end end\n"
        "  local function said(...) trace[#trace + 1] = sum local t = table.pack(...) for i = 1, t.n do add(type(t[i])) if type(t[i]) ~= 'thread' then add(tostring(t[i])) end end end\n"
        "  for round = 1, 60 do\n"
        "    local t, n = {}, R(round < 50 and 12 or 160) for i = 1, n do t[i] = {R(9), i} end\n"
        "    table.sort(t, function(a, b) add(a[2] .. ' ' .. b[2] .. ';') return a[1] < b[1] end)\n"
        "    for i = 1, n do add(tostring(t[i][2])) end\n"
        "    t = {} for i = 1, n do t[i] = R(50) end table.sort(t) add(table.concat(t, ' '))\n"
        "    t = {} for i = 1, n do t[i] = R(99) end said(pcall(table.sort, t, function(a, b) return R(3) > 0 end)) add(table.concat(t, ' '))\n"
        "  end\n"
        "  local lt = {__lt = function(a, b) return a.v < b.v end}\n"
        "  local t = {} for i = 1, 40 do t[i] = setmetatable({v = R(30)}, lt) end table.sort(t) for i = 1, 40 do add(t[i].v .. ' ') end\n"
        "  said(pcall(table.sort, {3, 1, 2}, function() error('mine') end)) said(pcall(table.sort, {3, 1, 2}, function() error({}) end) == false)\n"
        "  said(pcall(table.sort, {1, 2}, 5)) said(pcall(table.sort, 5)) said(pcall(table.sort)) said(pcall(table.sort, {}, function() end))\n"
        "  local proxy = setmetatable({}, {__index = function(_, k) return 9 - k end, __len = function() return 5 end, __newindex = function(_, k, v) add(k .. '=' .. v) end})\n"
        "  said(pcall(table.sort, proxy, function(a, b) return a > b end))\n"
        "  for kind = 1, 6 do for order = 1, 3 do\n"
        "    local mt, kept = {}, {5, 2, 8, 1, 9, 3, 7, 4, 6} local t = {5, 2, 8, 1, 9, 3, 7, 4, 6}\n"
        "    if kind == 2 or kind == 5 then mt.__len = function() add('#') return 5 end end\n"
        "    if kind == 3 then mt.__len = function() return 'long' end end if kind == 4 then mt.__lt = function() error('not asked') end end\n"
        "    if kind >= 5 then t = {} mt.__index = function(_, k) add('r' .. k) return kept[k] end mt.__newindex = function(_, k, v) add('w' .. k .. '=' .. v) kept[k] = v end end\n"
        "    if kind == 6 then mt.__len = function() return 9 end end\n"
        "    t = setmetatable(t, mt) if order == 1 then said(pcall(table.sort, t)) end said(pcall(table.sort, t, order == 2 and function(a, b) add(a .. '<' .. b) return a > b end or order == 3 and 7 or nil))\n"
        "    for i = 1, 9 do said(t[i]) end\n"
        "  end end\n";
    static const char *const second =
        "  said(pcall(table.sort, {3, {}, 1})) said(pcall(table.sort, {3, 'x', 1})) said(pcall(table.sort, {3, 1, nil, 2, 5}))\n"
        "  do local t t = {4, 2, 9, 1, 7, 3, 8} said(pcall(table.sort, t, function(a, b) if a == 1 then t[6] = 100 end return a < b end)) said(table.unpack(t)) end\n"
        "  local texts = {'', 'a', 'hello world from Lua', 'abc=1, d=22,e = 333', '  x  ', 'aaa', 'THE (quick) fox', ('ab '):rep(30)}\n"
        "  local patterns = {'', 'a', '%a+', '%a*', '(%a+)=(%d+)', '^%a', '^', '$', '%s*$', '()a()', '%f[%w]%w+', '.', '(a)(b)', 'a-', '%b()', '[', '%', 'b?', '^%s*', 'x*'}\n"
        "  for _, s in ipairs(texts) do for _, p in ipairs(patterns) do for most = -1, 3 do\n"
        "    local limit if most > 0 then limit = most - 1 elseif most == 0 then limit = -2 end\n"
        "    local calls = 0\n"
        "    said(pcall(string.gsub, s, p, function(...) said(...) calls = calls + 1\n"
        "      if calls % 5 == 1 then return '<' .. calls .. '>' elseif calls % 5 == 2 then return nil elseif calls % 5 == 3 then return calls\n"
        "      elseif calls % 5 == 4 then return false end return 1.5 end, limit))\n"
        "    said(pcall(string.gsub, s, p, '[%0]', limit)) said(pcall(string.gsub, s, p, {a = 'A', hello = 5}, limit))\n"
        "    if most == 1 then said(pcall(function() for a, b in s:gmatch(p) do said(a, b) end end)) said(pcall(string.find, s, p)) said(pcall(string.find, s, p, 3)) said(pcall(string.match, s, p, -2)) end\n"
        "  end end end\n"
        "  said(pcall(string.gsub, 'abc', 'b', function() return {} end)) said(pcall(string.gsub, 'abc', 'b', function() error('mine') end))\n"
        "  said(pcall(string.gsub, 'abc', 'b')) said(pcall(string.gsub)) said(pcall(string.gsub, 12321, 2, function(c) return c .. '-' end)) said(pcall(string.gsub, 'a', 'a', print, 'x'))\n"
        "  said(pcall(string.format, '%d', 'x')) said(pcall(string.rep)) said(pcall(table.concat, {1, {}, 3})) said(pcall(table.insert, {1, 2, 3}, 9, 1)) said(pcall(table.insert, {}, 1, 2, 3)) said(('x'):rep(3, ','))\n"
        "  said(table.unpack(table.move({1, 2, 3, 4, 5}, 2, 4, 3))) said(pcall(table.move, {}, 1, math.maxinteger, 2)) said(#table.pack(1, nil, 3)) said(table.unpack({1, 2, 3}, 2)) said(pcall(table.unpack, {}, 1, 1e8))\n"
        "  said(table.concat({1, 2, 3, 4}, '-', 2, 3)) said(table.concat({}, '-', 5, 2)) said(utf8.len('h\\195\\169llo')) said(utf8.len('\\xff')) said(utf8.codepoint('h\\195\\169llo', 1, -1)) said(load('return 1 +')) said(load('return 7')())\n"
        "  t = {1, 2, 3, 4} table.insert(t, 2, 9) table.insert(t, 7) said(table.remove(t, 1), table.remove(t), table.concat(t, ',')) said(table.remove({}))\n"
        "  for _, n in ipairs{0, -1, 7, -70, 1234567890123, math.maxinteger, math.mininteger, 1.5, 1e100, -0.0} do add('v' .. n) said(tostring(n)) end\n";
    static const char *const third =
        "  local co = coroutine.create(function(a, b) said(a, b) for i = 1, 300 do end said(coroutine.yield(a + b)) said(coroutine.isyieldable()) return 'end', nil, 3 end)\n"
        "  said(coroutine.resume(co, 1, 2)) said(coroutine.status(co)) said(coroutine.resume(co, 'x', nil)) said(coroutine.resume(co)) said(coroutine.status(co)) said(coroutine.close(co))\n"
        "  co = coroutine.create(function() local x <close> = setmetatable({}, {__close = function(_, e) said('closed', e) end}) for i = 1, 300 do end error('in it') end)\n"
        "  said(coroutine.resume(co)) said(coroutine.close(co)) said(coroutine.status(co))\n"
        "  local w = coroutine.wrap(function(...) said(...) local x <close> = setmetatable({}, {__close = function(_, e) said('closed', e) end}) for i = 1, 300 do end said(coroutine.yield()) error('wrapped') end)\n"
        "  said(w(1, nil, 3)) said(pcall(w, 'again')) said(pcall(w)) said(pcall(coroutine.resume, 5)) said(pcall(coroutine.wrap)) said(pcall(coroutine.create, 1)) said(pcall(coroutine.wrap(function() error({}) end)) == false)\n"
        "  w = coroutine.wrap(function() for a = 1, 9 do for b in coroutine.wrap(function() for i = 1, 5 do for k = 1, 50 do end coroutine.yield(i) end end) do coroutine.yield(a * b) end end end)\n"
        "  for v in w do said(v) end\n"
        "  co = coroutine.wrap(function() said(pcall(function() for i = 1, 200 do end coroutine.yield(1) error('deep') end)) said(select('#', table.unpack({}, 1, 200))) return 'out' end) said(co()) said(co())\n"
        "  local self self = coroutine.wrap(function() return pcall(self) end) said(select('#', self()))\n"
        "  return sum, trace\n"
        "end\n"
        "local plain, steps = all() yfm.work(all, function(sum, trace)\n"
        "  for i = 1, #steps do assert(trace[i] == steps[i], 'step ' .. i .. ' of ' .. #steps) end assert(sum == plain) yfm.log('same %d', sum) end)";
    static const long shares[] = {1000, 3000, 25000};
    char expected[64];
    assert(snprintf(text, sizeof(text), "%s%s%s", first, second, third) < (int)sizeof(text));
    plain_lua(text, expected, sizeof(expected));
    for (int i = 0; i < 3; i++) {
        MemoriesLua *lua = begins(text);
        while (MemoriesLua_Works(lua)) {
            if (!one_frame(lua, shares[i])) fprintf(stderr, "%s\n", why(lua));
            assert(!disabled(lua));
        }
        if (strcmp(expected, logged)) fprintf(stderr, "%s%s", expected, logged);
        assert(!strncmp(logged, "same ", 5) && !strcmp(expected, logged));
        MemoriesLua_Free(lua);
    }
}

/* A long text that yfm gives counts each time, though Lua may still have it from the same place: whether it has goes by the
 * addresses of this run and by what was collected. */
static const char *long_notes(void *context, int id)
{
    static const char notes[] = "a text of more than forty bytes, which Lua would keep by its address";
    (void)context;
    return id == 1 ? notes : NULL;
}
static void texts_count_each_time(void)
{
    static const MemoriesLuaView none = {0};
    static const MemoriesLuaView *view = &none;
    MemoriesLuaHost host = fake_host();
    MemoriesLua *lua;
    int frames;
    host.card_notes = long_notes, host.view = &view;
    clear();
    script("main.lua", "yfm.work(function() for i = 1, 20000 do assert(#yfm.cards.notes(1) == 68) end end)");
    lua = start_with(&host, 0);
    assert(run(lua));
    frames = frames_of(lua, 25000);
    if (frames != 18) fprintf(stderr, "%d frames\n", frames);
    assert(frames == 18);
    MemoriesLua_Free(lua);
}

/* It is suspended inside a sort, a gsub and its own coroutines at the end of each share, and what a call or an object costs is of
 * the share: the frames are these on every system. */
static void work_costs(void)
{
    static const struct { const char *text; int frames; } jobs[] = {
        {"local t = {} for i = 1, 20000 do t[i] = i * 7919 % 20011 end table.sort(t, function(a, b) return a < b end) for i = 2, 20000 do assert(t[i - 1] < t[i]) end", 166},
        {"local t = {} for i = 1, 5000 do t[i] = i * 7919 % 5003 end table.sort(t) for i = 2, 5000 do assert(t[i - 1] <= t[i]) end", 36},
        {"local s, n = ('word '):rep(20000):gsub('%a+', function(w) return w:upper() end) assert(n == 20000 and #s == 100000 and s:sub(-5) == 'WORD ')", 80},
        {"local n = coroutine.wrap(function() local n = 0 for i = 1, 400000 do n = n + 1 end return n end)() assert(n == 400000)", 33},
        {"local n = 0 for i = 1, 20000 do local t = {i, tostring(i) .. 'x'} n = n + #t end assert(n == 40000)", 32},
        {"local s = '' for i = 1, 4000 do s = s .. '0123456789' end assert(#s == 40000)", 52},
        {"local t = {} for i = 1, 10000 do t[i] = string.format('%d:%s;', i, 'abc') end assert(#table.concat(t) == 88894)", 14},
        {"local t = {} for i = 1, 3000 do table.insert(t, 1, i) end for i = 1, 3000 do table.remove(t, 1) end", 361},
        {"local s, n = ('x'):rep(100000), 0 for i = 1, 20 do n = n + (s:find('y') or 1) end", 41},
        {"local s, n = ('word '):rep(20000), 0 for w in s:gmatch('%a+') do n = n + 1 end assert(n == 20000)", 13},
        {"local s, n = ('word '):rep(2000), 0 for i = 1, 100 do n = n + #s:upper() + #s:sub(2) end", 12},
        {"local n = 0 for i = 1, 100000 do n = n + #('k' .. i) end assert(n == 588895)", 48},
        {"local n = 0 for i = 1, 20000 do n = n + #('k' .. i / 8) end assert(n > 100000)", 37},
        {"local t = {} for i = 1, 1000 do t[i] = i end for i = 1, 400 do local u = table.move(t, 1, 1000, 1, {}) end", 33},
        {"local t = {} for i = 1, 200 do t[i] = i end for i = 1, 3000 do local u = table.pack(table.unpack(t)) end", 52},
        {"local t, n = {}, 0 for i = 1, 20000 do t[i] = 'x' end for i = 1, 19990 do n = n + #table.concat(t, ',', i, i + 9) end assert(n == 379810)", 30},
        {"local s, n = ('word '):rep(2000), 0 for i = 1, 200 do n = n + utf8.len(s) end for i = 1, 200 do assert(load('return ' .. ('1 + '):rep(200) .. i)) end", 28},
        {"local f = {} for i = 1, 20000 do f[1] = function() return i end end", 12},
    };
    int wrong = 0;
    for (size_t i = 0; i < sizeof(jobs) / sizeof(jobs[0]); i++) {
        char text[600];
        MemoriesLua *lua;
        int frames;
        snprintf(text, sizeof(text), "yfm.work(function() %s end)", jobs[i].text);
        lua = begins(text);
        frames = frames_of(lua, 25000);
        if (frames != jobs[i].frames) fprintf(stderr, "job %d: %d frames, not %d\n", (int)i, frames, jobs[i].frames), wrong = 1;
        MemoriesLua_Free(lua);
    }
    assert(!wrong);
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
    script_times();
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
    work_is_the_same();
    work_is_long();
    work_is_counted();
    work_not_suspended();
    work_reads();
    work_several();
    work_ended();
    work_errors();
    work_stops_where_it_can();
    work_reads_the_same();
    left_is_the_same();
    work_from_inside();
    library_is_the_same();
    texts_count_each_time();
    work_costs();
    puts("lua runtime: sandbox, budgets, files, random");
    return 0;
}
