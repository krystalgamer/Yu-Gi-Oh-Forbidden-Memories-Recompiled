/* Where a script's polygons go (yfm.game.call of GsSortPoly and the like, lua_game.c): into the mods' packet area (memory.h),
 * for that one call, so that the frame's own buffer stays the game's, which looks at no end of it. The area is emptied as each
 * frame is drawn and what is used of it is in a save state. Where there is none, the game's buffer is held to a reserve. */
#include "pc/memory.h"
#include "pc/sdk/display.h"
#include "game/main.h"

/* The longest packet of those calls: a primitive of 255 words, and what they put before and after it (gpu_packets.c). */
#define PACKET_MOST 1040u
/* Left to the game: after its own drawing (frame()), and before it, when all of a busy duel is still to come. */
#define LEFT_LAST (16u * 1024u)
#define LEFT_EARLY (64u * 1024u)

extern u32 gGraphics_pPacketWorkCursor; /* as libgs.c has it */
extern u8 gGraphics_bPacketBufferIndex;

/* The bytes left in the half of the game's buffers that this frame fills, both in a save state; -1 when the cursor is elsewhere. */
static long room(void)
{
    const u32 used = gGraphics_pPacketWorkCursor - (u32)(uintptr_t)gGraphics_abPacketBuffers -
                     gGraphics_bPacketBufferIndex * (u32)GRAPHICS_PACKET_BUFFER_SIZE;
    return gGraphics_pPacketWorkCursor && used <= GRAPHICS_PACKET_BUFFER_SIZE ? (long)(GRAPHICS_PACKET_BUFFER_SIZE - used) : -1;
}

int Memories_ScriptPacketsBegin(MemoriesScriptPackets *kept, int last)
{
    static int tried;
    void *place;
    long left;
    kept->cursor = gGraphics_pPacketWorkCursor;
    kept->place = 0;
    if (!Memories_ModPacketBase && !tried) {
        tried = 1;
        Memories_MapModPackets();
    }
    if (Memories_ModPacketBase) {
        kept->used = Memories_ModPacketsUsed();
        if (!(place = Memories_TakeModPackets(PACKET_MOST))) return 0;
        gGraphics_pPacketWorkCursor = kept->place = (u32)(uintptr_t)place;
        return 1;
    }
    left = room();
    return left < 0 ? -1 : left >= (long)(last ? LEFT_LAST : LEFT_EARLY);
}

void Memories_ScriptPacketsEnd(const MemoriesScriptPackets *kept)
{
    if (!kept->place) return;
    /* What the packet did not need goes back, unless another was put behind it: a script's hook ran in the call. */
    if (Memories_ModPacketsUsed() == kept->used + PACKET_MOST)
        Memories_SetModPacketsUsed(kept->used + (gGraphics_pPacketWorkCursor - kept->place));
    gGraphics_pPacketWorkCursor = kept->cursor;
}
