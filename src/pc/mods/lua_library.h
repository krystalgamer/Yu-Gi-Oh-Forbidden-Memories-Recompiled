#ifndef MEMORIES_PC_MODS_LUA_LIBRARY_H
#define MEMORIES_PC_MODS_LUA_LIBRARY_H
/* Lua's own library functions as a work (yfm.work) needs them (lua_library.c): those that call the script back, and
 * coroutines, can be suspended inside, and in a work each counts by how much it does. Elsewhere they are what they were. After
 * the libraries are open, before a script runs. */
#include "pc/third_party/lua/lua.h"
void MemoriesLuaLibrary_Open(lua_State *L);
#endif
