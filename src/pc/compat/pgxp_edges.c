/* The polygons nearly edge-on that the picture has beside the game's own
 * (pgxp.h, PgxpEdge), from the drivers that leave them out to DrawOTag. */
#include "pgxp.h"
#include <string.h>

#define EDGES 8192u /* ten monsters on the field have about 900 */
static PgxpEdge edges[EDGES], edges_out[EDGES];
static unsigned edge_count;
static size_t edges_placed;
static int edge_next[EDGES];
/* Of edges before the same link the higher is drawn first, and of one rank the
 * last sorted. Ranks rise with each table that is made one chain, and in it with
 * the entry of an edge that was alone there. */
static unsigned edge_rank[EDGES], next_rank;
static struct { uint32_t before; int first; } edge_heads[2 * EDGES];

void Pgxp_Edge(uint32_t before, const uint32_t *words, unsigned count, float xyw[4][3], unsigned corners)
{
    PgxpEdge *edge;
    if (!Pgxp_Positions || edge_count == EDGES || count > 14) return;
    edge_rank[edge_count] = next_rank;
    edge = &edges[edge_count++];
    edge->before = before & 0xffffffu;
    edge->packet[0] = count << 24;
    memcpy(edge->packet + 1, words, count * 4);
    memcpy(edge->xyw, xyw, corners * sizeof(edge->xyw[0]));
}

unsigned Pgxp_Edges(void) { return edge_count; }
PgxpEdge *Pgxp_EdgeAt(unsigned index) { return &edges[index]; }
void Pgxp_DropEdges(unsigned from) { if (from < edge_count) edge_count = from; }

void Pgxp_MoveEdges(unsigned from, uint32_t at, uint32_t size, uint32_t by)
{
    for (; from < edge_count; from++) {
        if (edges[from].before - (at & 0xffffffu) < size) edges[from].before = (edges[from].before + by) & 0xffffffu;
    }
}

void Pgxp_EdgesFlat(unsigned from, const uint32_t *tags, unsigned count, uint32_t end)
{
    const uint32_t first = (uint32_t)(uintptr_t)tags & 0xffffffu;
    for (; from < edge_count; from++) {
        uint32_t *before = &edges[from].before, entry = (*before - first) / 4;
        if (*before == end) {
            *before = PGXP_EDGE_LAST;
            edge_rank[from] = next_rank + 1;
        } else if (*before - first < count * 4) { /* its entry was empty: what the nearer ones have */
            edge_rank[from] = next_rank + entry + 2;
            for (;; entry--) {
                const uint32_t link = tags[entry] & 0xffffffu;
                if (link != (entry ? first + (entry - 1) * 4 : end)) {
                    *before = link;
                    break;
                }
                if (!entry) {
                    *before = PGXP_EDGE_LAST;
                    break;
                }
            }
        }
    }
    next_rank += count + 2;
}

void Pgxp_EdgesLast(unsigned from, uint32_t next)
{
    for (; from < edge_count; from++) {
        if (edges[from].before == PGXP_EDGE_LAST) edges[from].before = next & 0xffffffu;
    }
}

/* The place of a link among the heads: its own, or a free one. */
static unsigned edge_head(uint32_t link)
{
    unsigned at = (link * 2654435761u) >> 18; /* 14 bits: 2 * EDGES */
    while (edge_heads[at].first >= 0 && edge_heads[at].before != link) at = (at + 1) & (2 * EDGES - 1);
    return at;
}

int Pgxp_EdgesBegin(void)
{
    unsigned i;
    edges_placed = 0;
    if (!edge_count) return 0;
    memset(edge_heads, 0xff, sizeof(edge_heads));
    for (i = 0; i < edge_count; i++) {
        const unsigned at = edge_head(edges[i].before);
        int *to = &edge_heads[at].first;
        edge_heads[at].before = edges[i].before;
        while (*to >= 0 && edge_rank[*to] > edge_rank[i]) to = &edge_next[*to];
        edge_next[i] = *to;
        *to = (int)i;
    }
    return 1;
}

int Pgxp_EdgeBefore(uint32_t link) { return edge_heads[edge_head(link & 0xffffffu)].first >= 0; }

void Pgxp_EdgesOnto(unsigned from, uint32_t link, uint32_t now)
{
    int i;
    link &= 0xffffffu;
    for (i = edge_heads[edge_head(link)].first; i >= 0; i = edge_next[i]) {
        if ((unsigned)i >= from && edges[i].before == link) edges[i].before = now & 0xffffffu;
    }
}

void Pgxp_EdgesNode(uint32_t link, size_t words)
{
    int i;
    for (i = edge_heads[edge_head(link)].first; i >= 0 && edges_placed < EDGES; i = edge_next[i]) {
        edges_out[edges_placed] = edges[i];
        edges_out[edges_placed++].before = (uint32_t)words;
    }
}

size_t Pgxp_EdgesEnd(const PgxpEdge **list)
{
    edge_count = next_rank = 0;
    *list = edges_out;
    return edges_placed;
}
