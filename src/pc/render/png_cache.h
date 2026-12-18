#ifndef MEMORIES_PC_RENDER_PNG_CACHE_H
#define MEMORIES_PC_RENDER_PNG_CACHE_H
/* PNG files as straight-alpha 0xAARRGGBB pixels, for code (a mod's too) that draws pictures from anywhere: a card's art
 * or frame lives in another mod's folder, where host->load_image does not reach. */
#include <stdint.h>

/* The picture of `path` read now: 1 with *argb (the caller frees it) and its size, 0 when it cannot be read. */
int PngCache_Load(const char *path, uint32_t **argb, int *w, int *h);

/* The picture of `path` from a cache, read on another thread so the game does not wait for a large one: its pixels and
 * size when it is ready; NULL while it is being read (*pending is set to 1, ask again in a few frames) or when it cannot
 * be read (*pending left alone). The cache keeps the 24 pictures asked for most recently; the pixels are good until
 * that many others have been asked for. Main thread only. */
const uint32_t *PngCache_Get(const char *path, int *w, int *h, int *pending);
#endif
