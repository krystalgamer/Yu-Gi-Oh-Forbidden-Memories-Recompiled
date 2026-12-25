#ifndef MEMORIES_PC_CARDS_CARD_PICTURE_H
#define MEMORIES_PC_CARDS_CARD_PICTURE_H
/* A card's art record as pixels: its 102 x 96 picture or its 40 x 32
 * thumbnail, each with its own colour table (art.h's CARD_ART_* and
 * CARD_THUMB_* offsets), into 0xAARRGGBB, row by row, no padding. */
#include <stdint.h>

/* `record` is a card's art record (CARD_ART_RECORD bytes at least);
 * `thumbnail` picks the small picture over the large one; `rgba` gets
 * CARD_ART_WIDTH * CARD_ART_HEIGHT or CARD_THUMB_WIDTH * CARD_THUMB_HEIGHT
 * pixels. 1 on success, 0 when an argument is NULL. */
int CardPicture_FromRecord(const unsigned char *record, int thumbnail, uint32_t *rgba);
/* A duelist's face: a portrait record (PORTRAIT_RECORD bytes) as PORTRAIT_SIDE * PORTRAIT_SIDE such pixels. */
void CardPicture_FromPortrait(const unsigned char *record, uint32_t *rgba);

#endif
