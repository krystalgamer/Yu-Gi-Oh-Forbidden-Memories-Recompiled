#ifndef MEMORIES_TRANSLATED_STATE_MEMORY_H
#define MEMORIES_TRANSLATED_STATE_MEMORY_H
#include "state.h"
/* The last saved region's `identity` in a state of the translated build. Loading replaces or frees every live block
 * whose token a saved one meets, while src/pc statics go on pointing at them, so a state loads only over the blocks of
 * the same kinds of allocation. 1: parsed manifests and the overlap report left the token arena for the host heap, and
 * every token after them moved. 2: so did the fusion rules. 3: and the cards' art records. 4: and the window's
 * pictures, the menus' and overlays' glyphs, the settings and the crash report (sdl.c, menu.c, overlay_text.c,
 * settings.c, android_report.c; issue #573), which every session allocates as it starts. A replay that starts from
 * a moment saved by a build of another format is refused before the restart that would play it (replay_list.h). */
#define MEMORIES_STATE_REGIONS_FORMAT 4u
typedef struct MemoriesNativeMemoryState MemoriesNativeMemoryState;
int Memories_NativeMemorySave(MemoriesState *state);
MemoriesNativeMemoryState *Memories_NativeMemoryPrepare(MemoriesState *state, char *why, size_t size);
int Memories_NativeMemoryApply(MemoriesNativeMemoryState *pending);
/* `old_size`: the saved image's size, which classifies an address; `stack`:
 * the words are on the native stack (translated_state_symbols.h). */
void Memories_NativeMemoryRelocate(MemoriesNativeMemoryState *pending, void *data, size_t size,
                                  uintptr_t old_image, uintptr_t new_image, size_t old_size, int stack);
void Memories_NativeMemoryFree(MemoriesNativeMemoryState *pending);
/* How many words of the saved regions point into another build's image
 * where the symbol tables cannot carry them (as the old image's size,
 * Memories_NativeSymbolsOldSize, classifies them). */
size_t Memories_NativeMemoryUncarried(MemoriesNativeMemoryState *pending, uintptr_t old_image);
void Memories_NativeMemoryRestorePayloads(MemoriesNativeMemoryState *pending,
                                         uintptr_t old_image, uintptr_t new_image, size_t old_size);
void Memories_NativeMemoryRemapGuests(MemoriesNativeMemoryState *pending, uint32_t from, uint32_t to, uint32_t size);
#endif
