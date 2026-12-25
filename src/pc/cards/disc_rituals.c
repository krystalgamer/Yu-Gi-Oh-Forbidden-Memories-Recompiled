#include "disc_rituals.h"
#include "pc/sdk/disc.h"
#include "game/card_constants.h"
#include <stdlib.h>
#include <string.h>

/* The disc's ritual table (disc_rituals.h), read as Duel_CheckRitual reads it:
 * five halfwords a record -- the ritual card, three tributes, the result --
 * until a ritual id of 0. The game walks the table by that stride and stops at
 * the first zero, so a record after it is never reached and is not kept. */

static int read_state; /* 0 unread, 1 read, -1 not readable */
static int *rows;      /* five ints a record */
static int count, room;

void DiscRituals_Reset(void)
{
    free(rows);
    rows = NULL;
    count = room = 0;
    read_state = 0;
}

static int add(const int *record)
{
    if (count == room) {
        int bigger = room ? room + room / 2 : 64;
        int *more;
        /* The sector holds DISC_RITUAL_MAX records at most: the last growth stops
         * there instead of failing (which would lose the records after it). */
        if (bigger > DISC_RITUAL_MAX) bigger = DISC_RITUAL_MAX;
        if (bigger <= room || (size_t)bigger > SIZE_MAX / (DISC_RITUAL_WORDS * sizeof(*rows)))
            return 0;
        more = realloc(rows, (size_t)bigger * DISC_RITUAL_WORDS * sizeof(*rows));
        if (!more) return 0;
        rows = more;
        room = bigger;
    }
    memcpy(rows + count * DISC_RITUAL_WORDS, record, DISC_RITUAL_WORDS * sizeof(*rows));
    count++;
    return 1;
}

static int read_rituals(void)
{
    static unsigned char block[DISC_RITUAL_SECTORS * 2048];
    int lba, at;
    unsigned size;
    if (read_state) return read_state > 0;
    read_state = -1;
    if (Memories_DiscOriginalFileInfo(DISC_RITUAL_WA_PATH, &lba, &size) != 0 || lba < 0 ||
        size < (unsigned)(DISC_RITUAL_SECTOR + DISC_RITUAL_SECTORS) * 2048u)
        return 0;
    if (Memories_DiscReadOriginal(lba + DISC_RITUAL_SECTOR, DISC_RITUAL_SECTORS, block) != DISC_RITUAL_SECTORS)
        return 0;
    for (at = 0; at + DISC_RITUAL_WORDS * 2 <= (int)sizeof(block); at += DISC_RITUAL_WORDS * 2) {
        int record[DISC_RITUAL_WORDS], word;
        for (word = 0; word < DISC_RITUAL_WORDS; word++)
            record[word] = block[at + word * 2] | (int)block[at + word * 2 + 1] << 8;
        if (record[0] == 0) break; /* the game's own terminator */
        /* The table's over-read past the cards is no rule either, as in disc_fusions.c: a
         * record naming no card (0 or past CARD_COUNT) is dropped, the terminator after it
         * still ending the table. */
        if (record[0] < 1 || record[0] > CARD_COUNT || record[1] < 1 || record[1] > CARD_COUNT ||
            record[2] < 1 || record[2] > CARD_COUNT || record[3] < 1 || record[3] > CARD_COUNT ||
            record[4] < 1 || record[4] > CARD_COUNT)
            continue;
        if (!add(record)) {
            free(rows);
            rows = NULL;
            count = room = 0;
            return 0;
        }
    }
    read_state = 1;
    return 1;
}

int DiscRituals_Count(void)
{
    return read_rituals() ? count : 0;
}

int DiscRituals_List(int *out, int max)
{
    int n;
    if (!out || max <= 0 || !read_rituals()) return 0;
    n = count < max ? count : max;
    if (n > 0) memcpy(out, rows, (size_t)n * DISC_RITUAL_WORDS * sizeof(*out)); /* never memcpy(out, NULL, 0) */
    return n;
}
