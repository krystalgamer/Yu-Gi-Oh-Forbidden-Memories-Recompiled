#ifndef MEMORIES_PC_MODS_LUA_RUNTIME_H
#define MEMORIES_PC_MODS_LUA_RUNTIME_H
/* Lua script mods: one Lua 5.4 state per script, sandboxed and budgeted
 * (notes/modding.md, "Script mods").
 *
 * A state is made with a counting allocator and a limit, on the host heap: a
 * save state, which holds the guest's memory and rewinds it on load, neither
 * carries nor frees it.
 *
 * The Lua sources are upstream's (src/pc/third_party/lua): what the sandbox
 * leaves out is not opened, or removed after, never cut from them.
 *
 * This interface is plain C: no SDL, no game. What a script reaches is lent
 * through MemoriesLuaHost, which mods.c fills in with a C mod's entries. */
#include <stddef.h>

typedef struct MemoriesLua MemoriesLua;
typedef struct lua_State lua_State;

/* What the runtime says of a script that ended: its error message (`why`,
 * empty while it runs well) and whether it is disabled (an error ended it). */
typedef struct MemoriesLuaStatus {
    int disabled;
    char why[512];
} MemoriesLuaStatus;

/* The host's side of a script, as MemoriesModHost is for C: the entries
 * below are the host functions a script reaches as `yfm` (lua_yfm.h), and
 * `context` is the host's own (the Mod record in mods.c). Any left NULL is
 * absent from what the script can do, which is how a test leaves out what it
 * does not test.
 *
 * mod_id and mod_directory name the mod: the chunk name of its script
 * ("@mods/<id>/<file>") and the folders it reads. open_data opens a file of
 * the mod's own data folder, as host->open_data does, and the runtime checks
 * every name through Paths_Contained itself, so a host that does not is
 * still safe. pad reads a pad port; rand draws from the mods' random
 * sequence (mod_libc.c), so a Lua draw and a C draw advance the same one --
 * the one a save state carries. overlay_* are the drawing entries: they work
 * only inside the overlay callback, as a C mod's do. */
struct JsonValue; /* json.h */
typedef struct MemoriesLuaHost {
    void *context;
    const char *mod_id;
    const char *mod_directory;
    void (*log)(void *context, const char *text);
    int (*log_enabled)(void *context);
    int (*setting)(void *context, const char *key, int fallback);
    void (*set_setting)(void *context, const char *key, int value);
    void *(*open_data)(void *context, const char *relative, const char *mode);
    int (*close_data)(void *context, void *file);
    size_t (*read_data)(void *context, void *file, void *out, size_t size);
    size_t (*write_data)(void *context, void *file, const void *data, size_t size);
    unsigned short (*pad)(void *context, int port);
    int (*rand)(void *context);
    void (*overlay_size)(void *context, int *width, int *height, int *scale);
    void (*draw_text)(void *context, int x, int middle, const char *text, unsigned long rgb, int scale);
    int (*text_width)(void *context, const char *text, int scale);
    void (*fill)(void *context, int x, int y, int w, int h, unsigned long rgb, unsigned alpha);
    /* yfm.on and yfm.after: a handler (a registry reference) of an event (mod_types.h) in a phase. 0 when it is refused, else
     * a number that no other subscription ever has, for unsubscribe. */
    int (*subscribe)(void *context, unsigned event, int phase, int priority, int handler);
    void (*unsubscribe)(void *context, int subscription);
    /* The mod's own pictures (PNG) and sounds (WAV, Ogg Vorbis), by a number from 1 up that is the script's: 0 when it
     * cannot, with why. Drawn only in the overlay callback, and freed with the script. */
    int (*picture_load)(void *context, const char *file, int *w, int *h, char *why, size_t why_size);
    void (*picture_draw)(void *context, int picture, int x, int y, int w, int h, unsigned alpha);
    void (*picture_free)(void *context, int picture);
    /* One of `rgba`'s pixels; or, with `picture`, these pixels into that one, of the same size. */
    int (*picture_new)(void *context, int w, int h, const unsigned char *rgba, int picture, char *why, size_t why_size);
    void (*clip)(void *context, int x, int y, int w, int h);
    int (*sound_load)(void *context, const char *file, char *why, size_t why_size);
    int (*sound_new)(void *context, const short *samples, size_t frames, int channels, unsigned rate, char *why, size_t why_size);
    int (*sound_play)(void *context, int sound, int volume, int pan);
    void (*sound_free)(void *context, int sound);
    /* The name of a title menu's item, and of the option `option` of mod `mod` when that is this one; NULL else. */
    const char *(*menu_item)(void *context, int item);
    const char *(*option)(void *context, int mod, int option);
    /* As host->overlay_picture, draw_text_px and text_width_px. */
    void (*area)(void *context, int *x, int *y, int *w, int *h, int *game_width);
    void (*draw_text_px)(void *context, int x, int middle, const char *text, unsigned long rgb, int px, unsigned alpha);
    int (*text_width_px)(void *context, const char *text, int px);
    /* A file of the mod's own folder, read as those of open_data are; and the disc's: a file's first sector, -1 for none, and its
     * bytes; and sectors, as many as were read. */
    void *(*open_asset)(void *context, const char *relative);
    int (*disc_file)(void *context, const char *path, unsigned *size);
    int (*disc_read)(void *context, int sector, int sectors, void *out);
    /* The mouse, its wheel and typed keys, as host->mouse and friends (modapi.h). */
    int (*pointer)(void *context, int *x, int *y, unsigned *buttons);
    void (*mouse)(void *context, int *dx, int *dy, unsigned *buttons);
    void (*mouse_capture)(void *context, int mode);
    int (*wheel)(void *context);
    void (*wheel_take)(void *context, int on);
    void (*typing)(void *context, int on);
    int (*key)(void *context);
    /* Pad buttons kept from the game; which menu of the port's is up, NULL for none, with `down` 0 for the menu bar alone, and
     * the height of its bar on the overlay's canvas; the parts of its HUD not shown
     * (MEMORIES_HUD_*, modapi.h). */
    void (*pad_take)(void *context, int port, unsigned buttons);
    const char *(*menu_open)(void *context, int *down);
    int (*menu_height)(void *context);
    void (*hide_hud)(void *context, unsigned mask);
    /* As host->card_notes, card_tag and limit, which is -2 before there are any. */
    const char *(*card_notes)(void *context, int id);
    int (*card_tag)(void *context, int id, const char *key, char *out, size_t size);
    long (*limit)(void *context, const char *name);
    /* The top-level `key` of each applied mod's manifest that has it, in load order: `each` is given the mod's id and the
     * value. And a line beside a mod in the Mods window (Mods_Note), this one for an `id` of NULL. */
    void (*manifests)(void *context, const char *key, void (*each)(const char *id, const struct JsonValue *value, void *to), void *to);
    void (*note)(void *context, const char *id, const char *text);
    /* The model service (yfm.model, lua_model.h), NULL there until the cards are; and this script's number to it. */
    const struct MemoriesLuaModels *const *models;
    /* A model of a "models", the mod's own or with `any` whoever's, and a record in a file of the mod's own folder: its place
     * among the mods' models (Mods_ModelNamed, Mods_ModelFile), -1 for none, -2 for one that cannot be had and why. A file is
     * given back with model_done, each time it was given. */
    int (*model_named)(void *context, const char *name, int any, char *why, size_t why_size);
    int (*model_file)(void *context, const char *file, char *why, size_t why_size);
    void (*model_done)(void *context, int place);
    int owner;
    const struct MemoriesLuaView *const *view; /* what it reads of the game (lua_view.h), NULL there until the cards are built */
} MemoriesLuaHost;

/* Create a state of `limit` bytes at most (0: MemoriesLua_DefaultLimit), open
 * the sandbox's libraries (no io, os, package, debug, require, dofile,
 * loadfile, no bytecode, no string.dump, no math.random) and install
 * `host`'s functions as `yfm`. NULL when there is no memory for it. */
MemoriesLua *MemoriesLua_New(const MemoriesLuaHost *host, size_t limit);
void MemoriesLua_Free(MemoriesLua *lua);

/* The state, for a host function of another unit (lua_yfm.c). NULL after a
 * script error disabled it. */
lua_State *MemoriesLua_State(MemoriesLua *lua);
/* Its host, for a body of MemoriesLua_Run, which has not the upvalues of yfm's functions. */
const MemoriesLuaHost *MemoriesLua_Host(const MemoriesLua *lua);

/* The bytes Lua holds now, and the limit they are held to (the allocator's
 * count: what Lua asked for, the wasted part of a block aside). */
/* `size` zeros for a script's yfm.state (mods.c), NULL for no memory. From here as this file's memory is not of the heap
 * that a save state holds. */
unsigned char *MemoriesLua_NewBuffer(size_t size);
void MemoriesLua_FreeBuffer(unsigned char *buffer);
/* What is left of the instructions of the call running now, to the thousand; 0 between calls. */
long MemoriesLua_Left(const MemoriesLua *lua);
size_t MemoriesLua_Bytes(const MemoriesLua *lua);
size_t MemoriesLua_Limit(const MemoriesLua *lua);

/* Load mod-relative `file` as text and run it (its top level) with `budget`
 * instructions at most: 1 when it ran and is enabled, 0 when it failed (the
 * status says why, and it is disabled: every later call does nothing). The
 * chunk name is "@mods/<id>/<file>", or "@<file>" for a host without a mod_id. */
int MemoriesLua_Load(MemoriesLua *lua, const char *file, long budget);
/* Run the script's function `name`, with `budget` instructions at most: 1
 * when it ran (or the script defined none), 0 when it failed. The overlay
 * callback is `overlay` (the drawing functions work only in it). */
int MemoriesLua_Call(MemoriesLua *lua, const char *name, long budget);
/* The same with arguments and an answer: `push` (NULL: no arguments) puts them on
 * the stack and returns how many. *answer (may be NULL), when the script has
 * the function, is the integer it returned, or 1 and 0 for true and anything
 * else. The pushing is inside the protected call: it may run out of memory. */
/* `body(context as a light userdata)` in protected mode, within the budget: 1, or 0 when it failed, the script ending
 * with `what` in its reason, as MemoriesLua_Call's does. */
int MemoriesLua_Run(MemoriesLua *lua, int (*body)(lua_State *L), void *context, const char *what, long budget);
typedef int (*MemoriesLuaPush)(lua_State *L, void *context);
int MemoriesLua_CallWith(MemoriesLua *lua, const char *name, MemoriesLuaPush push, void *context, long budget,
                         int *answer);
/* Run `install` with `context` as its light userdata argument, before the
 * script is loaded (or later, to change them): how the program gives a script of its own (the in-game
 * editor's, editor_window.c) functions a mod's never gets. 1 when it ran. */
int MemoriesLua_Extend(MemoriesLua *lua, int (*install)(lua_State *L), void *context);
/* Whether the script defines the function `name` (a callback it need not have). */
int MemoriesLua_Defines(const MemoriesLua *lua, const char *name);
/* Whether the overlay callback runs now. */
int MemoriesLua_InOverlay(const MemoriesLua *lua);
/* Whether the frame callback does: the game has drawn all of its frame. */
int MemoriesLua_InFrame(const MemoriesLua *lua);

/* Take one hook's count of instructions off the budget, as if they had run on L
 * (what the sandbox charges for a new coroutine): an error once it is spent. */
void MemoriesLua_Charge(lua_State *L);
/* The same for a host function that goes through `bytes` of the script's: an instruction for each 16. */
void MemoriesLua_ChargeBytes(lua_State *L, size_t bytes);
/* The same for bytes read of a file or the disc, or written, which count in a work only: its share is what keeps the frame short. */
void MemoriesLua_ChargeRead(lua_State *L, size_t bytes);

/* Long works (yfm.work): a function run as a coroutine a part at a time, suspended by the count of its instructions and by
 * nothing else, so that it takes the same frames in every run. BeginWork takes the stack's places of the function and of
 * the one its results go to, or nil, and gives a number for EndWork; both are for a function of yfm's. */
/* For Lua's own functions in a work (lua_library.c): count instructions; whether L could be suspended here; and around the
 * resuming of a coroutine, whether it came back suspended with the work, so that who resumed it has to be too. */
void MemoriesLua_Count(lua_State *L, long count);
int MemoriesLua_CanSuspend(lua_State *L);
void *MemoriesLua_Resuming(lua_State *L, lua_State *co);
int MemoriesLua_Resumed(lua_State *L, void *before);
int MemoriesLua_BeginWork(lua_State *L, int function, int done);
void MemoriesLua_EndWork(lua_State *L, int id);
int MemoriesLua_Works(const MemoriesLua *lua);
/* Once a frame: `share` instructions for each of the works under way. 0 when one failed, the script ending. */
int MemoriesLua_Work(MemoriesLua *lua, long share);
/* The instructions that the script's works have run so far, each part once it is over. */
long long MemoriesLua_Worked(const MemoriesLua *lua);
/* All of them end, as a save state is loaded: no state has them, so a play of a recording could not go on with them. */
void MemoriesLua_EndWorks(MemoriesLua *lua);
/* Whether the call running now is a work's. */
int MemoriesLua_InWork(const MemoriesLua *lua);

/* How the script stands: never disabled without a reason. */
const MemoriesLuaStatus *MemoriesLua_Status(const MemoriesLua *lua);

/* The bytes of a mod's script file, read from `directory` (mod-relative
 * `file`, contained), into a malloc'd string the caller frees. NULL when it
 * cannot be read, with why in `why`. */
char *MemoriesLua_ReadScript(const char *directory, const char *file, size_t *size, char *why, size_t why_size);

/* The per-script memory limit when none is given: MEMORIES_LUA_MEMORY_MB
 * when it is a whole number above 0 (below 4096), else
 * MEMORIES_LUA_MEMORY_DEFAULT (8 MiB). */
size_t MemoriesLua_DefaultLimit(void);

/* The instruction budget of each kind of call: a callback (init, frame,
 * overlay) and a script's top level, which may build tables. */
#define MEMORIES_LUA_CALLBACK_BUDGET 200000L
#define MEMORIES_LUA_LOAD_BUDGET 20000000L
/* What the works of all scripts have together in a frame, shared evenly. The same on every system: a recording made with
 * another number would not play the same. */
#define MEMORIES_LUA_WORK_SHARE 25000L
/* What all scripts took, in microseconds of `MemoriesLua_Clock`, which is NULL while nobody asks: hooks, events, callbacks and
 * works, each once. Taken, it begins again. */
extern unsigned long long (*MemoriesLua_Clock)(void);
unsigned MemoriesLua_TakeTime(void);
/* What the works that a jump inside a replay begins again have before its first frame (Mods_StateLoaded), all together. */
#define MEMORIES_LUA_FINISH_BUDGET 20000000L

#endif
