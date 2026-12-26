/* A state load frees no block that only a static points at, in another
 * process (issue #573) or in the one that saved it (issue #590).
 *
 * A static of src/pc is not in a state: a load leaves it as it was. A block of
 * the guest heap is, by its token: a load moves each live block whose token a
 * saved block meets to another token (it freed them, until #590), unless it
 * is the same block, which it keeps and overwrites. A play from here began
 * with blocks the recording never had (the replay's hold on the settings,
 * 0x6100 bytes), so every later token moved and the load freed them all, the
 * window's menu layer among them, which GL went on reading. The units whose blocks only
 * their statics hold are host-heap units now (tools/pc/build_arm64.py): their
 * blocks are plain malloc's, never registered, and the guest heap after them
 * starts as the recording's did.
 *
 * Here the "recording" has a mod's settings block on the guest heap and a
 * picture on the host heap; a "play" as before #573 has the settings hold
 * on the guest heap before them, and its settings block is not given the
 * recording's values; a play as now has it on the host heap: the block is
 * kept in place, and the host blocks are untouched.
 *
 * Then one process: a token is used again once its block is freed, so a block
 * made after a save can be where one of the state's goes back (a 3D Monsters
 * fight's sounds, between two loads). */
#include "pc/guest/translated_state_memory.h"
#include "pc/guest/low_memory.h"
#include "pc/guest/translated_runtime.h"
#include "pc/guest/state_io.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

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

/* The words a load moves in what it restores, from `remap_from` (Memories_NativeMemoryRemapGuests). */
static uint32_t remap_from, remap_to;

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
    if (remap_from) Memories_NativeMemoryRemapGuests(pending, remap_from, remap_to, 16); /* as the card shop's, last */
    Memories_NativeMemoryFree(pending);
}

static uint32_t token_of(const void *host)
{
    for (unsigned i = 0; i < GuestRuntime_RegionCount(); ++i)
        if (GuestRuntime_Region(i)->host == (uintptr_t)host) return GuestRuntime_Region(i)->guest;
    return 0;
}

static unsigned char *block(size_t length, int value)
{
    unsigned char *made = malloc(length);
    assert(made);
    memset(made, value, length);
    GuestRuntime_RegisterAllocation(made, length);
    return made;
}

static int filled(const unsigned char *at, size_t length, int value)
{
    for (size_t i = 0; i < length; i++)
        if (at[i] != value) return 0;
    return 1;
}

static void drop(void *at)
{
    assert(!GuestRuntime_UnregisterData(at));
    free(at);
}

/* Loads in the process that saved. `length`: of the block a static holds,
 * made where the saved one was. */
static void same_process(size_t length)
{
    enum { SAVED = 4096 };
    Process p = {0};
    unsigned char *kept, *gone, *held, *back;
    uint32_t token;
    uint8_t *image, *second = NULL;
    long size, second_size = 0;
    unsigned regions;

    start(&p, 0, 0);
    kept = block(SAVED, 0x21);
    gone = block(SAVED, 0x22);
    token = token_of(gone);
    p.game[0] = (uintptr_t)gone;
    image = save(&p, &size);
    memset(kept, 0x31, SAVED);   /* the same allocation: the load writes the saved bytes over it */
    drop(gone);
    if (length > SAVED) {        /* room for it: the next saved block is gone too */
        drop(p.later);
        p.later = NULL;
    }
    held = block(length, 0x44);  /* a static's, never in the state */
    assert(token_of(held) == token);
    if (length == SAVED) {       /* a state of its own, with the static's block at that token */
        drop(p.later);
        p.later = NULL;
        p.game[0] = (uintptr_t)held;
        second = save(&p, &second_size);
    }

    load(image, size);
    assert(registered(held) && token_of(held) != token && filled(held, length, 0x44));
    assert(registered(kept) && filled(kept, SAVED, 0x21));
    back = (unsigned char *)(uintptr_t)p.game[0];   /* the game's pointer follows its own block */
    assert(back != held && token_of(back) == token && filled(back, SAVED, 0x22));

    /* The block that came back is the saved one: another load keeps it. */
    memset(back, 0x55, SAVED);
    regions = GuestRuntime_RegionCount();
    load(image, size);
    assert(GuestRuntime_RegionCount() == regions && (unsigned char *)(uintptr_t)p.game[0] == back);
    assert(filled(back, SAVED, 0x22) && filled(held, length, 0x44));

    /* The two states in turn: the static's block goes back to its token with
     * the bytes it had there, the other gives it up, and no copies pile up. */
    for (int turn = 0; second && turn < 6; turn++) {
        memset(held, 0x66, length);
        load(second, second_size);
        assert((unsigned char *)(uintptr_t)p.game[0] == held && token_of(held) == token);
        assert(filled(held, length, 0x44) && registered(back) && filled(back, SAVED, 0x22));
        if (!turn) regions = GuestRuntime_RegionCount();
        load(image, size);
        assert((unsigned char *)(uintptr_t)p.game[0] == back && token_of(back) == token);
        assert(filled(back, SAVED, 0x22) && token_of(held) != token && filled(held, length, 0x44));
        assert(GuestRuntime_RegionCount() == regions);
    }
    free(second);

    /* Its holder frees it as ever (twice freed, before: the sanitizers' case). */
    drop(held);
    drop(back);
    drop(kept);
    free(image);
    stop(&p);
}

static int untouched(const uint32_t *picture)
{
    for (size_t i = 0; i < PICTURE / sizeof(*picture); i++)
        if (picture[i] != 0x11111111u) return 0;
    return 1;
}

/* Another session's state, loaded again: the block it has is put back once,
 * and one a static made since, at its token with its length, is not it. */
static void other_process_again(void)
{
    enum { SAVED = 4096 };
    Process p = {0};
    unsigned char *saved, *held, *again;
    uint32_t token;
    uint8_t *image;
    long size;

    start(&p, 0, 0);
    saved = block(SAVED, 0x22);
    token = token_of(saved);
    p.game[0] = (uintptr_t)saved;
    image = save(&p, &size);
    GuestRuntime_Reset();
    memset(&p, 0, sizeof(p));
    start(&p, 0, 0);
    load(image, size);
    again = (unsigned char *)(uintptr_t)p.game[0];
    assert(token_of(again) == token && filled(again, SAVED, 0x22));
    drop(again);
    held = block(SAVED, 0x44);
    assert(token_of(held) == token);
    load(image, size);
    assert(registered(held) && token_of(held) != token && filled(held, SAVED, 0x44));
    assert(filled((unsigned char *)(uintptr_t)p.game[0], SAVED, 0x22));
    drop(held);
    free(image);
    stop(&p);
}

/* A state with both another session's block at a token and this session's own
 * one elsewhere, loaded while the own one is at that token: each has its own
 * block, never the same one for both (the load would abort). */
static void one_block_each(void)
{
    enum { SAVED = 4096 };
    Process p = {0};
    unsigned char *at, *held;
    uint32_t token;
    uint8_t *theirs, *other, *home, *both;
    long theirs_size, other_size, home_size, both_size;

    start(&p, 0, 0);
    at = block(SAVED, 0x22);
    token = token_of(at);
    p.game[0] = (uintptr_t)at;
    theirs = save(&p, &theirs_size);
    GuestRuntime_Reset();
    memset(&p, 0, sizeof(p));

    start(&p, 0, 0);
    at = block(SAVED, 0x33);
    assert(token_of(at) == token);
    p.game[0] = (uintptr_t)at;
    other = save(&p, &other_size);
    drop(p.later);
    drop(at);
    held = block(SAVED, 0x44);         /* before the first load, as a session's first blocks */
    assert(token_of(held) == token);
    p.game[0] = (uintptr_t)held;
    home = save(&p, &home_size);       /* `held` at the token */
    load(other, other_size);           /* it is moved */
    drop((void *)(uintptr_t)p.game[0]);
    load(theirs, theirs_size);         /* the other session's block is at the token */
    assert(token_of((void *)(uintptr_t)p.game[0]) == token && token_of(held) != token);
    both = save(&p, &both_size);
    at = (unsigned char *)(uintptr_t)p.game[0];
    load(home, home_size);             /* `held` goes back to it */
    assert(token_of(held) == token && registered(at));
    drop(at);
    load(both, both_size);
    at = (unsigned char *)(uintptr_t)p.game[0];
    assert(at != held && token_of(at) == token && filled(at, SAVED, 0x22));
    assert(registered(held) && token_of(held) != token && filled(held, SAVED, 0x44));
    free(theirs);
    free(other);
    free(home);
    free(both);
    stop(&p);
}

/* The session's blocks (GuestRuntime_SessionBlock: mods.c's): a load of this
 * process's state or another's leaves their bytes, wherever it puts them. */
static void session_blocks(void)
{
    enum { SAVED = 4096 };
    Process p = {0};
    unsigned char *ours, *games, *at;
    uint32_t token;
    uint8_t *theirs, *home, *moved;
    long theirs_size, home_size, moved_size;

    start(&p, 0, 0);
    ours = block(SAVED, 0x21);
    p.game[0] = (uintptr_t)ours;
    theirs = save(&p, &theirs_size);
    GuestRuntime_Reset();
    memset(&p, 0, sizeof(p));

    start(&p, 0, 0);
    ours = block(SAVED, 0x31);
    GuestRuntime_SessionBlock(ours);
    games = block(SAVED, 0x41);
    token = token_of(ours);
    p.game[0] = (uintptr_t)ours;
    load(theirs, theirs_size);         /* the same block of every session: kept in place */
    assert(p.game[0] == (uintptr_t)ours && token_of(ours) == token && filled(ours, SAVED, 0x31));

    home = save(&p, &home_size);
    memset(ours, 0x32, SAVED);
    memset(games, 0x42, SAVED);
    load(home, home_size);             /* its own state: the game's go back, it does not */
    assert(filled(ours, SAVED, 0x32) && filled(games, SAVED, 0x41));

    /* Out of another block's way, and back at its token: still the session's. */
    drop(ours);
    at = block(SAVED, 0x51);
    assert(token_of(at) == token);
    p.game[0] = (uintptr_t)at;
    moved = save(&p, &moved_size);
    drop(at);
    ours = block(SAVED, 0x33);
    GuestRuntime_SessionBlock(ours);
    assert(token_of(ours) == token);
    free(home);
    p.game[0] = (uintptr_t)ours;
    home = save(&p, &home_size);
    for (int turn = 0; turn < 3; turn++) {
        memset(ours, 0x34 + turn, SAVED);
        load(moved, moved_size);
        assert(token_of(ours) != token && filled(ours, SAVED, 0x34 + turn));
        load(home, home_size);
        assert(p.game[0] == (uintptr_t)ours && token_of(ours) == token && filled(ours, SAVED, 0x34 + turn));
    }
    free(theirs);
    free(home);
    free(moved);
    stop(&p);
}

/* What a load does not restore it does not write any other way either: the
 * card shop's text, moved or not, has its addresses changed in the game's
 * blocks only. */
static void remapped(void)
{
    enum { SAVED = 4096 };
    Process p = {0};
    uint32_t *ours, *games;
    uint8_t *image;
    long size;
#ifdef MEMORIES_LOW_MEMORY
    uint32_t *low = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(low != MAP_FAILED);
#endif

    start(&p, 0, 0);
    ours = (uint32_t *)block(SAVED, 0x31);
    GuestRuntime_SessionBlock(ours);
    games = (uint32_t *)block(SAVED, 0x41);
    ours[7] = games[7] = remap_from = 0xd0123450u;
#ifdef MEMORIES_LOW_MEMORY
    assert(!GuestRuntime_RegisterMapping(low, 65536, MEMORIES_LOW_MEMORY_BASE));
    low[7] = remap_from;
#endif
    image = save(&p, &size);
    for (int moved = 0; moved < 2; moved++) {
        remap_to = remap_from + (moved ? 0x1000 : 0);
        ours[7] = games[7] = 0x11223344u;
#ifdef MEMORIES_LOW_MEMORY
        low[7] = 0x11223344u;
#endif
        load(image, size);
        assert(games[7] == remap_to && ours[7] == 0x11223344u && ours[8] == 0x31313131u);
#ifdef MEMORIES_LOW_MEMORY
        assert(low[7] == 0x11223344u);
#endif
    }
    remap_from = 0;
    free(image);
#ifdef MEMORIES_LOW_MEMORY
    assert(!GuestRuntime_UnregisterData(low) && !munmap(low, 65536));
#endif
    stop(&p);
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

    /* Before #573: the hold on the guest heap. Every later token moved: the
     * saved blocks meet the play's hold and its mod's block, which settings.c
     * and mods[] still point at. Both are whole at other tokens, without the
     * recording's values. The host block is not touched. */
    start(&play, 1, 1);
    options = play.options;
    load(image, size);
    assert(registered(options) && options[0] == 0);
    assert(registered(play.hold) && filled(play.hold, HOLD, 0x5e));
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

    same_process(4096);   /* the saved block's own length: not taken for it */
    same_process(1000);   /* another */
    same_process(9000);   /* over the next saved block too */
    other_process_again();
    one_block_each();
    session_blocks();
    remapped();
    puts("Host heap: a load frees no block a static holds, from another process or from this one");
    return 0;
}
