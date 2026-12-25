#ifndef MEMORIES_PC_CARDS_DISC_CARD_H
#define MEMORIES_PC_CARDS_DISC_CARD_H
/* A card's own art record as the disc has it, whatever the mods and packs of
 * this run draw over it: what the in-game editor shows as the disc's picture
 * (card_picture.h makes it pixels). It is where the game reads it
 * (card_preview.c, CardPreview_RequestResourceTransfer), from the disc image
 * itself (disc.h, Memories_DiscReadOriginal). */
#include "art.h"
#define DISC_CARD_WA_PATH "\\DATA\\WA_MRG.MRG;1"
#define DISC_CARD_SECTORS ((CARD_ART_RECORD + 2047) / 2048)
/* Card 1 to 722's record, CARD_ART_RECORD bytes: 1, or 0 when there is no
 * such card or the disc cannot be read. */
int DiscCard_Record(int id, unsigned char *record);
/* The same card's sectors, DISC_CARD_SECTORS * 2048 bytes, as the game reads them in this run: a mod's "data" over the
 * disc's, and told to the texture packs as a delivery to the game (disc.h, Memories_DiscReadSectors). At once, beside
 * whatever the drive is doing. 1, or 0 as above. */
int DiscCard_Sectors(int id, unsigned char *sectors);
/* The sector that starts with the card's thumbnail as a duel copies it (DuelCardThumbnailBlock), read at once too. */
int DiscCard_ThumbnailSector(int id, unsigned char *sector);
#endif
