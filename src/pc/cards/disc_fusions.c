#include "disc_fusions.h"
#include "pc/sdk/disc.h"
#include "game/card_constants.h"
#include <stdlib.h>
#include <string.h>

/* The disc's fusion table (disc_fusions.h), read as Duel_CheckFusion reads it:
 * for the lower card of a pair, its byte offset, then the records it points
 * at, each a count and 5-byte groups of two pairs. A pair is kept under the
 * smaller card, and the first record that names it is the one the game
 * answers with: later ones are dropped here, as they would never be used. */

static int read_state; /* 0 unread, 1 read, -1 not readable */
static int *rows;      /* low, high, result */
static int count, room;

void DiscFusions_Reset(void)
{
    free(rows);
    rows = NULL;
    count = room = 0;
    read_state = 0;
}

static int add(int low, int high, int result)
{
    if (count == room) {
        int bigger = room ? room + room / 2 : 1024;
        int *more;
        if (bigger > DISC_FUSION_LIST_MAX || (size_t)bigger > SIZE_MAX / (3 * sizeof(*rows))) return 0;
        more = realloc(rows, (size_t)bigger * 3 * sizeof(*rows));
        if (!more) return 0;
        rows = more;
        room = bigger;
    }
    rows[count * 3] = low;
    rows[count * 3 + 1] = high;
    rows[count * 3 + 2] = result;
    count++;
    return 1;
}

static int read_fusions(void)
{
    static unsigned char block[DISC_FUSION_SECTORS * 2048];
    const unsigned char *table = block;
    static unsigned char seen[CARD_COUNT + 1]; /* per card: the partners a record already named */
    int a, lba;
    unsigned size;
    if (read_state) return read_state > 0;
    read_state = -1;
    if (Memories_DiscOriginalFileInfo(DISC_FUSION_WA_PATH, &lba, &size) != 0 || lba < 0 ||
        size < (unsigned)(DISC_FUSION_SECTOR + DISC_FUSION_SECTORS) * 2048u)
        return 0;
    if (Memories_DiscReadOriginal(lba + DISC_FUSION_SECTOR, DISC_FUSION_SECTORS, block) != DISC_FUSION_SECTORS)
        return 0;
    for (a = 1; a <= CARD_COUNT; a++) {
        const unsigned char *p;
        int pairs;
        unsigned offset = (unsigned)table[a * 2] | (unsigned)table[a * 2 + 1] << 8;
        /* An offset at the very end of the block leaves no room for the bytes
         * after it: each is checked before it is read (the game's table is
         * whole, but a bad offset is no reason to read past this one). */
        if (offset == 0 || offset >= sizeof(block)) continue;
        p = table + offset;
        pairs = p[0];
        if (pairs == 0) {
            if ((size_t)(p - table) + 2 > sizeof(block)) continue;
            pairs = FUSION_TABLE_EXTENDED_COUNT_BASE - p[1];
            p++;
        }
        p++;
        memset(seen, 0, sizeof(seen));
        while (pairs > 0 && (size_t)(p - table) + FUSION_TABLE_ENTRY_SIZE <= sizeof(block)) {
            int group = p[0];
            for (int k = 0; k < FUSION_TABLE_PAIRS_PER_ENTRY; k++) {
                int shift_partner = k ? FUSION_TABLE_SECOND_PARTNER_SHIFT : FUSION_TABLE_FIRST_PARTNER_SHIFT;
                int shift_result = k ? FUSION_TABLE_SECOND_RESULT_SHIFT : FUSION_TABLE_FIRST_RESULT_SHIFT;
                int partner = ((group << shift_partner) & FUSION_TABLE_CARD_ID_HIGH_MASK) | p[1 + 2 * k];
                int result = ((group << shift_result) & FUSION_TABLE_CARD_ID_HIGH_MASK) | p[2 + 2 * k];
                /* The game looks a pair up by its smaller card only: a partner
                 * below it is never asked. The table's over-read past the cards
                 * is no rule either. */
                if (partner < a || partner > CARD_COUNT) continue;
                /* The first record naming a pair is the one the game answers
                 * with: a later one is never reached, even when it is no card. */
                if (seen[partner]) continue;
                seen[partner] = 1;
                if (result < 1 || result > CARD_COUNT) continue;
                if (!add(a, partner, result)) {
                    free(rows);
                    rows = NULL;
                    count = room = 0;
                    return 0;
                }
            }
            p += FUSION_TABLE_ENTRY_SIZE;
            pairs -= FUSION_TABLE_PAIRS_PER_ENTRY;
        }
    }
    read_state = 1;
    return 1;
}

int DiscFusions_Count(void)
{
    return read_fusions() ? count : 0;
}

int DiscFusions_List(int *out, int max)
{
    int n;
    if (!out || max <= 0 || !read_fusions()) return 0;
    n = count < max ? count : max;
    memcpy(out, rows, (size_t)n * 3 * sizeof(*out));
    return n;
}
