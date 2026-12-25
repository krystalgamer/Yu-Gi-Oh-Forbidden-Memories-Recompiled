/* Tests for the disc's own fusion table (src/pc/cards/disc_fusions.c): the
 * 32-sector block duel_scene.c fills gDuel_aFusionTable with -- a u16 byte
 * offset per card id, then the pair records Duel_CheckFusion walks -- read
 * from fixture bytes, never the game's data. The expected rows are worked out
 * from that layout (notes/gameplay-tables.md; tools/pc/fm_editor/gamedata.py
 * decode_fusions is the same reading), not from what the reader gives: a pair
 * is kept under the smaller card, the first record naming it wins, and a
 * partner or result past the disc's cards is the table's over-read, no rule. */
#ifdef NDEBUG
#undef NDEBUG /* a Release build defines it, and then the checks below would not run */
#endif
#include "pc/cards/disc_fusions.h"
#include "game/card_constants.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* 5903 is where the game's fusion table has on the American disc, WA_MRG.MRG
 * offset 0xB87800. A wrong number here passed every test, for they make their
 * own disc from the same name. */
_Static_assert(DISC_FUSION_SECTOR == 5903, "the fusion table's sector on the American disc");

/* WA_MRG is a file from FAKE_LBA on; the fusion block of terrain 0 starts at
 * DISC_FUSION_SECTOR of it. */
#define FAKE_LBA 1000
static unsigned char block[DISC_FUSION_SECTORS * 2048];
static int disc_ok = 1, reads;

int Memories_DiscOriginalFileInfo(const char *path, int *lba, unsigned *size)
{
    assert(strcmp(path, DISC_FUSION_WA_PATH) == 0);
    if (!disc_ok) return -1;
    *lba = FAKE_LBA;
    *size = (unsigned)(DISC_FUSION_SECTOR + DISC_FUSION_SECTORS) * 2048u;
    return 0;
}

int Memories_DiscReadOriginal(int lba, int sectors, void *out)
{
    assert(lba == FAKE_LBA + DISC_FUSION_SECTOR && sectors == DISC_FUSION_SECTORS);
    memcpy(out, block, sizeof(block));
    reads++;
    return sectors;
}

/* Card `low`'s record at `at`: `count` pairs, two to a 5-byte group, (partner,
 * result). Count 0 is the extended form: the second byte says 0x1FF - how many
 * pairs there are (so how_many here, as the game reads it). A group's second
 * pair is only there when both pairs are. */
static void record(int low, int at, int count, const int (*pairs)[2], int how_many)
{
    unsigned short *offsets = (unsigned short *)block;
    unsigned char *p = block + at;
    int i;
    offsets[low] = (unsigned short)at;
    p[0] = (unsigned char)count;
    p[1] = count ? 0 : (unsigned char)(FUSION_TABLE_EXTENDED_COUNT_BASE - how_many);
    p += count ? 1 : 2; /* the extended count is the two bytes */
    for (i = 0; i < how_many; i++) {
        unsigned char *group = p + (i / 2) * FUSION_TABLE_ENTRY_SIZE;
        int second = i % 2;
        int shift_partner = second ? FUSION_TABLE_SECOND_PARTNER_SHIFT : FUSION_TABLE_FIRST_PARTNER_SHIFT;
        int shift_result = second ? FUSION_TABLE_SECOND_RESULT_SHIFT : FUSION_TABLE_FIRST_RESULT_SHIFT;
        int partner = pairs[i][0], result = pairs[i][1];
        /* The high two bits of both go in the group's first byte, where the game
         * shifts them out of it: bit 8 of the value lands at (8 - shift). */
        if (i % 2 == 0 || how_many % 2 == 0) {
            group[0] |= (unsigned char)(((partner >> 8) << (8 - shift_partner)) |
                                       ((result >> 8) << (8 - shift_result)));
        }
        group[1 + 2 * second] = (unsigned char)partner;
        group[2 + 2 * second] = (unsigned char)result;
    }
}

/* The rows as "low high result", printed when a check fails. */
static const char *rows_text(void)
{
    static char text[1024];
    static int list[DISC_FUSION_LIST_MAX * 3];
    int i, n = DiscFusions_List(list, DISC_FUSION_LIST_MAX);
    text[0] = '\0';
    for (i = 0; i < n; i++)
        snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s%d %d %d", i ? ", " : "",
                 list[i * 3], list[i * 3 + 1], list[i * 3 + 2]);
    return text;
}

static int list[DISC_FUSION_LIST_MAX * 3];

/* Whether the rows are exactly `want` (low, high, result triples). */
static int rows_are(const int *want, int count)
{
    int i, n = DiscFusions_List(list, DISC_FUSION_LIST_MAX);
    if (n != count) return 0;
    for (i = 0; i < count; i++) {
        if (list[i * 3] != want[i * 3] || list[i * 3 + 1] != want[i * 3 + 1] ||
            list[i * 3 + 2] != want[i * 3 + 2]) return 0;
    }
    return 1;
}

#define CHECK(what, want) do { \
        if (!rows_are(want, (int)(sizeof(want) / sizeof(want[0]) / 3))) { \
            printf("%s: got %s\n", what, rows_text()); \
            return 1; \
        } \
    } while (0)

int main(void)
{
    static const int two[][2] = {{12, 40}, {13, 41}};
    static const int three[][2] = {{14, 42}, {15, 43}, {16, 44}};
    static const int once[][2] = {{14, 42}};
    static const int twice[][2] = {{12, 40}, {12, 41}};
    static const int junk[][2] = {{13, 40}, {5, 9}, {8, 11}};
    static const int no_result[][2] = {{9, 0}, {10, 42}};
    static const int past[][2] = {{723, 42}, {10, 722}};
    memset(block, 0, sizeof(block));
    /* Records far from the offsets (bytes 0..1445 for 722 cards) and from each
     * other, so no record's bytes are another card's offset. Card 4's extended
     * record says 0x1FF - 3 = 508 pairs, so the game reads on past the three
     * written ones: the next records are far enough that it reads zeros only
     * (a partner of 0, no card):
     *   3: 12 -> 40, 13 -> 41                 a plain count
     *   4: 14 -> 42, 15 -> 43, 16 -> 44       the extended count (0x1FF - 3)
     *   5: 14 -> 42
     *   6: 12 -> 40, 12 -> 41                 the first record of a pair wins, even
     *                                        when the second is no card
     *   7: 13 -> 40, 5 -> 9, 8 -> 11          a partner below it is never asked
     *                                        (card 7 looks up 5 only)
     *   8: 9 -> 0, 10 -> 42                   a result of 0 is no card, so no rule
     *   9: 723 -> 42, 10 -> 722               past the disc's cards (723, and the
     *                                        result), dropped; (9, 10) is kept, as
     *                                        the game would answer it */
    record(3, 2000, 2, two, 2);
    record(4, 2100, 0, three, 3);
    record(5, 4000, 1, once, 1);
    record(6, 4100, 2, twice, 2);
    record(7, 4200, 3, junk, 3);
    record(8, 4300, 2, no_result, 2);
    record(9, 4400, 2, past, 2);

    {
        static const int want[] = {3, 12, 40, 3, 13, 41, 4, 14, 42, 4, 15, 43, 4, 16, 44,
                                   5, 14, 42, 6, 12, 40, 7, 13, 40, 7, 8, 11, 8, 10, 42, 9, 10, 722};
        CHECK("the records", want);
    }
    assert(reads == 1); /* read once */
    DiscFusions_Count();
    assert(reads == 1);

    /* An offset at the very end of the block: card 10's is the last byte, so its
     * count is 0 and the second byte would be past the block (the reader must
     * not read it); card 11's leaves two bytes, a count of 200 pairs with no
     * room for one; card 12's record runs past the block's end after one group.
     * None is a rule, and none reads past the block. */
    memset(block, 0, sizeof(block));
    DiscFusions_Reset();
    {
        unsigned short *offsets = (unsigned short *)block;
        int last = (int)sizeof(block);
        offsets[10] = (unsigned short)(last - 1);
        offsets[11] = (unsigned short)(last - 2);
        block[last - 2] = 200;                 /* count 200 */
        offsets[12] = (unsigned short)(last - 6);
        block[last - 6] = 4;                   /* count 4: two groups, the second past the end */
        block[last - 4] = 13;                  /* 12 + 13 -> 40 in the first group */
        block[last - 3] = 40;
    }
    {
        static const int want[] = {12, 13, 40};
        CHECK("an offset at the end", want);
    }

    DiscFusions_Reset();
    disc_ok = 0;
    assert(DiscFusions_Count() == 0);
    assert(DiscFusions_List(list, DISC_FUSION_LIST_MAX) == 0);
    printf("disc fusions: ok\n");
    return 0;
}
