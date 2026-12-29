#include "pc/guest/state_remap.h"
#include <assert.h>
#include <string.h>

static size_t chunk(uint8_t *image, size_t at, const char *tag, const uint32_t *words, uint32_t length)
{
    memset(image + at, 0, 20);
    strcpy((char *)image + at, tag);
    memcpy(image + at + 16, &length, 4);
    memcpy(image + at + 20, words, length);
    return at + 20 + length;
}
static uint32_t word(const uint8_t *at) { uint32_t value; memcpy(&value, at, 4); return value; }

static void put(uint8_t *ram, uint32_t at, uint32_t value) { memcpy(ram + at, &value, 4); }
static int marked(const uint8_t *marks, uint32_t at) { return marks[at / 32] >> (at / 4 % 8) & 1; }

/* The packets of the frame a state was saved in: their words are numbers, whatever function's address they look like. */
static void frame_packets(void)
{
    static uint8_t ram[0x1000], mods[0x40], marks[sizeof(ram) / 32];
    const uint32_t first = 0x800000;
    unsigned at, count = 0;
    put(ram, 0x100, 0x80000200);            /* table 0: an entry of no words, a packet of eight, one of the mods', one more */
    put(ram, 0x200 + 16, 0x80000300);
    put(ram, 0x300, 0x00000400);
    put(ram, 0x400, 0x08800010);
    put(mods, 0x10, 0x02000500);
    put(ram, 0x500, 0x01ffffff);
    put(ram, 0x104, 0x80000220);            /* table 1: a list that comes back on itself */
    put(ram, 0x220 + 16, 0x80000600);
    put(ram, 0x600, 0x00000610);
    put(ram, 0x610, 0x01000600);
    put(ram, 0x108, 0x80000240);            /* table 2: a list that leads to nothing, its last packet past the end */
    put(ram, 0x240 + 16, 0x80000ff8);
    put(ram, 0xff8, 0x09700000);
    /* table 3 is not made yet */
    Memories_StateFramePackets(ram, sizeof(ram), mods, first, sizeof(mods), 0x100, marks);
    for (at = 0; at < sizeof(ram); at += 4) count += (unsigned)marked(marks, at);
    assert(marked(marks, 0x300) && !marked(marks, 0x304));
    assert(marked(marks, 0x400) && marked(marks, 0x420) && !marked(marks, 0x424));
    assert(marked(marks, 0x500) && marked(marks, 0x504));
    assert(marked(marks, 0x600) && marked(marks, 0x610) && marked(marks, 0x614));
    assert(marked(marks, 0xff8) && marked(marks, 0xffc));
    assert(count == 1 + 9 + 2 + 1 + 2 + 2);
    /* Without the mods' packets the list ends where they began. */
    memset(marks, 0, sizeof(marks));
    Memories_StateFramePackets(ram, sizeof(ram), NULL, 0, 0, 0x100, marks);
    assert(marked(marks, 0x420) && !marked(marks, 0x500));
}

int main(void)
{
    uint8_t image[512] = {0}, truncated[512];
    uint32_t pointers[] = {0x1000, 0x1004, 0x1080, 0x1084, 0xffc};
    uint32_t data[] = {0x1004, 0x1004};
    size_t end = 16, memory, variables, stack, entry, native, bss;
    memory = end + 20; end = chunk(image, end, "memory", pointers, sizeof(pointers));
    variables = end + 20; end = chunk(image, end, "data:game", data, sizeof(data));
    stack = end + 20; end = chunk(image, end, "stack", pointers, sizeof(pointers));
    entry = end + 20; end = chunk(image, end, "entry", pointers, sizeof(pointers));
    native = end + 20; end = chunk(image, end, "deck-shop", pointers, sizeof(pointers));
    bss = end + 20; end = chunk(image, end, "bss:game", pointers, sizeof(pointers));
    memcpy(truncated, image, sizeof(image));
    Memories_StateRemapImage(image, end, 0x1000, 0x3000, 0x80);
    assert(word(image + memory) == 0x3000 && word(image + memory + 4) == 0x3004);
    assert(word(image + memory + 8) == 0x3080); /* one past the text */
    assert(word(image + memory + 12) == 0x1084 && word(image + memory + 16) == 0xffc);
    assert(word(image + variables) == 0x1004 && word(image + variables + 4) == 0x3004);
    assert(word(image + stack) == 0x3000 && word(image + entry) == 0x3000);
    assert(word(image + bss) == 0x3000 && word(image + native) == 0x1000);
    Memories_StateRemapImage(truncated, end - 1, 0x1000, 0x3000, 0x80);
    assert(word(truncated + bss) == 0x1000); /* incomplete chunk is untouched */
    frame_packets();
    return 0;
}
