/* A start state loaded in another process frees no block that only a static
 * of src/pc points at (issue #573).
 *
 * A static of src/pc is not in a state: a load leaves it as it was. A block of
 * the guest heap is, by its token: a load frees each live block whose token a
 * saved block meets, unless it is the same block (same token and length),
 * which it keeps and overwrites. A play from here began with blocks the
 * recording never had (the replay's hold on the settings, 0x6100 bytes), so
 * every later token moved and the load freed them all, the window's menu
 * layer among them, which GL went on reading. The units whose blocks only
 * their statics hold are host-heap units now (tools/pc/build_arm64.py): their
 * blocks are plain malloc's, never registered, and the guest heap after them
 * starts as the recording's did.
 *
 * Here the "recording" has a mod's settings block on the guest heap and a
 * picture on the host heap; a "play" as before the fix has the settings hold
 * on the guest heap before them, and loses its settings block; a play as now
 * has it on the host heap and loses nothing: the block is kept in place, and
 * the host blocks are untouched. */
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
    unsigned char *hold;    /* a replay's hold on the settings (settings.c), or NULL */
    int *options;           /* a mod's started settings, guest heap (as mods.c's were) */
    uint32_t *picture;      /* the menu layer (sdl.c): host heap, as a static holds it */
    void *later;            /* the recording's: what its session allocated after the start */
    int hold_on_guest_heap;
} Process;

enum { HOLD = 0x6100, OPTIONS = 92, PICTURE = 64 * 1024 };

static int registered(const void *host)
{
    for (unsigned i = 0; i < GuestRuntime_RegionCount(); ++i)
        if (GuestRuntime_Region(i)->host == (uintptr_t)host) return 1;
    return 0;
}

/* As the game starts: its variables, a play's hold (on the guest heap, or the
 * host's), the mods' blocks, the window's picture. */
static void start(Process *p, int hold, int hold_on_guest_heap)
{
    p->ram = calloc(1, sizeof(*p->ram));
    assert(p->ram && !GuestRuntime_Bind(p->ram));
    GuestRuntime_RegisterGlobal(p->game, sizeof(p->game), 1, MEMORIES_REGION_GAME);
    p->hold = NULL;
    p->later = NULL;
    p->hold_on_guest_heap = hold_on_guest_heap;
    if (hold) {
        p->hold = malloc(HOLD);
        assert(p->hold);
        memset(p->hold, 0x5e, HOLD);
        if (hold_on_guest_heap) GuestRuntime_RegisterAllocation(p->hold, HOLD);
    }
    p->options = malloc(OPTIONS);
    assert(p->options);
    GuestRuntime_RegisterAllocation(p->options, OPTIONS);
    memset(p->options, 0, OPTIONS);
    p->picture = malloc(PICTURE);   /* a host-heap unit's: not registered */
    assert(p->picture);
    memset(p->picture, 0x11, PICTURE);
}

/* A block the load freed is not freed again; the blocks the load made are
 * the registry's to drop with it (a test's leak). */
static void stop(Process *p)
{
    int hold = p->hold && (!p->hold_on_guest_heap || registered(p->hold));
    int options = registered(p->options), later = p->later && registered(p->later);
    GuestRuntime_Reset();
    if (hold) free(p->hold);
    if (options) free(p->options);
    if (later) free(p->later);
    free(p->picture);
    free(p->ram);
}

static uint8_t *save(Process *p, long *size)
{
    MemoriesState state = {0, tmpfile(), NULL, 0};
    uint8_t header[16] = {0}, *image;
    assert(state.file);
    /* What the recording's session allocated before it saved: blocks at the
     * tokens a play's mods blocks get when something comes before them. */
    p->later = malloc(HOLD * 2);
    assert(p->later);
    memset(p->later, 0x77, HOLD * 2);
    GuestRuntime_RegisterAllocation(p->later, HOLD * 2);
    p->options[0] = 100;   /* the recording's turn_speed */
    p->game[1] = 0x1234;
    Memories_StateWrite(&state, header, sizeof(header));
    assert(!Memories_NativeMemorySave(&state));
    *size = ftell(state.file);
    image = malloc((size_t)*size);
    assert(image);
    rewind(state.file);
    assert(fread(image, 1, (size_t)*size, state.file) == (size_t)*size);
    fclose(state.file);
    return image;
}

static void load(uint8_t *image, long size)
{
    MemoriesState state = {1, NULL, image, (size_t)size};
    MemoriesNativeMemoryState *pending;
    char why[160];
    pending = Memories_NativeMemoryPrepare(&state, why, sizeof(why));
    if (!pending) fprintf(stderr, "refused: %s\n", why);
    assert(pending);
    assert(!Memories_NativeMemoryApply(pending));
    Memories_NativeMemoryRestorePayloads(pending, 0x100000000ull, 0x100000000ull, 0x1000);
    Memories_NativeMemoryFree(pending);
}

static int untouched(const uint32_t *picture)
{
    for (size_t i = 0; i < PICTURE / sizeof(*picture); i++)
        if (picture[i] != 0x11111111u) return 0;
    return 1;
}

int main(void)
{
    Process recording = {0}, play = {0};
    uint8_t *image;
    long size;
    int *options;

    start(&recording, 0, 0);
    image = save(&recording, &size);
    stop(&recording);

    /* Before: the hold on the guest heap. Every later token moved: the saved
     * blocks meet the play's hold and its mod's block, and the load frees
     * both while settings.c and mods[] still point at them. The host block
     * is not touched. */
    start(&play, 1, 1);
    options = play.options;
    load(image, size);
    assert(!registered(options) && !registered(play.hold));
    assert(untouched(play.picture));
    stop(&play);

    /* Now: the hold on the host heap. The guest heap starts as the
     * recording's did, the mod's block is kept in place with the recording's
     * values, and nothing is freed. */
    start(&play, 1, 0);
    options = play.options;
    load(image, size);
    assert(registered(options) && play.options == options && options[0] == 100);
    assert(!registered(play.hold) && play.hold[0] == 0x5e && play.hold[HOLD - 1] == 0x5e);
    assert(untouched(play.picture));
    assert((uint32_t)play.game[1] == 0x1234);
    stop(&play);

    free(image);
    puts("Host heap: a start state from another process frees no block a static holds once the hold is off the guest heap");
    return 0;
}
