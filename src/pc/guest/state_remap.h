#ifndef MEMORIES_PC_STATE_REMAP_H
#define MEMORIES_PC_STATE_REMAP_H
#include <stddef.h>
#include <stdint.h>

/* Rebase native text pointers in a save image before restoring its chunks. */
void Memories_StateRemapImage(uint8_t *image, size_t image_size, uint32_t from, uint32_t to, uint32_t size);

/* Sets in `marks` (a bit per word of `ram`, a state's guest RAM of `ram_size` bytes) every word of the packets that the
 * frame's four ordering tables lead to, their links included. `tables`: the physical address of the four pointers to
 * them (GsOT). `mods`: NULL, or the state's `mods_size` bytes of the mods' packet area, which began at `first`
 * (memory.h). A table not made yet has none, and a list that leads nowhere is followed as far as it goes. */
void Memories_StateFramePackets(const uint8_t *ram, uint32_t ram_size, const uint8_t *mods, uint32_t first,
                                uint32_t mods_size, uint32_t tables, uint8_t *marks);
#endif
