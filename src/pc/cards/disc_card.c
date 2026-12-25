#include "disc_card.h"
#include "pc/sdk/disc.h"
#include "game/card_constants.h"
#include <string.h>

/* card_preview.c's DUEL_RESOURCE_TRANSFER_POSITION on the US disc: the cards' thumbnails first, a sector each. */
#define RECORD_SECTOR(id) (((id) - 1) * DISC_CARD_SECTORS + CARD_COUNT)

int DiscCard_Record(int id, unsigned char *record)
{
    unsigned char block[DISC_CARD_SECTORS * 2048];
    int lba, sector;
    unsigned size;
    if (id < 1 || id > CARD_COUNT || !record) return 0;
    sector = RECORD_SECTOR(id);
    if (Memories_DiscOriginalFileInfo(DISC_CARD_WA_PATH, &lba, &size) != 0 || lba < 0 ||
        size < (unsigned)(sector + DISC_CARD_SECTORS) * 2048u)
        return 0;
    if (Memories_DiscReadOriginal(lba + sector, DISC_CARD_SECTORS, block) != DISC_CARD_SECTORS) return 0;
    memcpy(record, block, CARD_ART_RECORD);
    return 1;
}

int DiscCard_ThumbnailSector(int id, unsigned char *sector)
{
    int lba;
    unsigned size;
    if (id < 1 || id > CARD_COUNT || !sector) return 0;
    if (Memories_DiscFileInfo(DISC_CARD_WA_PATH, &lba, &size) != 0 || lba < 0 || size < (unsigned)id * 2048u) return 0;
    return Memories_DiscReadSectors(lba + id - 1, 1, sector) == 1;
}

int DiscCard_Sectors(int id, unsigned char *sectors)
{
    int lba;
    unsigned size;
    if (id < 1 || id > CARD_COUNT || !sectors) return 0;
    if (Memories_DiscFileInfo(DISC_CARD_WA_PATH, &lba, &size) != 0 || lba < 0 ||
        size < (unsigned)(RECORD_SECTOR(id) + DISC_CARD_SECTORS) * 2048u)
        return 0;
    return Memories_DiscReadSectors(lba + RECORD_SECTOR(id), DISC_CARD_SECTORS, sectors) == DISC_CARD_SECTORS;
}
