/* Tests for the disc's own campaign map (src/pc/cards/disc_map.c), read from
 * fixture bytes, never the game's data: the two packages' tables apart, read
 * once; none when the disc is missing, short, refuses a read or is another. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "pc/cards/disc_map.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define FAKE_LBA 1000
#define SECTORS ((DISC_MAP_TABLE + DISC_MAP_BYTES + 2047) / 2048)
static unsigned char blocks[2][SECTORS * 2048];
static int disc_ok = 1, reads, refused = -1;
static unsigned file_size = (unsigned)(DISC_MAP_AFTER + SECTORS) * 2048u;

int Memories_DiscOriginalFileInfo(const char *path, int *lba, unsigned *size)
{
    assert(strcmp(path, DISC_MAP_WA_PATH) == 0);
    *lba = FAKE_LBA;
    *size = file_size;
    return disc_ok ? 0 : -1;
}

int Memories_DiscReadOriginal(int lba, int sectors, void *out)
{
    int which = lba == FAKE_LBA + DISC_MAP_AFTER;
    assert((which || lba == FAKE_LBA + DISC_MAP_BEFORE) && sectors == SECTORS);
    reads++;
    if (which == refused) return sectors - 1;
    memcpy(out, blocks[which], sizeof(blocks[which]));
    return sectors;
}

int main(void)
{
    int i;
    assert(SECTORS == 3); /* 0x11A8 + 1056 bytes: past the second sector's end */
    for (i = 0; i < 2; i++) {
        int at;
        for (at = 0; at < (int)sizeof(blocks[i]); at++) blocks[i][at] = (unsigned char)(at * 7 + i * 31);
        memcpy(blocks[i], "\x14\0\0\0", 4);
    }
    assert(!memcmp(DiscMap_Table(0), blocks[0] + 0x11A8, 1056) && !memcmp(DiscMap_Table(1), blocks[1] + 0x11A8, 1056));
    assert(reads == 2 && !DiscMap_Table(2) && !DiscMap_Table(-1) && reads == 2);
    DiscMap_Reset();
    refused = 1;
    assert(!DiscMap_Table(0) && !DiscMap_Table(0) && reads == 4); /* none of it, and not asked again */
    refused = -1;
    DiscMap_Reset();
    blocks[1][0] = 0x15; /* another disc's */
    assert(!DiscMap_Table(0) && !DiscMap_Table(1));
    blocks[1][0] = 0x14;
    blocks[0][3] = 1;
    DiscMap_Reset();
    assert(!DiscMap_Table(0));
    blocks[0][3] = 0;
    file_size--;
    DiscMap_Reset();
    reads = 0;
    assert(!DiscMap_Table(0) && !reads);
    file_size++;
    disc_ok = 0;
    DiscMap_Reset();
    assert(!DiscMap_Table(0) && !reads);
    disc_ok = 1;
    DiscMap_Reset();
    assert(DiscMap_Table(1));
    puts("disc map: passed");
    return 0;
}
