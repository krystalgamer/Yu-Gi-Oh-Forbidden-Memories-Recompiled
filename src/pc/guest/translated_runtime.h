#ifndef MEMORIES_TRANSLATED_RUNTIME_H
#define MEMORIES_TRANSLATED_RUNTIME_H
#include "pc/memory.h"
/* Experimental native backend helpers used by translated LLVM IR. Registering
 * data, resolving and encoding are safe from any thread (translated_runtime.c);
 * Bind, Reset, RegisterFunction and walking the regions are not. */
/* Fatal diagnostics are formatted before abort, never in a signal handler.
 * This end writes them, so the handler's translated code never reads the
 * text: "translated runtime: <detail>\n" to `fd`, and nothing when there is
 * none. Safe in a signal handler. */
void GuestRuntime_WriteFatalDetail(int fd);
int GuestRuntime_Bind(MemoriesMemory *memory);
void GuestRuntime_Reset(void);
void GuestRuntime_SetFunctionResolver(void *(*resolver)(uint32_t));
int GuestRuntime_IsBound(void);
MemoriesMemory *GuestRuntime_Memory(void);
/* Read by generated fast paths; only Bind/Reset may change this context. */
extern MemoriesMemory *GuestRuntime_ActiveMemory;
int GuestRuntime_RegisterData(void *host, size_t length, uint32_t guest);
void GuestRuntime_RegisterAutomatic(void *host, size_t length);
enum {
    MEMORIES_REGION_GLOBAL = 1, MEMORIES_REGION_GAME = 2,
    MEMORIES_REGION_CONSTANT = 4, MEMORIES_REGION_HEAP = 8, MEMORIES_REGION_MAPPING = 16
};
typedef struct GuestRuntimeRegion {
    uintptr_t host;
    size_t length;
    uint32_t guest;
    uint16_t flags;
    uint16_t session; /* a heap block of the session's (GuestRuntime_SessionBlock) */
    uint64_t identity;
} GuestRuntimeRegion;
/* Two to a cache line: every guest access outside the PS1's memory reads one (GuestRuntime_ResolveData). */
_Static_assert(sizeof(void *) != 8 || sizeof(GuestRuntimeRegion) == 32, "a region's record is 32 bytes");
void GuestRuntime_RegisterGlobal(void *host, size_t length, uint64_t identity, unsigned flags);
/* 1 while a code mod registers its globals (ObjectLoader_Load, around
 * MemoriesModRegisterGlobals), 0 after. Its variables then take tokens from
 * the base of the arena, first fit, where the heap comes only after a wrap:
 * the same mods loaded in the same order get the same tokens in every
 * process, whatever the guest heap held when they loaded, as a save state
 * needs (it holds them by token; issue #567). On the thread that loads. */
void GuestRuntime_ModGlobals(int loading);
/* Bytes of the token arena (where registered host data gets its guest
 * address) not taken yet: a code mod is refused rather than registered
 * past it, which aborts. Fragmentation may leave less in one piece. */
size_t GuestRuntime_AutomaticSpace(void);
void GuestRuntime_RegisterAllocation(void *host, size_t length);
/* As GuestRuntime_RegisterAllocation, but -1 instead of the abort when the
 * arena has no room. For GuestRuntime_TryCalloc (try_alloc.h). */
int GuestRuntime_TryRegisterAllocation(void *host, size_t length);
unsigned GuestRuntime_RegionCount(void);
const GuestRuntimeRegion *GuestRuntime_Region(unsigned index);
/* A heap block a state load puts back at its saved token, with the saved region's `identity`. */
int GuestRuntime_RegisterAllocationAt(void *host, size_t length, uint32_t guest, uint64_t identity);
/* A heap region's `identity` says which allocation it is: this process's number above, then a count, so that a block
 * freed and another made at its token with its length are told apart (issue #590). */
/* Whether a saved block is the live one at its token with its length. One another process saved is taken for a block
 * this one made before its first load: every session makes the same ones as it starts. */
int GuestRuntime_SameAllocation(uint64_t saved, uint64_t live);
/* A state was loaded: the blocks made from here on are no session's first ones. */
void GuestRuntime_StateLoaded(void);
/* The heap block at `host` is the session's, not the game's: what says what is in it (a static) is in no state, so a
 * load leaves its bytes as they are. It has its token, and is in the states, as before. */
void GuestRuntime_SessionBlock(void *host);
/* As GuestRuntime_RegisterAllocation, the session's from the first: no load comes between. */
void GuestRuntime_RegisterSessionAllocation(void *host, size_t length);
/* Registers again a block that gave its token up to a load's, as it was: -1 when the arena has no room. */
int GuestRuntime_RegisterMoved(void *host, size_t length, uint64_t identity);
int GuestRuntime_RegisterMapping(void *host, size_t length, uint32_t guest);
/* A mapping a state load made where this process had none (translated_state_memory.c) is offered to the first
 * fixed-address map of the same guest address and length (translated_mman.c), which takes it with the state's bytes,
 * as a load in the process that made it leaves them: the host pointer, or NULL. The offer goes with the mapping's region (GuestRuntime_UnregisterData). Issue #567 (a code mod's arena). */
void GuestRuntime_OfferMapping(uint32_t guest, size_t length);
void *GuestRuntime_ClaimMapping(uint32_t guest, size_t length);
int GuestRuntime_ReserveRegions(size_t count);
int GuestRuntime_UnregisterData(void *host);
/* realloc for a registered heap block: the new block is registered, the old one
 * not, and no other thread can be handed the old block before that is done. */
void *GuestRuntime_ReallocRegistered(void *host, size_t length);
int GuestRuntime_RegisterFunction(uint32_t guest, void (*host)(void));
void *GuestRuntime_ResolveData(void *address, size_t length);
/* As the two Resolve functions, but NULL where those abort: for a word that need not be a pointer at all (lua_game.c). */
void *GuestRuntime_FindData(void *address, size_t length);
void *GuestRuntime_FindFunction(void *address);
/* Clear a resolved texture-map span and count entries whose value changed. */
unsigned GuestRuntime_Clear16(void *address, size_t count);
/* Flatten an OT's packet chains, preserving packet order and length bits. */
void GuestRuntime_FlattenOt(void *tags, unsigned count, uint32_t end,
                            uint32_t *first, uint32_t *last, unsigned *nearest);
void *GuestRuntime_ResolveFunction(void *address);
uint32_t GuestRuntime_EncodePointer(void *host);
/* Generated, typed dispatch for calls leaving an interpreted MIPS module. */
uint32_t GuestRuntime_InvokeNative(unsigned index, const uint32_t *arguments);
#endif
