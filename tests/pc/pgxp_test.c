#include "pc/compat/pgxp.h"
#include "pc/compat/gte.h"
#include <assert.h>
#include <string.h>

static uint32_t link_of(const void *p) { return (uint32_t)(uintptr_t)p & 0xffffffu; }
static uint32_t at_of(const void *p) { return (uint32_t)(uintptr_t)p; }

/* With positions (Pgxp_Positions): only what the game stored in place, or in
 * what the primitive is a copy of, is drawn where it exactly is. */
static void positions(void)
{
    /* A flat triangle, as the game makes it to the side and copies it. */
    uint32_t made[] = {0x04000000, 0x20000000, 0x0014000a, 0x0014000a, 0x001e000a}, packet[5], next[5], apart = 0x0014000b;
    uint32_t mods[] = {0x04000000, 0x20000000, 0x00300030, 0x00400030, 0x001e000a};
    const float a[] = {10.25f, 20.5f, 100}, b[] = {10.75f, 20.25f, 120}, c[] = {10.5f, 30.5f, 90}, d[] = {11.5f, 20.5f, 80};
    float x, y, w, xyw[3];
    Pgxp_Active = Pgxp_Positions = 1;
    Pgxp_NextFrame();
    Pgxp_StoredTo(at_of(&made[2]), made[2], a);
    Pgxp_StoredTo(at_of(&made[3]), made[3], b);
    Pgxp_StoredTo(at_of(&made[4]), made[4], c);
    memcpy(packet, made, sizeof(packet));
    Pgxp_AddPrim(packet);
    /* Two of its corners have one word: each has its own place all the same. */
    assert(Pgxp_FindAt(link_of(&packet[2]), packet[2], &x, &y, &w) == 1 && x == a[0] && y == a[1] && w == a[2]);
    assert(Pgxp_FindAt(link_of(&packet[3]), packet[3], &x, &y, &w) == 1 && x == b[0] && w == b[2]);
    assert(Pgxp_FindAt(link_of(&packet[4]), packet[4], &x, &y, &w) == 1 && y == c[1]);
    assert(Pgxp_StoredAt(&made[3], xyw) && xyw[0] == b[0]);

    /* The next has one of its corners written by hand: whole pixels for all three, as its neighbours by the same
     * code have them, and the depths of the words it stored. */
    memcpy(next, made, sizeof(next));
    next[2] = apart;
    Pgxp_StoredTo(at_of(&apart), apart, d);
    Pgxp_StoredTo(at_of(&next[3]), made[3], b);
    Pgxp_StoredTo(at_of(&next[4]), made[4], c);
    Pgxp_AddPrim(next);
    assert(Pgxp_FindAt(link_of(&next[4]), next[4], &x, &y, &w) == 1 && x == 10 && y == 30 && w == c[2]);

    /* Copied, and the game says from where. */
    Pgxp_Copied(&next[2], &apart);
    Pgxp_AddPrim(next);
    assert(Pgxp_FindAt(link_of(&next[2]), next[2], &x, &y, &w) == 1 && x == d[0]);
    assert(Pgxp_FindAt(link_of(&next[4]), next[4], &x, &y, &w) == 1 && y == c[1]);

    /* A corner with no place (off the screen, say) keeps its word, the others their places. */
    Pgxp_StoredTo(at_of(&next[2]), next[2], NULL);
    Pgxp_AddPrim(next);
    assert(Pgxp_FindAt(link_of(&next[2]), next[2], &x, &y, &w) == -1);
    assert(Pgxp_FindAt(link_of(&next[4]), next[4], &x, &y, &w) == 1 && y == c[1]);

    /* A mod's own, which says no place: its words get the places it gave, as with textures alone. */
    Pgxp_Stored(mods[4], c);
    Pgxp_AddPrim(mods);
    assert(Pgxp_FindAt(link_of(&mods[4]), mods[4], &x, &y, &w) == 1 && x == c[0] && y == c[1] && w == c[2]);

    /* A state is loaded: nothing kept is found, neither where it was put nor by its word. */
    Pgxp_StoredTo(at_of(&next[2]), next[2], d);
    Pgxp_Project(0x00550055, 85.5, 85.5, 70);
    assert(Pgxp_Find(0x00550055, &x, &y, &w));
    Pgxp_StateLoaded();
    assert(Pgxp_FindAt(link_of(&mods[4]), mods[4], &x, &y, &w) == 0 && !Pgxp_Find(0x00550055, &x, &y, &w));
    assert(!Pgxp_StoredAt(&next[2], xyw));
    Pgxp_Positions = 0;
}

/* Pgxp_Exactly against the sum in full, and Pgxp_Area. */
static void exactly(void)
{
    static const uint32_t hs[] = {200, 300, 512, 1000, 2047, 2048, 60000};
    const float a[] = {0, 0}, b[] = {0.25f, 0}, c[] = {0, 0.00390625f};
    uint32_t seed = 1;
    int i;
    for (i = 0; i < 200000; i++) {
        const uint32_t h = hs[i % 7];
        int32_t side, ahead;
        double want, got;
        seed = seed * 1664525u + 1013904223u;
        side = (int32_t)(seed >> 8) % 0x80000 * (seed & 1 ? -1 : 1);
        seed = seed * 1664525u + 1013904223u;
        ahead = (int32_t)(h * 8 + 16 + (seed >> 8) % 0x100000);
        got = Pgxp_Exactly(side, ahead, h, 160 << 16) / 256.0;
        want = 160 + (double)h * side / ahead;
        assert(got - want < 0.0040 + (h > 2047 ? 0.02 * (want < 0 ? 1 - want : want + 1) : 0));
        assert(want - got < 0.0040 + (h > 2047 ? 0.02 * (want < 0 ? 1 - want : want + 1) : 0));
    }
    assert(Pgxp_Area(a, b, c) > 0 && Pgxp_Area(a, c, b) < 0 && Pgxp_Area(a, b, b) == 0);
}

/* The polygons nearly edge-on, from a table of three entries to their places in
 * the list: entry 2 leads to 1, 1 to 0, 0 to the end. */
static void edges(void)
{
    uint32_t tags[3], words[14] = {0x24000000}, first, second;
    float xyw[4][3] = {{0}};
    const PgxpEdge *list;
    unsigned from;
    Pgxp_Positions = 1;
    tags[0] = 0xffffff;
    tags[1] = link_of(&tags[0]);
    tags[2] = link_of(&tags[1]);
    assert(!Pgxp_EdgesBegin()); /* none */
    words[1] = 1, Pgxp_Edge(tags[2], words, 7, xyw, 3); /* entry 2, still empty */
    first = 0x100, second = 0x200;                      /* two packets come after it */
    tags[2] = second;
    words[1] = 2, Pgxp_Edge(tags[2], words, 7, xyw, 3);
    words[1] = 3, Pgxp_Edge(tags[2], words, 7, xyw, 3); /* sorted after 2: drawn before it */
    words[1] = 4, Pgxp_Edge(tags[0], words, 7, xyw, 3); /* the end */
    assert(Pgxp_Edges() == 4 && Pgxp_EdgeAt(3)->packet[0] == 7u << 24 && Pgxp_EdgeAt(3)->packet[2] == 4);
    assert(Pgxp_EdgesBegin());
    Pgxp_EdgesNode(link_of(&tags[2]), 0);
    Pgxp_EdgesNode(second, 0);
    Pgxp_EdgesNode(first, 8);
    Pgxp_EdgesNode(link_of(&tags[1]), 16);
    Pgxp_EdgesNode(link_of(&tags[0]), 16);
    Pgxp_EdgesNode(0xffffff, 16);
    assert(Pgxp_EdgesEnd(&list) == 4 && Pgxp_Edges() == 0);
    assert(list[0].packet[2] == 3 && list[0].before == 0 && list[1].packet[2] == 2 && list[1].before == 0);
    assert(list[2].packet[2] == 1 && list[2].before == 16 && list[3].packet[2] == 4 && list[3].before == 16);

    /* A model's own table, moved and made one chain that goes into the frame's. */
    words[1] = 5, Pgxp_Edge(0x100, words, 7, xyw, 3); /* another model's, before it */
    from = Pgxp_Edges();
    tags[1] = 0x300, tags[2] = link_of(&tags[1]);
    words[1] = 6, Pgxp_Edge(tags[2], words, 7, xyw, 3); /* entry 2 is empty: what 1 has */
    words[1] = 7, Pgxp_Edge(0x300, words, 7, xyw, 3);
    words[1] = 8, Pgxp_Edge(link_of(&tags[0]), words, 7, xyw, 3); /* after all of 1, and 0 is empty: the last */
    words[1] = 9, Pgxp_Edge(0xffffff, words, 7, xyw, 3);
    Pgxp_MoveEdges(from, 0x80000300, 0x20, 0x1000);
    tags[1] = 0x1300;
    Pgxp_EdgesFlat(from, tags, 3, 0xffffff);
    assert(Pgxp_EdgeAt(0)->before == 0x100 && Pgxp_EdgeAt(from)->before == 0x1300 && Pgxp_EdgeAt(from + 1)->before == 0x1300);
    assert(Pgxp_EdgeAt(from + 2)->before == PGXP_EDGE_LAST && Pgxp_EdgeAt(from + 3)->before == PGXP_EDGE_LAST);
    Pgxp_EdgesLast(from, 0x80000500);
    assert(Pgxp_EdgeAt(from + 2)->before == 0x500);
    Pgxp_DropEdges(from);
    assert(Pgxp_Edges() == 1);
    /* What it lay before is not in this list: gone with the frame. */
    assert(Pgxp_EdgesBegin());
    Pgxp_EdgesNode(0xffffff, 4);
    assert(Pgxp_EdgesEnd(&list) == 0 && Pgxp_Edges() == 0);
    Pgxp_Positions = 0;
    Pgxp_Edge(0xffffff, words, 7, xyw, 3);
    assert(Pgxp_Edges() == 0);
}

int main(void)
{
    uint32_t packet[] = {0x04ffffff, 0x20000000, 0x0014000a, 0x00140014, 0x001e000a};
    uint32_t address = ((uint32_t)(uintptr_t)packet & 0x00ffffffu) + 8;
    float a[] = {10.25f, 20.5f, 100.0f}, b[] = {10.75f, 20.5f, 120.0f};
    float x, y, w;
    exactly();
    edges();
    positions();
    Pgxp_NextFrame();
    Pgxp_NextFrame();
    Pgxp_Active = 1;
    Pgxp_Project(packet[2], a[0], a[1], a[2]);
    Pgxp_Project(packet[2], b[0], b[1], b[2]);
    assert(!Pgxp_Find(packet[2], &x, &y, &w)); /* ambiguous by value */
    Pgxp_Stored(packet[2], a);
    Pgxp_AddPrim(packet);
    assert(Pgxp_FindAt(address, packet[2], &x, &y, &w) == 1 && x == a[0]);

    /* The same packet buffer is reused for a primitive without GTE stores.
     * An unchanged rounded word must not inherit the previous projection. */
    Pgxp_AddPrim(packet);
    assert(Pgxp_FindAt(address, packet[2], &x, &y, &w) == 0);
    Pgxp_Stored(packet[2], a);
    Pgxp_Stored(packet[2], b);
    Pgxp_AddPrim(packet);
    assert(Pgxp_FindAt(address, packet[2], &x, &y, &w) == -1);
    Pgxp_Stored(packet[2], a);
    Pgxp_AddPrim(packet);
    Pgxp_NextFrame();
    assert(Pgxp_FindAt(address, packet[2], &x, &y, &w) == 1);
    Pgxp_NextFrame();
    assert(Pgxp_FindAt(address, packet[2], &x, &y, &w) == 0);

    /* GsSortPoly copies the stored word moved by its offset: the packet's
     * word is (15, 17), and the precise position moves with it. */
    Pgxp_Stored(0x0014000a, a);
    packet[2] = 0x0011000f;
    Pgxp_AddPrimMoved(packet, 5, -3);
    assert(Pgxp_FindAt(address, packet[2], &x, &y, &w) == 1 && x == a[0] + 5 && y == a[1] - 3 && w == a[2]);

    /* The big card's scope: nothing is tracked outside it (setting off), and
     * inside it the stored words are kept (FindAt says 2) whatever PGXP is. */
    {
        uint32_t card[] = {0x04ffffff, 0x2c000000, 0x0016000c, 0x00160016, 0x00200010};
        uint32_t card_at = ((uint32_t)(uintptr_t)card & 0x00ffffffu) + 8;
        Pgxp_Active = 0;
        Pgxp_CardAllowed = 0;
        Pgxp_CardBegin();
        assert(Pgxp_Active == 0 && !Pgxp_CardSeen()); /* not allowed: nothing begins */
        Pgxp_CardAllowed = 1;
        Pgxp_CardBegin();
        assert(Pgxp_Active == 1);
        Pgxp_Stored(card[2], a);
        Pgxp_AddPrim(card);
        Pgxp_CardEnd();
        assert(Pgxp_Active == 0 && Pgxp_CardSeen());
        assert(Pgxp_FindAt(card_at, card[2], &x, &y, &w) == 2 && x == a[0] && y == a[1]);
        Pgxp_CardEnd(); /* ending twice changes nothing */
        assert(Pgxp_Active == 0);
        Pgxp_NextFrame();
        assert(Pgxp_CardSeen());
        Pgxp_NextFrame();
        assert(!Pgxp_CardSeen());
        Pgxp_CardAllowed = 0;
        Pgxp_Active = 1;
    }

    /* Close to the camera: R11 = R33 = 0.5 put the vertex at view x -150.5,
     * z 160.5, which the GTE truncates to IR1 = -151 and SZ3 = 160 before
     * it divides. The word is -284, the vertex really at -281.3: outside the
     * (-1, +2) window, but that is the truncation, so the precise position
     * is kept. */
    Memories_GteReset();
    Memories_GteWriteControl(0, 0x0800);
    Memories_GteWriteControl(2, 0x1000);
    Memories_GteWriteControl(4, 0x0800);
    Memories_GteWriteControl(26, 300);
    Memories_GteWriteData(0, (uint16_t)-301);
    Memories_GteWriteData(1, 321);
    Memories_GteCommand(0x0180001); /* RTPS, sf */
    assert((int16_t)Memories_GteReadData(14) == -284);
    assert(Memories_GtePrecise(2, &x, &y, &w) && x > -281.32f && x < -281.30f && w == 160.5f);

    /* A view x IR1 saturates is not the word's vertex: rejected. */
    Memories_GteWriteControl(0, 0x7fff);
    Memories_GteWriteData(0, 0x7fff);
    Memories_GteCommand(0x0180001);
    assert(!Memories_GtePrecise(2, &x, &y, &w));

    /* PGXP: keep a full duel field at full speed rewrote the tables as two
     * per kind (this frame's and the last's, swapped each frame, TABLE_SIZE
     * 65536, PROBES 64). None of the words above hash to bucket 0 (checked
     * separately), so this exercises a bucket of its own.
     *
     * These 65 words are `Cinv * (0 * 65536 + k) mod 2^32` for k = 0..64,
     * the inverse of first()'s multiplier (2654435761, odd, so invertible
     * mod 2^32): each maps to bucket 0, so all 65 probe the same chain. */
    {
        static const uint32_t bucket0[65] = {
            0x00000000, 0x0e8b2f51, 0x1d165ea2, 0x2ba18df3, 0x3a2cbd44, 0x48b7ec95, 0x57431be6, 0x65ce4b37,
            0x74597a88, 0x82e4a9d9, 0x916fd92a, 0x9ffb087b, 0xae8637cc, 0xbd11671d, 0xcb9c966e, 0xda27c5bf,
            0xe8b2f510, 0xf73e2461, 0x05c953b2, 0x14548303, 0x22dfb254, 0x316ae1a5, 0x3ff610f6, 0x4e814047,
            0x5d0c6f98, 0x6b979ee9, 0x7a22ce3a, 0x88adfd8b, 0x97392cdc, 0xa5c45c2d, 0xb44f8b7e, 0xc2dabacf,
            0xd165ea20, 0xdff11971, 0xee7c48c2, 0xfd077813, 0x0b92a764, 0x1a1dd6b5, 0x28a90606, 0x37343557,
            0x45bf64a8, 0x544a93f9, 0x62d5c34a, 0x7160f29b, 0x7fec21ec, 0x8e77513d, 0x9d02808e, 0xab8dafdf,
            0xba18df30, 0xc8a40e81, 0xd72f3dd2, 0xe5ba6d23, 0xf4459c74, 0x02d0cbc5, 0x115bfb16, 0x1fe72a67,
            0x2e7259b8, 0x3cfd8909, 0x4b88b85a, 0x5a13e7ab, 0x689f16fc, 0x772a464d, 0x85b5759e, 0x9440a4ef,
            0xa2cbd440,
        };
        int i;

        /* Fill the bucket's own 64 probe slots this frame; each must round-
         * trip its own, distinct value. */
        for (i = 0; i < 64; i++) {
            Pgxp_Project(bucket0[i], (double)i, (double)i + 100.0, (double)i + 1000.0);
        }
        for (i = 0; i < 64; i++) {
            assert(Pgxp_Find(bucket0[i], &x, &y, &w) && x == (float)i && y == (float)i + 100.0f &&
                   w == (float)i + 1000.0f);
        }

        /* The 65th word in the same chain finds every probe taken: stored
         * nowhere (the comment's "stays at whole pixels"), and the 64
         * already there are untouched. */
        Pgxp_Project(bucket0[64], 500.0, 600.0, 700.0);
        assert(!Pgxp_Find(bucket0[64], &x, &y, &w));
        assert(Pgxp_Find(bucket0[0], &x, &y, &w) && x == 0.0f);
        assert(Pgxp_Find(bucket0[63], &x, &y, &w) && x == 63.0f);

        /* One frame on: the 64 are still readable (the last frame's table),
         * and this frame's half of the same bucket is free again -- a fresh
         * value for bucket0[0] does not collide with its own aged entry. */
        Pgxp_NextFrame();
        for (i = 0; i < 64; i++) {
            assert(Pgxp_Find(bucket0[i], &x, &y, &w) && x == (float)i);
        }
        Pgxp_Project(bucket0[0], 9000.0, 9100.0, 9200.0);
        assert(Pgxp_Find(bucket0[0], &x, &y, &w) && x == 9000.0f);
        /* bucket0[1], never re-stored this frame, still reads the aged one. */
        assert(Pgxp_Find(bucket0[1], &x, &y, &w) && x == 1.0f);

        /* A second frame on: the original 64 are gone (older than the last
         * frame), but bucket0[0]'s fresher value, one frame old now, holds. */
        Pgxp_NextFrame();
        assert(!Pgxp_Find(bucket0[1], &x, &y, &w));
        assert(Pgxp_Find(bucket0[0], &x, &y, &w) && x == 9000.0f);
    }

    /* The same crowding and swap behaviour for Pgxp_StoreAt/Pgxp_FindAt
     * (the `placed` table, keyed by address instead of word): only the
     * first() hashing is shared, so a lighter check is enough here. */
    {
        static const uint32_t bucket0[65] = {
            0x00000000, 0x0e8b2f51, 0x1d165ea2, 0x2ba18df3, 0x3a2cbd44, 0x48b7ec95, 0x57431be6, 0x65ce4b37,
            0x74597a88, 0x82e4a9d9, 0x916fd92a, 0x9ffb087b, 0xae8637cc, 0xbd11671d, 0xcb9c966e, 0xda27c5bf,
            0xe8b2f510, 0xf73e2461, 0x05c953b2, 0x14548303, 0x22dfb254, 0x316ae1a5, 0x3ff610f6, 0x4e814047,
            0x5d0c6f98, 0x6b979ee9, 0x7a22ce3a, 0x88adfd8b, 0x97392cdc, 0xa5c45c2d, 0xb44f8b7e, 0xc2dabacf,
            0xd165ea20, 0xdff11971, 0xee7c48c2, 0xfd077813, 0x0b92a764, 0x1a1dd6b5, 0x28a90606, 0x37343557,
            0x45bf64a8, 0x544a93f9, 0x62d5c34a, 0x7160f29b, 0x7fec21ec, 0x8e77513d, 0x9d02808e, 0xab8dafdf,
            0xba18df30, 0xc8a40e81, 0xd72f3dd2, 0xe5ba6d23, 0xf4459c74, 0x02d0cbc5, 0x115bfb16, 0x1fe72a67,
            0x2e7259b8, 0x3cfd8909, 0x4b88b85a, 0x5a13e7ab, 0x689f16fc, 0x772a464d, 0x85b5759e, 0x9440a4ef,
            0xa2cbd440,
        };
        int i;
        float known[3];

        for (i = 0; i < 64; i++) {
            known[0] = (float)i;
            known[1] = (float)i + 100.0f;
            known[2] = (float)i + 1000.0f;
            Pgxp_StoreAt(bucket0[i], 0xaaaa0000u + (uint32_t)i, known);
        }
        for (i = 0; i < 64; i++) {
            assert(Pgxp_FindAt(bucket0[i], 0xaaaa0000u + (uint32_t)i, &x, &y, &w) == 1 && x == (float)i);
        }
        /* Crowded: the 65th neither stores nor corrupts the chain. */
        known[0] = 1.0f;
        known[1] = 2.0f;
        known[2] = 3.0f;
        Pgxp_StoreAt(bucket0[64], 0xaaaa0040u, known);
        assert(Pgxp_FindAt(bucket0[64], 0xaaaa0040u, &x, &y, &w) == 0);
        assert(Pgxp_FindAt(bucket0[0], 0xaaaa0000u, &x, &y, &w) == 1 && x == 0.0f);
        assert(Pgxp_FindAt(bucket0[63], 0xaaaa003fu, &x, &y, &w) == 1 && x == 63.0f);
    }
    return 0;
}
