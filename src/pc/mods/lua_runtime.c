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
#include "pc/third_party/lua/lstring.h"
#include "pc/third_party/lua/lstate.h" /* where a thread's count stands: the library tells only what it counts to */
#include "pc/compat/fs.h"
#include "pc/platform/paths.h"
#include <limits.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A long work (yfm.work): its thread and its done function are the registry's, so a script's end takes them. */
#define WORKS 16
typedef struct Work {
    int id, thread, done; /* `id` never comes twice; `done` LUA_REFNIL for none */
    long left;            /* 0 or less: what it took past its share, which the next frames' shares pay */
} Work;
/* The part of one that runs now. A copy: the script may end that work, and begin another in its place, from inside it. */
typedef struct Slice {
    lua_State *thread;
    int id, stuck, ended; /* `ended`: by the script, while it runs */
    lua_State *cuttable;  /* the thread that can be suspended now, NULL for none */
    int cut;              /* a coroutine was, and those that resumed it are to be */
    unsigned texts;       /* lua_texts_cost as it was last counted */
    long left, over;      /* of its share; run past it where it could not be suspended */
} Slice;

/* A script's state, beside its lua_State: the allocator's count and limit,
 * the host, the budget, and the way back from a panic. */
struct MemoriesLua {
    MemoriesLuaHost host;
    size_t bytes, limit;
    struct Free *free[8], *chunks; /* its small blocks (block_new), */
    size_t held;                   /* ...in all */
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
    Work works[WORKS]; /* the first `work_count`, in the order they were begun */
    int work_count, work_id;
    long long worked; /* what they have run, all together */
    Slice *slice;   /* NULL: the call running is none of a work's */
    Slice *running; /* the work's under way, also while a handler that its call reached runs */
    int depth, doomed; /* calls running now, one inside another; freed once the last of them is back */
};

#define MEMORIES_LUA_MEMORY_DEFAULT (8u << 20)
/* How many instructions between two of the hook's calls. */
#define HOOK_COUNT 1000

/* What a new object counts in a work, its collection later included: a table is some fifteen instructions' time.
 * `kind` is what Lua says of a new block. By kind and by a text's length, never by bytes, which are others on 32 bits; and not a
 * short text (up to 40 bytes): Lua makes one anew or finds it, by what was collected since. A function of yfm's that gives a text which
 * may be longer uses lua_pushlstring: lua_pushstring looks first whether it has it still, by the address it came from. */
static void work_charge(lua_State *L, Slice *slice, long count);
static void charge_object(Slice *slice, size_t kind, size_t size)
{
    long count = 0;
    if (kind == LUA_TTABLE) count = 15;
    else if (kind == LUA_TFUNCTION || kind == LUA_TUSERDATA) count = 10;
    else if (kind == LUA_TSTRING && size > sizelstring(LUAI_MAXSHORTLEN)) count = 10 + (long)((size - sizelstring(0)) / 64);
    if (count) work_charge(NULL, slice, count);
}

/* Lua's small blocks, texts and tables most of all: from lists of the script's own, as malloc and free are a third of what
 * making them takes. A list for each 16 bytes up to 128; what is freed goes back to its list, and all of it with the script.
 * Under a sanitizer a block in a list is watched as a freed one is. */
#define POOL_STEP 16
#define POOL_LISTS 8
#define POOL_BLOCKS 64
#define POOLED(size) ((size) <= POOL_STEP * POOL_LISTS)
typedef struct Free { struct Free *next; } Free;
#ifndef __has_feature
#define __has_feature(name) 0
#endif
#if defined(__SANITIZE_ADDRESS__) || __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
#else
#define ASAN_POISON_MEMORY_REGION(at, size) ((void)(at), (void)(size))
#define ASAN_UNPOISON_MEMORY_REGION(at, size) ((void)(at), (void)(size))
#endif
static void *block_new(MemoriesLua *lua, size_t size)
{
    const size_t list = (size - 1) / POOL_STEP;
    Free *block;
    if (!POOLED(size)) return malloc(size);
    if (!lua->free[list]) {
        const size_t each = (list + 1) * POOL_STEP;
        const size_t whole = POOL_STEP + POOL_BLOCKS * each;
        /* a list keeps what was freed: one size after another could hold the limit once for each */
        char *chunk = lua->held + whole <= 2 * lua->limit ? malloc(whole) : NULL;
        if (!chunk) return NULL;
        lua->held += whole;
        ((Free *)(void *)chunk)->next = lua->chunks;
        lua->chunks = (Free *)(void *)chunk;
        for (size_t k = 0; k < POOL_BLOCKS; k++) {
            block = (Free *)(void *)(chunk + POOL_STEP + k * each);
            block->next = lua->free[list];
            lua->free[list] = block;
            ASAN_POISON_MEMORY_REGION(block, each);
        }
    }
    block = lua->free[list];
    ASAN_UNPOISON_MEMORY_REGION(block, sizeof(*block));
    lua->free[list] = block->next;
    ASAN_UNPOISON_MEMORY_REGION(block, size);
    return block;
}
static void block_free(MemoriesLua *lua, void *block, size_t size)
{
    const size_t list = (size - 1) / POOL_STEP;
    if (!POOLED(size)) {
        free(block);
        return;
    }
    ASAN_UNPOISON_MEMORY_REGION(block, sizeof(Free)); /* a smaller one's end */
    ((Free *)block)->next = lua->free[list];
    lua->free[list] = block;
    ASAN_POISON_MEMORY_REGION(block, (list + 1) * POOL_STEP);
}

/* The allocator, with every byte asked for counted against the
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
            block_free(lua, block, old_size);
            lua->bytes -= without;
        }
        return NULL;
    }
    if (new_size > lua->limit || lua->bytes - without > lua->limit - new_size) return NULL;
    if (!block || POOLED(old_size) || POOLED(new_size)) {
        if ((fresh = block_new(lua, new_size)) && block) {
            memcpy(fresh, block, old_size < new_size ? old_size : new_size);
            block_free(lua, block, old_size);
        }
    } else {
        fresh = realloc(block, new_size);
    }
    if (!fresh) return NULL;
    if (!block && lua->slice) charge_object(lua->slice, old_size, new_size);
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
static void work_hook(lua_State *L, Slice *slice, int event);
static void budget_hook(lua_State *L, lua_Debug *debug)
{
    MemoriesLua *lua = *((MemoriesLua **)lua_getextraspace(L));
    const int event = debug ? debug->event : LUA_HOOKCOUNT;
    if (lua->slice) {
        work_hook(L, lua->slice, event);
        return;
    }
    if (event == LUA_HOOKRET) return; /* a work's thread that the script resumes itself */
    if ((lua->budget_left -= lua_gethookcount(L)) > 0) return;
    lua_sethook(L, budget_hook, LUA_MASKCOUNT, 1);
    luaL_error(L, "script used more than %d instructions", (int)lua->budget_total);
}

static void count_from(lua_State *L, int count) { lua_sethook(L, budget_hook, LUA_MASKCOUNT, count); }

static long texts_cost(Slice *slice)
{
    const unsigned made = lua_texts_cost - slice->texts;
    slice->texts = lua_texts_cost;
    return (long)made;
}

/* In a work the count is its share's, and its end no error: the work is suspended there, and goes on at the same
 * instruction in the next frame. `cuttable` is the thread that can be: the work's own, or a coroutine of its that is
 * suspended with it (lua_library.c). Not inside a C function that called it back (an __lt that table.sort asks): there it
 * goes on to the first instruction where it can, for as long as a callback may, and pays with its next shares. The way out
 * is seen as the C function returns; to look at each instruction instead takes six times as long as they do. The count is of
 * the threads' own instructions since the work began, so it stops at the same places in every run, on every system. */
static void work_hook(lua_State *L, Slice *slice, int event)
{
    const int count = lua_gethookcount(L), can = L == slice->cuttable && lua_isyieldable(L);
    if (event == LUA_HOOKRET) {
        if (can) count_from(L, 1); /* not here: at the next instruction */
        return;
    }
    slice->left -= count + texts_cost(slice);
    if (slice->left > 0 && !slice->ended && !slice->stuck) {
        if (count != HOOK_COUNT || lua_gethookmask(L) != LUA_MASKCOUNT) count_from(L, HOOK_COUNT);
        return;
    }
    if (can) {
        count_from(L, HOOK_COUNT);
        slice->cut = L != slice->thread;
        lua_yield(L, 0); /* from a hook: it returns, and Lua suspends the thread after it */
        return;
    }
    if (!slice->ended && !slice->stuck) {
        lua_sethook(L, budget_hook, LUA_MASKCOUNT | LUA_MASKRET, HOOK_COUNT);
        if ((slice->over += count) < MEMORIES_LUA_CALLBACK_BUDGET) return;
        slice->stuck = 1;
    }
    count_from(L, 1); /* at each instruction, until it is back where it can be suspended */
    luaL_error(L, slice->ended ? "the work has ended" :
                  "%d instructions where a work cannot be suspended: inside a function of the script's that one of Lua's or the "
                  "game's called", (int)MEMORIES_LUA_CALLBACK_BUDGET);
}

int MemoriesLua_CanSuspend(lua_State *L)
{
    const Slice *slice = (*(MemoriesLua **)lua_getextraspace(L))->slice;
    return slice && L == slice->cuttable && lua_isyieldable(L);
}
void *MemoriesLua_Resuming(lua_State *L, lua_State *co)
{
    Slice *slice = (*(MemoriesLua **)lua_getextraspace(L))->slice;
    lua_State *const before = slice ? slice->cuttable : NULL;
    if (slice) slice->cuttable = MemoriesLua_CanSuspend(L) ? co : NULL, slice->cut = 0;
    return before;
}
int MemoriesLua_Resumed(lua_State *L, void *before)
{
    Slice *slice = (*(MemoriesLua **)lua_getextraspace(L))->slice;
    if (!slice) return 0;
    slice->cuttable = before;
    if ((slice->left <= 0 || slice->ended) && !slice->cut) count_from(L, 1); /* spent in there, where it could not be suspended */
    return slice->cut;
}

/* A C function took `count` in a work. It cannot be suspended in C: the thread's next instruction is where it is. The
 * charge that takes the last of the share may be a large one; those after it are of the stay past it. */
#define DEBT_MOST 1000000000L
static void work_charge(lua_State *L, Slice *slice, long count)
{
    const int spent = slice->left <= 0;
    if (spent) slice->over += count < MEMORIES_LUA_CALLBACK_BUDGET ? count : MEMORIES_LUA_CALLBACK_BUDGET;
    slice->left = slice->left - count > -DEBT_MOST ? slice->left - count : -DEBT_MOST;
    if (slice->left > 0 || (spent && slice->over < MEMORIES_LUA_CALLBACK_BUDGET)) return; /* spent: the hook has seen to it */
    if (slice->cuttable) count_from(slice->cuttable, 1);
    if (L) count_from(L, 1);
}

void MemoriesLua_Charge(lua_State *L)
{
    MemoriesLua *lua = *((MemoriesLua **)lua_getextraspace(L));
    if (lua->slice) work_charge(L, lua->slice, HOOK_COUNT);
    else budget_hook(L, NULL);
}
void MemoriesLua_Count(lua_State *L, long count)
{
    MemoriesLua *lua = *((MemoriesLua **)lua_getextraspace(L));
    if (lua->slice) work_charge(L, lua->slice, count);
}
void MemoriesLua_ChargeRead(lua_State *L, size_t bytes)
{
    MemoriesLua *lua = *((MemoriesLua **)lua_getextraspace(L));
    if (lua->slice) work_charge(L, lua->slice, (long)(bytes / 16) + 1);
}
void MemoriesLua_ChargeBytes(lua_State *L, size_t bytes)
{
    MemoriesLua *lua = *((MemoriesLua **)lua_getextraspace(L));
    if (lua->slice) {
        MemoriesLua_ChargeRead(L, bytes);
        return;
    }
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

unsigned long long (*MemoriesLua_Clock)(void);
static unsigned script_time;
static int script_inside; /* a script's call may reach another script's: that time is the outer one's */
unsigned MemoriesLua_TakeTime(void)
{
    const unsigned taken = script_time;
    script_time = 0;
    return taken;
}

/* function(...) with `arguments` arguments, `results` results, `budget`
 * instructions at most: 1 when it ran, 0 when it failed (the reason in
 * `why`). The function and its arguments are at the top of the stack. */
static int protect_untimed(MemoriesLua *lua, int arguments, int results, long budget, char *why, size_t why_size)
{
    jmp_buf jump, *const outer = lua->panic_jump; /* a call inside a call: a replaced function's original ran another */
    const long outer_total = lua->budget_total, outer_left = lua->budget_left;
    lua_State *L = lua->state;
    const int depth = lua->depth;
    Slice *const slice = lua->slice, *const running = lua->running; /* a hook that a work's call ran is a call of its own */
    const int count = L->hookcount, every = lua_gethookcount(L);
    const unsigned texts = lua_texts_cost;
    int status, spent;
    lua->panic_jump = &jump;
    lua->panic_message[0] = '\0';
    if (setjmp(jump)) {
        lua->panic_jump = outer;
        lua->depth = depth;
        lua->slice = slice;
        lua->running = running;
        snprintf(why, why_size, "%s", lua->panic_message);
        return 0;
    }
    lua->budget_total = budget;
    lua->budget_left = budget;
    lua->slice = NULL;
    lua->depth++;
    /* A call's count begins with it, and one inside another leaves that one's where it was: else it would stand where the
     * calls before left it, overlay()'s among them, of which a replay has another number. */
    count_from(L, HOOK_COUNT);
    status = lua_pcall(L, arguments, results, 0);   /* no message handler: the message as Lua wrote it */
    lua->depth--;
    lua->slice = slice;
    if (slice) slice->texts += lua_texts_cost - texts; /* not the work's */
    if (outer) {
        count_from(L, every);
        L->hookcount = count;
    }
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

/* The same, timed. */
static int protect(MemoriesLua *lua, int arguments, int results, long budget, char *why, size_t why_size)
{
    unsigned long long (*const clock_now)(void) = script_inside ? NULL : MemoriesLua_Clock;
    const unsigned long long began = clock_now ? clock_now() : 0;
    int ran;
    script_inside++;
    ran = protect_untimed(lua, arguments, results, budget, why, why_size);
    script_inside--;
    if (clock_now) script_time += (unsigned)(clock_now() - began);
    return ran;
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
        MemoriesLua_Free(lua);
        return NULL;
    }
    *((MemoriesLua **)lua_getextraspace(L)) = lua;
    lua_atpanic(L, panic);
    lua->panic_jump = &jump;
    if (setjmp(jump)) { /* a limit too small for the libraries */
        MemoriesLua_Free(lua);
        return NULL;
    }
    lua_gc(L, LUA_GCINC, 150, 0, 0); /* begun again at half as much more, not twice: that may be past the limit, and then it is all done at once */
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
    while (lua->chunks) {
        struct Free *next = lua->chunks->next;
        free(lua->chunks);
        lua->chunks = next;
    }
    free(lua);
}

unsigned char *MemoriesLua_NewBuffer(size_t size) { return calloc(1, size); }
void MemoriesLua_FreeBuffer(unsigned char *buffer) { free(buffer); }

lua_State *MemoriesLua_State(MemoriesLua *lua) { return lua && !lua->disabled ? lua->state : NULL; }
long MemoriesLua_Left(const MemoriesLua *lua)
{
    if (lua->slice) return lua->slice->left > 0 ? lua->slice->left : 0;
    return lua->depth && lua->budget_left > 0 ? lua->budget_left : 0;
}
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

/* --- long works (yfm.work) ---------------------------------------------- */

int MemoriesLua_Works(const MemoriesLua *lua) { return lua->work_count; }
int MemoriesLua_InWork(const MemoriesLua *lua) { return lua->slice != NULL; }
long long MemoriesLua_Worked(const MemoriesLua *lua) { return lua->worked; }

int MemoriesLua_BeginWork(lua_State *L, int function, int done)
{
    MemoriesLua *lua = *((MemoriesLua **)lua_getextraspace(L));
    Work work = {0, LUA_NOREF, LUA_REFNIL, 0};
    lua_State *thread;
    if (lua->work_count == WORKS) return luaL_error(L, "a script has %d works at most under way", WORKS);
    MemoriesLua_Charge(L); /* as a coroutine is */
    thread = lua_newthread(L); /* first: there may be no memory for it */
    count_from(thread, HOOK_COUNT); /* its count begins here, whatever its maker's is at */
    lua_pushvalue(L, function);
    lua_xmove(L, thread, 1);
    work.thread = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pushvalue(L, done);
    work.done = luaL_ref(L, LUA_REGISTRYINDEX); /* LUA_REFNIL for nil */
    work.id = ++lua->work_id;
    lua->works[lua->work_count++] = work;
    return work.id;
}

/* Its place given up, with what it held left to the collector: nothing of the script's runs. */
static void drop_work(MemoriesLua *lua, int k)
{
    luaL_unref(lua->state, LUA_REGISTRYINDEX, lua->works[k].thread); /* neither of the two allocates */
    luaL_unref(lua->state, LUA_REGISTRYINDEX, lua->works[k].done);
    lua->work_count--;
    memmove(&lua->works[k], &lua->works[k + 1], (size_t)(lua->work_count - k) * sizeof(Work));
}

static int find_work(const MemoriesLua *lua, int id)
{
    int k = 0;
    while (k < lua->work_count && lua->works[k].id != id) k++;
    return k < lua->work_count ? k : -1;
}

void MemoriesLua_EndWork(lua_State *L, int id)
{
    MemoriesLua *lua = *((MemoriesLua **)lua_getextraspace(L));
    const int k = find_work(lua, id);
    if (k < 0) return;
    drop_work(lua, k);
    if (!lua->running || lua->running->id != id) return;
    lua->running->ended = 1; /* from inside it, or from a handler that its call reached: it goes no further */
    if (lua->running->cuttable) count_from(lua->running->cuttable, 1);
    if (lua->slice) count_from(L, 1);
}

void MemoriesLua_EndWorks(MemoriesLua *lua)
{
    const int count = lua->work_count;
    /* Loaded from a frame that a call of the script's drew: that call is gone, with its stack. */
    lua->slice = lua->running = NULL;
    lua->panic_jump = NULL;
    script_inside = 0;
    if (lua->disabled || !count) return;
    while (lua->work_count) drop_work(lua, lua->work_count - 1);
    if (lua->host.log && !MemoriesLua_Defines(lua, "reset"))
        lua->host.log(lua->host.context, "a state was loaded and ended its yfm.work: begin it again in reset(), which there is none of");
}

/* function(work): its next part. When that was the last, what it returned goes to its done function, a call of its own. */
typedef struct WorkCall {
    MemoriesLua *lua;
    Work work;
    long share;
    int finished; /* and the results, on its thread's stack */
} WorkCall;

static int run_slice(lua_State *L)
{
    WorkCall *call = lua_touserdata(L, 1);
    MemoriesLua *lua = call->lua;
    Slice slice = {.id = call->work.id, .left = call->share, .texts = lua_texts_cost};
    int status, results = 0, k;
    lua_rawgeti(L, LUA_REGISTRYINDEX, call->work.thread); /* and here it stays, should the work be ended from inside */
    slice.thread = slice.cuttable = lua_tothread(L, -1);
    lua->slice = lua->running = &slice;
    status = lua_resume(slice.thread, L, 0, &results);
    lua->slice = lua->running = NULL;
    if (slice.ended) return 0; /* its thread is given up with it, however it stopped */
    if (status != LUA_OK && status != LUA_YIELD) { /* no string: said as for any error */
        lua_xmove(slice.thread, L, 1);
        return lua_error(L);
    }
    if (slice.stuck) return luaL_error(L, "%d instructions where a work cannot be suspended", (int)MEMORIES_LUA_CALLBACK_BUDGET); /* and caught it */
    slice.left -= texts_cost(&slice);
    lua->worked += call->share - slice.left;
    k = find_work(lua, call->work.id);
    if (k >= 0) lua->works[k].left = slice.left < 0 ? slice.left : 0;
    if (status == LUA_YIELD) lua_pop(slice.thread, results); /* a coroutine.yield of its own: the rest is for the next frame */
    else call->finished = k >= 0;
    return 0;
}

static int run_done(lua_State *L)
{
    const WorkCall *call = lua_touserdata(L, 1);
    lua_State *thread;
    int results;
    lua_rawgeti(L, LUA_REGISTRYINDEX, call->work.done);
    lua_rawgeti(L, LUA_REGISTRYINDEX, call->work.thread);
    thread = lua_tothread(L, -1);
    lua_insert(L, 2);
    drop_work(call->lua, find_work(call->lua, call->work.id)); /* before its end is told: that may begin another */
    if (!lua_isfunction(L, 3)) return 0;
    results = lua_gettop(thread);
    luaL_checkstack(L, results + 1, "too many results of a work");
    lua_xmove(thread, L, results);
    lua_call(L, results, 0);
    return 0;
}

static int run_body(MemoriesLua *lua, lua_CFunction body, WorkCall *call, char *why, size_t why_size)
{
    lua_pushcfunction(lua->state, body); /* neither this nor the userdata allocates */
    lua_pushlightuserdata(lua->state, call);
    return protect(lua, 1, 0, MEMORIES_LUA_CALLBACK_BUDGET, why, why_size);
}

int MemoriesLua_Work(MemoriesLua *lua, long share)
{
    const int last = lua->work_id; /* one begun from here on has its first part in the next frame */
    char why[512];
    int id = 0, ran = 1;
    if (lua->disabled || lua->running) return !lua->disabled; /* a frame that a work's own call has drawn */
    while (ran && !lua->disabled) { /* what turns the mod off inside one leaves the script to finish() */
        WorkCall call = {lua, {0, 0, 0, 0}, 0, 0};
        int k = 0;
        while (k < lua->work_count && lua->works[k].id <= id) k++;
        if (k == lua->work_count || lua->works[k].id > last) break;
        call.work = lua->works[k];
        id = call.work.id;
        call.share = lua->works[k].left += share;
        if (call.share <= 0) continue; /* it still pays */
        ran = run_body(lua, run_slice, &call, why, sizeof(why));
        if (ran && call.finished && !lua->disabled) ran = run_body(lua, run_done, &call, why, sizeof(why));
    }
    return finish(lua, ran, "work", why);
}
