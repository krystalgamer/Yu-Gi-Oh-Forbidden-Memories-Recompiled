#ifndef MEMORIES_PC_DEBUG_PAD_LINE_H
#define MEMORIES_PC_DEBUG_PAD_LINE_H
/* A recording's I line: from VBlank `index` on, the two pads' bits, the part of them that the Japanese buttons leave alone,
 * and whether pad 2 is connected; then, where a script kept buttons from the game (yfm.input.take), those of each pad. A
 * recording from before has none of the last two, and a game from before reads past them. */
#include <stdint.h>

typedef struct {
    uint32_t index;
    uint16_t bits[2], fixed[2], taken[2];
    uint8_t pad2;
} PadEvent;

#ifndef MEMORIES_MOD /* the game's own: a mod's C library has none of what they call (src/pc/mods/sdk) */
#include <stdio.h>
#include <string.h>

static inline int PadLine_Read(const char *line, PadEvent *out)
{
    unsigned index, b1, f1, b2, f2, c2, t1 = 0, t2 = 0;
    const int read = sscanf(line, "I %u %x %x %x %x %u %x %x", &index, &b1, &f1, &b2, &f2, &c2, &t1, &t2);
    if (read < 6) return 0;
    if (read < 8) t1 = t2 = 0;
    out->index = index;
    out->bits[0] = (uint16_t)b1, out->bits[1] = (uint16_t)b2;
    out->fixed[0] = (uint16_t)f1, out->fixed[1] = (uint16_t)f2;
    out->taken[0] = (uint16_t)t1, out->taken[1] = (uint16_t)t2;
    out->pad2 = (uint8_t)(c2 != 0);
    return 1;
}

static inline void PadLine_Write(FILE *out, const PadEvent *event)
{
    fprintf(out, "I %u %04x %04x %04x %04x %u", event->index, event->bits[0], event->fixed[0], event->bits[1],
            event->fixed[1], event->pad2);
    if (event->taken[0] || event->taken[1]) fprintf(out, " %04x %04x", event->taken[0], event->taken[1]);
    fputc('\n', out);
}

static inline int PadLine_Same(const PadEvent *a, const PadEvent *b)
{
    return !memcmp(a->bits, b->bits, sizeof(a->bits)) && !memcmp(a->fixed, b->fixed, sizeof(a->fixed)) &&
           !memcmp(a->taken, b->taken, sizeof(a->taken)) && a->pad2 == b->pad2;
}
#endif /* MEMORIES_MOD */
#endif
