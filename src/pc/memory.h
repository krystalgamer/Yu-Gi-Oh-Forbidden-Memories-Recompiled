#ifndef MEMORIES_PC_MEMORY_H
#define MEMORIES_PC_MEMORY_H
#include <stddef.h>
#include <stdint.h>

#include "memory_map.h"

/* Guest-layout storage for adapters/fixtures, not a host address-space mapping.
 * MMIO, BIOS, overlay execution and RAM mirrors above 2 MiB are not supported. */
typedef struct MemoriesMemory {
    _Alignas(16) uint8_t ram[MEMORIES_RAM_SIZE];
    _Alignas(16) uint8_t scratchpad[MEMORIES_SCRATCHPAD_SIZE];
} MemoriesMemory;

/* Return NULL for an invalid span/alignment, even if only its final byte is bad.
 * Zero-length spans are allowed only at addresses inside a supported region. */
void *Memories_Resolve(MemoriesMemory *memory, uint32_t address,
                       size_t length, size_t alignment);
uint32_t Memories_ReadLE32(const uint8_t *bytes);
void Memories_WriteLE32(uint8_t *bytes, uint32_t value);

/* The mods' packet area (the mod API's packet_area, mod_packets.c): memory
 * past guest RAM's 8 MiB of mirrors but inside the 24 bits an ordering-table
 * link holds, at physical MEMORIES_MOD_PACKETS_FIRST.., mapped at the guest's
 * direct address for it only when a mod first asks (src/pc/mods). A mod's
 * polygons go there instead of the game's 140 KB frame buffer
 * (GRAPHICS_PACKET_BUFFER_SIZE); the GPU's walker (render/packets.c) and
 * GsSortOt's (compat/libgs_ot.c) take its links in every build, by
 * Memories_ModPacketBase. Memories_Resolve takes them only in the
 * fixed-address builds (guest/resolve.c), not in the others (memory.c).
 * Handed out per frame (Memories_TakeModPackets) and free again once
 * DrawOTag has read the frame's list, or Graphics_BeginFrame has passed it
 * by undrawn (Memories_ModPacketsFrame). A translated build has its bytes elsewhere: Memories_ModPacketBase is where the host reads
 * them, and what a mod is handed is the guest's address, which its accesses resolve. */
#define MEMORIES_MOD_PACKETS_FIRST 0x00800000u
#define MEMORIES_MOD_PACKETS_LAST 0x01000000u /* the 24-bit link space's end */
#define MEMORIES_MOD_PACKETS_SIZE 0x800000u /* all of it; less where something else is mapped there, down to: */
#define MEMORIES_MOD_PACKETS_STEP 0x100000u
extern uint8_t *Memories_ModPacketBase;
extern uint32_t Memories_ModPacketPhysical, Memories_ModPacketSize;
void Memories_SetModPackets(void *base, uint32_t physical, uint32_t size);
/* Maps the area if there is none yet, as large as there is room for; 1 if there is one now. */
int Memories_MapModPackets(void);
/* Whether a save state's `size` bytes of an area that began at `physical` can be put back at the same addresses: maps an
 * area over them if there is none yet, and changes nothing else. A load asks before it changes the game. */
int Memories_ReserveModPackets(uint32_t physical, uint32_t size);
/* Puts them back: 1 if they are at the same addresses here now. */
int Memories_RestoreModPackets(uint32_t physical, const void *bytes, uint32_t size);
/* `bytes` of this frame's area, 4-aligned; NULL when there is none or no room. */
void *Memories_TakeModPackets(size_t bytes);
void Memories_ModPacketsFrame(void);
/* The area's first `bytes` set aside from now on, for the battle's bigger models (src/pc/cards/battle_models.h): nobody is handed
 * any of them, and the rest, 1 MiB at the least, is what the mods share. The guest's address of them, or 0 when there is no such
 * area; and that address again. They count as handed out. */
uint32_t Memories_SetAsideModPackets(uint32_t bytes);
uint32_t Memories_ModPacketsAside(void);
/* The bytes handed out since the last reset, and a save state's say so. */
uint32_t Memories_ModPacketsUsed(void);
void Memories_SetModPacketsUsed(uint32_t bytes);
#endif
