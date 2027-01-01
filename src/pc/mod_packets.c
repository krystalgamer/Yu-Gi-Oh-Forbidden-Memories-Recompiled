/* The mods' packet area (memory.h): where it is once a mod asked for it
 * (src/pc/mods, packet_area), and the frame's share of it handed out so far.
 * Its own unit, linked wherever the GPU's walker is (build_config.py's
 * common files). The fixed-address builds map it where the guest has it (guest/resolve.c resolves its addresses); the
 * translated ones anywhere, registered at that address. */
#include "memory.h"
#include "memory_map.h"
#include "pc/compat/mman.h"
#ifdef MEMORIES_TRANSLATED
#include "pc/guest/translated_runtime.h"
#endif
#include <string.h>

uint8_t *Memories_ModPacketBase;
uint32_t Memories_ModPacketPhysical, Memories_ModPacketSize;
static uint32_t used, aside; /* `aside`: the first of them, never handed out */

void Memories_SetModPackets(void *base, uint32_t physical, uint32_t size)
{
    Memories_ModPacketBase = base;
    Memories_ModPacketPhysical = physical;
    Memories_ModPacketSize = base ? size : 0;
    used = aside = 0;
}

/* `size` bytes for guest `address`: where the host has them, NULL when they cannot be had there. */
static void *map(uint32_t address, uint32_t size)
{
#ifdef MEMORIES_TRANSLATED
    /* A region with no flag: guest accesses reach it, and a state's region table leaves it out (translated_state_memory.c):
     * its used part is a chunk of its own (state_subsystems.c). */
    void *host = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (host == MAP_FAILED) return NULL;
    if (!GuestRuntime_RegisterData(host, size, address)) return host;
    munmap(host, size);
    return NULL;
#else
    void *wanted = (void *)(uintptr_t)address;
    void *got = Memories_MapFixed(wanted, size, PROT_READ | PROT_WRITE, MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return got == wanted ? got : NULL;
#endif
}

/* The largest area there is room for that has all of physical `from`..`to` in it (nothing asked for: from == to). */
static int map_over(uint32_t from, uint32_t to)
{
    uint32_t size, physical;
    for (size = MEMORIES_MOD_PACKETS_SIZE; size >= MEMORIES_MOD_PACKETS_STEP; size -= MEMORIES_MOD_PACKETS_STEP) {
        for (physical = MEMORIES_MOD_PACKETS_FIRST; physical + size <= MEMORIES_MOD_PACKETS_LAST; physical += MEMORIES_MOD_PACKETS_STEP) {
            void *base;
            if (from < to && (physical > from || physical + size < to)) continue;
            base = map(MEMORIES_GUEST_RAM + physical, size);
            if (!base) continue;
            Memories_SetModPackets(base, physical, size);
            return 1;
        }
    }
    return 0;
}

int Memories_MapModPackets(void)
{
    return Memories_ModPacketBase || map_over(0, 0);
}

int Memories_ReserveModPackets(uint32_t physical, uint32_t size)
{
    if (physical < MEMORIES_MOD_PACKETS_FIRST || physical >= MEMORIES_MOD_PACKETS_LAST ||
        size > MEMORIES_MOD_PACKETS_LAST - physical) return 0;
    if (!Memories_ModPacketBase && !map_over(physical, physical + size)) return 0;
    return physical >= Memories_ModPacketPhysical && physical - Memories_ModPacketPhysical <= Memories_ModPacketSize &&
           size <= Memories_ModPacketSize - (physical - Memories_ModPacketPhysical);
}

int Memories_RestoreModPackets(uint32_t physical, const void *bytes, uint32_t size)
{
    if (!Memories_ReserveModPackets(physical, size)) return 0;
    used = physical - Memories_ModPacketPhysical;
    memcpy(Memories_ModPacketBase + used, bytes, size);
    used += size;
    if (used < aside) used = aside;
    return 1;
}

/* `at` bytes into the area, as a pointer of the guest's. */
static void *pointer_to(uint32_t at)
{
#ifndef MEMORIES_TRANSLATED
    if (Memories_ModPacketBase != (uint8_t *)(uintptr_t)(MEMORIES_GUEST_RAM + Memories_ModPacketPhysical))
        return Memories_ModPacketBase + at; /* a test's own */
#endif
    return (void *)(uintptr_t)(MEMORIES_GUEST_RAM + Memories_ModPacketPhysical + at);
}

uint32_t Memories_SetAsideModPackets(uint32_t bytes)
{
    if (!Memories_MapModPackets() || Memories_ModPacketSize < MEMORIES_MOD_PACKETS_STEP || bytes > Memories_ModPacketSize - MEMORIES_MOD_PACKETS_STEP)
        return 0;
    aside = bytes;
    if (used < aside) used = aside;
    return Memories_ModPacketsAside();
}

uint32_t Memories_ModPacketsAside(void)
{
    return aside ? (uint32_t)(uintptr_t)pointer_to(0) : 0;
}

void *Memories_TakeModPackets(size_t bytes)
{
    const uint32_t at = used;
    bytes = (bytes + 3u) & ~(size_t)3u;
    if (!Memories_ModPacketBase || !bytes || bytes > Memories_ModPacketSize - used) return NULL;
    used += (uint32_t)bytes;
    return pointer_to(at);
}

void Memories_ModPacketsFrame(void)
{
    used = aside;
}

uint32_t Memories_ModPacketsUsed(void)
{
    return used;
}

void Memories_SetModPacketsUsed(uint32_t bytes)
{
    used = bytes;
}
