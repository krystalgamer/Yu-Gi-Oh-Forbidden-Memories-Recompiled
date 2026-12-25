#ifndef MEMORIES_PC_CARDS_DISC_EQUIPS_H
#define MEMORIES_PC_CARDS_DISC_EQUIPS_H
#include "tables.h"
/* The disc's own equip table, whatever the mods of this run change: the five
 * sectors Duel_LoadPackageStage's case 2 fills gDuel_awEquipTable with, at
 * WA_MRG offset 0xB63000 + 0x22000 (terrain 0's duel package, the one every
 * copy has the same). Records of {u16 equip, u16 count, u16 monsters[count]},
 * ended by an equip of 0. */
#define DISC_EQUIP_WA_PATH "\\DATA\\WA_MRG.MRG;1"
/* 5898: the equip table's place in terrain 0's duel package of WA_MRG.MRG. */
#define DISC_EQUIP_SECTOR ((0xB63000 + 0x22000) / 2048)
#define DISC_EQUIP_SECTORS 5   /* 0x2800 bytes */
/* A pair is two ints: the equip and a monster it fits. The most kept: the
 * table's whole 0x2800 bytes could name no more than this, and the disc has
 * 4,041. */
#define DISC_EQUIP_LIST_MAX 23104

/* The disc's equip pairs as the game reads them, counted: the first record of
 * an equip is the one Duel_CheckEquip answers with, a monster of 0 is no card,
 * and a record running past the block keeps only what is in it. 0 when the
 * disc cannot be read. Read once, kept until DiscEquips_Reset. */
int DiscEquips_Count(void);
/* Up to `max` pairs into `out`, two ints each, in the table's order: what
 * DiscEquips_Count counted. Returns how many were written. */
int DiscEquips_List(int *out, int max);
void DiscEquips_Reset(void);
#endif
