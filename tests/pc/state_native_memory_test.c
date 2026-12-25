#include "pc/guest/translated_state_memory.h"
#include "pc/guest/translated_runtime.h"
#include "pc/guest/state_io.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
/* The mods' packet area as the translated builds have it, over the system's
 * own mmap: its bytes anywhere, registered at the guest's address. */
#define MEMORIES_TRANSLATED
#define MEMORIES_TRANSLATED_MMAN_IMPLEMENTATION
#include "../../src/pc/mod_packets.c"

/* No game beside the test: no symbol table, so states stay same-build
 * (translated_state_symbols.c). */
int Memories_SymbolTablePath(char *out, size_t size)
{
    if (out && size) out[0] = 0;
    return -1;
}

/* Another process: no area, and `block` of 1 MiB registered at physical
 * `taken` (0: nothing is). */
static void other_process(MemoriesMemory *ram, void *block, uint32_t taken)
{
    if (Memories_ModPacketBase) munmap(Memories_ModPacketBase, Memories_ModPacketSize);
    Memories_SetModPackets(NULL, 0, 0);
    GuestRuntime_Reset();
    assert(!GuestRuntime_Bind(ram));
    if (taken) assert(!GuestRuntime_RegisterData(block, MEMORIES_MOD_PACKETS_STEP, MEMORIES_GUEST_RAM + taken));
}
/* A state never names the area: it loads in a process without one, with one,
 * and with one of another size or place that has room for the used part. */
static void packet_area(void)
{
    MemoriesMemory *ram = calloc(1, sizeof(*ram));
    void *block = malloc(MEMORIES_MOD_PACKETS_STEP);
    const uint32_t first = MEMORIES_MOD_PACKETS_FIRST;
    MemoriesStateMemory sink;
    MemoriesState load;
    MemoriesNativeMemoryState *pending;
    uint8_t header[16] = {0}, used_part[64];
    uint32_t used_size;
    char why[128];
    assert(ram && block);
    other_process(ram, NULL, 0);
    assert(Memories_MapModPackets() && Memories_ModPacketPhysical == first);
    void *packets = Memories_TakeModPackets(sizeof(used_part));
    assert((uintptr_t)packets == MEMORIES_GUEST_RAM + first);
    memset(GuestRuntime_ResolveData(packets, sizeof(used_part)), 0x5a, sizeof(used_part));
    used_size = Memories_ModPacketsUsed();
    memcpy(used_part, Memories_ModPacketBase, used_size);
    Memories_StateMemoryOpen(&sink, NULL, 0);
    Memories_StateWrite(&sink.state, header, sizeof(header));
    assert(!Memories_NativeMemorySave(&sink.state));
    load = (MemoriesState){1, NULL, sink.buffer, sink.used};
    /* With the area mapped, as the process that saved it. */
    assert((pending = Memories_NativeMemoryPrepare(&load, why, sizeof(why))));
    assert(!Memories_NativeMemoryApply(pending));
    Memories_NativeMemoryFree(pending);
    assert(GuestRuntime_ResolveData(packets, 4) == Memories_ModPacketBase);
    /* Without one. */
    other_process(ram, NULL, 0);
    assert((pending = Memories_NativeMemoryPrepare(&load, why, sizeof(why))));
    Memories_NativeMemoryFree(pending);
    /* The largest area there is room for is above the block, the state's
     * packets are below it: the area goes over them. */
    other_process(ram, block, first + 3 * MEMORIES_MOD_PACKETS_STEP);
    assert(Memories_ReserveModPackets(first, used_size));
    assert(Memories_ModPacketPhysical == first && Memories_ModPacketSize == 3 * MEMORIES_MOD_PACKETS_STEP);
    assert(!Memories_ModPacketsUsed());
    assert((pending = Memories_NativeMemoryPrepare(&load, why, sizeof(why))));
    assert(!Memories_NativeMemoryApply(pending));
    Memories_NativeMemoryFree(pending);
    assert(Memories_RestoreModPackets(first, used_part, used_size));
    assert(!memcmp(GuestRuntime_ResolveData(packets, used_size), used_part, used_size));
    assert(Memories_ModPacketsUsed() == used_size);
    /* Something else has the addresses: refused, before and after there is an
     * area elsewhere. */
    other_process(ram, block, first);
    assert(!Memories_ReserveModPackets(first, used_size) && !Memories_ModPacketBase);
    assert(Memories_MapModPackets() && Memories_ModPacketPhysical == first + MEMORIES_MOD_PACKETS_STEP);
    assert(!Memories_RestoreModPackets(first, used_part, used_size) && !Memories_ModPacketsUsed());
    other_process(ram, NULL, 0);
    GuestRuntime_Reset();
    free(sink.buffer); free(block); free(ram);
}

int main(void)
{
    MemoriesMemory *old_ram = calloc(1, sizeof(*old_ram)), *new_ram = calloc(1, sizeof(*new_ram));
    uint64_t old_global[6], new_global[6] = {0}, old_constant = 22, new_constant = 11;
    /* The last word is no region's: adjacent + 4 is then only the second
     * region's end, and not also the start of whatever the compiler puts
     * after the array, which a load takes such an address for. */
    uint64_t adjacent[5] = {0}, moved[2] = {0};
    uint64_t *heap = malloc(3 * sizeof(*heap));
    uint32_t heap_token;
    MemoriesState save = {0, tmpfile(), NULL, 0}, load;
    MemoriesNativeMemoryState *pending;
    char why[128];
    uint8_t header[16] = {0}, *image;
    long size;
    assert(old_ram && new_ram && heap && save.file);
    assert(!GuestRuntime_Bind(old_ram));
    GuestRuntime_RegisterGlobal(old_global, sizeof(old_global), 1, MEMORIES_REGION_GAME);
    GuestRuntime_RegisterGlobal(&old_constant, sizeof(old_constant), 2, MEMORIES_REGION_CONSTANT);
    GuestRuntime_RegisterGlobal(adjacent, 2 * sizeof(uint64_t), 3, MEMORIES_REGION_GAME);
    GuestRuntime_RegisterGlobal(adjacent + 2, 2 * sizeof(uint64_t), 4, MEMORIES_REGION_GAME);
    GuestRuntime_RegisterAllocation(heap, 3 * sizeof(*heap));
    heap_token = GuestRuntime_EncodePointer(heap);
    old_global[0] = (uintptr_t)heap;
    old_global[1] = 0x100000123ull;
    /* Guest text cursors can be one past the final byte. */
    old_global[2] = ((uint64_t)0x90000011u << 32) | 0x90000010u;
    old_global[3] = ((uint64_t)0x9000000fu << 32) | 0x90000000u;
    /* The second region stays put while its adjacent predecessor moves.
     * A pointer owned by the second must not become the first's endpoint. */
    old_global[4] = (uintptr_t)(adjacent + 2);
    old_global[5] = (uintptr_t)(adjacent + 4);
    heap[0] = 42;
    heap[1] = (uintptr_t)old_ram->ram + 32;
    heap[2] = (uintptr_t)(heap + 3);
    uint32_t *mapping = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(mapping != MAP_FAILED);
    assert(!GuestRuntime_RegisterMapping(mapping, 4096, 0x9ff00000u));
    mapping[17] = 0x12345678;
    Memories_StateWrite(&save, header, sizeof(header));
    assert(!Memories_NativeMemorySave(&save));
    size = ftell(save.file);
    assert(size > 16);
    image = malloc((size_t)size);
    assert(image);
    rewind(save.file);
    assert(fread(image, 1, (size_t)size, save.file) == (size_t)size);
    fclose(save.file);
    load = (MemoriesState){1, NULL, image, (size_t)size};
    /* Rebind to different storage, like a second process under ASLR. */
    assert(!GuestRuntime_Bind(new_ram));
    GuestRuntime_RegisterGlobal(new_global, sizeof(new_global), 1, MEMORIES_REGION_GAME);
    GuestRuntime_RegisterGlobal(&new_constant, sizeof(new_constant), 2, MEMORIES_REGION_CONSTANT);
    GuestRuntime_RegisterGlobal(moved, sizeof(moved), 3, MEMORIES_REGION_GAME);
    GuestRuntime_RegisterGlobal(adjacent + 2, 2 * sizeof(uint64_t), 4, MEMORIES_REGION_GAME);
    /* The running game may have split the saved heap span into smaller
     * allocations. Preflight replaces every overlapping owned span. */
    uint64_t *small = malloc(sizeof(*small)), *neighbor = malloc(sizeof(*neighbor));
    assert(small && neighbor);
    GuestRuntime_RegisterAllocation(small, sizeof(*small));
    GuestRuntime_RegisterAllocation(neighbor, sizeof(*neighbor));
    assert(GuestRuntime_EncodePointer(small) == heap_token);
    assert(GuestRuntime_EncodePointer(neighbor) < heap_token + 3 * sizeof(*heap));
    /* Restore over an existing mapping at the same guest address whose
     * length changed since the save. It must be unmapped, not heap-freed. */
    uint32_t *resized_mapping = mmap(NULL, 8192, PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(resized_mapping != MAP_FAILED);
    assert(!GuestRuntime_RegisterMapping(resized_mapping, 8192, 0x9ff00000u));
    resized_mapping[17] = 0xdeadbeef;
    pending = Memories_NativeMemoryPrepare(&load, why, sizeof(why));
    assert(pending);
    assert(!Memories_NativeMemoryApply(pending));
    Memories_NativeMemoryRemapGuests(pending, 0x90000000u, 0x91000000u, 16);
    Memories_NativeMemoryRestorePayloads(pending, 0x100000000ull, 0x120000000ull, 0x1000);
    assert(new_global[1] == 0x120000123ull);
    assert(new_constant == 11);
    assert(new_global[4] == (uintptr_t)(adjacent + 2));
    assert(new_global[5] == (uintptr_t)(adjacent + 4));
    assert(new_global[2] == (((uint64_t)0x90000011u << 32) | 0x91000010u));
    assert(new_global[3] == (((uint64_t)0x9100000fu << 32) | 0x91000000u));
    assert(new_global[0] != (uintptr_t)heap);
    assert(GuestRuntime_EncodePointer((void *)(uintptr_t)new_global[0]) == heap_token);
    assert(((uint64_t *)(uintptr_t)new_global[0])[0] == 42);
    assert(((uint64_t *)(uintptr_t)new_global[0])[1] == (uintptr_t)new_ram->ram + 32);
    assert(((uint64_t *)(uintptr_t)new_global[0])[2] == new_global[0] + 3 * sizeof(*heap));
    uint32_t *restored_mapping = GuestRuntime_ResolveData((void *)(uintptr_t)0x9ff00000u, 4096);
    assert(restored_mapping != mapping && restored_mapping[17] == 0x12345678);
    /* The load made that mapping (this process's own had another length): the
     * first fixed map of its address and length takes it with the state's
     * bytes, as a code mod's arena does after a load in a new process (issue
     * #567); another length or a second take does not. */
    assert(!GuestRuntime_ClaimMapping(0x9ff00000u, 8192));
    assert(GuestRuntime_ClaimMapping(0x9ff00000u, 4096) == restored_mapping && restored_mapping[17] == 0x12345678);
    assert(!GuestRuntime_ClaimMapping(0x9ff00000u, 4096));
    /* An offer goes with its mapping's region: unregistered (an unmap, or a
     * later load that freed it), another mapping registered at the address
     * is not handed out. */
    GuestRuntime_OfferMapping(0x9ff00000u, 4096);
    assert(!GuestRuntime_UnregisterData(restored_mapping));
    assert(!GuestRuntime_RegisterMapping(restored_mapping, 4096, 0x9ff00000u));
    restored_mapping[17] = 7;
    assert(!GuestRuntime_ClaimMapping(0x9ff00000u, 4096) && restored_mapping[17] == 7);
    Memories_NativeMemoryFree(pending);
    /* A state from before the format is refused, naming why. */
    {
        size_t length = 0;
        uint8_t *chunk = (uint8_t *)Memories_StateFindChunk(&load, "arm64-regions", &length);
        unsigned count;
        uint64_t format, none = 0;
        size_t at;
        assert(chunk);
        memcpy(&count, chunk, sizeof(count));
        at = sizeof(count) + (count - 1) * (3 * sizeof(uint64_t) + 2 * sizeof(uint32_t)) + 2 * sizeof(uint64_t);
        memcpy(&format, chunk + at, sizeof(format));
        assert(format == MEMORIES_STATE_REGIONS_FORMAT);
        memcpy(chunk + at, &none, sizeof(none));
        assert(!Memories_NativeMemoryPrepare(&load, why, sizeof(why)) && strstr(why, "older build"));
        memcpy(chunk + at, &format, sizeof(format));
    }
    /* Invalid containers are rejected before modifying running storage. */
    load.image_size--;
    assert(!Memories_NativeMemoryPrepare(&load, why, sizeof(why)));
    assert(new_global[1] == 0x120000123ull);
    free((void *)(uintptr_t)new_global[0]);
    assert(!munmap(mapping, 4096) && !munmap(restored_mapping, 4096));
    GuestRuntime_Reset();
    packet_area();
    free(image); free(heap); free(old_ram); free(new_ram);
    puts("Native state memory: stable tokens, heap recreation, ASLR fixups, constants, preflight rejection and the mods' packet area passed");
    return 0;
}
