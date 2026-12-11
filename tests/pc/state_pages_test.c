#include "pc/guest/state_pages.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* States in memory (state_pages.h): the bytes come back as they went in,
 * unchanged pages are shared and counted once, a chunk that grows does not
 * move the pages of the chunks after it, and running out of memory drops the
 * image and leaves the store as it was. */

/* An image the way a state file lays it out (state_io.h): 16 bytes of header,
 * then chunks of a 16-byte tag, a 32-bit length and the payload. */
typedef struct Builder {
    uint8_t *data;
    size_t used;
} Builder;

static void put(Builder *builder, const void *bytes, size_t size)
{
    builder->data = realloc(builder->data, builder->used + size + 1);
    assert(builder->data);
    memcpy(builder->data + builder->used, bytes, size);
    builder->used += size;
}

static void chunk(Builder *builder, const char *tag, size_t size, uint8_t seed)
{
    char padded[16] = {0};
    uint32_t length = (uint32_t)size;
    size_t i;
    uint8_t *payload = malloc(size + 1);
    assert(payload);
    for (i = 0; i < size; i++) payload[i] = (uint8_t)(seed + i * 7 + i / 251);
    strncpy(padded, tag, 15);
    put(builder, padded, 16);
    put(builder, &length, 4);
    put(builder, payload, size);
    free(payload);
}

static void header(Builder *builder)
{
    uint32_t words[2] = {3, 0x1234};
    put(builder, "YFMSTATE", 8);
    put(builder, words, 8);
}

/* A state of three chunks with the "variable" chunk of `variable` bytes. */
static Builder make(size_t variable, uint8_t seed)
{
    Builder builder = {NULL, 0};
    header(&builder);
    chunk(&builder, "memory", 3 * STATE_PAGE_SIZE + 100, 1);
    chunk(&builder, "variable", variable, seed);
    chunk(&builder, "empty", 0, 0);
    chunk(&builder, "stack", 5000, 9);
    return builder;
}

static void check_back(const StateImage *image, const Builder *builder)
{
    uint8_t *out = malloc(builder->used + 8);
    assert(out);
    assert(StateImage_Size(image) == builder->used);
    assert(StatePages_Assemble(image, out, builder->used) == builder->used);
    assert(!memcmp(out, builder->data, builder->used));
    if (builder->used) assert(StatePages_Assemble(image, out, builder->used - 1) == 0);
    free(out);
}

/* An allocator that fails after `allowed` allocations, and counts what is
 * allocated and not yet freed. */
static long live;
static long allowed = -1;
static void *counting_allocate(size_t size)
{
    void *memory;
    if (allowed == 0) return NULL;
    if (allowed > 0) allowed--;
    memory = malloc(size);
    if (memory) live++;
    return memory;
}
static void counting_release(void *memory)
{
    if (memory) live--;
    free(memory);
}

int main(void)
{
    StatePages *store;
    Builder first, second, odd;
    StateImage *a, *b, *c;
    size_t pages, shared, unique_a, unique_two;
    uint8_t *edited;

    StatePages_SetAllocator(counting_allocate, counting_release);
    store = StatePages_Create();
    assert(store && live == 1);

    /* One image alone: every page is its own, the bytes come back. */
    first = make(10000, 5);
    a = StatePages_Add(store, first.data, first.used, NULL);
    assert(a);
    check_back(a, &first);
    StateImage_Pages(a, &pages, &shared);
    /* memory: 4 pages (the last short), variable: 3, empty: 0, stack: 2 */
    assert(pages == 4 + 3 + 0 + 2 && shared == 0);
    assert(StatePages_UniqueBytes(store) == (3 * STATE_PAGE_SIZE + 100) + 10000 + 5000);
    assert(StatePages_Images(store) == 1 && StatePages_Dropped(store) == 0);
    unique_a = StatePages_UniqueBytes(store);

    /* The same bytes again: nothing new is kept. */
    b = StatePages_Add(store, first.data, first.used, a);
    assert(b);
    StateImage_Pages(b, &pages, &shared);
    assert(pages == 9 && shared == 9 && StatePages_UniqueBytes(store) == unique_a);
    check_back(b, &first);

    /* One byte of one page changes, and the "variable" chunk grows by two
     * pages: its first pages are still shared, and the chunk after it (the
     * stack) is, though it now sits 8 KiB further on. */
    second = make(10000 + 2 * STATE_PAGE_SIZE, 5);
    memcpy(second.data + 16 + 20 + 100, "X", 1); /* the "memory" chunk's first page */
    assert(second.data[16 + 20 + 100] == 'X');
    c = StatePages_Add(store, second.data, second.used, b);
    assert(c);
    StateImage_Pages(c, &pages, &shared);
    /* the 4 memory pages: 1 changed; variable: 5 pages, of which the first two are
     * the first image's (its page 2 was short, 1808 bytes, and is a full one now);
     * stack: 2 shared */
    assert(pages == 4 + 5 + 2);
    assert(shared == 3 + 2 + 2);
    unique_two = StatePages_UniqueBytes(store);
    /* new: the edited page, and the variable chunk's pages 2 and 3 (full now) and 4 (short) */
    assert(unique_two == unique_a + 3 * STATE_PAGE_SIZE + 1808);
    check_back(c, &second);
    check_back(a, &first);

    /* Letting the first two go keeps what the third holds, and nothing else. */
    StatePages_Release(store, a);
    check_back(c, &second);
    StatePages_Release(store, b);
    check_back(c, &second);
    assert(StatePages_Images(store) == 1);
    assert(StatePages_UniqueBytes(store) == (3 * STATE_PAGE_SIZE + 100) + 10000 + 2 * STATE_PAGE_SIZE + 5000);
    StatePages_Release(store, c);
    assert(StatePages_Images(store) == 0 && StatePages_UniqueBytes(store) == 0 && StatePages_OverheadBytes(store) == 0);
    assert(live == 1); /* the store alone */

    /* Not a state, or part of one: the bytes still come back. */
    {
        uint8_t tiny[5] = {1, 2, 3, 4, 5};
        Builder cut = make(300, 2);
        Builder none = {NULL, 0};
        StateImage *image;
        image = StatePages_Add(store, tiny, sizeof(tiny), NULL);
        assert(image);
        none.data = tiny;
        none.used = sizeof(tiny);
        check_back(image, &none);
        StatePages_Release(store, image);
        image = StatePages_Add(store, tiny, 0, NULL);
        assert(image && StateImage_Size(image) == 0);
        StatePages_Release(store, image);
        /* a chunk whose length runs past the end, and a stray tail */
        cut.used -= 10;
        image = StatePages_Add(store, cut.data, cut.used, NULL);
        assert(image);
        check_back(image, &cut);
        StatePages_Release(store, image);
        put(&cut, "tail", 4);
        image = StatePages_Add(store, cut.data, cut.used, NULL);
        assert(image);
        check_back(image, &cut);
        StatePages_Release(store, image);
        free(cut.data);
    }
    assert(StatePages_UniqueBytes(store) == 0 && StatePages_OverheadBytes(store) == 0 && live == 1);

    /* A state with another set of chunks finds its pages by tag. */
    odd.data = NULL;
    odd.used = 0;
    header(&odd);
    chunk(&odd, "stack", 5000, 9);
    chunk(&odd, "memory", 3 * STATE_PAGE_SIZE + 100, 1);
    a = StatePages_Add(store, first.data, first.used, NULL);
    b = StatePages_Add(store, odd.data, odd.used, a);
    assert(a && b);
    StateImage_Pages(b, &pages, &shared);
    assert(pages == 6 && shared == 6);
    check_back(b, &odd);
    StatePages_Release(store, a);
    StatePages_Release(store, b);

    /* Running out of memory: at every allocation of an image's way in, the
     * image is dropped, said so, and the store (and the image it follows) is
     * as it was; no allocation is left behind. */
    a = StatePages_Add(store, first.data, first.used, NULL);
    assert(a);
    {
        long before_live = live;
        size_t before_unique = StatePages_UniqueBytes(store), before_overhead = StatePages_OverheadBytes(store);
        unsigned dropped = StatePages_Dropped(store);
        long failures = 0, budget;
        for (budget = 0;; budget++) {
            allowed = budget; /* the allocator counts it down */
            c = StatePages_Add(store, second.data, second.used, a);
            if (c) {
                allowed = -1;
                assert(budget > 5); /* the failing ones came first */
                check_back(c, &second);
                StatePages_Release(store, c);
                break;
            }
            failures++;
            assert(StatePages_Dropped(store) == dropped + (unsigned)failures);
            assert(live == before_live && StatePages_UniqueBytes(store) == before_unique &&
                   StatePages_OverheadBytes(store) == before_overhead && StatePages_Images(store) == 1);
            check_back(a, &first);
        }
        assert(failures > 5);
        assert(live == before_live && StatePages_UniqueBytes(store) == before_unique);
    }
    StatePages_Release(store, a);
    assert(StatePages_Images(store) == 0 && StatePages_UniqueBytes(store) == 0 && StatePages_OverheadBytes(store) == 0);
    assert(live == 1);

    /* A big state, 8 MiB, to the page: the pass is the same. */
    edited = malloc((8u << 20) + 256);
    assert(edited);
    {
        size_t i;
        Builder big = {NULL, 0};
        header(&big);
        for (i = 0; i < 4; i++) chunk(&big, "block", 2u << 20, (uint8_t)i);
        a = StatePages_Add(store, big.data, big.used, NULL);
        assert(a);
        big.data[big.used - 1] ^= 1;
        b = StatePages_Add(store, big.data, big.used, a);
        assert(b);
        StateImage_Pages(b, &pages, &shared);
        assert(pages == 4 * 512 && shared == pages - 1);
        assert(StatePages_Assemble(b, edited, (8u << 20) + 256) == big.used);
        assert(!memcmp(edited, big.data, big.used));
        StatePages_Release(store, a);
        StatePages_Release(store, b);
        free(big.data);
    }
    free(edited);
    free(first.data);
    free(second.data);
    free(odd.data);
    StatePages_Destroy(store);
    assert(live == 0);
    StatePages_SetAllocator(NULL, NULL);
    puts("State pages: round trip, sharing, tag lookup, odd images and allocation failure passed");
    return 0;
}
