/* Tests for the disc's own ritual table (src/pc/cards/disc_rituals.c): the one
 * sector duel_scene.c fills gDuel_awRitualData with -- five halfwords a record,
 * the ritual card, its three tributes and the result, ended by a ritual id of 0
 * -- read from fixture bytes, never the game's data. The expected records are
 * worked out from that layout (notes/research/the-game.md "The duel blob",
 * notes/duel-card-record.md "Ritual deck-entry views",
 * tools/pc/fm_editor/gamedata.py decode_rituals is the same reading), not from
 * what the reader gives: the game stops at the first zero ritual id, so a record
 * after it is never reached. */
#ifdef NDEBUG
#undef NDEBUG /* a Release build defines it, and then the checks below would not run */
#endif
#include "pc/cards/disc_rituals.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* 5935 is where the game's ritual table has on the American disc, WA_MRG.MRG
 * offset 0xB97800 (0xB63000 + 0x34800). A wrong number here passed every test,
 * for they make their own disc from the same name. */
_Static_assert(DISC_RITUAL_SECTOR == 5935, "the ritual table's sector on the American disc");

/* WA_MRG is a file from FAKE_LBA on; the ritual table is at DISC_RITUAL_SECTOR of it. */
#define FAKE_LBA 1000
static unsigned char block[DISC_RITUAL_SECTORS * 2048];
static int disc_ok = 1, reads;

int Memories_DiscOriginalFileInfo(const char *path, int *lba, unsigned *size)
{
    assert(strcmp(path, DISC_RITUAL_WA_PATH) == 0);
    if (!disc_ok) return -1;
    *lba = FAKE_LBA;
    *size = (unsigned)(DISC_RITUAL_SECTOR + DISC_RITUAL_SECTORS) * 2048u;
    return 0;
}

int Memories_DiscReadOriginal(int lba, int sectors, void *out)
{
    assert(lba == FAKE_LBA + DISC_RITUAL_SECTOR && sectors == DISC_RITUAL_SECTORS);
    memcpy(out, block, sizeof(block));
    reads++;
    return sectors;
}

/* One record at `at`, as the disc's table holds it: five little-endian u16. */
static void record(int at, int ritual, int t1, int t2, int t3, int result)
{
    static const int words[5] = {0, 1, 2, 3, 4};
    int value[5], i;
    value[0] = ritual;
    value[1] = t1;
    value[2] = t2;
    value[3] = t3;
    value[4] = result;
    for (i = 0; i < 5; i++) {
        int word = at + words[i] * 2;
        block[word] = (unsigned char)(value[i] & 0xFF);
        block[word + 1] = (unsigned char)((value[i] >> 8) & 0xFF);
    }
}

static int list[DISC_RITUAL_MAX * DISC_RITUAL_WORDS];

/* Whether the records are exactly `want` (five ints each). */
static int records_are(const int *want, int count)
{
    int i, n = DiscRituals_List(list, DISC_RITUAL_MAX);
    if (n != count) return 0;
    for (i = 0; i < count * DISC_RITUAL_WORDS; i++) {
        if (list[i] != want[i]) return 0;
    }
    return 1;
}

static const char *records_text(void)
{
    static char text[1024];
    int i, n = DiscRituals_List(list, DISC_RITUAL_MAX);
    text[0] = '\0';
    for (i = 0; i < n * DISC_RITUAL_WORDS; i += DISC_RITUAL_WORDS) {
        snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s%d %d %d %d -> %d", i ? ", " : "",
                 list[i], list[i + 1], list[i + 2], list[i + 3], list[i + 4]);
    }
    return text;
}

#define CHECK(what, want) do { \
        if (!records_are(want, (int)(sizeof(want) / sizeof(want[0]) / DISC_RITUAL_WORDS))) { \
            printf("%s: got %s\n", what, records_text()); \
            return 1; \
        } \
    } while (0)

int main(void)
{
    memset(block, 0, sizeof(block));
    /* Bytes 0, 10 and 20: three records, then a zero ritual id at 30 ends the
     * table -- and a record written after it is never reached by the game, so
     * not read here either:
     *   100: 1, 2, 3 -> 4                    a plain record
     *   101: 722, 5, 5 -> 722                a tribute named twice: two monsters,
     *                                        and the last card's id
     *   0x1234: 10, 11, 12 -> 13             no card of that id: dropped
     *   (after the zero) 14, 15, 16 -> 17    never reached */
    record(0, 100, 1, 2, 3, 4);
    record(10, 101, 0x2D2, 5, 5, 722);
    record(20, 0x1234, 10, 11, 12, 13); /* past the cards: no rule, dropped */
    record(30, 0, 0, 0, 0, 0);  /* the terminator */
    record(40, 14, 15, 16, 17, 18); /* past the terminator at 30 */
    {
        static const int want[] = {100, 1, 2, 3, 4, 101, 0x2D2, 5, 5, 722};
        CHECK("the records", want);
    }
    assert(reads == 1); /* read once */
    DiscRituals_Count();
    assert(reads == 1);

    /* A table of nothing but the terminator: no record at all. */
    memset(block, 0, sizeof(block));
    DiscRituals_Reset();
    assert(DiscRituals_Count() == 0 && DiscRituals_List(list, DISC_RITUAL_MAX) == 0);

    /* A record and then the terminator: the table ends there. */
    memset(block, 0, sizeof(block));
    DiscRituals_Reset();
    record(0, 500, 501, 502, 503, 504);
    record(10, 0, 0, 0, 0, 0); /* the terminator, which the game stops at */
    {
        static const int want[] = {500, 501, 502, 503, 504};
        CHECK("a record and its terminator", want);
    }
    /* A record naming no card is dropped, and one after it is still read: the
     * terminator alone ends the table. */
    memset(block, 0, sizeof(block));
    DiscRituals_Reset();
    record(0, 10, 11, 0, 12, 13);      /* a tribute of 0 */
    record(10, 10, 11, 12, 13, 723);   /* a result past the cards */
    record(20, 12, 13, 14, 15, 16);
    record(30, 0, 0, 0, 0, 0);
    {
        static const int want[] = {12, 13, 14, 15, 16};
        CHECK("out-of-range records dropped", want);
    }
    /* `max` records at most, the table's first ones. */
    memset(block, 0, sizeof(block));
    DiscRituals_Reset();
    record(0, 500, 501, 502, 503, 504);
    record(10, 0, 0, 0, 0, 0);
    assert(DiscRituals_List(list, 0) == 0 && DiscRituals_List(list, 1) == 1 && list[0] == 500);

    /* A full table: DISC_RITUAL_MAX records, every place of the sector a record
     * and no terminator. Every one of them is read: the last ones too. */
    memset(block, 0, sizeof(block));
    DiscRituals_Reset();
    for (int i = 0; i < DISC_RITUAL_MAX; i++) record(i * DISC_RITUAL_WORDS * 2, i + 1, 1, 2, 3, 4);
    {
        int n = DiscRituals_List(list, DISC_RITUAL_MAX);
        assert(n == DISC_RITUAL_MAX);
        assert(list[0] == 1 && list[(DISC_RITUAL_MAX - 1) * DISC_RITUAL_WORDS] == DISC_RITUAL_MAX);
        assert(DiscRituals_Count() == DISC_RITUAL_MAX);
        /* Asking for more than the table has: the table's length, not the ask. */
        assert(DiscRituals_List(list, DISC_RITUAL_MAX + 1) == DISC_RITUAL_MAX);
        assert(DiscRituals_List(list, DISC_RITUAL_MAX * 2) == DISC_RITUAL_MAX);
    }

    DiscRituals_Reset();
    disc_ok = 0;
    assert(DiscRituals_Count() == 0);
    assert(DiscRituals_List(list, DISC_RITUAL_MAX) == 0);
    printf("disc rituals: ok\n");
    return 0;
}
