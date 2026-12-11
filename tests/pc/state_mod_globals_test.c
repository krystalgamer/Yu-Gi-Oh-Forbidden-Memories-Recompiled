/* A code mod's variables keep their guest tokens from one process to the
 * next, whatever the guest heap held when the mod loaded (issue #567).
 *
 * A start state needs each variable at the token it had when the state was
 * made: the game's memory and heap hold those tokens as 32-bit words, and
 * nothing rewrites them. The game's own variables register before anything
 * else and always get the same ones. A mod's register when the mod loads,
 * after the settings, the mods' manifests and (for a play) the replay have
 * been read into guest heap, which is not the same in a play as in the
 * recording. Here the "recording" has one small heap block before its mod,
 * the "play" a different one: the mod's variables must come out at the same
 * tokens all the same, and the state must load (Prepare, Apply, payloads)
 * with the game's word that points at a mod's variable still pointing at it. */
#include "pc/guest/translated_state_memory.h"
#include "pc/guest/translated_runtime.h"
#include "pc/guest/state_io.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* No game beside the test: no symbol table, so states stay same-build
 * (translated_state_symbols.c). */
int Memories_SymbolTablePath(char *out, size_t size)
{
    if (out && size) out[0] = 0;
    return -1;
}

typedef struct Process {
    MemoriesMemory *ram;
    uint64_t game[2];       /* a game variable: saved and restored */
    uint64_t table[4];      /* a mod's variable */
    uint32_t counter;       /* another */
    const char *name;       /* a mod's constant */
    void *heap[2];
} Process;

/* As the game starts: its variables, guest heap of `before` bytes (the
 * settings, the manifests, a replay's files), the mod, then more heap. */
static void start(Process *p, size_t before)
{
    p->ram = calloc(1, sizeof(*p->ram));
    assert(p->ram && !GuestRuntime_Bind(p->ram));
    GuestRuntime_RegisterGlobal(p->game, sizeof(p->game), 1, MEMORIES_REGION_GAME);
    p->heap[0] = malloc(before);
    assert(p->heap[0]);
    GuestRuntime_RegisterAllocation(p->heap[0], before);
    /* MemoriesModRegisterGlobals, as ObjectLoader_Load calls it. */
    GuestRuntime_ModGlobals(1);
    GuestRuntime_RegisterGlobal(p->table, sizeof(p->table), 0x5101, 0);
    GuestRuntime_RegisterGlobal(&p->counter, sizeof(p->counter), 0x5102, 0);
    GuestRuntime_RegisterGlobal(&p->name, sizeof(p->name), 0x5103, MEMORIES_REGION_CONSTANT);
    GuestRuntime_ModGlobals(0);
    p->heap[1] = malloc(64);
    assert(p->heap[1]);
    GuestRuntime_RegisterAllocation(p->heap[1], 64);
}

static int registered(const void *host)
{
    for (unsigned i = 0; i < GuestRuntime_RegionCount(); ++i)
        if (GuestRuntime_Region(i)->host == (uintptr_t)host) return 1;
    return 0;
}

/* A heap block the state replaced was freed by Apply already. */
static void stop(Process *p)
{
    int keep[2] = {registered(p->heap[0]), registered(p->heap[1])};
    GuestRuntime_Reset();
    if (keep[0]) free(p->heap[0]);
    if (keep[1]) free(p->heap[1]);
    free(p->ram);
}

int main(void)
{
    Process recording = {0}, play = {0};
    MemoriesState save = {0, tmpfile(), NULL, 0}, load;
    MemoriesNativeMemoryState *pending;
    char why[160];
    uint8_t header[16] = {0}, *image;
    uint32_t table, counter, name;
    long size;
    assert(save.file);

    start(&recording, 48);
    table = GuestRuntime_EncodePointer(recording.table);
    counter = GuestRuntime_EncodePointer(&recording.counter);
    name = GuestRuntime_EncodePointer(&recording.name);
    /* The game holds a guest pointer to the mod's table, as a 32-bit word. */
    recording.game[0] = table + 8;
    recording.game[1] = 0x1234;
    Memories_StateWrite(&save, header, sizeof(header));
    assert(!Memories_NativeMemorySave(&save));
    size = ftell(save.file);
    assert(size > 16);
    image = malloc((size_t)size);
    assert(image);
    rewind(save.file);
    assert(fread(image, 1, (size_t)size, save.file) == (size_t)size);
    fclose(save.file);

    /* A new process (Bind starts the registry over), whose heap before the
     * mod differs: a play reads the replay first. */
    stop(&recording);
    start(&play, 4096);
    assert(GuestRuntime_EncodePointer(play.table) == table);
    assert(GuestRuntime_EncodePointer(&play.counter) == counter);
    assert(GuestRuntime_EncodePointer(&play.name) == name);

    load = (MemoriesState){1, NULL, image, (size_t)size};
    pending = Memories_NativeMemoryPrepare(&load, why, sizeof(why));
    if (!pending) fprintf(stderr, "refused: %s\n", why);
    assert(pending);
    assert(!Memories_NativeMemoryApply(pending));
    Memories_NativeMemoryRestorePayloads(pending, 0x100000000ull, 0x100000000ull, 0x1000);
    Memories_NativeMemoryFree(pending);
    assert(play.game[1] == 0x1234);
    assert((uint32_t)play.game[0] == table + 8);
    assert(GuestRuntime_ResolveData((void *)(uintptr_t)(uint32_t)play.game[0], 8) == (void *)&play.table[1]);

    /* A variable the mod gives back (an object that failed to load) leaves
     * its tokens to the next mod, not to the heap: the heap's next block
     * does not go there, and the same variable registered again gets the
     * same token. */
    assert(!GuestRuntime_UnregisterData(play.table));
    {
        void *block = malloc(sizeof(play.table));
        assert(block);
        GuestRuntime_RegisterAllocation(block, sizeof(play.table));
        assert(GuestRuntime_EncodePointer(block) != table);
        GuestRuntime_ModGlobals(1);
        GuestRuntime_RegisterGlobal(play.table, sizeof(play.table), 0x5101, 0);
        GuestRuntime_ModGlobals(0);
        assert(GuestRuntime_EncodePointer(play.table) == table);
        assert(!GuestRuntime_UnregisterData(block));
        free(block);
    }
    stop(&play);
    free(image);
    puts("Mod globals: the same tokens whatever the heap held before the mod, and a start state loads");
    return 0;
}
