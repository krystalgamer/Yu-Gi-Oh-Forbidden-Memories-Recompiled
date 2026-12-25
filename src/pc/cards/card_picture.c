/* A card's art record as pixels (card_picture.h): the record holds two
 * 8-bit pictures, each with its own BGR555 colour table (art.c's head), and
 * the screen wants them as 0xAARRGGBB, row by row, no padding. */
#include "card_picture.h"
#include "art.h"

/* One BGR555 colour as 0xAARRGGBB: each 5-bit channel widened over its top
 * bits ((v << 3) | (v >> 2), so 31 is 255 and 1 is 8), and the word 0
 * see-through -- the record's clear colour (art.c's to555 keeps black off
 * it). Every other word is opaque. */
static uint32_t colour_rgba(unsigned short colour)
{
    unsigned r, g, b;
    if (!colour) return 0;
    r = colour & 0x1F;
    g = (colour >> 5) & 0x1F;
    b = (colour >> 10) & 0x1F;
    return 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 3) | (g >> 2)) << 8) | ((b << 3) | (b >> 2));
}

void CardPicture_FromPortrait(const unsigned char *record, uint32_t *rgba)
{
    const unsigned char *clut = record + PORTRAIT_PIXELS;
    int i;
    for (i = 0; i < PORTRAIT_PIXELS; i++)
        rgba[i] = record[i] < 64 ? colour_rgba((unsigned short)(clut[record[i] * 2] | clut[record[i] * 2 + 1] << 8)) : 0;
}

int CardPicture_FromRecord(const unsigned char *record, int thumbnail, uint32_t *rgba)
{
    const unsigned char *pixels, *clut;
    int width, height, i;
    unsigned colours = thumbnail ? 64 : 256;
    if (!record || !rgba) return 0;
    if (thumbnail) {
        pixels = record + CARD_THUMB_PIXELS;
        clut = record + CARD_THUMB_CLUT;
        width = CARD_THUMB_WIDTH;
        height = CARD_THUMB_HEIGHT;
    } else {
        pixels = record + CARD_ART_PIXELS;
        clut = record + CARD_ART_CLUT;
        width = CARD_ART_WIDTH;
        height = CARD_ART_HEIGHT;
    }
    for (i = 0; i < width * height; i++) {
        unsigned entry = pixels[i];
        /* The small table ends the record: an index past it (a damaged one) has no colour. */
        rgba[i] = entry < colours ? colour_rgba((unsigned short)(clut[entry * 2] | clut[entry * 2 + 1] << 8)) : 0;
    }
    return 1;
}
