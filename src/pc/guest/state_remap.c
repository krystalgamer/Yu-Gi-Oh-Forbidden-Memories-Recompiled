#include "state_remap.h"
#include <string.h>

void Memories_StateRemapImage(uint8_t *image, size_t image_size, uint32_t from, uint32_t to, uint32_t size)
{
    size_t at = 16;
    if (!size || from == to) return;
    while (at <= image_size && image_size - at >= 20) {
        uint32_t length;
        size_t offset = 0;
        char tag[17];
        memcpy(tag, image + at, 16);
        tag[16] = 0;
        memcpy(&length, image + at + 16, 4);
        if (length > image_size - at - 20) return;
        if (!strncmp(tag, "data:", 5)) {
            /* The first half is the startup image, used to recognize data
             * the game never changed. Only the saved half has live pointers. */
            offset = length / 2;
        } else if (strcmp(tag, "memory") && strncmp(tag, "bss:", 4) &&
                   strcmp(tag, "stack") && strcmp(tag, "entry")) {
            at += 20 + length;
            continue;
        }
        for (; offset + 4 <= length; offset += 4) {
            uint32_t word;
            uint8_t *bytes = image + at + 20 + offset;
            memcpy(&word, bytes, 4);
            if (word >= from && word - from <= size) {
                word = to + (word - from); /* includes the end-of-stream pointer */
                memcpy(bytes, &word, 4);
            }
        }
        at += 20 + length;
    }
}

/* The word at physical `at` of a state's guest RAM or of its mods' packets; 0 when it is in neither. */
static int packet_word(const uint8_t *ram, uint32_t ram_size, const uint8_t *mods, uint32_t first, uint32_t mods_size,
                       uint32_t at, uint32_t *word)
{
    if (at <= ram_size - 4u) memcpy(word, ram + at, 4);
    else if (mods && mods_size >= 4u && at >= first && at - first <= mods_size - 4u) memcpy(word, mods + (at - first), 4);
    else return 0;
    return 1;
}

void Memories_StateFramePackets(const uint8_t *ram, uint32_t ram_size, const uint8_t *mods, uint32_t first,
                                uint32_t mods_size, uint32_t tables, uint8_t *marks)
{
    uint32_t table, at, tag, i;
    int64_t words;
    int n;
    for (n = 0; n < 4; n++) {
        if (!packet_word(ram, ram_size, NULL, 0, 0, tables + 4u * (uint32_t)n, &table) || !table ||
            !packet_word(ram, ram_size, NULL, 0, 0, (table & 0xffffffu) + 16u, &at)) /* GsOT's tag: the list's head */
            continue;
        at &= 0xffffffu;
        /* No list has more words than there are: one that comes back on itself ends here. */
        for (words = (ram_size + mods_size) / 4u; words > 0 && !(at & 3u); words -= 1 + (int64_t)(tag >> 24)) {
            if (!packet_word(ram, ram_size, mods, first, mods_size, at, &tag)) break;
            for (i = 0; i <= tag >> 24; i++)
                if (at + 4u * i < ram_size) marks[(at / 4u + i) / 8u] |= (uint8_t)(1u << ((at / 4u + i) % 8u));
            at = tag & 0xffffffu;
        }
    }
}
