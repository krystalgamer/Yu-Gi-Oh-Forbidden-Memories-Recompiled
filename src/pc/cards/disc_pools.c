#include "disc_pools.h"
#include "pc/sdk/disc.h"
#include "game/card_constants.h"
#include <stdlib.h>
#include <string.h>

/* As the game reads the disc, and the disc's own (disc_pools.h). */
typedef struct {
    int state; /* 0 unread, 1 read, -1 not readable */
    unsigned short (*rows)[DISC_POOL_COUNT][CARD_COUNT];
} Pools;
static Pools played, own;

void DiscPools_Reset(void)
{
    free(played.rows);
    free(own.rows);
    memset(&played, 0, sizeof(played));
    memset(&own, 0, sizeof(own));
}

static int read_pools(Pools *pools)
{
    int original = pools == &own;
    static unsigned char block[DROPS_SECTORS * 2048];
    int lba, duelist, pool, i;
    unsigned size;
    if (pools->state) return pools->state > 0;
    pools->state = -1;
    if ((original ? Memories_DiscOriginalFileInfo : Memories_DiscFileInfo)(WA_PATH, &lba, &size) != 0 || lba < 0 ||
        size < (unsigned)(DROPS_SECTOR + DUELISTS * DROPS_SECTORS) * 2048u)
        return 0;
    pools->rows = calloc(DUELISTS, sizeof(*pools->rows));
    if (!pools->rows) return 0;
    for (duelist = 1; duelist <= DUELISTS; duelist++) {
        int at = lba + DROPS_SECTOR + (duelist - 1) * DROPS_SECTORS;
        if ((original ? Memories_DiscReadOriginal : Memories_DiscReadSectors)(at, DROPS_SECTORS, block) != DROPS_SECTORS) {
            free(pools->rows);
            pools->rows = NULL;
            return 0;
        }
        for (pool = 0; pool < DISC_POOL_COUNT; pool++) {
            const unsigned char *row = block + pool * DROP_ROW;
            for (i = 0; i < CARD_COUNT; i++)
                pools->rows[duelist - 1][pool][i] = (unsigned short)(row[i * 2] | (unsigned)row[i * 2 + 1] << 8);
        }
    }
    pools->state = 1;
    return 1;
}

static const unsigned short *row_of(Pools *pools, int duelist, int pool)
{
    if (duelist < 1 || duelist > DUELISTS || pool < 0 || pool >= DISC_POOL_COUNT || !read_pools(pools)) return NULL;
    return pools->rows[duelist - 1][pool];
}
const unsigned short *DiscPools_Row(int duelist, int pool) { return row_of(&played, duelist, pool); }
const unsigned short *DiscPools_OriginalRow(int duelist, int pool) { return row_of(&own, duelist, pool); }
