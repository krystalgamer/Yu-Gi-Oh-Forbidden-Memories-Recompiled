#ifndef MEMORIES_PC_LUA_GAME_H
#define MEMORIES_PC_LUA_GAME_H
#include "lua_runtime.h"
#include "pc/third_party/lua/lauxlib.h"
#include "pc/sdk/display.h"
/* yfm.game: a script reaches the game's own functions and variables. mods.c gives it the names and the hooks. */
typedef struct {
    void *(*lookup)(const char *name);
    int (*hook)(MemoriesLua *lua, void *function, void *replacement, void **original);
    void (*unhook)(MemoriesLua *lua, int token);
    int (*allowed)(MemoriesLua *lua); /* the mod asked for it: "script_game" in its mod.json */
    void (*failed)(MemoriesLua *lua); /* a replacement ended the script: the player is told why */
    int (*no_frame)(void); /* whether the game cannot draw a frame now: one is being drawn, or a state loaded */
} LuaGameHost;
void LuaGame_SetHost(const LuaGameHost *host);
/* `ready`: whether a script may run now: not from the VBlank, where nothing may be allocated. */
void LuaGame_SetReady(int (*ready)(void));
/* Around a script's call that makes a packet (Memories_ScriptPacketsBegin and End). */
void LuaGame_SetPackets(int (*begin)(MemoriesScriptPackets *, int), void (*end)(const MemoriesScriptPackets *));
void LuaGame_Close(MemoriesLua *lua); /* before the script goes */
extern const luaL_Reg LuaGame_Functions[];
#endif
