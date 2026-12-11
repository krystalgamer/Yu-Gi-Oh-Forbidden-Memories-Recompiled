#ifndef MEMORIES_PC_GUEST_STATE_PAGES_H
#define MEMORIES_PC_GUEST_STATE_PAGES_H
/* Save states kept in memory, cheaply: the images of several states in a row
 * share what did not change between them (the seek of a replay keeps one
 * every few seconds, and most of a state is the same one to the next).
 *
 * An image (the bytes a state file holds: Memories_StateSaveToMemory) is cut
 * into its chunks (state_io.h), each chunk into pages of STATE_PAGE_SIZE
 * bytes, keyed by (tag, page index). A page equal to the page of the same key
 * of the image it is added after (`previous`) is not copied but shared, with
 * a count of who holds it; the last page of a chunk is short. A chunk that
 * changes size does not move the pages of the chunks after it, which is why it
 * is per chunk and not over the whole image. Bytes that are not chunks (a
 * truncated image's end) are kept as they are, so that any bytes come back
 * the same: only a state is shared well.
 *
 * Nothing here knows the game: it takes and gives bytes (tests/pc/
 * state_pages_test.c). The caller makes and thins the ring (replays.md). */
#include <stddef.h>
#include <stdint.h>

#define STATE_PAGE_SIZE 4096u

typedef struct StatePages StatePages;
typedef struct StateImage StateImage;

/* A store of images. Its numbers are of the pages in it: UniqueBytes are the
 * bytes of the distinct pages, which is what a budget counts; OverheadBytes
 * are the headers and tables around them. */
StatePages *StatePages_Create(void);
/* Frees the store. Its images are released first: it does not list them. */
void StatePages_Destroy(StatePages *store);

/* Keep an image: `data`, `size` bytes (copied). `previous` is the image kept
 * just before, whose pages this one shares when equal; NULL shares nothing.
 * Returns NULL, and says so on stderr, when memory runs out: nothing of the
 * image is kept, and the store is as it was (the image is dropped). */
StateImage *StatePages_Add(StatePages *store, const uint8_t *data, size_t size, const StateImage *previous);
/* Forget an image: the pages nobody else holds are freed. */
void StatePages_Release(StatePages *store, StateImage *image);

/* The image's bytes, whole, into `out` (capacity bytes, at least
 * StateImage_Size). Returns StateImage_Size, or 0 when `capacity` is short. */
size_t StatePages_Assemble(const StateImage *image, uint8_t *out, size_t capacity);
/* The same into a buffer this keeps: *buffer (malloc'd here, NULL at first)
 * and its *capacity grow to fit. Returns StateImage_Size, or 0 when the
 * buffer cannot grow (it is as it was). */
size_t StatePages_AssembleInto(const StateImage *image, uint8_t **buffer, size_t *capacity);

size_t StateImage_Size(const StateImage *image);
/* The pages of the image (the short ones too), and how many of them were
 * shared with `previous` when it was added instead of being copied. */
void StateImage_Pages(const StateImage *image, size_t *pages, size_t *shared);

size_t StatePages_UniqueBytes(const StatePages *store);
size_t StatePages_OverheadBytes(const StatePages *store);
size_t StatePages_Images(const StatePages *store);
/* The images StatePages_Add could not keep, since the store was made. */
unsigned StatePages_Dropped(const StatePages *store);

/* For the tests: the allocator every later allocation uses (NULL: malloc and
 * free). A failing one is how an image's drop is tried. */
void StatePages_SetAllocator(void *(*allocate)(size_t), void (*release)(void *));
#endif
