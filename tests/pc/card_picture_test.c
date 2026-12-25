/* Tests for a card's art record as pixels (src/pc/cards/card_picture.c),
 * from a record made here: each pixel and colour worked out from the
 * layout art.c's head gives, never from the function. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "pc/cards/card_picture.h"
#include "pc/cards/art.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ART_PIXELS (CARD_ART_WIDTH * CARD_ART_HEIGHT)
#define THUMB_PIXELS (CARD_THUMB_WIDTH * CARD_THUMB_HEIGHT)
#define SENTINEL 0xDEADBEEFu

/* A BGR555 colour word into a record's table at `at`. */
static void put(unsigned char *record, int at, unsigned short word)
{
    record[at] = (unsigned char)(word & 0xFF);
    record[at + 1] = (unsigned char)(word >> 8);
}

int main(void)
{
    static unsigned char record[CARD_ART_RECORD];
    static uint32_t rgba[ART_PIXELS];
    int i;

    memset(record, 0, sizeof(record));
    /* The art's table (+0x2640): entry 0 the clear word, then pure red
     * (0x001F), green (0x03E0), blue (0x7C00) and a mixed one (0x1234). */
    put(record, CARD_ART_CLUT + 0 * 2, 0x0000);
    put(record, CARD_ART_CLUT + 1 * 2, 0x001F);
    put(record, CARD_ART_CLUT + 2 * 2, 0x03E0);
    put(record, CARD_ART_CLUT + 3 * 2, 0x7C00);
    put(record, CARD_ART_CLUT + 4 * 2, 0x1234);
    /* The thumbnail's own (+0x2FE0): entry 1 green here, where the art's
     * entry 1 is red, so the two tables are told apart. */
    put(record, CARD_THUMB_CLUT + 0 * 2, 0x0000);
    put(record, CARD_THUMB_CLUT + 1 * 2, 0x03E0);
    put(record, CARD_THUMB_CLUT + 2 * 2, 0x7C00);

    /* The art (+0x0000, row by row, 102 across): 1 red at the first pixel,
     * 2 green at the last of the first row, 3 blue at the first of the
     * second, 4 mixed at the last pixel, and 0 at index 5. */
    record[CARD_ART_PIXELS + 0] = 1;
    record[CARD_ART_PIXELS + 5] = 0;
    record[CARD_ART_PIXELS + CARD_ART_WIDTH - 1] = 2;
    record[CARD_ART_PIXELS + CARD_ART_WIDTH] = 3;
    record[CARD_ART_PIXELS + ART_PIXELS - 1] = 4;
    /* The thumbnail (+0x2AE0, 40 across): 1 green at its first pixel, 2 blue
     * at the last, 3 blue at the first of its second row. */
    record[CARD_THUMB_PIXELS + 0] = 1;
    record[CARD_THUMB_PIXELS + 1] = 0;
    record[CARD_THUMB_PIXELS + CARD_THUMB_WIDTH] = 2;
    record[CARD_THUMB_PIXELS + THUMB_PIXELS - 1] = 2;

    for (i = 0; i < ART_PIXELS; i++) rgba[i] = SENTINEL;
    assert(CardPicture_FromRecord(record, 0, rgba) == 1);
    /* 0x001F: red 31 -> (31 << 3) | (31 >> 2) = 255, green and blue 0, opaque. */
    assert(rgba[0] == 0xFFFF0000u);
    /* Index 0's word is 0: see-through, alpha 0, whatever its bits. */
    assert(rgba[5] == 0x00000000u);
    /* The last pixel of row 0 is index 101, not 102: 0x03E0 is pure green. */
    assert(rgba[CARD_ART_WIDTH - 1] == 0xFF00FF00u);
    /* Row 1 starts at 102: 0x7C00 is pure blue. */
    assert(rgba[CARD_ART_WIDTH] == 0xFF0000FFu);
    /* 0x1234: red 20 -> 165 (0xA5), green 17 -> 140 (0x8C), blue 4 -> 33 (0x21). */
    assert(rgba[ART_PIXELS - 1] == 0xFFA58C21u);

    for (i = 0; i < ART_PIXELS; i++) rgba[i] = SENTINEL;
    assert(CardPicture_FromRecord(record, 1, rgba) == 1);
    /* The thumbnail's table is its own: entry 1 is green here, the art's red. */
    assert(rgba[0] == 0xFF00FF00u);
    /* Its index 0 is see-through too. */
    assert(rgba[1] == 0x00000000u);
    /* Row 1 starts at 40. */
    assert(rgba[CARD_THUMB_WIDTH] == 0xFF0000FFu);
    /* The 1280th pixel is the last: nothing is written past the thumbnail. */
    assert(rgba[THUMB_PIXELS - 1] == 0xFF0000FFu && rgba[THUMB_PIXELS] == SENTINEL);

    {
        /* An index past the small table's 64, in a record that ends where its memory does: no colour, nothing read past it. */
        unsigned char *exact = calloc(1, CARD_ART_RECORD);
        static uint32_t small[CARD_THUMB_WIDTH * CARD_THUMB_HEIGHT];
        assert(exact);
        exact[CARD_THUMB_PIXELS] = 255;
        assert(CardPicture_FromRecord(exact, 1, small) && small[0] == 0);
        free(exact);
    }
    {
        /* A duelist's face: 48 by 48 indices, then its 64 colours. An index past them has none. */
        static unsigned char face[PORTRAIT_RECORD];
        static uint32_t drawn[PORTRAIT_SIDE * PORTRAIT_SIDE];
        face[1] = 63;
        face[PORTRAIT_PIXELS - 1] = 64;
        face[PORTRAIT_PIXELS] = 0x1F; /* red */
        face[PORTRAIT_PIXELS + 63 * 2 + 1] = 0x7C; /* blue */
        CardPicture_FromPortrait(face, drawn);
        assert(drawn[0] == 0xFFFF0000u && drawn[1] == 0xFF0000FFu && drawn[PORTRAIT_PIXELS - 1] == 0);
    }
    puts("card picture: passed");
    return 0;
}
