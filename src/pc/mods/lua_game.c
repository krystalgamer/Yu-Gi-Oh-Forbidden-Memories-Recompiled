/* yfm.game (notes/modding.md, "Reaching into the game"): the game's own functions and variables by the decompilation's names: call one, put a Lua function
 * in its place (with the original to call), read and write a number at a name or a pointer. A replacement is one of
 * the functions made below, one set for each number of arguments: a callee may write over its arguments' places on the
 * stack, and past the ones it was given those are its caller's. What each takes and gives is in
 * script_functions.inc, so a pointer keeps all its bits and a narrow number its sign. */
#include "lua_yfm.h"
#include "lua_game.h"
#include "pc/third_party/lua/lauxlib.h"
#ifdef MEMORIES_TRANSLATED
#include "pc/guest/translated_runtime.h"
#endif
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ARGUMENTS 8
#define SLOTS 128
typedef uintptr_t Word;
typedef Word (*Native)(Word, Word, Word, Word, Word, Word, Word, Word);

static const struct Function { const char *name, *types; } functions[] = {
#include "script_functions.inc"
};

static const char *types_of(const char *name)
{
    int low = 0, high = (int)(sizeof(functions) / sizeof(functions[0]));
    while (low < high) {
        const int middle = (low + high) / 2, order = strcmp(name, functions[middle].name);
        if (!order) return functions[middle].types;
        if (order < 0) high = middle;
        else low = middle + 1;
    }
    return NULL;
}

typedef struct {
    MemoriesLua *lua;
    int handler, token, busy;
    Native original;
    const char *name, *types;
    struct Call *call; /* the one it is in */
} Slot;
static Slot slots[SLOTS];

typedef struct Call {
    Slot *slot;
    const Word *in;
    Word out, original; /* `original`: what the original gave */
} Call;

static const LuaGameHost *game_host;
static int (*game_ready)(void);
static _Thread_local int game_thread; /* the thread scripts are started on, the game's */
void LuaGame_SetHost(const LuaGameHost *host) { game_host = host, game_thread = 1; }
void LuaGame_SetReady(int (*ready)(void)) { game_ready = ready; }

/* Where the game's memory is translated, a place in it has two spellings: the word it has on the console, which is what the
 * game's code mostly hands on, and the machine's pointer. A script only ever sees the second, so that any two can be compared
 * and subtracted: what comes to it goes through seen(). What is no pointer (a small number, a mark such as 0xFFFFFFFF) stays
 * as it is. */
static Word seen(Word value)
{
#ifdef MEMORIES_TRANSLATED
    void *at = value < MEMORIES_GUEST_SCRATCHPAD_RETAIL ? NULL : GuestRuntime_FindData((void *)value, 1);
    if (at) return (Word)at;
#endif
    return value;
}

/* And the game gets the word back for its own memory: its code compares a pointer with its variables' words. */
static Word given(Word value)
{
#ifdef MEMORIES_TRANSLATED
    const MemoriesMemory *memory = GuestRuntime_Memory();
    if (memory && value - (Word)memory < sizeof(*memory)) return GuestRuntime_EncodePointer((void *)value);
#endif
    return value;
}

/* One value to the game: a number's bits above its own are never looked at, and a pointer has them all. */
static Word word(lua_State *L, int index, char type)
{
    if (lua_isboolean(L, index)) return (Word)lua_toboolean(L, index);
    if (type == 'p') return given((Word)luaL_optinteger(L, index, 0));
    if (type == 'l') return (Word)luaL_optinteger(L, index, 0);
    return (Word)(uint32_t)luaL_optinteger(L, index, 0);
}

static void push(lua_State *L, Word value, char type)
{
    switch (type) {
    case 'p': lua_pushinteger(L, (lua_Integer)seen(value)); break;
    case 'l': lua_pushinteger(L, (long)value); break;
    case 'i': lua_pushinteger(L, (int32_t)value); break;
    case 'h': lua_pushinteger(L, (int16_t)value); break;
    case 'H': lua_pushinteger(L, (uint16_t)value); break;
    case 'b': lua_pushinteger(L, (int8_t)value); break;
    case 'B': lua_pushinteger(L, (uint8_t)value); break;
    default: lua_pushnil(L); break;
    }
}

/* A pointer that a script hands on as it got it is the very one the game gave (`was`), in its spelling. */
static Word word_as(lua_State *L, int index, char type, Word was)
{
    const Word value = word(L, index, type);
    return type == 'p' && lua_isinteger(L, index) && (Word)lua_tointeger(L, index) == seen(was) ? was : value;
}

/* Lua's arguments from `first` on, as `types` has them, to the function; its result pushed. `call`: of the hook it is the original of. */
static int call_native(lua_State *L, Native function, const char *types, int first, Call *call)
{
    Word a[ARGUMENTS] = {0}, result;
    for (int i = 0; types[i + 1]; i++)
        a[i] = call ? word_as(L, first + i, types[i + 1], call->in[i]) : word(L, first + i, types[i + 1]);
    result = function(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
    if (call) call->original = result;
    push(L, result, types[0]);
    return 1;
}

static int original_upvalue(lua_State *L)
{
    const Slot *slot = lua_touserdata(L, lua_upvalueindex(1));
    if (!slot->lua) return luaL_error(L, "the script has ended");
    return call_native(L, slot->original, slot->types, 1, slot->call);
}

static int run_handler(lua_State *L)
{
    Call *call = lua_touserdata(L, 1);
    luaL_checkstack(L, ARGUMENTS + 4, NULL);
    lua_rawgeti(L, LUA_REGISTRYINDEX, call->slot->handler);
    lua_pushlightuserdata(L, call->slot);
    lua_pushcclosure(L, original_upvalue, 1);
    for (int i = 1; call->slot->types[i]; i++) push(L, call->in[i - 1], call->slot->types[i]);
    lua_call(L, (int)strlen(call->slot->types), 1);
    call->out = word_as(L, lua_gettop(L), call->slot->types[0], call->original);
    return 0;
}

static Word enter(int index, Word a, Word b, Word c, Word d, Word e, Word f, Word g, Word h)
{
    Slot *slot = &slots[index];
    const Word in[ARGUMENTS] = {a, b, c, d, e, f, g, h};
    Call call = {slot, in, 0, 0};
    MemoriesLua *const lua = slot->lua;
    const Native original = slot->original;
    if (slot->busy || !lua || !game_thread || (game_ready && !game_ready())) return slot->original(a, b, c, d, e, f, g, h); /* itself, from inside its replacement */
    slot->busy = 1, slot->call = &call;
    if (!MemoriesLua_Run(lua, run_handler, &call, slot->name, MEMORIES_LUA_CALLBACK_BUDGET)) {
        if (slot->lua == lua) game_host->failed(lua); /* else it ended in a call inside this one, and is gone */
        return original(a, b, c, d, e, f, g, h);
    }
    if (slot->lua == lua) slot->busy = 0, slot->call = NULL;
    return call.out;
}

/* thunk_<arguments>_<slot> */
#define TAKES_0 void
#define TAKES_1 Word a
#define TAKES_2 TAKES_1, Word b
#define TAKES_3 TAKES_2, Word c
#define TAKES_4 TAKES_3, Word d
#define TAKES_5 TAKES_4, Word e
#define TAKES_6 TAKES_5, Word f
#define TAKES_7 TAKES_6, Word g
#define TAKES_8 TAKES_7, Word h
#define GIVES_0 0, 0, 0, 0, 0, 0, 0, 0
#define GIVES_1 a, 0, 0, 0, 0, 0, 0, 0
#define GIVES_2 a, b, 0, 0, 0, 0, 0, 0
#define GIVES_3 a, b, c, 0, 0, 0, 0, 0
#define GIVES_4 a, b, c, d, 0, 0, 0, 0
#define GIVES_5 a, b, c, d, e, 0, 0, 0
#define GIVES_6 a, b, c, d, e, f, 0, 0
#define GIVES_7 a, b, c, d, e, f, g, 0
#define GIVES_8 a, b, c, d, e, f, g, h
#define THUNK(n, k) static Word thunk_##n##_##k(TAKES_##n) { return enter(0x##k, GIVES_##n); }
#define NAME(n, k) (Any)thunk_##n##_##k,
#define SIXTEEN(X, n, h) X(n, h##0) X(n, h##1) X(n, h##2) X(n, h##3) X(n, h##4) X(n, h##5) X(n, h##6) X(n, h##7) \
    X(n, h##8) X(n, h##9) X(n, h##A) X(n, h##B) X(n, h##C) X(n, h##D) X(n, h##E) X(n, h##F)
#define EACH_SLOT(X, n) SIXTEEN(X, n, 0) SIXTEEN(X, n, 1) SIXTEEN(X, n, 2) SIXTEEN(X, n, 3) \
    SIXTEEN(X, n, 4) SIXTEEN(X, n, 5) SIXTEEN(X, n, 6) SIXTEEN(X, n, 7)
typedef void (*Any)(void);
EACH_SLOT(THUNK, 0) EACH_SLOT(THUNK, 1) EACH_SLOT(THUNK, 2) EACH_SLOT(THUNK, 3) EACH_SLOT(THUNK, 4)
EACH_SLOT(THUNK, 5) EACH_SLOT(THUNK, 6) EACH_SLOT(THUNK, 7) EACH_SLOT(THUNK, 8)
static Any const thunks[ARGUMENTS + 1][SLOTS] = {
    {EACH_SLOT(NAME, 0)}, {EACH_SLOT(NAME, 1)}, {EACH_SLOT(NAME, 2)}, {EACH_SLOT(NAME, 3)}, {EACH_SLOT(NAME, 4)},
    {EACH_SLOT(NAME, 5)}, {EACH_SLOT(NAME, 6)}, {EACH_SLOT(NAME, 7)}, {EACH_SLOT(NAME, 8)}};

static void allowed(lua_State *L)
{
    if (!MemoriesLua_State(*(MemoriesLua **)lua_getextraspace(L))) luaL_error(L, "the script has ended"); /* inside its own call */
    if (!game_host || !game_host->allowed(*(MemoriesLua **)lua_getextraspace(L)))
        luaL_error(L, "yfm.game reaches into the game itself: the mod.json has to say \"script_game\": true");
}

static void *named(lua_State *L, int index)
{
    const char *name = luaL_checkstring(L, index);
    allowed(L);
    void *at = game_host ? game_host->lookup(name) : NULL;
    if (!at) luaL_error(L, "the game has nothing named \"%s\"", name);
    return at;
}

static const char *function_types(lua_State *L, int index)
{
    const char *types = types_of(lua_tostring(L, index));
    if (!types) { /* a name that was the game's in an earlier release: the function it is now */
        const void *at = named(L, index);
        for (size_t i = 0; i < sizeof(functions) / sizeof(functions[0]) && !types; i++)
            if (game_host->lookup(functions[i].name) == at) types = functions[i].types;
    }
    if (!types) luaL_error(L, "\"%s\" is no function that a script can reach", lua_tostring(L, index));
    return types;
}

/* What draws. A packet's place is found around the call (script_packets.c): the functions themselves look at no end. */
static const struct { const char *name; int packet, image; } drawing[] = {
    {"DrawSync", 0, 0}, {"GsSortPoly", 1, 0}, {"Graphics_SubmitDrawModePacket", 1, 0}, {"Graphics_SubmitMaskWritePacket", 1, 0},
    {"Graphics_SubmitTextureWindowPacket", 1, 0}, {"LoadImage", 0, 1}, {"StoreImage", 0, 1}};
/* What draws frames of its own: not from where one is just being drawn, or the game stops (GsSortOt). */
static const char *const frames[] = {
#include "script_frames.inc"
};
static int draws_frames(const char *name, const void *at)
{
    const int old = !types_of(name); /* a name of an earlier release */
    for (size_t i = 0; i < sizeof(frames) / sizeof(frames[0]); i++)
        if (old ? game_host->lookup(frames[i]) == at : !strcmp(frames[i], name)) return 1;
    return 0;
}
static int (*packets_begin)(MemoriesScriptPackets *, int);
static void (*packets_end)(const MemoriesScriptPackets *);
void LuaGame_SetPackets(int (*begin)(MemoriesScriptPackets *, int), void (*end)(const MemoriesScriptPackets *))
{
    packets_begin = begin, packets_end = end;
}
static void image_fits(lua_State *L);

static int game_call(lua_State *L)
{
    union { void *pointer; Native function; } at = {named(L, 1)};
    MemoriesLua *const lua = *(MemoriesLua **)lua_getextraspace(L);
    const char *const types = function_types(L, 1);
    int which = 0, place, null = 0;
    const int count = (int)(sizeof(drawing) / sizeof(drawing[0]));
    MemoriesScriptPackets kept;
    while (which < count && strcmp(lua_tostring(L, 1), drawing[which].name)) which++;
    if (game_host->no_frame() && draws_frames(lua_tostring(L, 1), at.pointer))
        return luaL_error(L, "%s: draws frames, which cannot be done while one is drawn: not in frame(), overlay(), reset(), a work or its done, "
                             "nor in a handler that they reach", lua_tostring(L, 1));
    if (which == count) return call_native(L, at.function, types, 2, NULL);
    if (MemoriesLua_InOverlay(lua))
        return luaL_error(L, "%s: in frame() or an event, not in overlay(), which may run twice for a frame or not at all", drawing[which].name);
    if (drawing[which].image) image_fits(L);
    if (drawing[which].packet && MemoriesLua_InWork(lua))
        return luaL_error(L, "%s: in frame() or an event, not in a work, which is drawn in one frame and not in the next", drawing[which].name);
    if (!drawing[which].packet) return call_native(L, at.function, types, 2, NULL);
    for (int i = 1; types[i]; i++) null |= !word(L, i + 1, types[i]) && types[i] == 'p'; /* a wrong argument is an error here, before the cursor is moved */
    /* As the game starts, its tables are not there yet, and a pointer to one is null. */
    place = packets_begin && !null ? packets_begin(&kept, MemoriesLua_InFrame(lua)) : -1;
    if (place <= 0) {
        lua_pushnil(L);
        lua_pushstring(L, place ? "no frame is being drawn" : "this frame has no room for more polygons");
        return 2;
    }
    call_native(L, at.function, types, 2, NULL);
    packets_end(&kept);
    return 1;
}

static int game_hook(lua_State *L)
{
    void *at = named(L, 1);
    const char *types = function_types(L, 1);
    union { Any function; void *pointer; } to;
    int k = 0;
    luaL_checktype(L, 2, LUA_TFUNCTION);
    while (k < SLOTS && slots[k].lua) k++;
    if (k == SLOTS) return luaL_error(L, "too many replaced functions");
    lua_pushvalue(L, 2);
    slots[k].handler = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pushvalue(L, 1);
    luaL_ref(L, LUA_REGISTRYINDEX); /* the name lives as long as the script */
    slots[k].name = lua_tostring(L, 1);
    slots[k].types = types;
    slots[k].lua = *(MemoriesLua **)lua_getextraspace(L);
    to.function = thunks[strlen(types) - 1][k];
    slots[k].token = game_host->hook(slots[k].lua, at, to.pointer, (void **)&slots[k].original);
    if (!slots[k].token) {
        slots[k].lua = NULL;
        return luaL_error(L, "\"%s\" is no function that can be replaced", lua_tostring(L, 1));
    }
    return 0;
}

/* A pointer the game keeps in memory is a word: its own low half, or a token where the memory is translated (port_ptr.h).
 * One that a function writes through a parameter is the machine's, whole. */
enum { POINTER = 6, FUNCTION, WRITTEN };
static uintptr_t from_word(uint32_t value, int type)
{
#ifdef MEMORIES_TRANSLATED
    if (type == FUNCTION && value) {
        void *function = GuestRuntime_FindFunction((void *)(uintptr_t)value);
        return function ? (uintptr_t)function : value;
    }
#else
    (void)type;
#endif
    return seen(value);
}

static uint32_t to_word(uintptr_t value)
{
#ifdef MEMORIES_TRANSLATED
    return value ? GuestRuntime_EncodePointer((void *)value) : 0;
#else
    return (uint32_t)value;
#endif
}

static unsigned char *place(lua_State *L, int *size, int *type)
{
    static const char *const types[] = {"s8", "u8", "s16", "u16", "s32", "u32", "pointer", "function", "written", NULL};
    unsigned char *at;
    allowed(L);
    *type = luaL_checkoption(L, 2, NULL, types);
    *size = *type < POINTER ? 1 << *type / 2 : *type == WRITTEN ? (int)sizeof(uintptr_t) : 4;
    /* a name, or a pointer that a function or a read gave */
    at = lua_isinteger(L, 1) ? (unsigned char *)(uintptr_t)lua_tointeger(L, 1) : (unsigned char *)named(L, 1);
    if (!at) luaL_error(L, "a null pointer");
    return at + luaL_optinteger(L, 3, 0);
}

static int game_read(lua_State *L)
{
    int size, type;
    const unsigned char *at = place(L, &size, &type);
    uint32_t value = 0;
    if (type == WRITTEN) {
        uintptr_t whole;
        memcpy(&whole, at, sizeof(whole));
        lua_pushinteger(L, (lua_Integer)seen(whole));
        return 1;
    }
    memcpy(&value, at, (size_t)size);
    if (type >= POINTER) lua_pushinteger(L, (lua_Integer)from_word(value, type));
    else if (type & 1) lua_pushinteger(L, (lua_Integer)value);
    else lua_pushinteger(L, size == 1 ? (int8_t)value : size == 2 ? (int16_t)value : (int32_t)value);
    return 1;
}

static int game_write(lua_State *L)
{
    int size, type;
    unsigned char *at = place(L, &size, &type);
    const lua_Integer given = luaL_checkinteger(L, 4);
    const uint32_t value = type == WRITTEN ? 0 : type >= POINTER ? to_word((uintptr_t)given) : (uint32_t)given;
    if (type == WRITTEN) {
        const uintptr_t whole = (uintptr_t)given;
        memcpy(at, &whole, sizeof(whole));
    } else {
        memcpy(at, &value, (size_t)size);
    }
    return 0;
}

/* Memory of the scripts' own, for what a function writes through a pointer. A fixed block: at an address that the game's
 * memory can hold on every system, and in no save state. */
#define POOL_SIZE (64 * 1024)
#define POOL_UNIT 16
static _Alignas(POOL_UNIT) unsigned char pool[POOL_SIZE];
static struct { MemoriesLua *lua; int first, count, size; } blocks[SLOTS];

static int game_buffer(lua_State *L)
{
    const lua_Integer size = luaL_checkinteger(L, 1);
    int first = 0, free_block = -1, count, i;
    allowed(L);
    luaL_argcheck(L, size >= 1 && size <= POOL_SIZE, 1, "a buffer has 1 to 65536 bytes");
    count = (int)((size + POOL_UNIT - 1) / POOL_UNIT);
    for (i = 0; i < SLOTS; i++) if (!blocks[i].lua) free_block = i;
    for (i = 0; i < SLOTS; i++) /* the first place that no block is in: past each one in the way, look again */
        if (blocks[i].lua && first < blocks[i].first + blocks[i].count && blocks[i].first < first + count)
            first = blocks[i].first + blocks[i].count, i = -1;
    if (free_block < 0 || first + count > POOL_SIZE / POOL_UNIT) return luaL_error(L, "no room left for a buffer: the scripts have 64 KiB");
    blocks[free_block].lua = *(MemoriesLua **)lua_getextraspace(L);
    blocks[free_block].first = first, blocks[free_block].count = count, blocks[free_block].size = (int)size;
    memset(pool + first * POOL_UNIT, 0, (size_t)count * POOL_UNIT);
    lua_pushinteger(L, (lua_Integer)(uintptr_t)(pool + first * POOL_UNIT));
    return 1;
}

/* yfm.game.copy(address, text[, offset]): the text's bytes at an address in one of the script's own buffers. */
static int game_copy(lua_State *L)
{
    const lua_Integer given = luaL_checkinteger(L, 1);
    const uintptr_t address = (uintptr_t)given, start = (uintptr_t)pool;
    size_t length;
    const char *text = luaL_checklstring(L, 2, &length);
    const lua_Integer offset = luaL_optinteger(L, 3, 0);
    lua_Integer at;
    allowed(L);
    luaL_argcheck(L, offset >= -POOL_SIZE && offset <= POOL_SIZE, 3, "outside the buffer");
    for (int i = 0; i < SLOTS && (lua_Integer)address == given /* a 32-bit game's has 32 */ && address >= start && address - start < POOL_SIZE; i++) {
        if (blocks[i].lua != *(MemoriesLua **)lua_getextraspace(L)) continue;
        at = (lua_Integer)(address - start) - (lua_Integer)blocks[i].first * POOL_UNIT;
        if (at < 0 || at >= blocks[i].size) continue;
        at += offset;
        if (at < 0 || at > blocks[i].size || length > (size_t)(blocks[i].size - at))
            return luaL_error(L, "%I bytes do not fit there: the buffer has %d", (LUAI_UACINT)length, blocks[i].size);
        memcpy(pool + blocks[i].first * POOL_UNIT + at, text, length);
        return 0;
    }
    return luaL_error(L, "no address in a buffer of this script's (yfm.game.buffer)");
}

/* LoadImage and StoreImage go by the rectangle alone: one that is more than what is left of the scripts' buffer it is read
 * from, or written to, would go on over what is behind. */
static void image_fits(lua_State *L)
{
    const uintptr_t rect = (uintptr_t)luaL_optinteger(L, 2, 0), at = (uintptr_t)luaL_optinteger(L, 3, 0) - (uintptr_t)pool;
    int16_t area[4]; /* x, y, w, h */
    int left = 0;
    if (at >= POOL_SIZE) return;
    if (!rect) luaL_error(L, "a null pointer");
    memcpy(area, (const void *)rect, sizeof(area));
    for (int i = 0; i < SLOTS; i++) {
        const int from = blocks[i].first * POOL_UNIT;
        if (blocks[i].lua && (int)at >= from && (int)at - from < blocks[i].size) left = blocks[i].size - ((int)at - from);
    }
    if (area[2] > 0 && area[3] > 0 && (int64_t)area[2] * area[3] * 2 > left)
        luaL_error(L, "%d by %d are %d bytes, and the buffer has %d there", area[2], area[3], area[2] * area[3] * 2, left);
}

static int game_address(lua_State *L)
{
    lua_pushinteger(L, (lua_Integer)seen((Word)named(L, 1))); /* the game's variables are listed by their words */
    return 1;
}

void LuaGame_Close(MemoriesLua *lua)
{
    for (int k = 0; k < SLOTS; k++) {
        if (slots[k].lua != lua || !lua) continue;
        game_host->unhook(lua, slots[k].token);
        memset(&slots[k], 0, sizeof(slots[k]));
    }
    for (int k = 0; k < SLOTS; k++) if (lua && blocks[k].lua == lua) blocks[k].lua = NULL;
}

const luaL_Reg LuaGame_Functions[] = {{"address", game_address}, {"buffer", game_buffer}, {"call", game_call}, {"copy", game_copy}, {"hook", game_hook}, {"read", game_read}, {"write", game_write}, {NULL, NULL}};
