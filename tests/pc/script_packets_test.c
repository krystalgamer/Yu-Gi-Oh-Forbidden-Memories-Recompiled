/* Where a script's polygons go (src/pc/sdk/script_packets.c): the mods' packet area for the one call, with the cursor put back
 * wherever it was; with `none`, a process without one, the room in the game's own two buffers. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "types.h"
#include "pc/memory.h"
#include "pc/sdk/display.h"
#include "game/main.h"
#include "pc/compat/mman.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

u32 gGraphics_pPacketWorkCursor;
u8 gGraphics_bPacketBufferIndex;
u8 gGraphics_abPacketBuffers[2 * GRAPHICS_PACKET_BUFFER_SIZE];
static u32 half(int which) { return (u32)(uintptr_t)gGraphics_abPacketBuffers + (u32)which * GRAPHICS_PACKET_BUFFER_SIZE; }

/* What a call does: a packet of `bytes` at the cursor. */
static u32 draw(u32 bytes)
{
    const u32 at = gGraphics_pPacketWorkCursor;
    gGraphics_pPacketWorkCursor += bytes;
    return at;
}
static int called(u32 bytes, u32 *at, int last)
{
    MemoriesScriptPackets kept;
    const u32 cursor = gGraphics_pPacketWorkCursor;
    const int place = Memories_ScriptPacketsBegin(&kept, last);
    if (place <= 0) {
        assert(gGraphics_pPacketWorkCursor == cursor);
        return place;
    }
    *at = draw(bytes);
    Memories_ScriptPacketsEnd(&kept);
    return 1;
}

static void in_the_area(void)
{
    static unsigned char area[64 * 1024];
    const u32 base = (u32)(uintptr_t)area;
    MemoriesScriptPackets outer;
    u32 at = 0, places[] = {half(0) + 100, half(1) + GRAPHICS_PACKET_BUFFER_SIZE - 4, 0, base + 60000};
    int i, n;
    Memories_SetModPackets(area, MEMORIES_MOD_PACKETS_FIRST, sizeof(area));
    /* The game's cursor in either buffer, a full one too, nowhere yet, or where a mod in C has it: left as it was. */
    for (i = 0; i < 4; i++) {
        gGraphics_bPacketBufferIndex = (u8)(i & 1);
        gGraphics_pPacketWorkCursor = places[i];
        assert(called(40, &at, 0) == 1 && at == base + (u32)i * 40 && gGraphics_pPacketWorkCursor == places[i]);
        assert(Memories_ModPacketsUsed() == (u32)(i + 1) * 40); /* no more than it needed */
    }
    /* A C mod's own piece is not touched, and one taken between is not written over. */
    assert(Memories_TakeModPackets(1000) && called(52, &at, 0) == 1 && at == base + 1160);
    assert(Memories_ScriptPacketsBegin(&outer, 0) == 1);
    draw(16);
    assert(called(40, &at, 0) == 1 && at == base + 1212 + 1040);
    Memories_ScriptPacketsEnd(&outer);
    assert(called(40, &at, 0) == 1 && at == base + 1212 + 1040 + 40 && gGraphics_pPacketWorkCursor == places[3]);
    /* To the end, and not past it; the next frame has all of it again. */
    for (n = 0; called(40, &at, 0) == 1; n++) assert(at + 40 <= base + sizeof(area));
    assert(n > 1000 && called(40, &at, 1) == 0);
    Memories_ModPacketsFrame();
    assert(called(40, &at, 0) == 1 && at == base);
}

static void in_the_games(void)
{
    u32 at = 0;
    int which;
    gGraphics_pPacketWorkCursor = 0; /* before the first frame */
    assert(called(40, &at, 1) == -1 && !Memories_ModPacketBase);
    for (which = 0; which < 2; which++) {
        gGraphics_bPacketBufferIndex = (u8)which;
        gGraphics_pPacketWorkCursor = half(which);
        assert(called(40, &at, 0) == 1 && at == half(which) && gGraphics_pPacketWorkCursor == half(which) + 40);
        gGraphics_pPacketWorkCursor = half(which) + GRAPHICS_PACKET_BUFFER_SIZE - 64 * 1024;
        assert(called(0, &at, 0) == 1);
        gGraphics_pPacketWorkCursor += 4;
        assert(called(0, &at, 0) == 0 && called(0, &at, 1) == 1); /* more is left to the game before it has drawn */
        gGraphics_pPacketWorkCursor = half(which) + GRAPHICS_PACKET_BUFFER_SIZE - 16 * 1024 + 4;
        assert(called(0, &at, 1) == 0);
        gGraphics_pPacketWorkCursor = half(which) + GRAPHICS_PACKET_BUFFER_SIZE;
        assert(called(0, &at, 1) == 0);
        gGraphics_pPacketWorkCursor += 4; /* past it */
        assert(called(0, &at, 1) == -1);
        gGraphics_pPacketWorkCursor = half(which) - 4;
        assert(called(0, &at, 1) == -1);
    }
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "none")) {
        /* Everything where the area could be is taken: it cannot be had. */
        uint32_t physical;
        for (physical = MEMORIES_MOD_PACKETS_FIRST; physical < MEMORIES_MOD_PACKETS_LAST; physical += MEMORIES_MOD_PACKETS_STEP)
            Memories_MapFixed((void *)(uintptr_t)(MEMORIES_GUEST_RAM + physical), MEMORIES_MOD_PACKETS_STEP, PROT_READ,
                              MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        in_the_games();
    } else {
        in_the_area();
    }
    printf("script packets: ok\n");
    return 0;
}
