#ifndef MEMORIES_STATE_SUBSYSTEMS_H
#define MEMORIES_STATE_SUBSYSTEMS_H
#include "state.h"
void Memories_StateSubsystems(MemoriesState *state);
#if defined(_WIN32) && defined(__x86_64__) && !defined(MEMORIES_TRANSLATED)
void Memories_StateJumps(MemoriesState *state);
#endif
int Memories_StateCompatibleMods(MemoriesState *state);
/* Whether the state's part of the mods' packet area (memory.h) can be put back at its addresses; maps the area for it. */
int Memories_StateCompatiblePackets(const MemoriesState *state);
int Memories_StateCompatibleLanguage(const MemoriesState *state, const char *path, char *why, size_t why_size);
#endif
