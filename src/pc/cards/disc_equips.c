#include "disc_equips.h"
#include "pc/sdk/disc.h"
#include "game/card_constants.h"
#include <stdlib.h>
#include <string.h>

/* The disc's equip table (disc_equips.h), read as Duel_CheckEquip reads it:
 * {u16 equip, u16 count, u16 monsters[count]} records until an equip of 0.
 * The first record of an equip is the one the game answers with (it returns
 * at that record whether or not a monster of it matched), so later ones are
 * dropped here, as they would never be used. */

static int read_state; /* 0 unread, 1 read, -1 not readable */
static int *pairs;     /* equip, monster */
static int count, room;

void DiscEquips_Reset(void)
{
    free(pairs);
    pairs = NULL;
    count = room = 0;
    read_state = 0;
}

static int add(int equip, int monster)
{
    if (count == room) {
        int bigger = room ? room + room / 2 : 1024;
        int *more;
        if (bigger > DISC_EQUIP_LIST_MAX || (size_t)bigger > SIZE_MAX / (2 * sizeof(*pairs))) return 0;
        more = realloc(pairs, (size_t)bigger * 2 * sizeof(*pairs));
        if (!more) return 0;
        pairs = more;
        room = bigger;
    }
    pairs[count * 2] = equip;
    pairs[count * 2 + 1] = monster;
    count++;
    return 1;
}

static int read_equips(void)
{
    static unsigned char block[DISC_EQUIP_SECTORS * 2048];
    static unsigned char seen[CARD_COUNT + 1]; /* per equip: a record already read */
    const unsigned char *p = block;
    int lba;
    unsigned size;
    if (read_state) return read_state > 0;
    read_state = -1;
    if (Memories_DiscOriginalFileInfo(DISC_EQUIP_WA_PATH, &lba, &size) != 0 || lba < 0 ||
        size < (unsigned)(DISC_EQUIP_SECTOR + DISC_EQUIP_SECTORS) * 2048u)
        return 0;
    if (Memories_DiscReadOriginal(lba + DISC_EQUIP_SECTOR, DISC_EQUIP_SECTORS, block) != DISC_EQUIP_SECTORS)
        return 0;
    memset(seen, 0, sizeof(seen));
    while ((size_t)(p - block) + 4 <= sizeof(block)) {
        size_t left = sizeof(block) - (size_t)(p - block) - 4;
        int equip = p[0] | p[1] << 8;
        /* How many of the record's monsters are in the block: the game's table
         * is whole, but a bad count is no reason to read past this one. */
        int wanted = p[2] | p[3] << 8;
        int monsters = (size_t)wanted > left / 2 ? (int)(left / 2) : wanted;
        int i, first = equip <= CARD_COUNT && !seen[equip];
        if (equip == 0) break;
        p += 4;
        if (first) seen[equip] = 1;
        for (i = 0; i < monsters; i++) {
            int monster = p[2 * i] | p[2 * i + 1] << 8;
            /* A monster past the disc's cards is the table's over-read: the
             * game's check never matches one (cards.h keeps ids to the disc's). */
            if (!first || monster == 0 || monster > CARD_COUNT) continue;
            if (!add(equip, monster)) {
                free(pairs);
                pairs = NULL;
                count = room = 0;
                return 0;
            }
        }
        p += 2 * monsters;
        /* A record that ran past the block is the last one there is. */
        if (monsters < wanted) break;
    }
    read_state = 1;
    return 1;
}

int DiscEquips_Count(void)
{
    return read_equips() ? count : 0;
}

int DiscEquips_List(int *out, int max)
{
    int n;
    if (!out || max <= 0 || !read_equips()) return 0;
    n = count < max ? count : max;
    if (n <= 0) return 0; /* the table can be empty, and then `pairs` is NULL */
    memcpy(out, pairs, (size_t)n * 2 * sizeof(*out));
    return n;
}
