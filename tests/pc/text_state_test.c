/* A text box that is typing, in a save state (src/pc/text/text_state.c): what it still has to type comes back in another
 * run of the game, where the text's own block is gone. The channels and the state's chunks are stand-ins. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "types.h"
#include "game/duel_effect_states.h"
#include "game/duel_effect_text.h"
#include "pc/guest/state.h"
#include "pc/guest/state_io.h"
#include "pc/text/text_state.h"

static int failures;
#define CHECK(condition, ...)                                                                   \
    do {                                                                                        \
        if (!(condition)) {                                                                     \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                \
            fprintf(stderr, __VA_ARGS__);                                                       \
            fputc('\n', stderr);                                                                \
            failures++;                                                                         \
        }                                                                                       \
    } while (0)

DuelEffectChannel gText_aChannels[DUEL_EFFECT_CHANNEL_COUNT];

static unsigned char chunk[16384];
static size_t chunk_size; /* 0: the state has no chunk */
int Memories_StateLoading(const MemoriesState *state) { return state->loading; }
const uint8_t *Memories_StateFindChunk(const MemoriesState *state, const char *tag, size_t *size)
{
    (void)state;
    CHECK(!strcmp(tag, "text-streams"), "the chunk's tag");
    *size = chunk_size;
    return chunk_size ? chunk : NULL;
}
int Memories_StateChunk(MemoriesState *state, const char *tag, const MemoriesStateField *fields, size_t count)
{
    size_t at = 0, i;
    CHECK(!strcmp(tag, "text-streams"), "the chunk's tag");
    for (i = 0; i < count; i++) at += fields[i].size;
    CHECK(at <= sizeof(chunk), "the chunk's size");
    if (state->loading && at != chunk_size) return 0;
    for (at = i = 0; i < count; at += fields[i++].size) {
        if (state->loading) memcpy(fields[i].data, chunk + at, fields[i].size);
        else memcpy(chunk + at, fields[i].data, fields[i].size);
    }
    if (!state->loading) chunk_size = at;
    return state->loading;
}

static MemoriesState saving, loading = {.loading = 1};

/* A text in a block of its own, as a mod's card text is; the test takes it away before it loads. */
static u8 *block(const void *bytes, size_t size)
{
    u8 *made = malloc(size);
    if (!made) abort();
    memcpy(made, bytes, size);
    return made;
}

static void box(int channel, int top)
{
    gText_aChannels[channel].status.f.flags = DUEL_EFFECT_CHANNEL_FLAG_ACTIVE;
    gText_aChannels[channel].stream_index = (s8)top;
}

int main(void)
{
    /* Letters, a letter of two bytes whose second is the end's, a line break, a color and an icon whose number is the
     * end's. */
    static const u8 card[] = {1, 2, 3, 0xF1, 0xFF, 0xFE, 0xF8, 0x0A, 0xFF, 4, 0xF8, 0x0B, 0xFF, 5, 0xFF};
    static const u8 star[] = {9, 8, 0xFF}, menu[] = {1, 0xF8, 0x03, 7, 0xFF}, ended[] = {0xFF};
    u8 *text = block(card, sizeof(card)), *name = block(star, sizeof(star)), *jumps = block(menu, sizeof(menu));
    u8 *last = block(ended, sizeof(ended)), *longest = malloc(20000), *digits = gText_aChannels[2].decimal_buffer;
    u8 *const guest = (u8 *)(uintptr_t)0x80012345u;
    int i;

    /* Nothing is typing: no chunk, and a state without one changes nothing. */
    gText_aChannels[0].streams[0] = text;
    TextState_Streams(&saving);
    CHECK(!chunk_size, "no box: no chunk");
    TextState_Streams(&loading);
    CHECK(gText_aChannels[0].streams[0] == text, "no chunk: the box is as it was");

    memset(gText_aChannels, 0, sizeof(gText_aChannels));
    box(0, 1);
    gText_aChannels[0].streams[0] = guest;          /* the box's own string, in the game's memory */
    gText_aChannels[0].streams[1] = text + 3;       /* the card's text, three letters in */
    gText_aChannels[0].streams[2] = name;           /* past the top: read no more */
    box(1, 1);
    gText_aChannels[1].streams[0] = jumps;          /* no plain text */
    gText_aChannels[1].streams[1] = name;
    box(2, 1);
    gText_aChannels[2].streams[0] = last;           /* at its end */
    gText_aChannels[2].streams[1] = digits;
    gText_aChannels[3].streams[0] = text;           /* a box that is not there */
    gText_aChannels[3].stream_index = 0;
    TextState_Streams(&saving);
    CHECK(chunk_size, "a chunk");
    CHECK(gText_aChannels[0].streams[1] == text + 3 && gText_aChannels[1].streams[1] == name, "a save changes nothing");

    /* Another run: the blocks are gone, and what the channels hold is what the state's memory had. */
    memset(text, 0xF8, sizeof(card));
    memset(name, 0xF8, sizeof(star));
    TextState_Streams(&loading);
    CHECK(gText_aChannels[0].streams[1] != text + 3, "not the old address");
    CHECK(!memcmp(gText_aChannels[0].streams[1], card + 3, sizeof(card) - 3), "the rest of the card's text");
    CHECK(!memcmp(gText_aChannels[1].streams[1], star, sizeof(star)), "the whole of the star's name");
    CHECK(gText_aChannels[2].streams[0] != last && *gText_aChannels[2].streams[0] == 0xFF, "an end is an end");
    CHECK(gText_aChannels[0].streams[0] == guest, "the game's memory is the state's");
    CHECK(gText_aChannels[0].streams[2] == name, "past the top: as it was");
    CHECK(gText_aChannels[1].streams[0] == jumps, "no plain text: as it was");
    CHECK(gText_aChannels[2].streams[1] == digits, "the box's own digits: as they were");
    CHECK(gText_aChannels[3].streams[0] == text, "a box that is not there: as it was");

    /* Saved again from what a load gave, two letters on, and loaded over it. */
    gText_aChannels[0].streams[1] += 3;
    chunk_size = 0;
    TextState_Streams(&saving);
    TextState_Streams(&loading);
    CHECK(!memcmp(gText_aChannels[0].streams[1], card + 6, sizeof(card) - 6), "a second state, from the first one's text");

    /* Longer than the room: cut between two codes, and ended. */
    if (!longest) abort();
    for (i = 0; i < 19998; i += 2) longest[i] = 0xF1, longest[i + 1] = 0xFF;
    longest[19998] = longest[19999] = 0xFF;
    memset(gText_aChannels, 0, sizeof(gText_aChannels));
    box(0, 0);
    box(1, 0);
    gText_aChannels[0].streams[0] = longest;
    gText_aChannels[1].streams[0] = name;
    memcpy(name, star, sizeof(star));
    chunk_size = 0;
    TextState_Streams(&saving);
    TextState_Streams(&loading);
    for (i = 0; gText_aChannels[0].streams[0][i] == 0xF1; i += 2) {}
    CHECK(i > 8000 && i < 8192 && gText_aChannels[0].streams[0][i] == 0xFF, "a text past the room is cut at %d", i);

    /* A chunk whose numbers are wrong: nothing past the channels or the text is written or pointed at. */
    memset(chunk, 0xF1, sizeof(chunk));
    memset(gText_aChannels, 0, sizeof(gText_aChannels));
    TextState_Streams(&loading);
    for (i = 0; i < DUEL_EFFECT_CHANNEL_COUNT; i++) CHECK(!gText_aChannels[i].streams[0], "a wrong chunk: box %d", i);

    free(text), free(name), free(jumps), free(last), free(longest);
    if (!failures) puts("text state: ok");
    return failures != 0;
}
