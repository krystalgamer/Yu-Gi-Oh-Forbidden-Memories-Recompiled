/* text_state.h. */
#include "text_state.h"
#include "types.h"
#include "game/duel_effect_states.h"
#include "game/duel_effect_text.h"
#include "pc/guest/low_memory.h"
#include "pc/guest/state.h"
#include "pc/guest/state_io.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TAG "text-streams"
#define SLOTS ((int)(sizeof(gText_aChannels[0].streams) / sizeof(gText_aChannels[0].streams[0])))
#define STREAMS (DUEL_EFFECT_CHANNEL_COUNT * 8)
#define TEXT_BYTES 8192 /* of all the boxes; a card's text is eight lines of twenty letters */
#define ENDS 3          /* the last bytes, always the end's: no code is longer */
#define END 0xFF
#define GUEST_RAM 0x80000000u
#define GUEST_RAM_BYTES 0x00200000u

typedef struct {
    uint32_t count;
    struct { uint8_t channel, slot; uint16_t at; } streams[STREAMS];
} Header;

/* The bytes one code takes (text_stream_commands.h): 0 for the end, -1 for a code no plain text has. */
static int code_bytes(const u8 *at)
{
    if (at[0] == END) return 0;
    if (at[0] < 0xF0 || at[0] == 0xFE) return 1;          /* a letter; a line break */
    if (at[0] <= 0xF5) return 2;                            /* a letter past the first 240 */
    if (at[0] == 0xF8 && (at[1] == 0x0A || at[1] == 0x0B)) return 3;  /* a color, an icon */
    return -1;
}

/* The bytes from `at` to the end of its text, the end left out, `room` at most and never half a code; -1 when it is
 * not a plain text. */
static int rest_of(const u8 *at, int room)
{
    int used = 0, bytes;
    while ((bytes = code_bytes(at + used)) > 0) {
        if (used + bytes > room) return used;
        used += bytes;
    }
    return bytes < 0 ? -1 : used;
}

/* Whether the state has what `at` points to: the game's memory, and the box's own digits (decimal_buffer). */
static int in_the_state(const u8 *at)
{
    const uintptr_t address = (uintptr_t)at, channels = (uintptr_t)gText_aChannels;
    return address - GUEST_RAM < GUEST_RAM_BYTES || address - channels < sizeof(gText_aChannels);
}

void TextState_Streams(MemoriesState *state)
{
    static u8 *loaded; /* what the boxes type on from after a load: the game keeps its address in 4 bytes */
    static u8 text[TEXT_BYTES];
    Header header;
    MemoriesStateField fields[2] = {{&header, sizeof(header)}, {text, sizeof(text)}};
    uint32_t i, used = 0;
    size_t size;
    if (Memories_StateLoading(state)) {
        if (!Memories_StateFindChunk(state, TAG, &size) || !Memories_StateChunk(state, TAG, fields, 2)) return;
        if (!loaded && !(loaded = Memories_LowAlloc(TEXT_BYTES))) return;
        memcpy(loaded, text, TEXT_BYTES);
        memset(loaded + TEXT_BYTES - ENDS, END, ENDS); /* whatever the file holds, a text ends */
        for (i = 0; i < header.count && i < STREAMS; i++) {
            const int channel = header.streams[i].channel, slot = header.streams[i].slot;
            if (channel >= DUEL_EFFECT_CHANNEL_COUNT || slot >= SLOTS || header.streams[i].at >= TEXT_BYTES) continue;
            gText_aChannels[channel].streams[slot] = loaded + header.streams[i].at;
        }
        return;
    }
    memset(&header, 0, sizeof(header));
    memset(text, END, sizeof(text));
    for (int channel = 0; channel < DUEL_EFFECT_CHANNEL_COUNT; channel++) {
        const DuelEffectChannel *box = &gText_aChannels[channel];
        if (!(box->status.f.flags & DUEL_EFFECT_CHANNEL_FLAG_ACTIVE)) continue;
        for (int slot = 0; slot <= box->stream_index && slot < SLOTS; slot++) {
            const u8 *at = box->streams[slot];
            int bytes;
            if (!at || in_the_state(at) || used + ENDS >= sizeof(text)) continue;
            if ((bytes = rest_of(at, (int)(sizeof(text) - used) - ENDS)) < 0) continue;
            memcpy(text + used, at, (size_t)bytes);
            header.streams[header.count].channel = (uint8_t)channel;
            header.streams[header.count].slot = (uint8_t)slot;
            header.streams[header.count++].at = (uint16_t)used;
            used += (uint32_t)bytes + 1;
        }
    }
    if (header.count) Memories_StateChunk(state, TAG, fields, 2);
}
