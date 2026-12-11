#ifndef MEMORIES_PC_SPU_REVERB_H
#define MEMORIES_PC_SPU_REVERB_H
/* The SPU's reverb unit as psx-spx documents it ("SPU Reverb Formula",
 * "Reverb Buffer Resampling"): the reverb-enabled voices' sum is filtered
 * down to 22.05 kHz by the 39-tap FIR, runs through the same-side and
 * different-side reflections, four combs and two all-pass filters in a work
 * area of 16-bit words, is scaled by the output volume (the game's "depth")
 * and filtered back up to 44.1 kHz. Integer math throughout, so a stream is
 * the same on every compiler and width.
 *
 * Where psx-spx leaves a choice open, this is what is done (and what the
 * second model in notes/pc-build.md's check does too):
 *  - every product is (a * b) >> 15 on its own, arithmetic shift;
 *  - the reverb input, each down-sampled and up-sampled value, the comb sum,
 *    each all-pass stage's two results, the output and every word written
 *    to the work area are saturated to 16 bits; the reflections' inner sums
 *    are not;
 *  - an all-pass stage reads [mAPF - dAPF] again after writing [mAPF] (the
 *    same word when dAPF is 0);
 *  - the stages run as the formula lists them, left line before right;
 *  - frames are counted from the reset, and odd frames run a 22.05 kHz
 *    step; up-sampling is the same FIR over the step outputs with a zero
 *    between each (gain 2, so >> 14);
 *  - with the master enable (ATTR bit 7) off, the reflections and the
 *    all-pass writes are skipped and the output still reads the buffer;
 *  - the vIIR = -8000h quirk psx-spx describes is not modelled (no preset
 *    uses it).
 *
 * The work area is the unit's own, not sound RAM, and it is zeroed when a
 * mode is set (SpuReverb_SetBase). The console does neither: the game never
 * clears its work area (that takes SPU_REV_MODE_CLEAR_WA), so on hardware a
 * song may start with the previous song's tail, or with whatever sound RAM
 * held there, for a moment. Here it starts silent. */
#include <stdint.h>

#define SPU_REVERB_MODES 10
/* The largest work area a preset uses (Echo and Delay, 18040h bytes), in
 * 16-bit words. A base that would make a larger one is raised to fit. */
#define SPU_REVERB_AREA_WORDS (0x18040 / 2)
/* Mode 0 (off)'s base: the reset value. */
#define SPU_REVERB_OFF_BASE 0xFFFEu

/* The library's tables in the retail exe (LIBSPU): each mode's work-area
 * start in 8-byte units (_spu_rev_startaddr), and the 68 bytes SpuSetReverbModeParam
 * copies (_spu_rev_param): a register mask (0, every register) and the 32
 * registers 1F801DC0h..1F801DFEh. tests/pc/spu_reverb_test.c compares them
 * with the disc's exe and with psx-spx's tables. */
typedef struct {
    uint32_t mask;
    uint16_t regs[32];
} SpuReverbPreset;
extern const uint32_t SpuReverb_Bases[SPU_REVERB_MODES];
extern const SpuReverbPreset SpuReverb_Presets[SPU_REVERB_MODES];

/* The registers a mode stands for. `word` is SPU_REVERB_MODE_WORD's: the
 * mode, and for Echo and Delay the library's delay time and feedback (0-127),
 * applied as SpuSetReverbModeParam does. A mode past the table is mode 0. */
#define SPU_REVERB_MODE_WORD(mode, delay, feedback) \
    ((uint32_t)((mode) & 0xff) | (uint32_t)((delay) & 0xff) << 8 | (uint32_t)((feedback) & 0xff) << 16)
void SpuReverb_ModeRegisters(uint32_t word, uint16_t regs[32]);

enum { SPU_REVERB_OFFSETS = 28 };
typedef struct SpuReverb {
    uint16_t regs[32];
    int16_t depth[2];  /* EVOLL, EVOLR */
    uint32_t enabled;  /* ATTR bit 7 */
    uint32_t base;     /* ESA, 8-byte units */
    uint32_t words;    /* the work area, ESA*8 .. 7FFFFh, in 16-bit words */
    uint32_t current;  /* BufferAddress, a word in it */
    uint32_t phase;    /* 1 on the frames that run a 22.05 kHz step */
    uint32_t in_at, out_at;
    uint32_t offsets[SPU_REVERB_OFFSETS]; /* the registers' addresses from `current`, in words, below `words` */
    int16_t in[2][128]; /* the last 64 inputs, twice over so the FIR reads 39 in a row */
    int16_t out[2][64]; /* the last 32 step outputs, likewise */
    int16_t area[SPU_REVERB_AREA_WORDS];
} SpuReverb;

/* Everything zero: mode 0's base, no registers, depth 0, master off. */
void SpuReverb_Reset(SpuReverb *reverb);
/* The registers 1F801DC0h..1F801DFEh. */
void SpuReverb_SetRegisters(SpuReverb *reverb, const uint16_t regs[32]);
/* ESA: the work area becomes ESA*8 .. 7FFFFh, zeroed, and the buffer
 * address its start. */
void SpuReverb_SetBase(SpuReverb *reverb, uint32_t base);
/* The work area and the filters' histories zeroed (the port's reverb
 * setting turned back on: what was there is from another time). */
void SpuReverb_Clear(SpuReverb *reverb);
/* After loading a SpuReverb's bytes: its derived addresses again. */
void SpuReverb_Loaded(SpuReverb *reverb);
/* One 44.1 kHz frame: the reverb-enabled voices' sum in, the reverb's
 * output (after the depth) out, for the mixer to add before the main and
 * master volumes. */
void SpuReverb_Frame(SpuReverb *reverb, int send_left, int send_right, int wet[2]);
#endif
