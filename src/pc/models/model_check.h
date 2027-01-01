#ifndef MEMORIES_PC_MODELS_MODEL_CHECK_H
#define MEMORIES_PC_MODELS_MODEL_CHECK_H
/* Whether the model data of a mod's file (notes/modding.md, "The record": its first stage) can be handed to the game. The game
 * believes every number in it: it follows offsets, indexes vertices and rows of animation, and writes into it as it draws. This
 * goes through all of that first, on a copy, as the game would, and says no to whatever would leave the data or write over what
 * is read as an offset later. All 621 records of the disc pass.
 *
 * What it does not see: pixels, palettes and samples, which can only look or sound wrong; the attack's code; and whether a
 * fight with it comes to its end, for which every part has to leave its row as the attack expects. */
#include <stddef.h>
#include <stdint.h>

/* The most that a bigger model's polygons (notes/modding.md, "Bigger models") may take in a frame, in bytes of GPU packets: 13,000
 * shaded triangles of 40, 10,000 shaded quads of 52. The same on every machine and with every setting. And what each battle slot
 * has for them (src/pc/cards/battle_models.c): twice that, for the fade that draws each polygon twice, and the slot's shadow. In
 * the smallest polygons (32 bytes) it is 16,250 of them, which a mesh of the GPU's still holds (GPU_MODEL_POLYGONS). */
#define MODEL_PACKETS_MOST 520000
#define MODEL_PACKETS_ROOM 0x100000

/* `data`: `bytes` of model data, that will be parsed at the start of `room` bytes of memory, where its own work area has to fit
 * too. `pages`: the texture pages it brings besides a record's (0 to 8). 1, or 0 and in `why` what is wrong with it. */
int ModelCheck_Data(const unsigned char *data, size_t bytes, size_t room, int pages, char *why, size_t why_size);
/* The same with the record's other 180 sectors right after the data: its list of sounds and their bank too, which a battle
 * reads. As Mods_SetModelCheck wants it. */
int ModelCheck_Record(const unsigned char *data, size_t bytes, size_t room, int pages, char *why, size_t why_size);

/* What its polygons cover as it rests (row 1, the pose that its first key has), in the root part's own space: y is down, so
 * low[1] is its top and high[1] what it stands on. And the middle of its parts' places. A polygon without a surface, as of parts that an
 * animation has made nothing of, does not count. 0: it cannot be told. The size of a mod's .glb goes by it (skins.h). */
typedef struct ModelRest {
    int32_t low[3], high[3], middle[3];
} ModelRest;
int ModelCheck_Rest(const unsigned char *data, size_t bytes, ModelRest *out);

#endif
