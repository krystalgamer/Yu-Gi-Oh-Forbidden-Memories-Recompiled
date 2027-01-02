/* The `yfm` table (lua_yfm.h): what a script mod reaches of the host, as the
 * C mod API entries of the same names. Every function checks its arguments
 * (luaL_check*) and every host entry for NULL: a script's mistake is a Lua
 * error it can catch, never a crash. */
#include "lua_yfm.h"
#include "lua_view.h"
#include "lua_game.h"
#include "lua_model.h"
#include "lua_runtime.h"
#include "pc/third_party/lua/lauxlib.h"
#include "pc/third_party/lua/lualib.h"
#include "mod_types.h"
#include "events.h"
#include "json.h"
#include "pc/platform/paths.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* 2: yfm.on, yfm.after, yfm.state, yfm.cards, yfm.duel, yfm.game, yfm.left; 3: stop(), what on and after return, "effect",
 * yfm.menu_open, yfm.input.take, yfm.cards.notes and tag, yfm.limit, yfm.duelists.drops and deck, yfm.hud, yfm.sound.new,
 * yfm.draw.image and menu_height, yfm.share and shared, yfm.game.copy; 4: yfm.work, yfm.model */
#define YFM_VERSION 6

/* The host and the runtime, as upvalues of every function (lua_yfm.h). A script can end inside a call of its own, which then
 * still runs: it takes nothing more, as there is no one to give it back. */
static MemoriesLua *lua_of(lua_State *L) { return (MemoriesLua *)lua_touserdata(L, lua_upvalueindex(2)); }
static MemoriesLuaHost *host_of(lua_State *L)
{
    if (!MemoriesLua_State(lua_of(L))) luaL_error(L, "the script has ended");
    return (MemoriesLuaHost *)lua_touserdata(L, lua_upvalueindex(1));
}

/* A text that may be a long one, nil for NULL. Not lua_pushstring: charge_object, lua_runtime.c. */
static void push_text(lua_State *L, const char *text)
{
    if (text) lua_pushlstring(L, text, strlen(text));
    else lua_pushnil(L);
}

/* --- logging --------------------------------------------------------- */

/* The key of string.format in the registry: a script may change its own. */
#define FORMAT_KEY "yfm.format"

/* yfm.log(format, ...): one line, as string.format makes it. */
static int log_line(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    luaL_checkstring(L, 1);
    lua_getfield(L, LUA_REGISTRYINDEX, FORMAT_KEY);
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, 1);
    if (host->log) host->log(host->context, lua_tostring(L, -1));
    return 0;
}

static int yfm_log_enabled(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    lua_pushboolean(L, host && host->log_enabled && host->log_enabled(host->context));
    return 1;
}

/* --- settings -------------------------------------------------------- */

static int yfm_setting(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    const char *key = luaL_checkstring(L, 1);
    int fallback = (int)luaL_optinteger(L, 2, 0);
    lua_pushinteger(L, host && host->setting ? host->setting(host->context, key, fallback) : fallback);
    return 1;
}

static int yfm_set_setting(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    const char *key = luaL_checkstring(L, 1);
    int value = (int)luaL_checkinteger(L, 2);
    if (host && host->set_setting) host->set_setting(host->context, key, value);
    return 0;
}

/* --- the mod's own files (yfm.save) ----------------------------------- */

/* The text of the open file (a light userdata), as a string. */
static int read_text(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    void *file = lua_touserdata(L, 1);
    luaL_Buffer text;
    size_t got, all = 0;
    luaL_buffinit(L, &text);
    do {
        char *room = luaL_prepbuffer(&text);
        got = host->read_data(host->context, file, room, LUAL_BUFFERSIZE);
        luaL_addsize(&text, got);
        all += got;
    } while (got);
    MemoriesLua_ChargeRead(L, all); /* at once: a piece has half as many bytes on 32 bits */
    luaL_pushresult(&text);
    return 1;
}

/* A file's whole text, or nil (no file, or none that can be read). Read in a
 * protected call: one too big for the script's memory is closed all the same. */
static int read_file(lua_State *L, int own)
{
    MemoriesLuaHost *host = host_of(L);
    const char *name = luaL_checkstring(L, 1);
    void *file;
    int status;
    void *(*const asset)(void *, const char *) = own ? host->open_asset : NULL;
    if (!host->read_data || (own ? !asset : !host->open_data)) return luaL_error(L, "there are no files here");
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_pushvalue(L, lua_upvalueindex(2));
    lua_pushcclosure(L, read_text, 2);
    if (!Paths_Contained(name)) return 0;
    if (!(file = own ? asset(host->context, name) : host->open_data(host->context, name, "rb"))) return 0;
    lua_pushlightuserdata(L, file);
    status = lua_pcall(L, 1, 1, 0);
    if (host->close_data) host->close_data(host->context, file);
    return status == LUA_OK ? 1 : lua_error(L);
}

static int save_read(lua_State *L) { return read_file(L, 0); }
/* yfm.files.read(name): the same of the mod's own folder, which it cannot write to. */
static int files_read(lua_State *L) { return read_file(L, 1); }

/* yfm.disc.read(path, offset, size): bytes of a file on the player's disc, fewer at its end, nil past it or with no such file. */
#define DISC_SECTOR 2048
#define DISC_READ_MAX (1 << 20)
static int disc_read(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const char *path = luaL_checkstring(L, 1);
    const lua_Integer offset = luaL_checkinteger(L, 2);
    lua_Integer size = luaL_checkinteger(L, 3);
    unsigned whole = 0;
    char name[128];
    unsigned char *sectors;
    int start, first, count;
    luaL_argcheck(L, offset >= 0 && offset < 1 << 30, 2, "0 or more");
    luaL_argcheck(L, size >= 1 && size <= DISC_READ_MAX, 3, "1 to 1048576 bytes");
    if (!host->disc_file || !host->disc_read) return luaL_error(L, "there is no disc here");
    snprintf(name, sizeof(name), "\\%s;1", path);
    for (char *c = name; *c; c++) if (*c == '/') *c = '\\';
    if ((start = host->disc_file(host->context, name, &whole)) < 0 || offset >= whole) return 0;
    if (size > whole - offset) size = whole - offset;
    first = (int)(offset / DISC_SECTOR);
    count = (int)((offset + size - 1) / DISC_SECTOR) - first + 1;
    sectors = lua_newuserdatauv(L, (size_t)count * DISC_SECTOR, 0);
    MemoriesLua_ChargeRead(L, (size_t)count * DISC_SECTOR);
    if (host->disc_read(host->context, start + first, count, sectors) != count) return 0;
    lua_pushlstring(L, (const char *)sectors + offset % DISC_SECTOR, (size_t)size);
    return 1;
}

static int save_write(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    const char *name = luaL_checkstring(L, 1);
    size_t length;
    const char *data = luaL_checklstring(L, 2, &length);
    void *file;
    int ok = 1;
    if (!host || !host->open_data || !host->write_data) return luaL_error(L, "yfm.save is not available");
    if (!Paths_Contained(name) || !(file = host->open_data(host->context, name, "wb"))) {
        lua_pushboolean(L, 0);
        return 1;
    }
    MemoriesLua_ChargeRead(L, length);
    if (length && host->write_data(host->context, file, data, length) != length) ok = 0;
    if (host->close_data && host->close_data(host->context, file)) ok = 0;
    lua_pushboolean(L, ok);
    return 1;
}

/* --- input ----------------------------------------------------------- */

/* Pad 0 or 1 (another port is held to them, as the C host's pad(port) reads
 * only those two): the buttons held, a bit mask. */
static int yfm_pad(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    int port = (int)luaL_optinteger(L, 1, 0);
    if (port != 0 && port != 1) port = 0;
    lua_pushinteger(L, host && host->pad ? host->pad(host->context, port) : 0);
    return 1;
}

/* --- drawing (the overlay callback only) ------------------------------ */

/* Whether drawing does anything now: inside the overlay callback, as a C
 * mod's host->draw_text is only in its overlay callback. Outside it the calls
 * return what the C ones do (nothing, or 0), they do not raise. */
static int drawing(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    return host && MemoriesLua_InOverlay(lua_of(L));
}

static int yfm_size(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    int width = 0, height = 0, scale = 1;
    if (drawing(L) && host->overlay_size) host->overlay_size(host->context, &width, &height, &scale);
    lua_pushinteger(L, width);
    lua_pushinteger(L, height);
    lua_pushinteger(L, scale);
    return 3;
}

/* yfm.draw.menu_height(): how much of the canvas's top the port's menu bar covers. */
static int yfm_menu_height(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    lua_pushinteger(L, drawing(L) && host->menu_height ? host->menu_height(host->context) : 0);
    return 1;
}

static int yfm_text(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    int x = (int)luaL_checkinteger(L, 1), middle = (int)luaL_checkinteger(L, 2);
    const char *text = luaL_checkstring(L, 3);
    unsigned long color = (unsigned long)luaL_optinteger(L, 4, 0xFFFFFF);
    int scale = (int)luaL_optinteger(L, 5, 1);
    if (drawing(L) && host->draw_text) host->draw_text(host->context, x, middle, text, color & 0xFFFFFFu, scale);
    return 0;
}

static int yfm_text_width(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    const char *text = luaL_checkstring(L, 1);
    int scale = (int)luaL_optinteger(L, 2, 1);
    lua_pushinteger(L, drawing(L) && host->text_width ? host->text_width(host->context, text, scale) : 0);
    return 1;
}

static int alpha_at(lua_State *L, int index)
{
    const lua_Integer alpha = luaL_optinteger(L, index, 255);
    return alpha < 0 ? 0 : alpha > 255 ? 255 : (int)alpha;
}

/* yfm.draw.text_px(x, middle, text, px[, color[, alpha]]): the text at a size of its own, in pixels. */
static int yfm_text_px(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const int x = (int)luaL_checkinteger(L, 1), middle = (int)luaL_checkinteger(L, 2), px = (int)luaL_checkinteger(L, 4);
    const char *text = luaL_checkstring(L, 3);
    const unsigned long color = (unsigned long)luaL_optinteger(L, 5, 0xFFFFFF) & 0xFFFFFFu;
    const int alpha = alpha_at(L, 6);
    if (drawing(L) && host->draw_text_px) host->draw_text_px(host->context, x, middle, text, color, px, (unsigned)alpha);
    return 0;
}

static int yfm_text_width_px(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const char *text = luaL_checkstring(L, 1);
    const int px = (int)luaL_checkinteger(L, 2);
    lua_pushinteger(L, drawing(L) && host->text_width_px ? host->text_width_px(host->context, text, px) : 0);
    return 1;
}

/* yfm.draw.area(): where the game's picture is in the window, x, y, w and h, and how many of the game's pixels it is wide. */
static int yfm_area(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    int at[5] = {0};
    if (drawing(L) && host->area) host->area(host->context, &at[0], &at[1], &at[2], &at[3], &at[4]);
    for (int i = 0; i < 5; i++) lua_pushinteger(L, at[i]);
    return 5;
}

static int yfm_fill(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    int x = (int)luaL_checkinteger(L, 1), y = (int)luaL_checkinteger(L, 2);
    int w = (int)luaL_checkinteger(L, 3), h = (int)luaL_checkinteger(L, 4);
    unsigned long color = (unsigned long)luaL_optinteger(L, 5, 0xFFFFFF);
    unsigned alpha = (unsigned)luaL_optinteger(L, 6, 255);
    if (drawing(L) && host->fill) host->fill(host->context, x, y, w, h, color & 0xFFFFFFu, alpha);
    return 0;
}

/* --- random ---------------------------------------------------------- */

/* The mods' random sequence (mod_libc.c), the generator C mods get, which a
 * save state carries: yfm.random() is 0..32767 as rand(); with `up`, 1..up;
 * with `low` and `up`, low..up (low for an empty interval). */
static int yfm_random(lua_State *L)
{
    MemoriesLuaHost *host = host_of(L);
    lua_Integer low = 1, up = 0;
    lua_Unsigned value, span;
    int arguments = lua_gettop(L);
    if (!host->rand) return luaL_error(L, "yfm.random is not available");
    if (arguments == 1) {
        up = luaL_checkinteger(L, 1);
    } else if (arguments) {
        low = luaL_checkinteger(L, 1);
        up = luaL_checkinteger(L, 2);
    }
    value = (lua_Unsigned)host->rand(host->context); /* after the checks: an error draws nothing */
    if (arguments) {
        span = up > low ? (lua_Unsigned)up - (lua_Unsigned)low + 1 : 1;
        value = (lua_Unsigned)low + (span ? value % span : value); /* 0: every integer there is */
    }
    lua_pushinteger(L, (lua_Integer)value);
    return 1;
}

/* Seeding it is the C srand, and it is what a replay cannot follow: it is
 * refused, with the reason, rather than silently done. */
static int yfm_random_seed(lua_State *L)
{
    (void)luaL_checkinteger(L, 1);
    return luaL_error(L, "yfm.random_seed is not allowed: a fixed seed makes this script's draws differ from a replay's");
}

/* --- events ------------------------------------------------------------ */

/* The gameplay events a script may take part in (notes/modding.md), with the names of their numbers a, b and c, the one
 * it may edit first where there is one, and what an answer is. INPUT is no script's: it can come from an interrupt,
 * where nothing may be allocated. */
enum { ANSWER_LIFE, ANSWER_CARD, ANSWER_YES_NO, ANSWER_CANCEL, ANSWER_CHOICE, ANSWER_NONE };
static const struct {
    const char *name;
    unsigned event;
    const char *fields[3]; /* a, b, c */
    int edited;            /* which a script may change, -1 none */
    int answer;
    const char *result;    /* what yfm.after finds it under */
} events[] = {
    {"damage", MEMORIES_EVENT_DAMAGE, {"side", "amount", NULL}, 1, ANSWER_LIFE, "life"},
    {"fusion", MEMORIES_EVENT_FUSION, {"first", "second", NULL}, -1, ANSWER_CARD, "made"},
    {"equip", MEMORIES_EVENT_EQUIP, {"equip", "monster", NULL}, -1, ANSWER_YES_NO, "fits"},
    {"reward", MEMORIES_EVENT_REWARD, {"card", NULL, NULL}, 0, ANSWER_CANCEL, NULL},
    {"starchip", MEMORIES_EVENT_STARCHIP, {"prize", NULL, NULL}, 0, ANSWER_CANCEL, "given"},
    {"monster", MEMORIES_EVENT_MONSTER, {"card", NULL, NULL}, -1, ANSWER_CANCEL, NULL},
    {"drop", MODS_EVENT_DROP, {"pool", NULL, NULL}, 0, ANSWER_CARD, "card"},
    {"turn", MODS_EVENT_TURN, {"side", NULL, NULL}, -1, ANSWER_NONE, NULL},
    {"scene", MEMORIES_EVENT_SCENE, {"choice", "from", NULL}, 0, ANSWER_NONE, NULL},
    {"menu", MEMORIES_EVENT_MENU, {NULL, "menu", NULL}, -1, ANSWER_CHOICE, NULL},
    {"option", MEMORIES_EVENT_SETTINGS, {NULL, NULL, NULL}, -1, ANSWER_NONE, NULL},
    {"saved", MEMORIES_EVENT_SLOT_SAVE, {"slot", "token", NULL}, -1, ANSWER_NONE, NULL},
    {"loaded", MEMORIES_EVENT_SLOT_LOAD, {"slot", "token", NULL}, -1, ANSWER_NONE, NULL},
    {"effect", MEMORIES_EVENT_EFFECT, {"card", NULL, NULL}, -1, ANSWER_CANCEL, NULL}, /* its first start only (mods.c) */
};
#define EVENTS ((int)(sizeof(events) / sizeof(events[0])))
#define EVENT_KEY "yfm.events" /* the registry's: a table for each, used again at every call */
static const char *const monster_words[] = {"summon", "flip", "draw", "combat", "destroyed", "destroy_opponent"};

/* What yfm.on and yfm.after return: the handler goes, once. Its third and fourth upvalues are the subscription and the
 * function's reference. */
static int handler_off(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const int token = (int)lua_tointeger(L, lua_upvalueindex(3));
    if (!token) return 0;
    lua_pushinteger(L, 0);
    lua_replace(L, lua_upvalueindex(3));
    if (host->unsubscribe) host->unsubscribe(host->context, token);
    luaL_unref(L, LUA_REGISTRYINDEX, (int)lua_tointeger(L, lua_upvalueindex(4)));
    return 0;
}

static int subscribe(lua_State *L, int phase)
{
    const MemoriesLuaHost *host = host_of(L);
    int handler, token;
    const char *name = luaL_checkstring(L, 1);
    const lua_Integer priority = luaL_optinteger(L, 3, 0);
    int which;
    luaL_checktype(L, 2, LUA_TFUNCTION);
    luaL_argcheck(L, priority >= -1000000 && priority <= 1000000, 3, "a priority is -1000000 to 1000000");
    for (which = 0; which < EVENTS && strcmp(events[which].name, name); which++) {}
    if (which == EVENTS) return luaL_error(L, "there is no event \"%s\" for scripts", name);
    lua_pushvalue(L, 2);
    handler = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_pushvalue(L, lua_upvalueindex(2));
    lua_pushinteger(L, 0);
    lua_pushinteger(L, handler);
    lua_pushcclosure(L, handler_off, 4); /* made first: once subscribed, nothing here can fail */
    token = host && host->subscribe ? host->subscribe(host->context, events[which].event, phase, (int)priority, handler) : 0;
    if (!token) {
        luaL_unref(L, LUA_REGISTRYINDEX, handler);
        return luaL_error(L, "too many handlers of events");
    }
    lua_pushinteger(L, token);
    lua_setupvalue(L, -2, 3);
    return 1;
}
static int yfm_on(lua_State *L) { return subscribe(L, MEMORIES_BEFORE); }
static int yfm_after(lua_State *L) { return subscribe(L, MEMORIES_AFTER); }

static void number_field(lua_State *L, const char *name, int value)
{
    if (!name) return;
    lua_pushinteger(L, value);
    lua_setfield(L, -2, name);
}

/* The event's table, on the stack, with its fields as they are now. */
static void push_event(lua_State *L, const MemoriesLuaHost *host, int which, const MemoriesModEvent *event)
{
    lua_getfield(L, LUA_REGISTRYINDEX, EVENT_KEY);
    if (lua_rawgeti(L, -1, which + 1) != LUA_TTABLE) {
        lua_pop(L, 1);
        lua_createtable(L, 0, 6);
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, which + 1);
    }
    lua_remove(L, -2);
    if (events[which].result) { /* the last call's: before, there is none yet */
        lua_pushnil(L);
        lua_setfield(L, -2, events[which].result);
    }
    number_field(L, events[which].fields[0], event->a);
    number_field(L, events[which].fields[1], event->b);
    if (event->type == MEMORIES_EVENT_DAMAGE) {
        lua_pushstring(L, event->c ? "effect" : "battle");
        lua_setfield(L, -2, "kind");
        number_field(L, "life", event->result); /* before: what there is; after: what is left */
    } else if (event->type == MEMORIES_EVENT_MENU || event->type == MEMORIES_EVENT_SETTINGS) {
        const int menu = event->type == MEMORIES_EVENT_MENU;
        push_text(L, menu ? host->menu_item(host->context, event->a) : host->option(host->context, event->a, event->b));
        lua_setfield(L, -2, menu ? "item" : "key");
        number_field(L, "value", event->c);
    } else if (event->type == MEMORIES_EVENT_EFFECT) {
        if (host->view && *host->view && (*host->view)->side) lua_pushinteger(L, (*host->view)->side());
        else lua_pushnil(L);
        lua_setfield(L, -2, "side");
    } else if (event->type == MEMORIES_EVENT_MONSTER) {
        const int zone = event->b % 15 - 4; /* 1 to 5 in the monster zones */
        number_field(L, "side", event->b / 15);
        if (zone >= 1 && zone <= 5) lua_pushinteger(L, zone);
        else lua_pushnil(L);
        lua_setfield(L, -2, "zone");
        lua_pushstring(L, event->c >= 0 && event->c < (int)(sizeof(monster_words) / sizeof(*monster_words)) ?
                              monster_words[event->c] : "other");
        lua_setfield(L, -2, "what");
    } else if (event->phase == MEMORIES_AFTER && events[which].answer == ANSWER_YES_NO) {
        lua_pushboolean(L, event->result != 0);
        lua_setfield(L, -2, events[which].result);
    } else if (event->phase == MEMORIES_AFTER) {
        number_field(L, events[which].result, event->result);
    }
}

typedef struct {
    int handler;
    MemoriesModEvent *event;
    const MemoriesLuaHost *host;
} EventCall;

static int answered(lua_State *L, int answer, int *result)
{
    const int no = lua_isboolean(L, -1) && !lua_toboolean(L, -1);
    switch (answer) {
    case ANSWER_YES_NO:
        if (!lua_isboolean(L, -1)) return luaL_error(L, "an \"equip\" handler returns true, false or nothing");
        *result = lua_toboolean(L, -1);
        return 1;
    case ANSWER_CANCEL:
        if (!no) return luaL_error(L, "this handler returns false, to leave it out, or nothing");
        return 1;
    case ANSWER_NONE:
        return luaL_error(L, "nothing is asked of this handler: it returns nothing"); /* a scene left out is the debug menu */
    case ANSWER_CARD:
    case ANSWER_CHOICE:
        if (no) {
            *result = answer == ANSWER_CARD ? 0 : -1; /* the title stays */
            return 1;
        }
        break;
    default:
        break;
    }
    if (!lua_isinteger(L, -1) || lua_tointeger(L, -1) < 0 || lua_tointeger(L, -1) > 65535)
        return luaL_error(L, answer == ANSWER_CARD ? "this handler returns a card's number, false or nothing" :
                             answer == ANSWER_CHOICE ? "a \"menu\" handler returns a choice's number, false or nothing" :
                                                     "a \"damage\" handler returns the life points left, or nothing");
    *result = (int)lua_tointeger(L, -1);
    return 1;
}

/* function(call): the event is written last of all, so a handler that fails leaves it as it was. */
static int call_handler(lua_State *L)
{
    const EventCall *call = lua_touserdata(L, 1);
    MemoriesModEvent event = *call->event;
    int which, edited, handled = 0;
    for (which = 0; which < EVENTS && events[which].event != event.type; which++) {}
    if (which == EVENTS) return 0;
    if (event.type == MEMORIES_EVENT_SETTINGS && !call->host->option(call->host->context, event.a, event.b)) return 0; /* another mod's */
    push_event(L, call->host, which, &event);
    lua_rawgeti(L, LUA_REGISTRYINDEX, call->handler);
    lua_pushvalue(L, 2);
    lua_call(L, 1, 1);
    if (event.phase != MEMORIES_BEFORE) return 0;
    if (!lua_isnil(L, -1)) handled = answered(L, events[which].answer, &event.result);
    edited = events[which].edited;
    if (edited >= 0) {
        lua_getfield(L, 2, events[which].fields[edited]);
        if (!lua_isinteger(L, -1) || lua_tointeger(L, -1) < 0 || lua_tointeger(L, -1) > 0x7FFFFFFF)
            return luaL_error(L, "\"%s\" is a whole number, 0 or more", events[which].fields[edited]);
        if (event.type == MODS_EVENT_DROP && (lua_tointeger(L, -1) < 1 || lua_tointeger(L, -1) > 3))
            return luaL_error(L, "a \"pool\" is 1 (S/A-POW), 2 (B/C/D) or 3 (S/A-TEC)");
        *(edited ? &event.b : &event.a) = (int)lua_tointeger(L, -1);
    }
    if (handled) event.handled = 1;
    *call->event = event;
    return 0;
}

int MemoriesLuaYfm_Event(MemoriesLua *lua, int handler, void *event)
{
    EventCall call = {handler, event, MemoriesLua_Host(lua)};
    int which;
    for (which = 0; which < EVENTS && events[which].event != call.event->type; which++) {}
    return MemoriesLua_Run(lua, call_handler, &call, which < EVENTS ? events[which].name : "event", MEMORIES_LUA_CALLBACK_BUDGET);
}

/* --- yfm.state --------------------------------------------------------- */

/* In a buffer: "YFMS", the u32 length of what follows, then the table. A value is a tag and its bytes; a table's are its
 * keys and values by turns, and END. In the machine's byte order, as a state is. */
enum { END, NO, YES, INTEGER, FLOAT, STRING, TABLE };
#define STATE_DEPTH 16
#define STATE_HEAD 8

typedef struct {
    unsigned char *out; /* NULL: only counted */
    const unsigned char *in;
    size_t at, size;
    const char *what; /* packing: whose, for what is said of it */
} Packed;

static void pack_bytes(lua_State *L, Packed *p, int tag, const void *bytes, size_t size)
{
    if (p->size - p->at < size + 1) luaL_error(L, "%s is over %d bytes", p->what, (int)p->size);
    if (p->out) p->out[p->at] = (unsigned char)tag;
    else MemoriesLua_ChargeBytes(L, size + 1);
    p->at++;
    if (p->out && size) memcpy(p->out + p->at, bytes, size);
    p->at += size;
}

static void pack_value(lua_State *L, Packed *p, int index, int depth)
{
    lua_Integer integer;
    lua_Number number;
    const char *text;
    size_t length;
    uint32_t length32;
    index = lua_absindex(L, index);
    luaL_checkstack(L, 4, "yfm.state is nested too deeply");
    switch (lua_type(L, index)) {
    case LUA_TBOOLEAN:
        pack_bytes(L, p, lua_toboolean(L, index) ? YES : NO, NULL, 0);
        return;
    case LUA_TNUMBER:
        if (lua_isinteger(L, index)) {
            integer = lua_tointeger(L, index);
            pack_bytes(L, p, INTEGER, &integer, sizeof(integer));
        } else {
            number = lua_tonumber(L, index);
            pack_bytes(L, p, FLOAT, &number, sizeof(number));
        }
        return;
    case LUA_TSTRING:
        text = lua_tolstring(L, index, &length);
        length32 = (uint32_t)length;
        if (length > p->size) length32 = 0, length = p->size; /* it does not fit: said below */
        pack_bytes(L, p, STRING, &length32, sizeof(length32));
        if (p->size - p->at < length) luaL_error(L, "%s is over %d bytes", p->what, (int)p->size);
        if (p->out) memcpy(p->out + p->at, text, length);
        else MemoriesLua_ChargeBytes(L, length);
        p->at += length;
        return;
    case LUA_TTABLE:
        if (depth == STATE_DEPTH) luaL_error(L, "%s is nested more than %d deep, or holds itself", p->what, STATE_DEPTH);
        pack_bytes(L, p, TABLE, NULL, 0);
        for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
            pack_value(L, p, -2, depth + 1);
            pack_value(L, p, -1, depth + 1);
        }
        pack_bytes(L, p, END, NULL, 0);
        return;
    default:
        luaL_error(L, "%s cannot keep a %s", p->what, luaL_typename(L, index));
    }
}

static const void *unpack_bytes(lua_State *L, Packed *p, size_t size)
{
    const void *bytes = p->in + p->at;
    if (p->size - p->at < size) luaL_error(L, "the state's yfm.state is damaged");
    p->at += size;
    return bytes;
}

/* 1 with the next value on the stack, 0 at a table's end. */
static int unpack_value(lua_State *L, Packed *p, int depth)
{
    lua_Integer integer;
    lua_Number number;
    uint32_t length;
    const int tag = *(const unsigned char *)unpack_bytes(L, p, 1);
    luaL_checkstack(L, 4, "yfm.state is nested too deeply");
    switch (tag) {
    case END: return 0;
    case NO: case YES: lua_pushboolean(L, tag == YES); return 1;
    case INTEGER:
        memcpy(&integer, unpack_bytes(L, p, sizeof(integer)), sizeof(integer));
        lua_pushinteger(L, integer);
        return 1;
    case FLOAT:
        memcpy(&number, unpack_bytes(L, p, sizeof(number)), sizeof(number));
        lua_pushnumber(L, number);
        return 1;
    case STRING:
        memcpy(&length, unpack_bytes(L, p, sizeof(length)), sizeof(length));
        lua_pushlstring(L, unpack_bytes(L, p, length), length);
        return 1;
    case TABLE:
        if (depth > STATE_DEPTH) break;
        lua_newtable(L);
        while (unpack_value(L, p, depth + 1)) {
            if ((lua_isnumber(L, -1) && lua_tonumber(L, -1) != lua_tonumber(L, -1)) || !unpack_value(L, p, depth + 1))
                luaL_error(L, "the state's yfm.state is damaged");
            lua_rawset(L, -3);
        }
        return 1;
    default: break;
    }
    return luaL_error(L, "the state's yfm.state is damaged");
}

static void push_state(lua_State *L)
{
    lua_getglobal(L, "yfm");
    if (lua_istable(L, -1)) lua_getfield(L, -1, "state");
    else lua_pushnil(L);
}

static int has_state(lua_State *L)
{
    push_state(L);
    *(int *)lua_touserdata(L, 1) = lua_istable(L, -1);
    return 0;
}

static int pack_state(lua_State *L)
{
    Packed *p = lua_touserdata(L, 1);
    push_state(L);
    if (!lua_isnil(L, -1)) { /* taken away since: no table */
        if (!lua_istable(L, -1)) return luaL_error(L, "yfm.state is a table, not a %s", luaL_typename(L, -1));
        pack_value(L, p, -1, 0);
    }
    if (!MemoriesLuaModel_Pack(*(MemoriesLua **)lua_getextraspace(L), p->out + p->at, p->size - p->at))
        return luaL_error(L, "yfm.state is over %d bytes with the script's models", (int)p->size);
    return 0;
}

static int unpack_state(lua_State *L)
{
    Packed *p = lua_touserdata(L, 1);
    lua_getglobal(L, "yfm");
    luaL_checktype(L, -1, LUA_TTABLE);
    if (!p->size) lua_pushnil(L); /* the script had taken it away */
    else if (p->in[0] != TABLE) return luaL_error(L, "the state's yfm.state is damaged");
    else unpack_value(L, p, 0);
    lua_setfield(L, 2, "state");
    return 0;
}

int MemoriesLuaYfm_HasState(MemoriesLua *lua)
{
    int has = 0;
    return MemoriesLua_Run(lua, has_state, &has, "yfm.state", MEMORIES_LUA_CALLBACK_BUDGET) && has;
}

int MemoriesLuaYfm_PackState(MemoriesLua *lua, unsigned char *buffer, size_t size)
{
    Packed p = {buffer + STATE_HEAD, NULL, 0, size - STATE_HEAD, "yfm.state"};
    uint32_t length;
    memset(buffer, 0, size); /* a script that fails here leaves no table */
    if (!MemoriesLua_Run(lua, pack_state, &p, "yfm.state", MEMORIES_LUA_CALLBACK_BUDGET)) {
        memset(buffer, 0, size);
        return 0;
    }
    length = (uint32_t)p.at;
    memcpy(buffer, "YFMS", 4);
    memcpy(buffer + 4, &length, sizeof(length));
    return 1;
}

int MemoriesLuaYfm_IsPacked(const unsigned char *buffer) { return !memcmp(buffer, "YFMS", 4); }

const unsigned char *MemoriesLuaYfm_StateModels(const unsigned char *buffer, size_t size, size_t *left)
{
    uint32_t length;
    memcpy(&length, buffer + 4, sizeof(length));
    *left = MemoriesLuaYfm_IsPacked(buffer) && length < size - STATE_HEAD ? size - STATE_HEAD - length : 0;
    return buffer + (*left ? size - *left : 0);
}

int MemoriesLuaYfm_UnpackState(MemoriesLua *lua, const unsigned char *buffer, size_t size)
{
    Packed p = {NULL, buffer + STATE_HEAD, 0, 0, NULL};
    uint32_t length;
    memcpy(&length, buffer + 4, sizeof(length));
    p.size = length > size - STATE_HEAD ? size - STATE_HEAD : length;
    return MemoriesLua_Run(lua, unpack_state, &p, "yfm.state", MEMORIES_LUA_CALLBACK_BUDGET);
}

/* --- yfm.share --------------------------------------------------------- */

/* What the scripts share, packed as yfm.state is: no script ever holds another's memory. Here and not in mods.c, whose
 * memory a save state of the 64-bit phone game takes back (build_arm64.py, HOST_HEAP_UNITS). */
#define SHARED_MOST 1024
#define SHARED_EACH 64
#define SHARED_SIZE (64 * 1024)
#define SHARED_NAME 64
static struct {
    MemoriesLua *lua; /* whose; NULL: a free place */
    char name[SHARED_NAME];
    unsigned char *bytes;
    size_t size;
} shared[SHARED_MOST];

static void unshare(int k)
{
    MemoriesLua_FreeBuffer(shared[k].bytes);
    memset(&shared[k], 0, sizeof(shared[k]));
}

void MemoriesLuaYfm_Unshare(const MemoriesLua *lua)
{
    for (int k = 0; lua && k < SHARED_MOST; k++) if (shared[k].lua == lua) unshare(k);
}

/* yfm.share(name, value): the value as it is now, for yfm.shared; nil takes it back. */
static int yfm_share(lua_State *L)
{
    MemoriesLua *lua = lua_of(L);
    Packed p = {NULL, NULL, 0, SHARED_SIZE, "yfm.share"};
    unsigned char *bytes, *packed;
    int k, place = -1, mine = 0;
    size_t length;
    const char *name = luaL_checklstring(L, 1, &length);
    (void)host_of(L);
    luaL_argcheck(L, length >= 1 && length < SHARED_NAME && strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == length,
                  1, "a name has 1 to 63 letters, digits, '_' and '-'");
    luaL_checkany(L, 2);
    for (k = SHARED_MOST - 1; k >= 0; k--) if (!shared[k].lua) place = k;
    for (k = 0; k < SHARED_MOST; k++) {
        if (shared[k].lua != lua) continue;
        mine++;
        if (!strcmp(shared[k].name, name)) break;
    }
    if (k < SHARED_MOST) place = k;
    if (lua_isnil(L, 2)) {
        if (k < SHARED_MOST) unshare(k);
        return 0;
    }
    if (k == SHARED_MOST && mine >= SHARED_EACH) return luaL_error(L, "a script shares %d names at most", SHARED_EACH);
    if (place < 0) return luaL_error(L, "the scripts share too much already");
    pack_value(L, &p, 2, 0);
    packed = p.out = lua_newuserdatauv(L, p.at, 0); /* Lua's, until nothing can fail any more */
    p.size = p.at, p.at = 0;
    pack_value(L, &p, 2, 0);
    if (!(bytes = MemoriesLua_NewBuffer(p.at))) return luaL_error(L, "no memory left to share that");
    memcpy(bytes, packed, p.at);
    unshare(place);
    shared[place].lua = lua;
    memcpy(shared[place].name, name, length + 1);
    shared[place].bytes = bytes, shared[place].size = p.at;
    return 0;
}

/* yfm.shared("mod-id:name"): a copy of what that mod's script shares under the name, nil for nothing. */
static int yfm_shared(lua_State *L)
{
    const char *whole = luaL_checkstring(L, 1), *colon = strchr(whole, ':');
    (void)host_of(L);
    luaL_argcheck(L, colon && colon != whole && colon[1], 1, "\"mod-id:name\"");
    for (int k = 0; k < SHARED_MOST; k++) {
        const char *id = shared[k].lua ? MemoriesLua_Host(shared[k].lua)->mod_id : NULL;
        if (!id || strncmp(id, whole, (size_t)(colon - whole)) || id[colon - whole] || strcmp(shared[k].name, colon + 1)) continue;
        MemoriesLua_ChargeBytes(L, 4 * shared[k].size); /* a value in it may be a byte */
        unpack_value(L, &(Packed){NULL, shared[k].bytes, 0, shared[k].size, NULL}, 0);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

/* --- cards ------------------------------------------------------------- */

/* While the game starts, a script's top level and its init(), there are no cards yet: said, not answered with none. */
static const MemoriesLuaView *view_of(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    if (!host || !host->view || !*host->view) luaL_error(L, "the cards are not there yet as the game starts: read them in frame() or an event");
    return *host->view;
}

static int cards_count(lua_State *L)
{
    lua_pushinteger(L, view_of(L)->card_count());
    return 1;
}

static int cards_get(lua_State *L)
{
    const MemoriesLuaView *view = view_of(L);
    const lua_Integer id = luaL_checkinteger(L, 1);
    MemoriesLuaCard card = {0};
    int i, stars = 0;
    if (id < 1 || id > 0x7FFFFFFF || !view->card((int)id, &card)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 9);
    number_field(L, "id", (int)id);
    push_text(L, card.name);
    lua_setfield(L, -2, "name");
    lua_pushstring(L, card.kind);
    lua_setfield(L, -2, "kind");
    if (!card.kind || strcmp(card.kind, "monster")) return 1;
    number_field(L, "attack", card.attack);
    number_field(L, "defense", card.defense);
    number_field(L, "level", card.level);
    number_field(L, "type", card.type);
    number_field(L, "attribute", card.attribute);
    lua_createtable(L, 2, 0);
    for (i = 0; i < 2; i++) {
        if (!card.stars[i]) continue;
        lua_pushinteger(L, card.stars[i]);
        lua_rawseti(L, -2, ++stars);
    }
    lua_setfield(L, -2, "stars");
    return 1;
}

static int cards_find(lua_State *L)
{
    const int id = view_of(L)->card_find(luaL_checkstring(L, 1));
    MemoriesLua_Count(L, 50 + view_of(L)->card_count() / 2); /* it goes through them */
    if (id > 0) lua_pushinteger(L, id);
    else lua_pushnil(L);
    return 1;
}

/* yfm.cards.notes(id): the notes the mods gave it; yfm.cards.tag(id, key): what its <key: value> says, "" for a <key>. */
static int notes_id(lua_State *L)
{
    const lua_Integer id = luaL_checkinteger(L, 1);
    (void)view_of(L);
    return id < 1 || id > 0x7FFFFFFF ? 0 : (int)id;
}
static int cards_notes(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const int id = notes_id(L);
    push_text(L, id && host->card_notes ? host->card_notes(host->context, id) : NULL); /* nil for NULL */
    return 1;
}
static int cards_tag(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const int id = notes_id(L);
    const char *key = luaL_checkstring(L, 2);
    const int length = id && host->card_tag ? host->card_tag(host->context, id, key, NULL, 0) : -1;
    if (length < 0) {
        lua_pushnil(L);
    } else {
        char *value = lua_newuserdatauv(L, (size_t)length + 1, 0);
        host->card_tag(host->context, id, key, value, (size_t)length + 1);
        lua_pushlstring(L, value, (size_t)length);
    }
    return 1;
}

/* yfm.limit(name): what the game counts with this run (host->limit). */
static int yfm_limit(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const char *name = luaL_checkstring(L, 1);
    const long value = host->limit ? host->limit(host->context, name) : -2;
    if (value == -2) return luaL_error(L, "the limits are not there yet as the game starts: read them in frame() or an event");
    if (value < 0) return luaL_error(L, "there is no limit \"%s\"", name);
    lua_pushinteger(L, value);
    return 1;
}

/* --- yfm.manifests, yfm.note --------------------------------------------- */

/* A value of a mod.json as a script has it: an object and a list are tables, a null is left out. */
static void push_json(lua_State *L, const JsonValue *value)
{
    const JsonValue *one;
    int place = 0;
    luaL_checkstack(L, 4, "a manifest nests too deep");
    MemoriesLua_Count(L, 10);
    switch (Json_TypeOf(value)) {
    case JSON_BOOL: lua_pushboolean(L, Json_Bool(value, 0)); return;
    case JSON_NUMBER: lua_pushinteger(L, Json_Number(value, 0)); return;
    case JSON_STRING: push_text(L, Json_String(value, "")); return;
    case JSON_ARRAY:
        lua_newtable(L);
        for (one = Json_At(value, 0); one; one = Json_Next(one)) {
            push_json(L, one);
            lua_rawseti(L, -2, ++place);
        }
        return;
    case JSON_OBJECT:
        lua_newtable(L);
        for (one = Json_At(value, 0); one; one = Json_Next(one)) {
            /* The first of a key that is there twice, as everything else that reads a manifest has it. */
            if (lua_getfield(L, -1, Json_Name(one)) == LUA_TNIL) {
                push_json(L, one);
                lua_setfield(L, -3, Json_Name(one));
            }
            lua_pop(L, 1);
        }
        return;
    default: lua_pushnil(L);
    }
}

/* The manifests are looked at whole first and made into tables after: an error of the script's (its memory) leaves nothing
 * of the mods' half done. */
typedef struct {
    const char *id;
    const JsonValue *value;
} ManifestKey;
typedef struct {
    ManifestKey *all;
    int count, room;
} ManifestKeys;
static void one_manifest(const char *id, const JsonValue *value, void *to)
{
    ManifestKeys *keys = to;
    if (keys->count < keys->room) keys->all[keys->count] = (ManifestKey){id, value};
    keys->count++;
}

/* yfm.manifests(key): {id =, value =} of each applied mod whose mod.json has that key, in load order. */
static int yfm_manifests(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const char *key = luaL_checkstring(L, 1);
    ManifestKeys keys = {NULL, 0, 0};
    int i;
    if (host && host->manifests) {
        host->manifests(host->context, key, one_manifest, &keys);
        keys.room = keys.count;
        keys.count = 0;
        keys.all = lua_newuserdatauv(L, (size_t)(keys.room ? keys.room : 1) * sizeof(*keys.all), 0);
        host->manifests(host->context, key, one_manifest, &keys);
    }
    lua_newtable(L);
    for (i = 0; i < keys.count; i++) {
        lua_createtable(L, 0, 2);
        push_text(L, keys.all[i].id);
        lua_setfield(L, -2, "id");
        push_json(L, keys.all[i].value);
        lua_setfield(L, -2, "value");
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

/* yfm.note(text[, mod]): a line beside this mod, or the one with that id, in the Mods window and on stderr. */
static int yfm_note(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const char *text = luaL_checkstring(L, 1), *id = luaL_optstring(L, 2, NULL);
    if (host && host->note) host->note(host->context, id, text);
    return 0;
}

/* --- yfm.act ----------------------------------------------------------- */

/* Each asks the duel for one thing and says whether it is taken; it is done, and shown, once the field has settled. */
static int ask(lua_State *L, int what, int side, int place, lua_Integer number, lua_Integer defense)
{
    const MemoriesLuaAct act = {what, side, place, (int)number, (int)defense};
    const int taken = view_of(L)->act(&act);
    if (taken < 0) return luaL_error(L, what == MEMORIES_ACT_FIELD ? "there is no field %d" : "card %d is no magic card with an effect of its own", (int)number);
    lua_pushboolean(L, taken);
    return 1;
}
static int side_at(lua_State *L, int index)
{
    const lua_Integer side = luaL_checkinteger(L, index);
    luaL_argcheck(L, side == 0 || side == 1, index, "a side is 0 (the player) or 1 (the opponent)");
    return (int)side;
}
static lua_Integer number_at(lua_State *L, int index, lua_Integer low, lua_Integer high)
{
    const lua_Integer number = luaL_checkinteger(L, index);
    if (number < low || number > high) luaL_error(L, "argument %d is %I to %I", index, (LUAI_UACINT)low, (LUAI_UACINT)high);
    return number;
}
#define ACT_MAX 65535
static int act_heal(lua_State *L) { return ask(L, MEMORIES_ACT_HEAL, side_at(L, 1), 0, number_at(L, 2, 1, ACT_MAX), 0); }
static int act_damage(lua_State *L) { return ask(L, MEMORIES_ACT_DAMAGE, side_at(L, 1), 0, number_at(L, 2, 1, ACT_MAX), 0); }
static int act_boost(lua_State *L)
{
    const int side = side_at(L, 1), place = (int)number_at(L, 2, 1, 5) - 1;
    const lua_Integer attack = number_at(L, 3, -ACT_MAX, ACT_MAX);
    return ask(L, MEMORIES_ACT_BOOST, side, place, attack, lua_isnoneornil(L, 4) ? attack : number_at(L, 4, -ACT_MAX, ACT_MAX));
}
static int act_destroy(lua_State *L) { const int side = side_at(L, 1); return ask(L, MEMORIES_ACT_DESTROY, side, (int)number_at(L, 2, 1, 5) - 1, 0, 0); }
static int act_magic(lua_State *L) { return ask(L, MEMORIES_ACT_MAGIC, side_at(L, 1), 0, number_at(L, 2, 1, ACT_MAX), 0); }
static int act_field(lua_State *L) { return ask(L, MEMORIES_ACT_FIELD, side_at(L, 1), 0, number_at(L, 2, 1, ACT_MAX), 0); }
static const luaL_Reg act_functions[] = {
    {"boost", act_boost},
    {"damage", act_damage},
    {"destroy", act_destroy},
    {"field", act_field},
    {"heal", act_heal},
    {"magic", act_magic},
    {NULL, NULL}
};

static int duelists_count(lua_State *L)
{
    lua_pushinteger(L, view_of(L)->duelist_count());
    return 1;
}
static int duelists_get(lua_State *L)
{
    const MemoriesLuaView *view = view_of(L);
    const lua_Integer id = luaL_checkinteger(L, 1);
    MemoriesLuaDuelist one = {0};
    if (id < 1 || id > 0x7FFFFFFF || !view->duelist((int)id, &one)) return 0;
    lua_createtable(L, 0, 6);
    number_field(L, "id", (int)id);
    number_field(L, "base", one.base);
    number_field(L, "wins", one.wins);
    number_field(L, "losses", one.losses);
    lua_pushboolean(L, one.sight);
    lua_setfield(L, -2, "sight");
    push_text(L, one.name);
    lua_setfield(L, -2, "name");
    return 1;
}
static int duelists_find(lua_State *L)
{
    const int id = view_of(L)->duelist_find(luaL_checkstring(L, 1));
    if (id < 1) return 0;
    lua_pushinteger(L, id);
    return 1;
}
/* A duelist's pool as a table, card -> weight; nil when there is no such duelist. */
static int push_pool(lua_State *L, int pool)
{
    const MemoriesLuaView *view = view_of(L);
    const lua_Integer id = luaL_checkinteger(L, 1);
    int count = 0;
    const unsigned short *weights = id >= 1 && id <= 0x7FFFFFFF && view->pool ? view->pool((int)id, pool, &count) : NULL;
    if (!weights) {
        lua_pushnil(L);
        return 1;
    }
    MemoriesLua_ChargeBytes(L, 16 * (size_t)count);
    lua_newtable(L);
    for (int i = 0; i < count; i++) {
        if (!weights[i]) continue;
        lua_pushinteger(L, weights[i]);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}
static int duelists_deck(lua_State *L) { return push_pool(L, 0); }
static int duelists_drops(lua_State *L)
{
    const lua_Integer pool = luaL_checkinteger(L, 2);
    luaL_argcheck(L, pool >= 1 && pool <= 3, 2, "a pool is 1 (S/A-POW), 2 (B/C/D) or 3 (S/A-TEC)");
    return push_pool(L, (int)pool);
}
static const luaL_Reg duelist_functions[] = {
    {"count", duelists_count},
    {"deck", duelists_deck},
    {"drops", duelists_drops},
    {"find", duelists_find},
    {"get", duelists_get},
    {NULL, NULL}
};
static const luaL_Reg file_functions[] = {{"read", files_read}, {NULL, NULL}};
static const luaL_Reg disc_functions[] = {{"read", disc_read}, {NULL, NULL}};

static const luaL_Reg card_functions[] = {
    {"count", cards_count},
    {"find", cards_find},
    {"get", cards_get},
    {"notes", cards_notes},
    {"tag", cards_tag},
    {NULL, NULL}
};

/* --- yfm.duel ---------------------------------------------------------- */

enum { HAND, MONSTERS, SPELLS };

/* The cards of five places at 1 to 5; an empty place has none. */
static void push_cards(lua_State *L, const char *name, const MemoriesLuaDuelCard *cards, int where)
{
    int i;
    lua_createtable(L, 5, 0);
    for (i = 0; i < 5; i++) {
        if (!cards[i].id) continue;
        lua_createtable(L, 0, 6);
        number_field(L, "id", cards[i].id);
        lua_pushboolean(L, cards[i].face_down);
        lua_setfield(L, -2, "face_down");
        lua_pushboolean(L, cards[i].used);
        lua_setfield(L, -2, "used");
        if (where != SPELLS) {
            number_field(L, "attack", cards[i].attack);
            number_field(L, "defense", cards[i].defense);
        }
        if (where == MONSTERS) {
            lua_pushboolean(L, cards[i].defending);
            lua_setfield(L, -2, "defending");
        }
        lua_rawseti(L, -2, i + 1);
    }
    lua_setfield(L, -2, name);
}

static int yfm_duel(lua_State *L)
{
    const MemoriesLuaView *view = view_of(L);
    MemoriesLuaDuel duel = {0};
    int i;
    if (!view->duel(&duel)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 3);
    number_field(L, "turn", duel.turn);
    number_field(L, "field", duel.field);
    if (duel.opponent) number_field(L, "opponent", duel.opponent);
    lua_createtable(L, 2, 0);
    for (i = 0; i < 2; i++) {
        lua_createtable(L, 0, 5);
        number_field(L, "life", duel.sides[i].life);
        number_field(L, "deck", duel.sides[i].deck);
        push_cards(L, "hand", duel.sides[i].hand, HAND);
        push_cards(L, "monsters", duel.sides[i].monsters, MONSTERS);
        push_cards(L, "spells", duel.sides[i].spells, SPELLS);
        lua_rawseti(L, -2, i);
    }
    lua_setfield(L, -2, "sides");
    return 1;
}

/* --- the table ------------------------------------------------------- */

/* yfm.left(): what a long job looks at to stop in time and go on in the next frame. */
static int yfm_left(lua_State *L)
{
    lua_pushinteger(L, MemoriesLua_Left(*(MemoriesLua **)lua_getextraspace(L)));
    return 1;
}

/* yfm.worked(): what a script goes by that gives its work an end, as its parts are smaller while others work too. */
static int yfm_worked(lua_State *L)
{
    lua_pushinteger(L, (lua_Integer)MemoriesLua_Worked(*(MemoriesLua **)lua_getextraspace(L)));
    return 1;
}

/* yfm.work(fn[, done]): fn runs over the next frames, a part in each, and what it returns goes to done. What it gives ends
 * it. */
static int work_off(lua_State *L)
{
    (void)host_of(L);
    MemoriesLua_EndWork(L, (int)lua_tointeger(L, lua_upvalueindex(3)));
    return 0;
}
static int yfm_work(lua_State *L)
{
    (void)host_of(L);
    luaL_checktype(L, 1, LUA_TFUNCTION);
    if (!lua_isnoneornil(L, 2)) luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_settop(L, 2);
    if (MemoriesLua_InOverlay(lua_of(L)))
        return luaL_error(L, "begin a work in frame() or an event, not in overlay(), which may run twice for a frame or not at all");
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_pushvalue(L, lua_upvalueindex(2));
    lua_pushinteger(L, MemoriesLua_BeginWork(L, 1, 2));
    lua_pushcclosure(L, work_off, 3);
    return 1;
}

/* yfm.menu_open(): the menu or window of the port's that is up, a word, or false; and whether it is more than the bar with none
 * of its menus down. */
static int yfm_menu_open(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    int down = 0;
    const char *word = host->menu_open ? host->menu_open(host->context, &down) : NULL;
    if (word) lua_pushstring(L, word);
    else lua_pushboolean(L, 0);
    lua_pushboolean(L, word && down);
    return 2;
}

/* yfm.hud.hide(...): the parts of the port's HUD that are not shown from now on; none shows them all. */
static int yfm_hide(lua_State *L)
{
    static const char *const parts[] = {"fusion_helper", "rank", "free_duel_progress", NULL};
    static const unsigned masks[] = {MEMORIES_HUD_FUSION_HELPER, MEMORIES_HUD_RANK, MEMORIES_HUD_FREE_DUEL_PROGRESS};
    const MemoriesLuaHost *host = host_of(L);
    unsigned mask = 0;
    for (int i = lua_gettop(L); i > 0; i--) mask |= masks[luaL_checkoption(L, i, NULL, parts)];
    if (host->hide_hud) host->hide_hud(host->context, mask);
    return 0;
}
static const luaL_Reg hud_functions[] = {{"hide", yfm_hide}, {NULL, NULL}};

static const luaL_Reg yfm_functions[] = {
    {"left", yfm_left}, {"worked", yfm_worked},
    {"limit", yfm_limit},
    {"menu_open", yfm_menu_open},
    {"share", yfm_share},
    {"shared", yfm_shared},
    {"duel", yfm_duel},
    {"after", yfm_after},
    {"log_enabled", yfm_log_enabled},
    {"log", log_line},
    {"manifests", yfm_manifests},
    {"note", yfm_note},
    {"on", yfm_on},
    {"random", yfm_random},
    {"random_seed", yfm_random_seed},
    {"set_setting", yfm_set_setting},
    {"setting", yfm_setting},
    {"work", yfm_work},
    {NULL, NULL}
};

static const luaL_Reg save_functions[] = {
    {"read", save_read},
    {"write", save_write},
    {NULL, NULL}
};

/* yfm.input.pointer(): where the mouse points in the game's picture and its buttons as bits, nil when it does not. */
static int yfm_pointer(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    int x = 0, y = 0;
    unsigned buttons = 0;
    if (!host || !host->pointer || !host->pointer(host->context, &x, &y, &buttons)) return 0;
    lua_pushinteger(L, x);
    lua_pushinteger(L, y);
    lua_pushinteger(L, buttons);
    return 3;
}

/* yfm.input.mouse(): how far it moved since the last call, right and down, and its buttons as bits. */
static int yfm_mouse(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    int dx = 0, dy = 0;
    unsigned buttons = 0;
    if (host && host->mouse) host->mouse(host->context, &dx, &dy, &buttons);
    lua_pushinteger(L, dx);
    lua_pushinteger(L, dy);
    lua_pushinteger(L, buttons);
    return 3;
}

static int yfm_capture(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const lua_Integer mode = luaL_checkinteger(L, 1);
    luaL_argcheck(L, mode >= 0 && mode <= 2, 1, "0 gives the mouse back, 1 takes it, 2 takes Escape alone");
    if (host && host->mouse_capture) host->mouse_capture(host->context, (int)mode);
    return 0;
}

/* yfm.input.wheel([on]): with an argument takes the wheel or gives it back; without one the notches since the last call. */
static int yfm_wheel(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    if (!lua_isnone(L, 1)) {
        luaL_checktype(L, 1, LUA_TBOOLEAN);
        if (host && host->wheel_take) host->wheel_take(host->context, lua_toboolean(L, 1));
        return 0;
    }
    lua_pushinteger(L, host && host->wheel ? host->wheel(host->context) : 0);
    return 1;
}

/* yfm.input.typing(on): the keyboard is the script's to write with; yfm.input.key(): the next key typed, nil for none. */
static int yfm_typing(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    luaL_checktype(L, 1, LUA_TBOOLEAN);
    if (host && host->typing) host->typing(host->context, lua_toboolean(L, 1));
    return 0;
}
static int yfm_key(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const int key = host && host->key ? host->key(host->context) : 0;
    const char letter = (char)key;
    if (!key) lua_pushnil(L);
    else if (key >= 32 && key <= 126) lua_pushlstring(L, &letter, 1);
    else lua_pushstring(L, key == MEMORIES_KEY_BACKSPACE ? "backspace" : key == MEMORIES_KEY_ENTER ? "enter" : "escape");
    return 1;
}

/* yfm.input.take(buttons[, port]): those of the pad do not reach the game; 0 gives them back. */
static int yfm_take(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const lua_Integer buttons = luaL_checkinteger(L, 1), port = luaL_optinteger(L, 2, 0);
    luaL_argcheck(L, buttons >= 0 && buttons <= 0xFFFF, 1, "the buttons are bits, as yfm.input.pad gives them: 0 to 65535");
    luaL_argcheck(L, port == 0 || port == 1, 2, "a pad is 0 or 1");
    if (MemoriesLua_InOverlay(lua_of(L))) return luaL_error(L, "take buttons in frame() or an event, not in overlay(), which a replay may not run");
    if (host->pad_take) host->pad_take(host->context, (int)port, (unsigned)buttons);
    return 0;
}

static const luaL_Reg input_functions[] = {
    {"take", yfm_take},
    {"capture", yfm_capture},
    {"key", yfm_key},
    {"mouse", yfm_mouse},
    {"pointer", yfm_pointer},
    {"typing", yfm_typing},
    {"wheel", yfm_wheel},
    {"pad", yfm_pad},
    {NULL, NULL}
};

/* --- pictures and sounds ------------------------------------------------- */

static int not_loaded(lua_State *L, const char *why)
{
    lua_pushnil(L);
    push_text(L, why);
    return 2;
}

/* yfm.draw.load(file): the picture, its width and its height; nil and why. */
static int yfm_load_picture(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    char why[256] = "there are no pictures here";
    int w = 0, h = 0;
    const char *file = luaL_checkstring(L, 1);
    const int picture = host && host->picture_load ? host->picture_load(host->context, file, &w, &h, why, sizeof(why)) : 0;
    if (!picture) return not_loaded(L, why);
    lua_pushinteger(L, picture);
    lua_pushinteger(L, w);
    lua_pushinteger(L, h);
    return 3;
}

/* yfm.draw.image(w, h, pixels[, picture]): a picture of these pixels, four bytes each, R G B A, from the top left; or new
 * pixels for one of the script's, of that size. */
#define IMAGE_MOST 4096
static int yfm_image(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    char why[256] = "there are no pictures here";
    const lua_Integer w = luaL_checkinteger(L, 1), h = luaL_checkinteger(L, 2), old = luaL_optinteger(L, 4, 0);
    size_t length;
    const char *pixels = luaL_checklstring(L, 3, &length);
    int picture;
    luaL_argcheck(L, w >= 1 && w <= IMAGE_MOST, 1, "a picture is 1 to 4096 wide");
    luaL_argcheck(L, h >= 1 && h <= IMAGE_MOST, 2, "a picture is 1 to 4096 high");
    if (length != (size_t)w * (size_t)h * 4)
        return luaL_error(L, "%d by %d pixels are %d bytes, not %I", (int)w, (int)h, (int)(w * h * 4), (LUAI_UACINT)length);
    luaL_argcheck(L, lua_isnoneornil(L, 4) || (old >= 1 && old <= 0x7FFFFFFF), 4, "no picture");
    MemoriesLua_ChargeBytes(L, length);
    picture = host->picture_new ? host->picture_new(host->context, (int)w, (int)h, (const unsigned char *)pixels, (int)old, why, sizeof(why)) : 0;
    if (!picture) return old ? luaL_error(L, "%s", why) : not_loaded(L, why);
    lua_pushinteger(L, picture);
    lua_pushinteger(L, w);
    lua_pushinteger(L, h);
    return 3;
}

/* yfm.draw.picture(picture, x, y[, w, h[, alpha]]): at its own size without w and h. */
static int yfm_picture(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const int picture = (int)luaL_checkinteger(L, 1), x = (int)luaL_checkinteger(L, 2), y = (int)luaL_checkinteger(L, 3);
    const int w = (int)luaL_optinteger(L, 4, 0), h = (int)luaL_optinteger(L, 5, 0);
    const lua_Integer alpha = luaL_optinteger(L, 6, 255);
    luaL_argcheck(L, alpha >= 0 && alpha <= 255, 6, "alpha is 0 to 255");
    if (drawing(L) && host->picture_draw) host->picture_draw(host->context, picture, x, y, w, h, (unsigned)alpha);
    return 0;
}

static int yfm_free_picture(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    if (host && host->picture_free) host->picture_free(host->context, (int)luaL_checkinteger(L, 1));
    return 0;
}

/* yfm.draw.clip(x, y, w, h), or clip() for none: what is drawn next stays inside. */
static int yfm_clip(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    if (drawing(L) && host->clip)
        host->clip(host->context, (int)luaL_optinteger(L, 1, 0), (int)luaL_optinteger(L, 2, 0),
                   (int)luaL_optinteger(L, 3, 0), (int)luaL_optinteger(L, 4, 0));
    return 0;
}

static int yfm_load_sound(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    char why[256] = "there is no sound here";
    const char *file = luaL_checkstring(L, 1);
    const int sound = host && host->sound_load ? host->sound_load(host->context, file, why, sizeof(why)) : 0;
    if (!sound) return not_loaded(L, why);
    lua_pushinteger(L, sound);
    return 1;
}

/* yfm.sound.new(rate, channels, samples): a sound of these samples, signed, 16 bits, the low byte first, left and right by
 * turns where there are two channels. */
static int yfm_new_sound(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    char why[256] = "there is no sound here";
    const lua_Integer rate = luaL_checkinteger(L, 1), channels = luaL_checkinteger(L, 2);
    size_t length;
    const unsigned char *bytes = (const unsigned char *)luaL_checklstring(L, 3, &length);
    int16_t *samples;
    int sound;
    luaL_argcheck(L, rate >= 1000 && rate <= 192000, 1, "a rate is 1000 to 192000 samples a second");
    luaL_argcheck(L, channels == 1 || channels == 2, 2, "1 channel or 2");
    luaL_argcheck(L, length && length % (2 * (size_t)channels) == 0, 3, "two bytes for each sample of each channel, and not none");
    if (!host->sound_new) return not_loaded(L, why);
    MemoriesLua_ChargeBytes(L, length + (size_t)((uint64_t)(length / 2 / (size_t)channels) * 44100 / (uint64_t)rate * 4)); /* and as it is played */
    if (!(samples = (int16_t *)MemoriesLua_NewBuffer(length))) return not_loaded(L, "no memory left for the sound");
    for (size_t i = 0; i < length / 2; i++) samples[i] = (int16_t)(uint16_t)(bytes[2 * i] | (unsigned)bytes[2 * i + 1] << 8);
    sound = host->sound_new(host->context, samples, length / 2 / (size_t)channels, (int)channels, (unsigned)rate, why, sizeof(why));
    MemoriesLua_FreeBuffer((unsigned char *)samples);
    if (!sound) return not_loaded(L, why);
    lua_pushinteger(L, sound);
    return 1;
}

/* yfm.sound.play(sound[, volume[, pan]]): whether it plays. */
static int yfm_play(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    const int sound = (int)luaL_checkinteger(L, 1);
    const lua_Integer volume = luaL_optinteger(L, 2, 255), pan = luaL_optinteger(L, 3, 0);
    luaL_argcheck(L, volume >= 0 && volume <= 255, 2, "a volume is 0 to 255");
    luaL_argcheck(L, pan >= -128 && pan <= 128, 3, "a pan is -128 (left) to 128 (right)");
    lua_pushboolean(L, host && host->sound_play && host->sound_play(host->context, sound, (int)volume, (int)pan));
    return 1;
}

static int yfm_free_sound(lua_State *L)
{
    const MemoriesLuaHost *host = host_of(L);
    if (host && host->sound_free) host->sound_free(host->context, (int)luaL_checkinteger(L, 1));
    return 0;
}

static const luaL_Reg sound_functions[] = {
    {"free", yfm_free_sound},
    {"load", yfm_load_sound},
    {"new", yfm_new_sound},
    {"play", yfm_play},
    {NULL, NULL}
};

static const luaL_Reg draw_functions[] = {
    {"clip", yfm_clip},
    {"free", yfm_free_picture},
    {"image", yfm_image},
    {"load", yfm_load_picture},
    {"picture", yfm_picture},
    {"area", yfm_area},
    {"fill", yfm_fill},
    {"menu_height", yfm_menu_height},
    {"size", yfm_size},
    {"text_width", yfm_text_width},
    {"text", yfm_text},
    {"text_px", yfm_text_px},
    {"text_width_px", yfm_text_width_px},
    {NULL, NULL}
};

/* A table of `functions`, with the host and the runtime as every function's
 * upvalues, on the stack. The caller has pushed those two upvalues (they are
 * its pseudo-indices 1 and 2 while it builds the table; open_table calls
 * this directly, so they stay its own). */
static void functions_table(lua_State *L, const luaL_Reg *functions)
{
    lua_newtable(L);
    for (; functions->name; functions++) {
        lua_pushvalue(L, 1);
        lua_pushvalue(L, 2);
        lua_pushcclosure(L, functions->func, 2);
        lua_setfield(L, -2, functions->name);
    }
}

/* A subtable of yfm: open_table(L, "save", save_functions) leaves it in yfm.save.
 * The host and the runtime are the stack's first two values (Install). */
static void open_table(lua_State *L, const char *name, const luaL_Reg *functions)
{
    functions_table(L, functions);
    lua_setfield(L, -2, name);
}

void MemoriesLuaYfm_Install(lua_State *L, MemoriesLua *lua, const MemoriesLuaHost *host)
{
    /* The two values every function shares as upvalues: the host (a struct
     * the runtime holds) and the runtime itself. They stay at 1 and 2 below
     * the table being built. */
    lua_pushlightuserdata(L, (void *)(uintptr_t)host);
    lua_pushlightuserdata(L, lua);
    functions_table(L, yfm_functions);
    lua_pushinteger(L, YFM_VERSION);
    lua_setfield(L, -2, "version");
    lua_pushinteger(L, MEMORIES_MOD_API);
    lua_setfield(L, -2, "api");
    lua_pushstring(L, host && host->mod_id ? host->mod_id : "");
    lua_setfield(L, -2, "id");
    open_table(L, "save", save_functions);
    open_table(L, "input", input_functions);
    open_table(L, "draw", draw_functions);
    open_table(L, "act", act_functions);
    open_table(L, "disc", disc_functions);
    open_table(L, "duelists", duelist_functions);
    open_table(L, "files", file_functions);
    open_table(L, "hud", hud_functions);
    open_table(L, "cards", card_functions);
    open_table(L, "sound", sound_functions);
    open_table(L, "game", LuaGame_Functions);
    open_table(L, "model", MemoriesLuaModel_Functions);
    lua_setglobal(L, "yfm");
    lua_settop(L, 0);
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, EVENT_KEY);
    lua_getglobal(L, LUA_STRLIBNAME);
    lua_getfield(L, -1, "format");
    lua_setfield(L, LUA_REGISTRYINDEX, FORMAT_KEY);
    lua_pop(L, 1);
}
