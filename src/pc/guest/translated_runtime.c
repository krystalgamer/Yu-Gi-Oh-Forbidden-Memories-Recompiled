#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#elif !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE /* MAP_ANONYMOUS (Android, Linux) */
#endif
#include "../../types.h"
#include "translated_runtime.h"
#include "pc/memory_span.h"
#include "pc/compat/ot_chain.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <sched.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <unistd.h>

#define FUNCTION_LIMIT 8192
/* External native data uses explicit guest-visible spans, never truncation. */
#define EXTERNAL_BASE (MEMORIES_GUEST_RAM + MEMORIES_RAM_SIZE)
#define EXTERNAL_END 0xf0000000u
/* Automatic globals/heaps are a subset of the external mapping arena, from
 * where the console's direct segments end up to the game's stacks, which have
 * fixed tokens from 0xE0000000 and register after the mods have loaded. A save
 * state holds its globals by token, so they stay where they have always been:
 * tokens start at AUTOMATIC_START, go on to the end, and only then come back to
 * the base. A code mod's globals (GuestRuntime_ModGlobals) start at the base
 * instead: they register when the mod loads, after whatever the guest heap
 * took before it, which is not the same from one start to the next (a play
 * lays the replay's settings over the player's first), so after the cursor
 * they would land wherever that left it, and a state would not find them at
 * its tokens in the next process. */
#define AUTOMATIC_BASE 0xc0000000u
#define AUTOMATIC_START 0xd0000000u
#define AUTOMATIC_END 0xe0000000u
_Static_assert(AUTOMATIC_BASE >= MEMORIES_GUEST_DIRECT_END, "the arena must not reach the direct segments");
struct Function {
    u32 guest;
    uintptr_t host;
};
MemoriesMemory *GuestRuntime_ActiveMemory;
_Static_assert(offsetof(MemoriesMemory, ram) == 0, "IR fast resolver requires RAM first");
/* The region tables are used by every thread of the game, not only the one
 * that runs it: the picture reader, Import, the HD pack, the update check all
 * allocate, and all resolve pointers.
 *
 * Writers take registry_lock. The tables are one mapping that never moves, so a
 * reader on another thread can never be left holding freed memory; only the
 * pages in use take real memory.
 *
 * Readers take no lock. A region keeps its slot in `regions` for as long as it
 * lives, and a slot is only used again long after it was freed (FREE_KEPT), so
 * the page cache in GuestRuntime_ResolveData reads a slot without any barrier:
 * for a live pointer, nothing writes to the slot it finds. The two sorted orders
 * do move, so what searches them (a cache miss, GuestRuntime_EncodePointer) goes
 * by registry_sequence, odd during a change, and looks again if it changed. */
#define REGION_LIMIT (1u << 22)
#define FREE_KEPT 4096u
static GuestRuntimeRegion *regions;
static unsigned *region_order; /* live slots sorted by guest base */
static unsigned *host_order;   /* live slots sorted by native base */
static unsigned *free_slots;   /* a ring: oldest first */
static unsigned free_first, free_count;
static void *region_tables;
static pthread_mutex_t registry_lock = PTHREAD_MUTEX_INITIALIZER;
/* Each on a line of its own: the hit path reads slot_count and region_epoch all
 * the time, and writers change the others. */
static _Alignas(64) unsigned registry_sequence;
static _Thread_local int changing; /* this thread is between change_begin and change_end */
static _Alignas(64) u32 automatic_cursor = AUTOMATIC_START;
static _Thread_local int mod_globals; /* GuestRuntime_ModGlobals: this thread registers a code mod's globals */
static struct Function functions[FUNCTION_LIMIT];
static unsigned function_host_order[FUNCTION_LIMIT];
static _Alignas(64) unsigned region_count; /* live: the length of the two orders */
static _Alignas(64) unsigned slot_count;   /* slots of `regions` ever used */
static unsigned function_count;
/* Direct page candidates avoid hash collisions across model arenas. Entries
 * retain slots, which do not move; complete spans are checked.
 * Removal invalidates candidates by epoch without clearing megabytes. */
#define REGION_PAGE_SHIFT 12
#define REGION_PAGE_COUNT ((EXTERNAL_END - EXTERNAL_BASE + 4095u) >> REGION_PAGE_SHIFT)
static struct { unsigned index, epoch; } region_pages[REGION_PAGE_COUNT];
static _Alignas(64) unsigned region_epoch = 1;
/* GuestRuntime_OfferMapping's mappings, which a load made where this process had none. */
#define OFFERED_MAPPINGS 64
static struct { u32 guest; size_t length; } offered[OFFERED_MAPPINGS];
static unsigned offered_count;
/* The last heap region's identity (translated_runtime.h). Under registry_lock. */
static uint64_t last_allocation;
static uint64_t first_load; /* what it was at the first state load, or 0 */
static uint64_t next_allocation(void)
{
    if (!last_allocation) {
        struct timespec now = {0};
        uint64_t mixed;
        clock_gettime(CLOCK_REALTIME, &now);
        mixed = ((uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec) ^ (uint64_t)getpid() << 40 ^
                (uint64_t)(uintptr_t)&now;
        mixed *= 0x9e3779b97f4a7c15u;
        last_allocation = (mixed | (uint64_t)1 << 32) & ~(uint64_t)UINT32_MAX;
    }
    /* The count wraps without touching the process's number. */
    last_allocation = (last_allocation & ~(uint64_t)UINT32_MAX) | (uint32_t)((uint32_t)last_allocation + 1u);
    return last_allocation;
}
int GuestRuntime_SameAllocation(uint64_t saved, uint64_t live)
{
    int same;
    pthread_mutex_lock(&registry_lock);
    if (saved == live) same = 1;
    else if (saved >> 32 == last_allocation >> 32 || live >> 32 != last_allocation >> 32) same = 0;
    else same = !first_load || live <= first_load;
    pthread_mutex_unlock(&registry_lock);
    return same;
}
void GuestRuntime_StateLoaded(void)
{
    pthread_mutex_lock(&registry_lock);
    if (!first_load) first_load = next_allocation();
    pthread_mutex_unlock(&registry_lock);
}
static void invalidate_region_pages(void)
{
    if (!++region_epoch) {
        memset(region_pages, 0, sizeof(region_pages));
        region_epoch = 1;
    }
}
static int reserve_regions(size_t count);
static void *(*function_resolver)(u32);
static char fatal_detail[512];

void GuestRuntime_WriteFatalDetail(int fd)
{
    static const char before[] = "translated runtime: ", after[] = "\n";
    const char *end = memchr(fatal_detail, 0, sizeof(fatal_detail));
    size_t length = end ? (size_t)(end - fatal_detail) : sizeof(fatal_detail);
    if (!length) return;
    (void)!write(fd, before, sizeof(before) - 1);
    (void)!write(fd, fatal_detail, length);
    (void)!write(fd, after, sizeof(after) - 1);
}

/* PS1 C often carries addresses through signed s32 locals. A subsequent
 * integer-to-pointer cast sign-extends on ARM64; preserve its guest bits.
 * Ordinary macOS user pointers cannot occupy this negative address range. */
static uintptr_t guest_bits(uintptr_t address)
{
    if (address > UINT32_MAX &&
        (address >> 32) == UINT32_MAX && (address & MEMORIES_GUEST_RAM))
        return (u32)address;
    return address;
}

/* Keep fatal diagnostics out of the per-access resolver. Inlining this
 * region summary spills SIMD registers even on valid native accesses. */
static __attribute__((cold, noinline, noreturn))
void invalid(const char *operation, uintptr_t address, size_t length)
{
    size_t bytes = 0, heap_bytes = 0;
    unsigned i;
    for (i = 0; i < region_count; ++i) {
        bytes += regions[region_order[i]].length;
        if (regions[region_order[i]].flags & MEMORIES_REGION_HEAP) heap_bytes += regions[region_order[i]].length;
    }
    /* Prepared before abort; the signal handler only copies this text. */
    snprintf(fatal_detail, sizeof(fatal_detail),
             "%s at 0x%llx (%zu bytes); regions=%u live=%zu heap=%zu cursor=0x%x",
             operation, (unsigned long long)address, length,
             region_count, bytes, heap_bytes, automatic_cursor);
    fprintf(stderr, "translated runtime: %s\n", fatal_detail);
    abort();
}

/* Writers hold registry_lock. A reader waits out a change, for as long as it
 * takes: the writer may have lost its core. Only a signal handler on the
 * writer's own thread (the clock's tick runs game code, with MEMORIES_CLOCK=
 * interrupt or MEMORIES_PROFILE) cannot, and has the slots, always whole. */
static void change_begin(void)
{
    changing = 1;
    __atomic_signal_fence(__ATOMIC_SEQ_CST); /* set before the sequence is odd */
    __atomic_store_n(&registry_sequence, registry_sequence + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
}
static void change_end(void)
{
    __atomic_store_n(&registry_sequence, registry_sequence + 1, __ATOMIC_RELEASE);
    __atomic_signal_fence(__ATOMIC_SEQ_CST); /* cleared once it is even */
    changing = 0;
}
static unsigned read_begin(void)
{
    for (unsigned tries = 0;; ++tries) {
        unsigned sequence = __atomic_load_n(&registry_sequence, __ATOMIC_ACQUIRE);
        if (!(sequence & 1)) return sequence;
        if (tries > 256) sched_yield();
    }
}
static int read_changed(unsigned sequence)
{
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return __atomic_load_n(&registry_sequence, __ATOMIC_RELAXED) != sequence;
}

static size_t tables_size(void)
{
    return (size_t)REGION_LIMIT * (sizeof(*regions) + 3 * sizeof(*region_order));
}
static int map_tables(void)
{
    char *at;
    if (region_tables) return 0;
#ifdef _WIN32
    at = VirtualAlloc(NULL, tables_size(), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!at) return -1;
#else
    at = mmap(NULL, tables_size(), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (at == MAP_FAILED) return -1;
#endif
    regions = (GuestRuntimeRegion *)at;
    at += (size_t)REGION_LIMIT * sizeof(*regions);
    region_order = (unsigned *)at;
    host_order = region_order + REGION_LIMIT;
    free_slots = host_order + REGION_LIMIT;
    region_tables = regions;
    return 0;
}
static void unmap_tables(void)
{
    if (!region_tables) return;
#ifdef _WIN32
    VirtualFree(region_tables, 0, MEM_RELEASE);
#else
    munmap(region_tables, tables_size());
#endif
    region_tables = NULL;
    regions = NULL;
    region_order = host_order = free_slots = NULL;
}

void GuestRuntime_Reset(void)
{
    fatal_detail[0] = 0;
    GuestRuntime_ActiveMemory = NULL;
    function_resolver = NULL;
    region_count = slot_count = function_count = 0;
    free_first = free_count = 0;
    invalidate_region_pages();
    unmap_tables();
    automatic_cursor = AUTOMATIC_START;
    mod_globals = 0;
    offered_count = 0;
    last_allocation = first_load = 0; /* another arena: its blocks are not the last one's */
}
int GuestRuntime_IsBound(void) { return GuestRuntime_ActiveMemory != NULL; }
MemoriesMemory *GuestRuntime_Memory(void) { return GuestRuntime_ActiveMemory; }
void GuestRuntime_SetFunctionResolver(void *(*resolver)(u32)) { function_resolver = resolver; }
int GuestRuntime_Bind(MemoriesMemory *memory)
{
    if (!memory) return -1;
    GuestRuntime_Reset();
    GuestRuntime_ActiveMemory = memory;
    return 0;
}
/* Function tokens use the cached RAM alias; data aliases are resolved by
 * Memories_Resolve. External native regions retain their assigned tokens. */
static u32 canonical(u32 address)
{
    if (address < MEMORIES_RAM_SIZE ||
        (address >= MEMORIES_GUEST_RAM && address - MEMORIES_GUEST_RAM < MEMORIES_RAM_SIZE) ||
        (address >= MEMORIES_GUEST_RAM_UNCACHED && address - MEMORIES_GUEST_RAM_UNCACHED < MEMORIES_RAM_SIZE))
        return MEMORIES_GUEST_RAM | (address & (MEMORIES_RAM_SIZE - 1u));
    return address;
}
/* The first place in `order` whose region's `key` (guest or host base) is not
 * below `value`. */
static unsigned guest_place(const unsigned *order, unsigned count, u32 value)
{
    unsigned low = 0, high = count;
    while (low < high) {
        unsigned middle = low + (high - low) / 2;
        if (regions[order[middle]].guest < value) low = middle + 1;
        else high = middle;
    }
    return low;
}
static unsigned host_place(const unsigned *order, unsigned count, uintptr_t value)
{
    unsigned low = 0, high = count;
    while (low < high) {
        unsigned middle = low + (high - low) / 2;
        if (regions[order[middle]].host < value) low = middle + 1;
        else high = middle;
    }
    return low;
}
/* The slot, or -1. */
static int register_data(void *host, size_t length, u32 guest)
{
    unsigned slot, position;
    uintptr_t start = (uintptr_t)host;
    GuestRuntimeRegion *fresh;
    if (!GuestRuntime_ActiveMemory || !host || !length ||
        length > UINTPTR_MAX - start || guest < EXTERNAL_BASE || guest >= EXTERNAL_END ||
        length > EXTERNAL_END - guest) return -1;
    /* Guest aliases take precedence in resolution/encoding. An external
     * mapping must not shadow them or register the memory context itself. */
    if ((guest < MEMORIES_GUEST_RAM_UNCACHED + MEMORIES_RAM_SIZE &&
         guest + length > MEMORIES_GUEST_RAM_UNCACHED) ||
        (guest < MEMORIES_GUEST_SCRATCHPAD + MEMORIES_SCRATCHPAD_SIZE &&
         guest + length > MEMORIES_GUEST_SCRATCHPAD) ||
        (start < (uintptr_t)GuestRuntime_ActiveMemory->ram + MEMORIES_RAM_SIZE &&
         start + length > (uintptr_t)GuestRuntime_ActiveMemory->ram) ||
        (start < (uintptr_t)GuestRuntime_ActiveMemory->scratchpad + MEMORIES_SCRATCHPAD_SIZE &&
         start + length > (uintptr_t)GuestRuntime_ActiveMemory->scratchpad)) return -1;
    /* Regions do not overlap, so only the ones either side can. */
    if (reserve_regions((size_t)region_count + 1)) return -1;
    position = host_place(host_order, region_count, start);
    if (position < region_count && regions[host_order[position]].host < start + length) return -1;
    if (position && regions[host_order[position - 1]].host + regions[host_order[position - 1]].length > start) return -1;
    position = guest_place(region_order, region_count, guest);
    if (position < region_count && regions[region_order[position]].guest < (size_t)guest + length) return -1;
    if (position && (size_t)regions[region_order[position - 1]].guest + regions[region_order[position - 1]].length > guest)
        return -1;
    if (free_count > FREE_KEPT) {
        slot = free_slots[free_first];
        free_first = (free_first + 1) % REGION_LIMIT;
        --free_count;
    } else {
        if (slot_count >= REGION_LIMIT) return -1;
        slot = slot_count;
    }
    /* Everything but the length first: until that is there, no span fits. */
    fresh = &regions[slot];
    fresh->host = start;
    fresh->guest = guest;
    fresh->flags = 0;
    fresh->identity = 0;
    fresh->session = 0;
    __atomic_store_n(&fresh->length, length, __ATOMIC_RELEASE);
    change_begin();
    position = guest_place(region_order, region_count, guest);
    memmove(region_order + position + 1, region_order + position, (region_count - position) * sizeof(*region_order));
    region_order[position] = slot;
    position = host_place(host_order, region_count, start);
    memmove(host_order + position + 1, host_order + position, (region_count - position) * sizeof(*host_order));
    host_order[position] = slot;
    if (slot == slot_count) ++slot_count;
    ++region_count;
    change_end();
    return (int)slot;
}
int GuestRuntime_RegisterData(void *host, size_t length, u32 guest)
{
    int slot;
    pthread_mutex_lock(&registry_lock);
    slot = register_data(host, length, guest);
    pthread_mutex_unlock(&registry_lock);
    return slot < 0 ? -1 : 0;
}
static int reserve_regions(size_t count)
{
    return count > REGION_LIMIT || map_tables() ? -1 : 0;
}
int GuestRuntime_ReserveRegions(size_t count)
{
    int result;
    pthread_mutex_lock(&registry_lock);
    result = reserve_regions(count);
    pthread_mutex_unlock(&registry_lock);
    return result;
}
int GuestRuntime_RegisterFunction(u32 guest, void (*host)(void))
{
    unsigned i;
    guest = canonical(guest);
    if (!GuestRuntime_ActiveMemory || !host || (guest & 3u) || guest < 0x80010000u ||
        guest >= EXTERNAL_BASE || function_count == FUNCTION_LIMIT) return -1;
    for (i = 0; i < function_count; ++i)
        if (functions[i].guest == guest && functions[i].host == (uintptr_t)host) return -1;
    /* Equal host addresses retain registration order: aliases encode to the
     * first token, as they did with the linear lookup. */
    unsigned position = function_count;
    while (position && functions[function_host_order[position - 1]].host > (uintptr_t)host) {
        function_host_order[position] = function_host_order[position - 1];
        --position;
    }
    function_host_order[position] = function_count;
    functions[function_count++] = (struct Function){guest, (uintptr_t)host};
    return 0;
}
/* The first entry of region_order that ends past `address`. Regions do not
 * overlap, so their ends are in the same order as their bases. */
static unsigned first_region_past(u32 address)
{
    unsigned low = 0, high = region_count;
    while (low < high) {
        unsigned middle = low + (high - low) / 2;
        const GuestRuntimeRegion *r = &regions[region_order[middle]];
        if ((size_t)r->guest + r->length <= address) low = middle + 1;
        else high = middle;
    }
    return low;
}
/* The slot; -1 with the arena full when the caller can do without (`fatal` 0),
 * -2 with nothing to register. */
static int register_automatic(void *host, size_t length, int fatal)
{
    u32 candidate = automatic_cursor;
    unsigned i, position;
    int slot;
    if (!host || !length) return -2;
    if (region_tables) {
        i = host_place(host_order, region_count, (uintptr_t)host);
        if (i < region_count && regions[host_order[i]].host == (uintptr_t)host && regions[host_order[i]].length == length)
            return (int)host_order[i];
    }
    /* Try the cursor first, then the complete arena. A larger temporary
     * allocation may skip a small free span and leave the cursor above it.
     * Failing at the upper end must not hide that reusable lower span.
     * The walk goes up the regions in address order, each looked at once: a
     * big allocation may have to step over all of them. */
    int wrapped = 0;
    position = first_region_past(candidate);
    for (;;) {
        const GuestRuntimeRegion *r;
        size_t next;
        if (length > AUTOMATIC_END - candidate) {
            if (wrapped) {
                if (!fatal) return -1;
                invalid("guest token arena exhausted", (uintptr_t)host, length);
            }
            candidate = AUTOMATIC_BASE;
            wrapped = 1;
            position = first_region_past(candidate);
            continue;
        }
        /* Rounding up to 16 can pass a short region whole. */
        while (position < region_count) {
            r = &regions[region_order[position]];
            if ((size_t)r->guest + r->length > candidate) break;
            ++position;
        }
        if (position == region_count) break;
        r = &regions[region_order[position]];
        if (r->guest >= (size_t)candidate + length) break;
        next = ((size_t)r->guest + r->length + 15u) & ~(size_t)15u;
        candidate = next >= AUTOMATIC_END ? AUTOMATIC_END : (u32)next;
        ++position;
    }
    slot = register_data(host, length, candidate);
    if (slot < 0) invalid("cannot register native allocation", (uintptr_t)host, length);
    automatic_cursor = (u32)(((size_t)candidate + length + 15u) & ~(size_t)15u);
    return slot;
}
/* A code mod's global: the first gap from AUTOMATIC_BASE that holds it, below
 * AUTOMATIC_START, which depends only on what is below there (the mods loaded
 * before it, unless a wrapped heap came down there) and never moves the heap's
 * cursor. Where that is full, the heap's search as for any global. */
static int register_mod_global(void *host, size_t length)
{
    u32 candidate = AUTOMATIC_BASE;
    unsigned position;
    int slot;
    if (!host || !length) return -2;
    if (region_tables) {
        position = host_place(host_order, region_count, (uintptr_t)host);
        if (position < region_count && regions[host_order[position]].host == (uintptr_t)host &&
            regions[host_order[position]].length == length)
            return (int)host_order[position];
    }
    position = first_region_past(candidate);
    for (;;) {
        const GuestRuntimeRegion *r;
        size_t next;
        if (length > AUTOMATIC_START - candidate) return register_automatic(host, length, 1);
        while (position < region_count) {
            r = &regions[region_order[position]];
            if ((size_t)r->guest + r->length > candidate) break;
            ++position;
        }
        if (position == region_count) break;
        r = &regions[region_order[position]];
        if (r->guest >= (size_t)candidate + length) break;
        next = ((size_t)r->guest + r->length + 15u) & ~(size_t)15u;
        if (next >= AUTOMATIC_START) return register_automatic(host, length, 1);
        candidate = (u32)next;
        ++position;
    }
    slot = register_data(host, length, candidate);
    if (slot < 0) invalid("cannot register native allocation", (uintptr_t)host, length);
    return slot;
}
void GuestRuntime_ModGlobals(int loading) { mod_globals = loading != 0; }
void GuestRuntime_RegisterAutomatic(void *host, size_t length)
{
    pthread_mutex_lock(&registry_lock);
    register_automatic(host, length, 1);
    pthread_mutex_unlock(&registry_lock);
}
/* In address order. */
unsigned GuestRuntime_RegionCount(void) { return region_count; }
const GuestRuntimeRegion *GuestRuntime_Region(unsigned index)
{
    return index < region_count ? &regions[region_order[index]] : NULL;
}
size_t GuestRuntime_AutomaticSpace(void)
{
    size_t used = 0;
    unsigned i;
    pthread_mutex_lock(&registry_lock);
    for (i = 0; i < region_count; ++i) {
        const GuestRuntimeRegion *r = &regions[region_order[i]];
        if (r->guest >= AUTOMATIC_BASE && r->guest < AUTOMATIC_END)
            used += ((size_t)r->length + 15u) & ~(size_t)15u;
    }
    pthread_mutex_unlock(&registry_lock);
    return used >= AUTOMATIC_END - AUTOMATIC_BASE ? 0 : AUTOMATIC_END - AUTOMATIC_BASE - used;
}
void GuestRuntime_RegisterGlobal(void *host, size_t length, uint64_t identity, unsigned flags)
{
    int slot;
    pthread_mutex_lock(&registry_lock);
    slot = mod_globals ? register_mod_global(host, length) : register_automatic(host, length, 1);
    if (slot >= 0) {
        if (!regions[slot].identity) regions[slot].identity = identity;
        regions[slot].flags |= MEMORIES_REGION_GLOBAL | flags;
    }
    pthread_mutex_unlock(&registry_lock);
}
static void mark_allocation(int slot)
{
    regions[slot].flags |= MEMORIES_REGION_HEAP;
    regions[slot].identity = next_allocation();
}
void GuestRuntime_RegisterAllocation(void *host, size_t length)
{
    int slot;
    pthread_mutex_lock(&registry_lock);
    slot = register_automatic(host, length, 1);
    if (slot >= 0) mark_allocation(slot);
    pthread_mutex_unlock(&registry_lock);
}
int GuestRuntime_TryRegisterAllocation(void *host, size_t length)
{
    int slot;
    pthread_mutex_lock(&registry_lock);
    slot = register_automatic(host, length, 0);
    if (slot >= 0) mark_allocation(slot);
    pthread_mutex_unlock(&registry_lock);
    return slot == -1 ? -1 : 0;
}
void GuestRuntime_RegisterSessionAllocation(void *host, size_t length)
{
    int slot;
    pthread_mutex_lock(&registry_lock);
    slot = register_automatic(host, length, 1);
    if (slot >= 0) {
        mark_allocation(slot);
        regions[slot].session = 1;
    }
    pthread_mutex_unlock(&registry_lock);
}
void GuestRuntime_SessionBlock(void *host)
{
    unsigned at;
    pthread_mutex_lock(&registry_lock);
    if (region_tables) {
        at = host_place(host_order, region_count, (uintptr_t)host);
        if (at < region_count && regions[host_order[at]].host == (uintptr_t)host) regions[host_order[at]].session = 1;
    }
    pthread_mutex_unlock(&registry_lock);
}
int GuestRuntime_RegisterMoved(void *host, size_t length, uint64_t identity)
{
    int slot;
    pthread_mutex_lock(&registry_lock);
    slot = register_automatic(host, length, 0);
    if (slot >= 0) {
        regions[slot].flags |= MEMORIES_REGION_HEAP;
        regions[slot].identity = identity;
    }
    pthread_mutex_unlock(&registry_lock);
    return slot < 0 ? -1 : 0;
}
int GuestRuntime_RegisterAllocationAt(void *host, size_t length, uint32_t guest, uint64_t identity)
{
    int slot;
    pthread_mutex_lock(&registry_lock);
    slot = register_data(host, length, guest);
    if (slot >= 0) {
        regions[slot].flags = MEMORIES_REGION_HEAP;
        regions[slot].identity = identity;
    }
    pthread_mutex_unlock(&registry_lock);
    return slot < 0 ? -1 : 0;
}
int GuestRuntime_RegisterMapping(void *host, size_t length, uint32_t guest)
{
    int slot;
    pthread_mutex_lock(&registry_lock);
    slot = register_data(host, length, guest);
    if (slot >= 0) regions[slot].flags = MEMORIES_REGION_MAPPING;
    pthread_mutex_unlock(&registry_lock);
    return slot < 0 ? -1 : 0;
}

/* Mappings a state load made where this process had none: a code mod's arena
 * (host->map_fixed, translated_mman.c) that the saving process had mapped. The
 * mod's variables are not in a state, so after the load it asks for the arena
 * again; its first ask takes this mapping instead of EEXIST. It is not
 * cleared: it holds the state's bytes, as the same mapping does after a load
 * in the process that made it, so a from-here play sees what its recording
 * saw (a cleared one parted the two on 3d-monsters' data areas). Before, 3d-monsters drew no monster after a from-here
 * load in a new process ("no arena at 0x90000000"), and the play went out of
 * step (issue #567). Under registry_lock; `offered` is with the registry's
 * other statics. An offer lives only while its mapping is registered:
 * unregister_data withdraws it in the same hold, so an unmap, a later load
 * that frees it or a load's rollback leaves none behind, and a mapping of the
 * caller's own can only register where no offer is. */
static void withdraw_mapping_locked(u32 guest)
{
    for (unsigned i = 0; i < offered_count; ++i)
        if (offered[i].guest == guest) {
            offered[i] = offered[--offered_count];
            return;
        }
}
void GuestRuntime_OfferMapping(uint32_t guest, size_t length)
{
    pthread_mutex_lock(&registry_lock);
    withdraw_mapping_locked(guest);
    if (offered_count < OFFERED_MAPPINGS) {
        offered[offered_count].guest = guest;
        offered[offered_count++].length = length;
    }
    pthread_mutex_unlock(&registry_lock);
}
void *GuestRuntime_ClaimMapping(uint32_t guest, size_t length)
{
    void *host = NULL;
    pthread_mutex_lock(&registry_lock);
    for (unsigned i = 0; i < offered_count; ++i) {
        if (offered[i].guest != guest) continue;
        if (offered[i].length == length) {
            /* The load's mapping, whole (unregister_data withdraws the offer
             * with it, so this is a check, not a search for a stale one). */
            unsigned position = guest_place(region_order, region_count, guest);
            if (position < region_count) {
                const GuestRuntimeRegion *region = &regions[region_order[position]];
                if (region->guest == guest && region->length == length && region->flags == MEMORIES_REGION_MAPPING)
                    host = (void *)region->host;
            }
            if (host) offered[i] = offered[--offered_count];
        }
        break;
    }
    pthread_mutex_unlock(&registry_lock);
    return host;
}
static int unregister_data(void *host)
{
    unsigned position, slot;
    u32 guest;
    if (!region_count) return -1;
    position = host_place(host_order, region_count, (uintptr_t)host);
    if (position == region_count || regions[host_order[position]].host != (uintptr_t)host) return -1;
    slot = host_order[position];
    guest = regions[slot].guest;
    /* A global given back below AUTOMATIC_START (a code mod's, whose object
     * failed to load) leaves its tokens to the next mod, not to the heap. */
    if (guest >= AUTOMATIC_BASE && guest < automatic_cursor &&
        !(guest < AUTOMATIC_START && (regions[slot].flags & MEMORIES_REGION_GLOBAL)))
        automatic_cursor = guest;
    if (regions[slot].flags & MEMORIES_REGION_MAPPING) withdraw_mapping_locked(guest);
    change_begin();
    memmove(host_order + position, host_order + position + 1, (region_count - position - 1) * sizeof(*host_order));
    position = guest_place(region_order, region_count, guest);
    memmove(region_order + position, region_order + position + 1, (region_count - position - 1) * sizeof(*region_order));
    --region_count;
    invalidate_region_pages();
    __atomic_store_n(&regions[slot].length, 0, __ATOMIC_RELEASE);
    regions[slot].host = 0;
    regions[slot].guest = 0;
    regions[slot].flags = 0;
    regions[slot].identity = 0;
    free_slots[(free_first + free_count) % REGION_LIMIT] = slot;
    ++free_count;
    change_end();
    return 0;
}
int GuestRuntime_UnregisterData(void *host)
{
    int result;
    pthread_mutex_lock(&registry_lock);
    result = unregister_data(host);
    pthread_mutex_unlock(&registry_lock);
    return result;
}
void *GuestRuntime_ReallocRegistered(void *host, size_t length)
{
    void *moved;
    volatile uintptr_t key = (uintptr_t)host;
    if (!GuestRuntime_IsBound()) return realloc(host, length);
    /* Held across realloc: the moment it frees the old block another thread can
     * be handed it, and the old region must be gone before that one registers. */
    pthread_mutex_lock(&registry_lock);
    moved = realloc(host, length);
    if (moved) {
        int slot;
        /* The old address is only a key, never read. Through a volatile, so
         * GCC 13's -Wuse-after-free cannot trace it to the freed block. */
        unregister_data((void *)key);
        slot = register_automatic(moved, length, 1);
        if (slot >= 0) mark_allocation(slot);
    }
    pthread_mutex_unlock(&registry_lock);
    return moved;
}
/* The registered region that holds the span; NULL for none. */
static void *find_region(uintptr_t address, size_t length, unsigned page)
{
    unsigned i;
    if (changing) {
        for (i = 0; i < slot_count; ++i) {
            const GuestRuntimeRegion *r = &regions[i];
            if (address >= r->guest && address - r->guest < r->length && length <= r->length - (address - r->guest))
                return (void *)(r->host + (address - r->guest));
        }
        return NULL;
    }
    /* Small regions can share a page. A sorted fallback stays logarithmic
     * instead of scanning every registered global on a candidate miss. */
    for (;;) {
        unsigned sequence = read_begin(), low = 0, high = __atomic_load_n(&region_count, __ATOMIC_ACQUIRE);
        uintptr_t found_host = 0;
        size_t found_length = 0;
        u32 found_guest = 0;
        while (low < high) {
            unsigned middle = low + (high - low) / 2;
            if (regions[region_order[middle]].guest <= address) low = middle + 1;
            else high = middle;
        }
        i = 0;
        if (low) {
            i = region_order[low - 1];
            found_host = regions[i].host;
            found_length = regions[i].length;
            found_guest = regions[i].guest;
        }
        if (read_changed(sequence)) continue;
        if (low) {
            size_t offset = address - found_guest;
            if (offset < found_length && length <= found_length - offset) {
                region_pages[page].index = i;
                region_pages[page].epoch = region_epoch;
                return (void *)(found_host + offset);
            }
        }
        return NULL;
    }
}
/* Out of line: the page-cache hit is on the path of every access, and a search
 * inline would have it spill registers. */
static __attribute__((noinline, cold)) void *resolve_miss(uintptr_t address, size_t length, unsigned page)
{
    void *host = find_region(address, length, page);
    if (!host) invalid("invalid guest data span", address, length);
    return host;
}
void *GuestRuntime_FindData(void *pointer, size_t length)
{
    uintptr_t address = guest_bits((uintptr_t)pointer);
    void *host;
    if (address > UINT32_MAX) return pointer;
    if (!GuestRuntime_ActiveMemory) return NULL;
    host = Memories_ResolveSpan(GuestRuntime_ActiveMemory, (u32)address, length, 1);
    if (host || address < EXTERNAL_BASE || address >= EXTERNAL_END) return host;
    return find_region(address, length, (unsigned)((address - EXTERNAL_BASE) >> REGION_PAGE_SHIFT));
}
void *GuestRuntime_ResolveData(void *pointer, size_t length)
{
    uintptr_t address = guest_bits((uintptr_t)pointer);
    void *host;
    /* Full-width host pointers already address native storage. */
    if (address > UINT32_MAX) return pointer;
    if (!GuestRuntime_ActiveMemory) invalid("memory context is unbound", address, length);
    host = Memories_ResolveSpan(GuestRuntime_ActiveMemory, (u32)address, length, 1);
    if (host) return host;
    if (address < EXTERNAL_BASE || address >= EXTERNAL_END)
        invalid("invalid guest data span", address, length);
    unsigned page = (address - EXTERNAL_BASE) >> REGION_PAGE_SHIFT;
    if (region_pages[page].epoch == region_epoch) {
        unsigned cached = region_pages[page].index;
        if (cached < __atomic_load_n(&slot_count, __ATOMIC_RELAXED)) {
            const GuestRuntimeRegion *r = &regions[cached];
            u32 base = __atomic_load_n(&r->guest, __ATOMIC_RELAXED);
            if (address >= base) {
                size_t offset = address - base, span = __atomic_load_n(&r->length, __ATOMIC_RELAXED);
                if (offset < span && length <= span - offset)
                    return (void *)(__atomic_load_n(&r->host, __ATOMIC_RELAXED) + offset);
            }
        }
    }
    return resolve_miss(address, length, page);
}
void *GuestRuntime_FindFunction(void *pointer)
{
    uintptr_t address = guest_bits((uintptr_t)pointer);
    u32 guest;
    unsigned i;
    if (address > UINT32_MAX) return pointer;
    guest = canonical((u32)address);
    if (function_resolver) {
        void *target = function_resolver(guest);
        if (target) return target;
    }
    for (i = 0; i < function_count; ++i)
        if (functions[i].guest == guest) return (void *)functions[i].host;
    return NULL;
}
void *GuestRuntime_ResolveFunction(void *pointer)
{
    void *host = GuestRuntime_FindFunction(pointer);
    if (!host) invalid("unknown guest function", guest_bits((uintptr_t)pointer), 0);
    return host;
}
unsigned GuestRuntime_Clear16(void *address, size_t count)
{
    unsigned changed = 0;
    if (count > SIZE_MAX / sizeof(u16)) invalid("invalid clear span", (uintptr_t)address, count);
    u16 *values = GuestRuntime_ResolveData(address, count * sizeof(u16));
    for (size_t i = 0; i < count; ++i) changed += values[i] != 0;
    memset(values, 0, count * sizeof(u16));
    return changed;
}
static uint32_t *resolve_ot_word(uint32_t guest, void *context)
{
    (void)context;
    return GuestRuntime_ResolveData((void *)(uintptr_t)guest, sizeof(uint32_t));
}
void GuestRuntime_FlattenOt(void *address, unsigned count, u32 end,
                            u32 *first_out, u32 *last_out, unsigned *nearest_out)
{
    MemoriesOtChain chain;
    int result;
    if (!count || count > 0x4000u) invalid("invalid ordering table span", (uintptr_t)address, count);
    u32 base = GuestRuntime_EncodePointer(address);
    const u32 *tags = GuestRuntime_ResolveData(address, (size_t)count * sizeof(u32));
    result = Memories_FlattenOtChain(tags, base, count, end, resolve_ot_word, NULL, &chain);
    if (result) invalid(result == -2 ? "cyclic ordering table" : "invalid ordering table span", base, count);
    *(u32 *)GuestRuntime_ResolveData(first_out, sizeof(u32)) = chain.first;
    *(u32 *)GuestRuntime_ResolveData(last_out, sizeof(u32)) = chain.last;
    *(unsigned *)GuestRuntime_ResolveData(nearest_out, sizeof(unsigned)) = chain.nearest;
}
u32 GuestRuntime_EncodePointer(void *pointer)
{
    uintptr_t host = guest_bits((uintptr_t)pointer);
    uintptr_t ram, scratch, found_host, found_length;
    u32 found_guest;
    if (host <= UINT32_MAX) return (u32)host;
    if (!GuestRuntime_ActiveMemory) invalid("memory context is unbound", host, 0);
    ram = (uintptr_t)GuestRuntime_ActiveMemory->ram;
    scratch = (uintptr_t)GuestRuntime_ActiveMemory->scratchpad;
    /* Prefer an address inside storage to another allocation's one-past.
     * Native globals may be adjacent while guest tokens are aligned apart.
     * RAM and scratchpad are also adjacent in MemoriesMemory. */
    if (host >= ram && host - ram < MEMORIES_RAM_SIZE) return MEMORIES_GUEST_RAM + (u32)(host - ram);
    if (host >= scratch && host - scratch < MEMORIES_SCRATCHPAD_SIZE) return MEMORIES_GUEST_SCRATCHPAD_RETAIL + (u32)(host - scratch);
    /* Model transforms and packet sorting repeatedly encode native pointers.
     * Searching every function and global here makes that cost grow with the
     * whole game, even though the pointer belongs to one small model arena. */
    unsigned low = 0, high = function_count;
    while (low < high) {
        unsigned middle = low + (high - low) / 2;
        if (functions[function_host_order[middle]].host < host) low = middle + 1;
        else high = middle;
    }
    if (low < function_count && functions[function_host_order[low]].host == host)
        return functions[function_host_order[low]].guest;
    for (;;) {
        unsigned sequence = __atomic_load_n(&registry_sequence, __ATOMIC_ACQUIRE);
        found_host = found_length = found_guest = 0;
        low = 0;
        /* The thread-local costs a call on Android: only when a change is on. */
        if ((sequence & 1) && changing) {
            for (unsigned slot = 0; slot < slot_count; ++slot) {
                const GuestRuntimeRegion *r = &regions[slot];
                if (host < r->host || !r->length || host - r->host > r->length) continue;
                if (host - r->host < r->length) return r->guest + (u32)(host - r->host);
                low = 1; /* one past it: last of all, below */
                found_host = r->host;
                found_length = r->length;
                found_guest = r->guest;
            }
            break;
        }
        if (sequence & 1) sequence = read_begin();
        high = __atomic_load_n(&region_count, __ATOMIC_ACQUIRE);
        while (low < high) {
            unsigned middle = low + (high - low) / 2;
            if (regions[host_order[middle]].host <= host) low = middle + 1;
            else high = middle;
        }
        if (low) {
            const GuestRuntimeRegion *r = &regions[host_order[low - 1]];
            found_host = r->host;
            found_length = r->length;
            found_guest = r->guest;
        }
        if (!read_changed(sequence)) break;
    }
    if (low && host - found_host < found_length) return found_guest + (u32)(host - found_host);
    /* Keep one-past encodings for legal pointer arithmetic only after all
     * containing regions and function entries have been considered. */
    if (host == ram + MEMORIES_RAM_SIZE) return MEMORIES_GUEST_RAM + MEMORIES_RAM_SIZE;
    if (host == scratch + MEMORIES_SCRATCHPAD_SIZE) return MEMORIES_GUEST_SCRATCHPAD_RETAIL + MEMORIES_SCRATCHPAD_SIZE;
    if (low && host - found_host == found_length) return found_guest + (u32)found_length;
    invalid("unregistered native pointer cannot fit guest storage", host, 0);
    return 0;
}
