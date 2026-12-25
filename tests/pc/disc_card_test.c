/* Tests for a card's own record from the disc (src/pc/cards/disc_card.c), from
 * fixture bytes: each sector holds its own number, so the sectors asked for are
 * seen in what is given. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "pc/cards/disc_card.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define FAKE_LBA 1000
static int disc_ok = 1, short_read;
static unsigned file_size = (722 + 722 * 7) * 2048u;

int Memories_DiscOriginalFileInfo(const char *path, int *lba, unsigned *size)
{
    assert(strcmp(path, DISC_CARD_WA_PATH) == 0);
    *lba = FAKE_LBA;
    *size = file_size;
    return disc_ok ? 0 : -1;
}

int Memories_DiscReadOriginal(int lba, int sectors, void *out)
{
    unsigned char *bytes = out;
    int i;
    for (i = 0; i < sectors * 2048; i++) bytes[i] = (unsigned char)((lba - FAKE_LBA + i / 2048) * 3 + (i & 1));
    return short_read ? sectors - 1 : sectors;
}

/* What the game reads in this run: a mod's "data" may have moved the file and changed it, so another place and other
 * bytes. */
int Memories_DiscFileInfo(const char *path, int *lba, unsigned *size)
{
    const int found = Memories_DiscOriginalFileInfo(path, lba, size);
    *lba += 5000;
    return found;
}
int Memories_DiscReadSectors(int lba, int sectors, void *out)
{
    const int count = Memories_DiscReadOriginal(lba - 5000, sectors, out);
    int i;
    for (i = 0; i < sectors * 2048; i++) ((unsigned char *)out)[i] ^= 0x80;
    return count;
}

int main(void)
{
    static unsigned char record[CARD_ART_RECORD + 1], whole[DISC_CARD_SECTORS * 2048 + 1];
    assert(DISC_CARD_SECTORS == 7);
    record[CARD_ART_RECORD] = 0xA5;
    assert(DiscCard_Record(1, record) && record[0] == (unsigned char)(722 * 3)); /* after the 722 thumbnails */
    assert(record[0x3000] == (unsigned char)((722 + 6) * 3) && record[CARD_ART_RECORD] == 0xA5); /* its last sector, and no byte more */
    assert(DiscCard_Record(722, record) && record[1] == (unsigned char)((722 + 721 * 7) * 3 + 1));
    assert(!DiscCard_Record(0, record) && !DiscCard_Record(723, record) && !DiscCard_Record(1, NULL));
    whole[sizeof(whole) - 1] = 0xA5;
    assert(DiscCard_Sectors(1, whole) && whole[0] == (unsigned char)(722 * 3 ^ 0x80)); /* the file of this run */
    assert(whole[6 * 2048 + 2046] == (unsigned char)((722 + 6) * 3 ^ 0x80) && whole[sizeof(whole) - 1] == 0xA5);
    assert(!DiscCard_Sectors(0, whole) && !DiscCard_Sectors(723, whole) && !DiscCard_Sectors(1, NULL));
    memset(whole, 0xA5, sizeof(whole));
    assert(DiscCard_ThumbnailSector(1, whole) && whole[0] == 0x80 && whole[1] == (1 ^ 0x80)); /* the file's first sector */
    assert(DiscCard_ThumbnailSector(722, whole) && whole[2046] == (unsigned char)((721 * 3) ^ 0x80) && whole[2048] == 0xA5);
    assert(!DiscCard_ThumbnailSector(0, whole) && !DiscCard_ThumbnailSector(723, whole) && !DiscCard_ThumbnailSector(1, NULL));
    file_size--; /* the last card's record is not whole */
    assert(!DiscCard_Sectors(722, whole) && DiscCard_Sectors(721, whole));
    assert(!DiscCard_Record(722, record) && DiscCard_Record(721, record));
    short_read = 1;
    assert(!DiscCard_Record(1, record) && !DiscCard_Sectors(1, whole) && !DiscCard_ThumbnailSector(1, whole));
    short_read = disc_ok = 0;
    assert(!DiscCard_Record(1, record) && !DiscCard_Sectors(1, whole) && !DiscCard_ThumbnailSector(1, whole));
    puts("disc card: passed");
    return 0;
}
