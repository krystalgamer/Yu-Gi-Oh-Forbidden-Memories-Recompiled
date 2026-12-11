#ifndef MEMORIES_STATE_IO_H
#define MEMORIES_STATE_IO_H
#include "state.h"
#include <stdio.h>

struct MemoriesState {
    int loading;
    FILE *file;              /* saving to a file */
    const uint8_t *image;    /* loading: the whole file */
    size_t image_size;
};

/* A state saved into memory, not to a file: a MemoriesState (the first member:
 * pass &sink.state to what writes it) that Memories_StateWrite appends to
 * `buffer`, grown by realloc. MemoriesState itself is as it was (mods are
 * compiled against it); this is told from a file's by its `image`, which is
 * what Memories_StateMemoryOpen sets. A growth that fails is remembered in
 * `failed` and the writes after it are dropped; the buffer then holds a part. */
typedef struct MemoriesStateMemory {
    MemoriesState state;
    uint8_t *buffer;
    size_t used, capacity;
    int failed;
} MemoriesStateMemory;
/* Start a sink: empty, writing into `buffer` of `capacity` bytes (NULL, 0: its own). */
void Memories_StateMemoryOpen(MemoriesStateMemory *sink, uint8_t *buffer, size_t capacity);
/* 1 when `state` is a memory sink that ran out of memory. */
int Memories_StateMemoryFailed(const MemoriesState *state);

/* Architecture-independent YFMSTATE tagged chunks. The first 16 bytes
 * belong to the header; both backends validate their version themselves. */
void Memories_StateWrite(MemoriesState *state, const void *data, size_t size);
const uint8_t *Memories_StateFindChunk(const MemoriesState *state, const char *tag, size_t *size);
/* Optional integrity footer for new backends; legacy files stay unchanged. */
int Memories_StateSeal(MemoriesState *state);
int Memories_StateIntegrity(const MemoriesState *state);
#endif
