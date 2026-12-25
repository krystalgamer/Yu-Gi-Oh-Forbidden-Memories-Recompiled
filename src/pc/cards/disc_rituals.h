#ifndef MEMORIES_PC_CARDS_DISC_RITUALS_H
#define MEMORIES_PC_CARDS_DISC_RITUALS_H
/* The disc's own ritual table, whatever the mods of this run change: the one
 * sector Duel_LoadPackageStage's case 4 fills gDuel_awRitualData with, at
 * WA_MRG offset 0xB63000 + 0x34800 (terrain 0's duel package, the one every
 * copy has the same). Records of five u16 -- the ritual card, its three
 * tributes, the result -- ended by a ritual id of 0 (notes/research/the-game.md
 * "The duel blob", notes/duel-card-record.md "Ritual deck-entry views"). */
#include "tables.h"

#define DISC_RITUAL_WA_PATH "\\DATA\\WA_MRG.MRG;1"
/* 5935: the ritual table's place in terrain 0's duel package of WA_MRG.MRG. */
#define DISC_RITUAL_SECTOR ((0xB63000 + 0x34800) / 2048)
#define DISC_RITUAL_SECTORS 1 /* 0x800 bytes */
/* A record is five halfwords: the ritual, three tributes and the result. */
#define DISC_RITUAL_WORDS 5
/* The most records the table can hold: 0x800 bytes of five halfwords, less the
 * terminator. The game stops at the first zero ritual id (Duel_CheckRitual). */
#define DISC_RITUAL_MAX (DISC_RITUAL_SECTORS * 2048 / (DISC_RITUAL_WORDS * 2))

/* The disc's ritual table as the game reads it, counted: the records before the
 * first zero ritual id, in the table's order (a later record for the same ritual
 * is the one Duel_CheckRitual answers with, so both are kept). 0 when the disc
 * cannot be read. Read once, kept until DiscRituals_Reset. */
int DiscRituals_Count(void);
/* Up to `max` records into `out`, DISC_RITUAL_WORDS ints each (ritual, tribute
 * 1-3, result), in the table's order: what DiscRituals_Count counted. Returns how
 * many were written. */
int DiscRituals_List(int *out, int max);
void DiscRituals_Reset(void);
#endif
