/* Tests for the card pools of the disc's opponents (src/pc/cards/disc_pools.c),
 * from fixture bytes, never the game's data: as the game reads them, with the
 * mods' "data" over the disc, and as the disc itself has them, each read once
 * and neither taken for the other. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "pc/cards/disc_pools.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The archive is at 500 with the mods on, and at 100 on the disc; the bytes are 2 there and 1 here. */
static int original_reads, played_reads, refused;

static int give(int sectors, void *out, int value)
{
    memset(out, value, (size_t)sectors * 2048);
    return sectors;
}

int Memories_DiscFileInfo(const char *path, int *lba, unsigned *size)
{
    assert(strcmp(path, WA_PATH) == 0);
    *lba = 500;
    *size = 0x7fffffff;
    return 0;
}

int Memories_DiscOriginalFileInfo(const char *path, int *lba, unsigned *size)
{
    assert(strcmp(path, WA_PATH) == 0);
    *lba = 100;
    *size = 0x7fffffff;
    return 0;
}

int Memories_DiscReadSectors(int lba, int sectors, void *out)
{
    assert(lba == 500 + DROPS_SECTOR + played_reads % DUELISTS * DROPS_SECTORS);
    played_reads++;
    return give(sectors, out, 2);
}

int Memories_DiscReadOriginal(int lba, int sectors, void *out)
{
    assert(lba == 100 + DROPS_SECTOR + original_reads % DUELISTS * DROPS_SECTORS);
    if (refused) return 0;
    original_reads++;
    return give(sectors, out, 1);
}

int main(void)
{
    assert(DiscPools_Row(1, DISC_POOL_DECK)[0] == 0x202 && !original_reads);
    assert(DiscPools_OriginalRow(DUELISTS, DISC_POOL_TEC)[721] == 0x101);
    assert(DiscPools_Row(DUELISTS, DISC_POOL_TEC)[721] == 0x202);
    assert(played_reads == DUELISTS && original_reads == DUELISTS); /* once each */
    assert(!DiscPools_Row(0, 0) && !DiscPools_OriginalRow(DUELISTS + 1, 0) && !DiscPools_OriginalRow(1, DISC_POOL_COUNT));
    DiscPools_Reset();
    refused = 1;
    original_reads = 0;
    assert(!DiscPools_OriginalRow(1, 0) && !DiscPools_OriginalRow(1, 0) && DiscPools_Row(1, 0));
    DiscPools_Reset();
    puts("disc pools: ok");
    return 0;
}
