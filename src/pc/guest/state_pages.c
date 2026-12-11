/* Save states in memory, sharing what did not change (state_pages.h). */
#include "state_pages.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Page {
    uint32_t refs;   /* the images holding it */
    uint32_t length; /* STATE_PAGE_SIZE, or less for the last page of a chunk */
    uint8_t data[];
} Page;

typedef struct Chunk {
    char tag[16];
    uint32_t length; /* the payload's bytes, its own 20-byte header not counted */
    size_t count;    /* pages, ceil(length / STATE_PAGE_SIZE) */
    Page **pages;
} Chunk;

struct StateImage {
    size_t size;      /* the image's bytes */
    size_t head_size; /* the first 16 bytes (YFMSTATE, the version, the build): kept as they are */
    uint8_t head[16];
    size_t chunk_count;
    Chunk *chunks;
    size_t tail_size; /* what follows the last whole chunk: nothing in a state, but any bytes must come back */
    uint8_t *tail;
    size_t pages, shared;
};

struct StatePages {
    size_t unique, overhead, images;
    unsigned dropped;
};

static void *(*allocate)(size_t) = malloc;
static void (*release)(void *) = free;

void StatePages_SetAllocator(void *(*allocator)(size_t), void (*releaser)(void *))
{
    allocate = allocator ? allocator : malloc;
    release = releaser ? releaser : free;
}

StatePages *StatePages_Create(void)
{
    StatePages *store = allocate(sizeof(*store));
    if (store) memset(store, 0, sizeof(*store));
    return store;
}

/* Zeroed, so that a half-made image can be freed by the same code. */
static void *zeroed(size_t size)
{
    void *memory = allocate(size);
    if (memory) memset(memory, 0, size);
    return memory;
}

/* Drop the image's hold on its pages and free what is left of it, however
 * far it was made (the tables are zeroed first, so a NULL is a part not made). */
static void discard(StatePages *store, StateImage *image)
{
    size_t i, j;
    for (i = 0; i < image->chunk_count; i++) {
        Chunk *chunk = &image->chunks[i];
        for (j = 0; chunk->pages && j < chunk->count; j++) {
            Page *page = chunk->pages[j];
            if (!page || --page->refs) continue;
            store->unique -= page->length;
            store->overhead -= sizeof(Page);
            release(page);
        }
        if (chunk->pages) {
            store->overhead -= chunk->count * sizeof(Page *);
            release(chunk->pages);
        }
    }
    if (image->chunks) {
        store->overhead -= image->chunk_count * sizeof(Chunk);
        release(image->chunks);
    }
    if (image->tail) {
        store->overhead -= image->tail_size;
        release(image->tail);
    }
    store->overhead -= sizeof(*image);
    release(image);
}

StateImage *StatePages_Add(StatePages *store, const uint8_t *data, size_t size, const StateImage *previous)
{
    StateImage *image;
    size_t at, count = 0, i, j;
    if (!store || (size && !data)) return NULL;
    image = zeroed(sizeof(*image));
    if (!image) goto dropped;
    store->overhead += sizeof(*image);
    image->size = size;
    image->head_size = size < sizeof(image->head) ? size : sizeof(image->head);
    if (image->head_size) memcpy(image->head, data, image->head_size);
    at = image->head_size;
    /* The chunks: a 16-byte tag, a 32-bit length, the payload. */
    if (size >= sizeof(image->head)) {
        while (size - at >= 20) {
            uint32_t length;
            memcpy(&length, data + at + 16, 4);
            if (length > size - at - 20) break;
            count++;
            at += 20 + (size_t)length;
        }
    }
    image->tail_size = size - at;
    if (count) {
        image->chunks = zeroed(count * sizeof(Chunk));
        if (!image->chunks) goto failed;
        image->chunk_count = count;
        store->overhead += count * sizeof(Chunk);
    }
    if (image->tail_size) {
        image->tail = allocate(image->tail_size);
        if (!image->tail) goto failed;
        store->overhead += image->tail_size;
        memcpy(image->tail, data + at, image->tail_size);
    }
    at = image->head_size;
    for (i = 0; i < count; i++) {
        Chunk *chunk = &image->chunks[i];
        const Chunk *before = NULL;
        uint32_t length;
        memcpy(chunk->tag, data + at, 16);
        memcpy(&length, data + at + 16, 4);
        chunk->length = length;
        at += 20;
        if (previous && previous->chunk_count) {
            /* Usually the same place; a state with another set of chunks (a
             * mod that came or went) finds its chunk by its tag. */
            size_t guess = i < previous->chunk_count ? i : 0;
            if (!memcmp(previous->chunks[guess].tag, chunk->tag, 16)) before = &previous->chunks[guess];
            for (j = 0; !before && j < previous->chunk_count; j++)
                if (!memcmp(previous->chunks[j].tag, chunk->tag, 16)) before = &previous->chunks[j];
        }
        if (length) {
            size_t pages = ((size_t)length + STATE_PAGE_SIZE - 1) / STATE_PAGE_SIZE;
            chunk->pages = zeroed(pages * sizeof(Page *));
            if (!chunk->pages) goto failed;
            chunk->count = pages;
            store->overhead += pages * sizeof(Page *);
            for (j = 0; j < pages; j++) {
                size_t offset = j * STATE_PAGE_SIZE, bytes = length - offset < STATE_PAGE_SIZE ? length - offset : STATE_PAGE_SIZE;
                Page *page = before && j < before->count ? before->pages[j] : NULL;
                if (page && page->length == bytes && !memcmp(page->data, data + at + offset, bytes)) {
                    page->refs++;
                    image->shared++;
                } else {
                    page = allocate(sizeof(Page) + bytes);
                    if (!page) goto failed;
                    page->refs = 1;
                    page->length = (uint32_t)bytes;
                    memcpy(page->data, data + at + offset, bytes);
                    store->unique += bytes;
                    store->overhead += sizeof(Page);
                }
                chunk->pages[j] = page;
                image->pages++;
            }
        }
        at += length;
    }
    store->images++;
    return image;
failed:
    if (image) discard(store, image);
dropped:
    store->dropped++;
    fprintf(stderr, "memories-pc: state pages: out of memory keeping a %lu-byte state; it is dropped (%lu images, %lu bytes kept)\n",
            (unsigned long)size, (unsigned long)store->images, (unsigned long)store->unique);
    return NULL;
}

void StatePages_Release(StatePages *store, StateImage *image)
{
    if (!store || !image) return;
    discard(store, image);
    store->images--;
}

size_t StatePages_Assemble(const StateImage *image, uint8_t *out, size_t capacity)
{
    size_t at = 0, i, j;
    if (!image || (image->size && !out) || capacity < image->size) return 0;
    if (image->head_size) memcpy(out, image->head, image->head_size);
    at = image->head_size;
    for (i = 0; i < image->chunk_count; i++) {
        const Chunk *chunk = &image->chunks[i];
        memcpy(out + at, chunk->tag, 16);
        memcpy(out + at + 16, &chunk->length, 4);
        at += 20;
        for (j = 0; j < chunk->count; j++) {
            memcpy(out + at, chunk->pages[j]->data, chunk->pages[j]->length);
            at += chunk->pages[j]->length;
        }
    }
    if (image->tail_size) memcpy(out + at, image->tail, image->tail_size);
    return image->size;
}

size_t StatePages_AssembleInto(const StateImage *image, uint8_t **buffer, size_t *capacity)
{
    if (!image || !buffer || !capacity) return 0;
    if (*capacity < image->size) {
        uint8_t *grown = realloc(*buffer, image->size ? image->size : 1);
        if (!grown) return 0;
        *buffer = grown;
        *capacity = image->size;
    }
    return StatePages_Assemble(image, *buffer, *capacity);
}

size_t StateImage_Size(const StateImage *image) { return image ? image->size : 0; }

void StateImage_Pages(const StateImage *image, size_t *pages, size_t *shared)
{
    if (pages) *pages = image ? image->pages : 0;
    if (shared) *shared = image ? image->shared : 0;
}

size_t StatePages_UniqueBytes(const StatePages *store) { return store ? store->unique : 0; }
size_t StatePages_OverheadBytes(const StatePages *store) { return store ? store->overhead : 0; }
size_t StatePages_Images(const StatePages *store) { return store ? store->images : 0; }
unsigned StatePages_Dropped(const StatePages *store) { return store ? store->dropped : 0; }

void StatePages_Destroy(StatePages *store)
{
    /* The images are the holder's to release (state_pages.h): a store destroyed
     * with images in it leaks theirs. */
    if (store) release(store);
}
