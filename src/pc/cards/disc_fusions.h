#ifndef MEMORIES_PC_CARDS_DISC_FUSIONS_H
#define MEMORIES_PC_CARDS_DISC_FUSIONS_H
#include "tables.h"
/* The disc's own fusion table, whatever the mods of this run change: the 32
 * sectors Duel_LoadPackageStage's case 3 fills gDuel_aFusionTable with, at
 * WA_MRG offset 0xB63000 + 0x24800 (terrain 0's duel package, the one every
 * copy has the same). A u16 byte offset per card id from 0, then per card the
 * pair records: a byte of how many pairs (0: 0x1FF - the next byte), and
 * 5-byte groups of two pairs, each a 10-bit partner and a 10-bit result. */
#define DISC_FUSION_WA_PATH "\\DATA\\WA_MRG.MRG;1"
/* 5903: the fusion table's place in terrain 0's duel package of WA_MRG.MRG. */
#define DISC_FUSION_SECTOR ((0xB63000 + 0x24800) / 2048)
#define DISC_FUSION_SECTORS 32  /* 0x10000 bytes */
/* A rule is three ints: the lower card, the higher, and what it makes. The
 * most rules kept: every pair of the disc's cards is 722 * 721 / 2 = 260,281,
 * and this is above that. */
#define DISC_FUSION_LIST_MAX 262144

/* The disc's fusion rules as the game reads them, counted: a pair is kept
 * under the smaller card, the first record of it wins, and a card past the
 * disc's (the table's over-read) is not a rule. 0 when the disc cannot be
 * read. Read once, kept until DiscFusions_Reset. */
int DiscFusions_Count(void);
/* Up to `max` rules into `out`, three ints each, in the table's order: what
 * DiscFusions_Count counted. Returns how many were written. */
int DiscFusions_List(int *out, int max);
void DiscFusions_Reset(void);
#endif
