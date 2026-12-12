/* What the sound driver keeps of the song's reverb, for LIBSPU's load of a
 * save state from before the port had a reverb (libspu.c, LibSpu_State).
 * Apart from libspu.c, so that unit and its test stay clear of the game's
 * headers and their 32-bit layouts. SD_ApplySequenceReverbParameter stores each song's NRPN
 * reverb mode at gSD_pSecondaryState +0x844 and its depth (the register's high byte)
 * at +0x845; nothing else writes them. */
#include "game/sound.h"

int LibSpu_DriverReverb(unsigned *mode, unsigned *depth);

int LibSpu_DriverReverb(unsigned *mode, unsigned *depth)
{
    const SDSecondaryState *driver = gSD_pSecondaryState;
    if (!driver) return 0;
    *mode = driver->reverb_mode_control;
    *depth = driver->reverb_depth_control;
    return 1;
}
