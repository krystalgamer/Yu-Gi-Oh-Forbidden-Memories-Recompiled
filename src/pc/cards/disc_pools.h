#ifndef MEMORIES_PC_CARDS_DISC_POOLS_H
#define MEMORIES_PC_CARDS_DISC_POOLS_H
#include "tables.h"
/* The card pools of the disc's opponents: WA_MRG 0xE9B000 + 0x1800 * (id - 1), three sectors an opponent,
 * four 1460-byte rows of 722 halfword weights (deck, S/A-POW, B/C/D,
 * S/A-TEC) and the rank table. */
#define WA_PATH "\\DATA\\WA_MRG.MRG;1"
/* 7478: where the opponents' card pools start in WA_MRG.MRG. */
#define DROPS_SECTOR (0xE9B000 / 2048)
#define DROPS_SECTORS 3   /* one opponent's block */
#define DROP_ROW 1460     /* 722 weights and 16 bytes of padding */
/* Opponents 1-39; 0 is no opponent. */
#define DUELISTS (TABLES_DUELIST_COUNT - 1)

enum { DISC_POOL_DECK, DISC_POOL_POW, DISC_POOL_BCD, DISC_POOL_TEC, DISC_POOL_COUNT };
/* Opponent 1 to 39's pool as the game reads it, the mods' "data" over the
 * disc (their "drops" and "decks" are tables.h's to add): CARD_COUNT weights
 * by card id less one, out of 2048; NULL when the disc cannot be read or there is no such opponent. Read
 * once, kept until DiscPools_Reset. */
const unsigned short *DiscPools_Row(int duelist, int pool);
/* The same from the disc itself, whatever the mods of this run change: what
 * the editor compares a mod with. */
const unsigned short *DiscPools_OriginalRow(int duelist, int pool);
void DiscPools_Reset(void);
#endif
