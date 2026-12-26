/* lua_runtime.h: the parts of a script's life that do not need the game --
 * the sandbox, the budgets and the checks around a script's text.
 *
 * The Lua library is Lua 5.4.8 as upstream ships it (src/pc/third_party/lua,
 * never edited): what a script does not get is not opened or is removed from
 * a table after opening, never cut out of the source. */
#include "lua_runtime.h"
#include "lua_sandbox.h"
#include "lua_yfm.h"
#include "pc/third_party/lua/lua.h"
#include "pc/third_party/lua/lauxlib.h"
#include "pc/third_party/lua/lualib.h"
#include "pc/compat/fs.h"
#include "pc/platform/paths.h"
#include <limits.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A script's state, beside its lua_State: the allocator's count and limit,
 * the host, the budget, and the way back from a panic. */
struct MemoriesLua {
    MemoriesLuaHost host;
    size_t bytes, limit;
    lua_State *state;
    int disabled;
    MemoriesLuaStatus status;
    /* Around one entry into Lua: a panic longjmps here. */
    jmp_buf *panic_jump;
    char panic_message[256];
    /* The budget of the call running: what it was given, and what is left of
     * it, shared by every thread of the call (the hook counts against it on
     * whichever coroutine it fires on). */
    long budget_total, budget_left;
    /* The overlay callback runs now (the drawing functions work only then). */
    int in_overlay, in_frame;
    int depth, doomed; /* calls running now, one inside another; freed once the last of them is back */
};

#define MEMORIES_LUA_MEMORY_DEFAULT (8u << 20)
/* How many instructions between two of the hook's calls. */
#define HOOK_COUNT 1000

/* The allocator: malloc/free, with every byte asked for counted against the
 * limit. A request past it returns NULL, which Lua raises as "not enough
 * memory" -- an ordinary error pcall catches, not a crash. `old_size` is what
 * Lua says the block is (Lua tracks sizes itself: there is no hidden header). */
static void *counted_alloc(void *data, void *block, size_t old_size, size_t new_size)
{
    MemoriesLua *lua = data;
    size_t without = block ? old_size : 0;
    void *fresh;
    if (new_size == 0) {
        if (block) {
            free(block);
            lua->bytes -= without;
        }
        return NULL;
    }
    if (new_size > lua->limit || lua->bytes - without > lua->limit - new_size) return NULL;
    fresh = block ? realloc(block, new_size) : malloc(new_size);
    if (!fresh) return NULL;
    lua->bytes = lua->bytes - without + new_size;
    return fresh;
}

/* Lua's panic: an error with no protected call around it. Returning would
 * make Lua abort the process (lua.h's lua_atpanic), so this jumps back to
 * protect() instead. */
static int panic(lua_State *L)
{
    MemoriesLua *lua = *((MemoriesLua **)lua_getextraspace(L));
    const char *message = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "error object is not a string";
    if (lua) {
        snprintf(lua->panic_message, sizeof(lua->panic_message), "%s", message);
        if (lua->panic_jump) longjmp(*lua->panic_jump, 1);
    }
    /* No state of ours to go back to (never through this runtime): say it and
     * let Lua stop. */
    fprintf(stderr, "memories-pc: lua: unprotected error (%s)\n", message);
    return 0;
}

/* The instruction budget: one counter for the whole call. The hook is set once,
 * on the main thread as the state is made, and Lua gives a new coroutine its
 * maker's, so every thread counts on this counter, in whichever call it runs.
 * Once it is spent every hook raises, and the thread that got there raises at
 * each instruction: neither pcall nor a coroutine gives a script more.
 *
 * What a C function does between two instructions is not counted (a pattern
 * that backtracks over a long string): notes/modding.md says so. */
static void budget_hook(lua_State *L, lua_Debug *debug)
{
    MemoriesLua *lua = *((MemoriesLua **)lua_getextraspace(L));
    (void)debug;
    if ((lua->budget_left -= lua_gethookcount(L)) > 0) return;
    lua_sethook(L, budget_hook, LUA_MASKCOUNT, 1);
    luaL_error(L, "script used more than %d instructions", (int)lua->budget_total);
}
void MemoriesLua_Charge(lua_State *L) { budget_hook(L, NULL); }
void MemoriesLua_ChargeBytes(lua_State *L, size_t bytes)
{
    MemoriesLua *lua = *((MemoriesLua **)lua_getextraspace(L));
    lua->budget_left -= (long)(bytes / 16) + 1;
    if (lua->budget_left <= 0) budget_hook(L, NULL);
}

/* The memory limit's name: MEMORIES_LUA_MEMORY_MB is the game's spelling
 * (notes/modding.md), and the Lua library reads its own getenv at start-up
 * for LUA_INIT; the port's environment is the one the rest of the game reads
 * (compat/fs.h on Windows). */
size_t MemoriesLua_DefaultLimit(void)
{
    const char *named = getenv("MEMORIES_LUA_MEMORY_MB");
    if (named && *named) {
        char *end;
        long megabytes = strtol(named, &end, 10);
        if (!*end && megabytes > 0 && megabytes < 4096) return (size_t)megabytes << 20;
    }
    return MEMORIES_LUA_MEMORY_DEFAULT;
}

/* The script's failure: kept for the Mods window and the log channel (as a C
 * mod's failed start is), and every later call does nothing. */
static void disable(MemoriesLua *lua, const char *where, const char *why)
{
    lua->disabled = 1;
    lua->status.disabled = 1;
    snprintf(lua->status.why, sizeof(lua->status.why), "%s%s%s", where, where[0] ? ": " : "", why);
    if (lua->host.log) lua->host.log(lua->host.context, lua->status.why);
    else fprintf(stderr, "memories-pc: lua: %s\n", lua->status.why);
}

/* After a protected call: its failure is the script's end; one that was freed from inside it goes now. */
static int finish(MemoriesLua *lua, int ran, const char *what, const char *why)
{
    if (lua->doomed) MemoriesLua_Free(lua); /* not yet, inside another call still */
    else if (!ran) disable(lua, what, why);
    return ran;
}

/* function(...) with `arguments` arguments, `results` results, `budget`
 * instructions at most: 1 when it ran, 0 when it failed (the reason in
 * `why`). The function and its arguments are at the top of the stack. */
static int protect(MemoriesLua *lua, int arguments, int results, long budget, char *why, size_t why_size)
{
    jmp_buf jump, *const outer = lua->panic_jump; /* a call inside a call: a replaced function's original ran another */
    const long outer_total = lua->budget_total, outer_left = lua->budget_left;
    lua_State *L = lua->state;
    const int depth = lua->depth;
    int status, spent;
    lua->panic_jump = &jump;
    lua->panic_message[0] = '\0';
    if (setjmp(jump)) {
        lua->panic_jump = outer;
        lua->depth = depth;
        snprintf(why, why_size, "%s", lua->panic_message);
        return 0;
    }
    lua->budget_total = budget;
    lua->budget_left = budget;
    lua->depth++;
    status = lua_pcall(L, arguments, results, 0);   /* no message handler: the message as Lua wrote it */
    lua->depth--;
    lua->panic_jump = outer;
    spent = lua->budget_left <= 0;
    if (outer) lua->budget_total = outer_total, lua->budget_left = outer_left;
    if (status != LUA_OK) {
        const char *message = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "error object is not a string";
        snprintf(why, why_size, "%s", message);
        lua_pop(L, 1);
        return 0;
    }
    if (spent) { /* spent in a coroutine, and caught there */
        lua_pop(L, results);
        snprintf(why, why_size, "script used more than %ld instructions", budget);
        return 0;
    }
    return 1;
}

/* The callbacks' names. The state holds them from its start, so looking one up
 * allocates nothing and cannot fail, even with no memory left. */
static const char *const callbacks[] = {"init", "frame", "overlay", "reset", "stop"};

MemoriesLua *MemoriesLua_New(const MemoriesLuaHost *host, size_t limit)
{
    MemoriesLua *lua = calloc(1, sizeof(*lua));
    jmp_buf jump;
    lua_State *L;
    if (!lua) return NULL;
    if (host) lua->host = *host;
    lua->limit = limit ? limit : MemoriesLua_DefaultLimit();
    L = lua->state = lua_newstate(counted_alloc, lua);
    if (!L) {
        free(lua);
        return NULL;
    }
    *((MemoriesLua **)lua_getextraspace(L)) = lua;
    lua_atpanic(L, panic);
    lua->panic_jump = &jump;
    if (setjmp(jump)) { /* a limit too small for the libraries */
        MemoriesLua_Free(lua);
        return NULL;
    }
    lua_sethook(L, budget_hook, LUA_MASKCOUNT, HOOK_COUNT);
    lua->budget_left = MEMORIES_LUA_LOAD_BUDGET; /* for the sandbox's own few lines */
    MemoriesLuaSandbox_Open(L);
    MemoriesLuaYfm_Install(L, lua, &lua->host);
    for (size_t i = 0; i < sizeof(callbacks) / sizeof(callbacks[0]); i++) {
        lua_pushstring(L, callbacks[i]);
        lua_rawsetp(L, LUA_REGISTRYINDEX, callbacks[i]);
    }
    lua->panic_jump = NULL;
    return lua;
}

void MemoriesLua_Free(MemoriesLua *lua)
{
    if (!lua) return;
    MemoriesLuaYfm_Unshare(lua);
    if (lua->depth) { /* from inside one of its own calls: it runs nothing new, and goes when that is back */
        lua->doomed = lua->disabled = 1;
        return;
    }
    if (lua->state) lua_close(lua->state);   /* every block through the allocator */
    lua->state = NULL;
    free(lua);
}

unsigned char *MemoriesLua_NewBuffer(size_t size) { return calloc(1, size); }
void MemoriesLua_FreeBuffer(unsigned char *buffer) { free(buffer); }

lua_State *MemoriesLua_State(MemoriesLua *lua) { return lua && !lua->disabled ? lua->state : NULL; }
long MemoriesLua_Left(const MemoriesLua *lua) { return lua->depth && lua->budget_left > 0 ? lua->budget_left : 0; }
size_t MemoriesLua_Bytes(const MemoriesLua *lua) { return lua ? lua->bytes : 0; }
size_t MemoriesLua_Limit(const MemoriesLua *lua) { return lua ? lua->limit : 0; }
const MemoriesLuaStatus *MemoriesLua_Status(const MemoriesLua *lua) { return &lua->status; }
int MemoriesLua_InOverlay(const MemoriesLua *lua) { return lua && lua->in_overlay; }
int MemoriesLua_InFrame(const MemoriesLua *lua) { return lua && lua->in_frame; }

/* The script's function `name` on the stack: 1, or 0 and nothing. Raw, so that
 * no metamethod of the script's (a strict _G) runs outside a protected call. */
static int push_callback(lua_State *L, const char *name)
{
    lua_pushglobaltable(L);
    lua_pushstring(L, name);
    lua_rawget(L, -2);
    lua_remove(L, -2);
    if (lua_isfunction(L, -1)) return 1;
    lua_pop(L, 1);
    return 0;
}

int MemoriesLua_Defines(const MemoriesLua *lua, const char *name)
{
    if (!push_callback(lua->state, name)) return 0;
    lua_pop(lua->state, 1);
    return 1;
}

char *MemoriesLua_ReadScript(const char *directory, const char *file, size_t *size, char *why, size_t why_size)
{
    char path[1024];
    FILE *handle;
    long length;
    char *text;
    if (size) *size = 0;
    if (!directory || !file || !Paths_Contained(file)) {
        snprintf(why, why_size, "%s is outside the mod", file ? file : "the script");
        return NULL;
    }
    if (snprintf(path, sizeof(path), "%s/%s", directory, file) >= (int)sizeof(path)) {
        snprintf(why, why_size, "%s is too long a name", file);
        return NULL;
    }
    if (!(handle = fopen(path, "rb"))) {
        snprintf(why, why_size, "cannot read %s", file);
        return NULL;
    }
    if (fseek(handle, 0, SEEK_END) || (length = ftell(handle)) < 0 || fseek(handle, 0, SEEK_SET)) {
        fclose(handle);
        snprintf(why, why_size, "cannot read %s", file);
        return NULL;
    }
    text = malloc((size_t)length + 1);
    if (!text || fread(text, 1, (size_t)length, handle) != (size_t)length) {
        free(text);
        fclose(handle);
        snprintf(why, why_size, "cannot read %s", file);
        return NULL;
    }
    fclose(handle);
    text[length] = '\0';
    if (size) *size = (size_t)length;
    return text;
}

int MemoriesLua_Load(MemoriesLua *lua, const char *file, long budget)
{
    char chunk[1024], why[512];
    size_t size = 0;
    char *text;
    const MemoriesLuaHost *host = &lua->host;
    if (lua->disabled) return 0;
    text = MemoriesLua_ReadScript(host->mod_directory, file, &size, why, sizeof(why));
    if (!text) {
        disable(lua, "", why);
        return 0;
    }
    /* Bytecode is refused by its signature: the loader's text mode alone
     * would say "attempt to load a binary chunk", which tells a modder less. */
    if (size >= 4 && !memcmp(text, LUA_SIGNATURE, 4)) {
        free(text);
        disable(lua, "", "this script is compiled bytecode: ship its source");
        return 0;
    }
    if (host->mod_id) snprintf(chunk, sizeof(chunk), "@mods/%s/%s", host->mod_id, file);
    else snprintf(chunk, sizeof(chunk), "@%s", file);
    if (luaL_loadbufferx(lua->state, text, size, chunk, "t") != LUA_OK) {
        const char *message = lua_tostring(lua->state, -1);
        snprintf(why, sizeof(why), "%s", message ? message : "cannot be loaded");
        lua_pop(lua->state, 1);
        free(text);
        disable(lua, "", why);
        return 0;
    }
    free(text);
    return finish(lua, protect(lua, 0, 0, budget, why, sizeof(why)), "", why);
}

int MemoriesLua_Call(MemoriesLua *lua, const char *name, long budget)
{
    char why[512];
    int ran;
    if (lua->disabled) return 0;
    if (!push_callback(lua->state, name)) return 1;
    lua->in_overlay = !strcmp(name, "overlay");
    lua->in_frame = !strcmp(name, "frame");
    ran = protect(lua, 0, 0, budget, why, sizeof(why));
    lua->in_overlay = lua->in_frame = 0;
    return finish(lua, ran, name, why);
}

const MemoriesLuaHost *MemoriesLua_Host(const MemoriesLua *lua) { return &lua->host; }

int MemoriesLua_Run(MemoriesLua *lua, int (*body)(lua_State *L), void *context, const char *what, long budget)
{
    char why[512];
    if (lua->disabled) return 0;
    lua_pushcfunction(lua->state, body); /* neither this nor the userdata allocates */
    lua_pushlightuserdata(lua->state, context);
    return finish(lua, protect(lua, 1, 0, budget, why, sizeof(why)), what, why);
}

/* --- calls with arguments ---------------------------------------------- */

typedef struct Request {
    MemoriesLuaPush push;
    void *context;
    int answer;
} Request;

/* function(request, callback): the callback with what `push` gives it. */
static int call_request(lua_State *L)
{
    Request *request = lua_touserdata(L, 1);
    int arguments = request->push ? request->push(L, request->context) : 0;
    lua_call(L, arguments, 1);
    request->answer = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) : lua_toboolean(L, -1);
    return 0;
}

int MemoriesLua_CallWith(MemoriesLua *lua, const char *name, MemoriesLuaPush push, void *context, long budget,
                         int *answer)
{
    Request request = {push, context, 0};
    char why[512];
    if (lua->disabled) return 0;
    lua_pushcfunction(lua->state, call_request); /* neither this nor the userdata allocates */
    lua_pushlightuserdata(lua->state, &request);
    if (!push_callback(lua->state, name)) {
        lua_pop(lua->state, 2);
        return 1;
    }
    if (!finish(lua, protect(lua, 2, 0, budget, why, sizeof(why)), name, why)) return 0;
    if (answer) *answer = request.answer;
    return 1;
}

int MemoriesLua_Extend(MemoriesLua *lua, int (*install)(lua_State *L), void *context)
{
    char why[512];
    if (lua->disabled) return 0;
    lua_pushcfunction(lua->state, install);
    lua_pushlightuserdata(lua->state, context);
    return finish(lua, protect(lua, 1, 0, MEMORIES_LUA_LOAD_BUDGET, why, sizeof(why)), "", why);
}
