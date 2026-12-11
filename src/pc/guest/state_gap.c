/* Where the game goes long between two places a state can be taken. */
#include "state_gap.h"
#include "pc/debug/log.h"
#include "pc/platform/platform.h"

static int have_last;

void Memories_StateGapRestart(void) { have_last = 0; }

void Memories_StateNoteGap(unsigned mode)
{
    static unsigned last, longest;
    const unsigned now = Platform_VBlankCount();
    /* After a load the count is the state's own and may be behind: no gap. */
    if (have_last && now - last < 0x80000000u && (now - last >= 30 || now - last > longest)) {
        LOG(LOG_STATE, "state point gap: %u VBlanks, to VBlank %u (mode %02x)%s", now - last, now, mode,
            now - last > longest ? ", the longest so far" : "");
        if (now - last > longest) longest = now - last;
    }
    last = now;
    have_last = 1;
}
