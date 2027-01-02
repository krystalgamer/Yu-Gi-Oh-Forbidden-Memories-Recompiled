#ifndef MEMORIES_PC_MODS_LUA_YFM_H
#define MEMORIES_PC_MODS_LUA_YFM_H
/* The `yfm` table a script mod sees (lua_yfm.c): the host functions of a C
 * mod, as Lua.
 *
 *   yfm.version                    the Lua API's version (6)
 *   yfm.api                        the game's C mod API (MEMORIES_MOD_API)
 *   yfm.id                         the mod's id
 *   yfm.log(fmt, ...)              a line in the log, as host->log
 *   yfm.log_enabled()              whether that line would show
 *   yfm.setting(key[, default])    as Mods_Setting: the manifest's default before the script's own
 *   yfm.set_setting(key, value)    host->set_setting
 *   yfm.save.read(name)            the mod's own file, as text, or nil
 *   yfm.save.write(name, text)     and writing it: true, or false
 *   yfm.input.pad([port])          host->pad: the buttons held, 0 or 1
 *   yfm.draw.size()                the overlay's width, height and scale
 *   yfm.draw.text(x, middle, text[, color[, scale]])
 *   yfm.draw.text_width(text[, scale])
 *   yfm.draw.fill(x, y, w, h[, color[, alpha]])
 *   yfm.random([low[, high]])      the mods' random sequence (mod_libc.c)
 *   yfm.random_seed(n)             and its seed, as srand
 *
 * and the rest, which notes/modding.md ("Script mods") has whole.
 *
 * The drawing functions do nothing outside the overlay callback, as the C
 * ones do. Files are the mod's own data folder only, by a contained name.
 * yfm.log takes printf's conversions %d %i %u %x %X %o %s %q %f %g %e %% with
 * their flags and widths, at most 512 bytes: no %n or %p, which a C mod's
 * log could be handed by mistake but a script must never make. */
#include "pc/third_party/lua/lua.h"
#include "lua_runtime.h"

/* Install the table as the global `yfm`, with `host` behind its functions
 * and the runtime `lua` (which the drawing functions check for the
 * overlay). */
/* A handler of yfm.on or yfm.after called with `event`: what it changed or answered is in `event` after. 0 when it failed:
 * the script has ended, and the event is as it was. */
/* yfm.state, the table a script keeps in save states: whether it declared one, and the table written into `buffer` or a
 * new one read from it. 0 when the script failed (what cannot be kept, or too much of it) and has ended: the buffer is
 * zeros then, as it is before the first PackState, and there is nothing in it to unpack (IsPacked). */
#define MEMORIES_LUA_STATE_SIZE (64 * 1024)
int MemoriesLuaYfm_HasState(MemoriesLua *lua);
int MemoriesLuaYfm_PackState(MemoriesLua *lua, unsigned char *buffer, size_t size);
int MemoriesLuaYfm_IsPacked(const unsigned char *buffer);
/* What follows the table there, the script's models (MemoriesLuaModel_Pack): where, and how many bytes are left. */
const unsigned char *MemoriesLuaYfm_StateModels(const unsigned char *buffer, size_t size, size_t *left);
int MemoriesLuaYfm_UnpackState(MemoriesLua *lua, const unsigned char *buffer, size_t size);
int MemoriesLuaYfm_Event(MemoriesLua *lua, int handler, void *event);
/* What the script shared (yfm.share) goes: as it ends (MemoriesLua_Free). */
void MemoriesLuaYfm_Unshare(const MemoriesLua *lua);
void MemoriesLuaYfm_Install(lua_State *L, MemoriesLua *lua, const MemoriesLuaHost *host);

#endif
