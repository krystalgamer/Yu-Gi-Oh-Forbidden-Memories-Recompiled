/* Tests for the disc's own equip table (src/pc/cards/disc_equips.c): the five
 * sectors duel_scene.c fills gDuel_awEquipTable with -- {u16 equip, u16 count,
 * u16 monsters[count]} records, ended by a 0 equip -- read from fixture bytes,
 * never the game's data. The expected pairs are worked out from that layout
 * (notes/research/fusion-and-drop-tables/; tools/pc/fm_editor/gamedata.py
 * decode_equips is the same reading), not from what the reader gives: the
 * first record of an equip is the one Duel_CheckEquip answers with, a monster
 * of 0 is no card, and a record running past the block keeps only what is in
 * it. */
#ifdef NDEBUG
#undef NDEBUG /* a Release build defines it, and then the checks below would not run */
#endif
#include "pc/cards/disc_equips.h"
#include "game/card_constants.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* 5898 is where the game's equip table has on the American disc, WA_MRG.MRG
 * offset 0xB85000 (0xB63000 + 0x22000). A wrong number here passed every test,
 * for they make their own disc from the same name. */
_Static_assert(DISC_EQUIP_SECTOR == 5898, "the equip table's sector on the American disc");

/* WA_MRG is a file from FAKE_LBA on; the equip block of terrain 0 starts at
 * DISC_EQUIP_SECTOR of it. */
#define FAKE_LBA 1000
static unsigned char block[DISC_EQUIP_SECTORS * 2048];
static int disc_ok = 1, reads;

int Memories_DiscOriginalFileInfo(const char *path, int *lba, unsigned *size)
{
    assert(strcmp(path, DISC_EQUIP_WA_PATH) == 0);
    if (!disc_ok) return -1;
    *lba = FAKE_LBA;
    *size = (unsigned)(DISC_EQUIP_SECTOR + DISC_EQUIP_SECTORS) * 2048u;
    return 0;
}

int Memories_DiscReadOriginal(int lba, int sectors, void *out)
{
    assert(lba == FAKE_LBA + DISC_EQUIP_SECTOR && sectors == DISC_EQUIP_SECTORS);
    memcpy(out, block, sizeof(block));
    reads++;
    return sectors;
}

/* A record at `at` of `count` monsters (the list may hold 0s, written as they
 * are): the game's own layout. */
static void record(int at, int equip, int count, const int *monsters)
{
    unsigned char *p = block + at;
    int i;
    p[0] = (unsigned char)equip;
    p[1] = (unsigned char)(equip >> 8);
    p[2] = (unsigned char)count;
    p[3] = (unsigned char)(count >> 8);
    for (i = 0; i < count; i++) {
        p[4 + 2 * i] = (unsigned char)monsters[i];
        p[5 + 2 * i] = (unsigned char)(monsters[i] >> 8);
    }
}

/* The pairs as "equip monster", printed when a check fails. */
static const char *pairs_text(void)
{
    static char text[1024];
    static int list[DISC_EQUIP_LIST_MAX * 2];
    int i, n = DiscEquips_List(list, DISC_EQUIP_LIST_MAX);
    text[0] = '\0';
    for (i = 0; i < n; i++)
        snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s%d %d", i ? ", " : "", list[i * 2],
                 list[i * 2 + 1]);
    return text;
}

static int list[DISC_EQUIP_LIST_MAX * 2];

/* Whether the pairs are exactly `want` (equip, monster pairs). */
static int pairs_are(const int *want, int count)
{
    int i, n = DiscEquips_List(list, DISC_EQUIP_LIST_MAX);
    if (n != count) return 0;
    for (i = 0; i < count; i++) {
        if (list[i * 2] != want[i * 2] || list[i * 2 + 1] != want[i * 2 + 1]) return 0;
    }
    return 1;
}

#define CHECK(what, want) do { \
        if (!pairs_are(want, (int)(sizeof(want) / sizeof(want[0]) / 2))) { \
            printf("%s: got %s\n", what, pairs_text()); \
            return 1; \
        } \
    } while (0)

int main(void)
{
    static const int two[] = {12, 13};
    static const int one[] = {14};
    static const int with_zero[] = {1, 0, 2};
    static const int none[] = {0};
    memset(block, 0, sizeof(block));
    /* Records laid out one after another, as the disc has them:
     *   20: 12, 13         then 20 again: 14 (never read: the first record wins)
     *   21: 1, 0, 2        a 0 is no card
     *   30: none           a record of no monsters
     *   40: ...            a count past the block: what is in it is kept, and the
     *                      record's key is past the disc's last card
     */
    record(0, 20, 2, two);
    record(8, 20, 1, one);
    record(14, 21, 3, with_zero);
    record(24, 30, 1, none);
    {
        static const int want[] = {20, 12, 20, 13, 21, 1, 21, 2};
        CHECK("the records", want);
        assert(DiscEquips_Count() == (int)(sizeof(want) / sizeof(want[0]) / 2)); /* a pair per row */
    }
    assert(reads == 1); /* read once */
    DiscEquips_Count();
    assert(reads == 1);

    /* A count that runs past the block: the monsters inside it are kept, and
     * the walk stops there, never reading past the block. */
    memset(block, 0, sizeof(block));
    DiscEquips_Reset();
    {
        unsigned char *p = block;
        p[0] = 50; p[1] = 0;      /* equip 50 */
        p[2] = 0x70; p[3] = 0x17; /* 6000 monsters: the block holds fewer */
        p[4] = 7;  p[5] = 0;
    }
    {
        static const int want[] = {50, 7};
        CHECK("a record past the end", want);
    }

    /* A key past the disc's cards still ends the table at a 0: the game's
     * table holds what it holds, and each monster is a card of the disc's.
     * The first record of an equip is the one read: a second of the same
     * equip, even with a monster the first lacks, adds nothing. */
    memset(block, 0, sizeof(block));
    DiscEquips_Reset();
    {
        static const int past[] = {723, 19};
        static const int next[] = {5};
        static const int again[] = {18, 19};
        record(0, 60, 2, past);
        record(8, 61, 1, next);
        record(14, 60, 2, again);
    }
    {
        static const int want[] = {60, 19, 61, 5};
        CHECK("a monster past the disc's cards, and an equip twice", want);
    }

    DiscEquips_Reset();
    disc_ok = 0;
    assert(DiscEquips_Count() == 0);
    assert(DiscEquips_List(list, DISC_EQUIP_LIST_MAX) == 0);
    printf("disc equips: ok\n");
    return 0;
}
