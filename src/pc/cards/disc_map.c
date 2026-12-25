#include "disc_map.h"
#include "pc/sdk/disc.h"
#include <string.h>

/* The table ends in its package's third sector (disc_map.h). */
#define SECTORS ((DISC_MAP_TABLE + DISC_MAP_BYTES + 2047) / 2048)

static int read_state; /* 0 unread, 1 read, -1 not readable */
static unsigned char tables[DISC_MAP_PACKAGES][DISC_MAP_BYTES];

void DiscMap_Reset(void) { read_state = 0; }

static int read_tables(void)
{
    static const int sectors[DISC_MAP_PACKAGES] = {DISC_MAP_BEFORE, DISC_MAP_AFTER};
    static unsigned char block[SECTORS * 2048];
    int lba, i;
    unsigned size;
    if (read_state) return read_state > 0;
    read_state = -1;
    if (Memories_DiscOriginalFileInfo(DISC_MAP_WA_PATH, &lba, &size) != 0 || lba < 0 ||
        size < (unsigned)(DISC_MAP_AFTER + SECTORS) * 2048u)
        return 0;
    for (i = 0; i < DISC_MAP_PACKAGES; i++) {
        if (Memories_DiscReadOriginal(lba + sectors[i], SECTORS, block) != SECTORS) return 0;
        if ((block[0] | block[1] << 8 | block[2] << 16 | (unsigned)block[3] << 24) != DISC_MAP_IDENTIFIER) return 0;
        memcpy(tables[i], block + DISC_MAP_TABLE, DISC_MAP_BYTES);
    }
    read_state = 1;
    return 1;
}

const unsigned char *DiscMap_Table(int which)
{
    return which >= 0 && which < DISC_MAP_PACKAGES && read_tables() ? tables[which] : NULL;
}
