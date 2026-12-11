#ifndef MEMORIES_PC_SPU_H
#define MEMORIES_PC_SPU_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Software SPU: 24 ADPCM voices with hardware ADSR, 512 KiB sound RAM, and a
 * CD/XA input. The game thread (including its interrupt handlers) sets
 * parameters; one mixer calls Spu_Mix: the audio thread, or the game thread
 * under the virtual clock with no device (platform_common.c). Key on/off
 * cross threads as atomic bit sets, everything else is single-word state, so no locks are
 * taken anywhere a signal handler can run.
 * Samples pass through the hardware's four-tap Gaussian interpolation, and
 * the reverb-enabled voices through the reverb unit (spu_reverb.h).
 * Not modelled: noise, pitch modulation, volume sweeps, IRQ address, and
 * the CD and external inputs' reverb sends (the game keeps them off). */
#define SPU_RAM_SIZE 0x80000u
#define SPU_VOICES 24

extern uint8_t Spu_Ram[SPU_RAM_SIZE];

void Spu_Reset(void);
void Spu_KeyOn(uint32_t voices);
void Spu_KeyOff(uint32_t voices);
void Spu_SetVolume(unsigned voice, int16_t left, int16_t right); /* register values */
void Spu_SetPitch(unsigned voice, uint16_t pitch);              /* 0x1000 = 44.1 kHz */
void Spu_SetStart(unsigned voice, uint32_t address);
void Spu_SetLoop(unsigned voice, uint32_t address);
void Spu_SetAdsr(unsigned voice, uint16_t adsr1, uint16_t adsr2);
void Spu_GetAdsr(unsigned voice, uint16_t *adsr1, uint16_t *adsr2);
void Spu_SetMaster(int16_t left, int16_t right);
void Spu_SetCd(int16_t left, int16_t right, int enabled);
/* 0 off, 1 on, 2 key off but still releasing, 3 keyed on with a silent envelope */
int Spu_KeyStatus(unsigned voice);
int16_t Spu_Envelope(unsigned voice);

/* Reverb, as LIBSPU sets it (src/pc/sdk/libspu.c). Each is one word the
 * mixer takes up at its next call, so they are safe from the game thread's
 * interrupt handlers while another thread mixes.
 *  - Spu_SetReverbMode: the registers of SPU_REVERB_MODE_WORD(mode, delay,
 *    feedback); with `rebase`, also the mode's work area (ESA), which starts
 *    zeroed;
 *  - Spu_SetReverbDepth: the output volume (EVOLL/EVOLR);
 *  - Spu_SetReverbEnable: the master enable (ATTR bit 7);
 *  - Spu_SetReverbVoices: the voices sent to it (EON). */
void Spu_SetReverbMode(uint32_t word, int rebase);
void Spu_SetReverbDepth(int16_t left, int16_t right);
void Spu_SetReverbEnable(int on);
void Spu_SetReverbVoices(uint32_t voices);
/* Back to the reset: a save state from before there was a reverb. */
void Spu_ReverbReset(void);
/* The port's setting (Audio > Reverb), outside save states: off, the mixer
 * skips the reverb altogether and its output is what it was before there
 * was one. Back on, the reverb starts from silence. */
void Spu_SetReverbOutput(int on);
int Spu_ReverbOutput(void);
/* MEMORIES_DUMP_REVERB (the platform opens the files): while the reverb is
 * on, each frame's input (the reverb-enabled voices' sum) and output as
 * four s16le words (input L, R, output L, R) to `frames`, and to `events`
 * the changes the mixer took up, by frame, in the form the second
 * model reads (notes/pc-build.md, "Reverb"). Both or neither. */
void Spu_SetReverbDump(FILE *frames, FILE *events);

/* CD/XA input: interleaved stereo at `rate` Hz. Single producer (the disc
 * service); returns frames accepted. */
size_t Spu_CdWrite(const int16_t *frames, size_t count, unsigned rate);
size_t Spu_CdSpace(void);
void Spu_CdFlush(void);

/* Output volume over the whole mix, 0-100: the port's own control, not the
 * game's. Set from the main thread, read by the mixer. */
void Spu_SetOutputVolume(int percent);
int Spu_GetOutputVolume(void);
void Spu_SetMuted(int muted);
/* How voices are resampled: the console's Gaussian filter (the default), or
 * a sharper cubic that keeps the high frequencies the Gaussian rolls off. */
typedef enum { SPU_INTERPOLATION_GAUSSIAN, SPU_INTERPOLATION_CUBIC } SpuInterpolation;
void Spu_SetInterpolation(SpuInterpolation mode);
int Spu_Muted(void);

typedef enum { SPU_BUS_MUSIC, SPU_BUS_SFX, SPU_BUS_STREAM, SPU_BUS_COUNT } SpuBus;
/* Port gains outside save-state data. Voices 0-19 are music, 20-23 are the
 * game's dedicated SFX slots, and CD/XA is the stream bus. */
void Spu_SetBusVolume(SpuBus bus, int percent);
int Spu_GetBusVolume(SpuBus bus);

/* Save states: make the mixer (the audio thread, or the game thread under
 * the virtual clock with no device) output silence, and wait until it is
 * outside Spu_Mix, so the voices can be read or replaced. */
void Spu_Hold(int on);
/* Nonzero while held: a mixer that steps Spu_Mix itself (the virtual
 * clock's, platform_common.c) keeps those frames owed instead of mixing
 * them as silence. */
int Spu_Held(void);

/* The mixer (the audio thread, or the game thread under the virtual clock
 * with no device): interleaved stereo at 44.1 kHz. */
void Spu_Mix(int16_t *out, size_t frames);
#endif
