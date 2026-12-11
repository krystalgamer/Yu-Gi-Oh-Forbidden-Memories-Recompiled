/* The SPU's reverb (src/pc/audio/spu_reverb.c), as LIBSPU drives it
 * (src/pc/sdk/libspu.c) and the mixer plays it (src/pc/audio/spu.c).
 *
 *  1. The presets: each of the ten, field by field, against psx-spx's
 *     published tables ("SPU Reverb Examples"), and each mode's work-area
 *     base against the table's size.
 *  2. Each mode's impulse response, two seconds at full depth, against a
 *     golden SHA-256. The digests are those of a second model of psx-spx's
 *     algorithm, written apart from this C from psx-spx and a statement of
 *     the choices spu_reverb.h lists (notes/pc-build.md, "Reverb"), which
 *     gave the same samples for ten seconds of every mode.
 *  3. A voice through the mixer with the reverb on, mixed in calls of 1, 44,
 *     45 and 256 frames: one stream, whose digest is golden too.
 *  4. Saved in the middle of the tail and loaded into a scrambled SPU, the
 *     stream goes on as it did; saved, loaded and saved again, the chunks
 *     are the same bytes. A state with neither reverb chunk (from before
 *     the reverb) gets the song's mode and depth from the sound driver's
 *     cache, as a fresh setting of them would.
 *  5. The setting off is the dry stream, the same as with no reverb set up;
 *     on, it is not. A mod's music mute leaves nothing for the reverb.
 *  6. Setting a mode zeroes the depth, even in a call that also sets it.
 *
 * `spu_reverb_test exe` instead compares the tables with the retail exe's
 * own (_spu_rev_startaddr, _spu_rev_param) on the disc (MEMORIES_DISC, a raw
 * 2352-byte-sector image); without one it is skipped (77).
 * `spu_reverb_test print` prints the digests instead of checking them. */
#include "types.h"
#include "pc/audio/replace.h"
#include "pc/audio/spu.h"
#include "pc/audio/spu_reverb.h"
#include "pc/debug/log.h"
#include "pc/guest/sha256.h"
#include "pc/guest/state.h"
#include "psyq/libspu.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modes 0-9, two seconds of response to (32767, 0) then (0, 32767). */
static const char *const IMPULSE[SPU_REVERB_MODES] = {
    "19f0212a2c85ff556ebeb0e7ec8d5ac64299145a606f207ac650c4aab24bf73c",
    "a4d55c86b74e3b677f0a48b8036a8cc631410aee407baed4a9e63231350fa4ba",
    "fca4ade72f389be80553614a15328e2a37d2123a0ca6467f9cf76c905a5a0a70",
    "6086651ce33c69eaaabe794ecc7ea55bc336984c3413ecbe079c93c0f9f1cc94",
    "e96a46557679f497c005fbe8f2373e6accd71ff47a58f1d51177d10e618fe22e",
    "70ed0c50b6806ae0fa39418f9d16b31962eeac924518ed31bf4b68dcb0cd8d06",
    "0a0459299b285f4a794a55e6945335845275a6d51842bb30c35d7c02e61d3781",
    "b2f19a6a6246de6d0b01efbf348a47aa3df7fd55725d54a1962e21cf2b899fdb",
    "364b026ba75cc6aa5a6ab73a16d2246d1a24665df42b6f462cb414cc04ae7ff3",
    "c55969df8411dd8a895f328c8c82acbbb05340dad68f196553e01342cb3af6d9"};
/* Section 3's stream: Studio C at depth 50 << 8, three seconds. */
static const char STREAM[] = "b07ab36b4788c1752b6f9f84878754826798d2cc93672515fc6aada690bdbd7d";

static int failed, print;

static void fail(const char *what)
{
    fprintf(stderr, "spu_reverb_test: %s\n", what);
    failed = 1;
}

/* --- what the units link against ----------------------------------------- */

int Log_Wanted(LogChannel channel)
{
    (void)channel;
    return 0;
}
void Log_Printf(LogChannel channel, const char *format, ...)
{
    (void)channel;
    (void)format;
}
void Log_Signal(LogChannel channel, const char *literal_format, long a, long b, long c, long d, long e, long f)
{
    (void)channel, (void)literal_format, (void)a, (void)b, (void)c, (void)d, (void)e, (void)f;
}
int Platform_StartAudio(void (*mix)(int16_t *frames, size_t count))
{
    (void)mix;
    return 0;
}
static int replace_mode;
int AudioReplace_MixBegin(void) { return replace_mode; }
void AudioReplace_MixFrame(int out[6]) { memset(out, 0, 6 * sizeof(out[0])); }
void AudioReplace_MixEnd(void) {}
/* The sound driver's cache of the song's reverb (libspu_driver.c). */
static unsigned driver_mode, driver_depth;
int LibSpu_DriverReverb(unsigned *mode, unsigned *depth);
int LibSpu_DriverReverb(unsigned *mode, unsigned *depth)
{
    *mode = driver_mode;
    *depth = driver_depth;
    return 1;
}

/* Save states: each chunk kept by tag. `without_reverb` drops the two
 * reverb chunks from a save, as a state from before them lacks them. */
#define CHUNKS 8
struct MemoriesState {
    int loading;
};
static struct {
    char tag[16];
    uint8_t *data;
    size_t size;
} chunks[CHUNKS];
static int without_reverb;

int Memories_StateLoading(const MemoriesState *state) { return state->loading; }
int Memories_StateChunk(MemoriesState *state, const char *tag, const MemoriesStateField *fields, size_t count)
{
    size_t total = 0, i, at = 0;
    int c;
    for (i = 0; i < count; i++) total += fields[i].size;
    for (c = 0; c < CHUNKS && chunks[c].tag[0] && strcmp(chunks[c].tag, tag); c++) {}
    if (c == CHUNKS) {
        fail("too many chunks");
        exit(1);
    }
    if (!state->loading) {
        if (without_reverb && strstr(tag, "reverb")) return 0;
        snprintf(chunks[c].tag, sizeof(chunks[c].tag), "%s", tag);
        free(chunks[c].data);
        chunks[c].data = malloc(total);
        chunks[c].size = total;
        for (i = 0; i < count; i++) memcpy(chunks[c].data + at, fields[i].data, fields[i].size), at += fields[i].size;
        return 0;
    }
    if (!chunks[c].tag[0] || chunks[c].size != total) return 0;
    for (i = 0; i < count; i++) memcpy(fields[i].data, chunks[c].data + at, fields[i].size), at += fields[i].size;
    return 1;
}

static void forget_states(void)
{
    int c;
    for (c = 0; c < CHUNKS; c++) {
        free(chunks[c].data);
        memset(&chunks[c], 0, sizeof(chunks[c]));
    }
}

/* As state_subsystems.c orders them. */
static void state(int loading)
{
    MemoriesState s = {loading};
    Spu_State(&s);
    Spu_ReverbState(&s);
    LibSpu_State(&s);
}

/* --- helpers --------------------------------------------------------------- */

typedef struct {
    int16_t *frames;
    size_t count, capacity;
} Stream;

static void put(Stream *stream, const int16_t *frames, size_t count)
{
    if (stream->count + count > stream->capacity) {
        stream->capacity = (stream->count + count) * 2;
        stream->frames = realloc(stream->frames, stream->capacity * 2 * sizeof(int16_t));
    }
    memcpy(stream->frames + stream->count * 2, frames, count * 2 * sizeof(int16_t));
    stream->count += count;
}

static void digest(const Stream *stream, char hex[65])
{
    uint8_t *bytes = malloc(stream->count * 4 + 1), sum[32];
    size_t i;
    for (i = 0; i < stream->count * 2; i++) {
        bytes[2 * i] = (uint8_t)((uint16_t)stream->frames[i] & 0xff);
        bytes[2 * i + 1] = (uint8_t)((uint16_t)stream->frames[i] >> 8);
    }
    Sha256(bytes, stream->count * 4, sum);
    for (i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", sum[i]);
    free(bytes);
}

static void check(const char *what, const Stream *stream, const char *want)
{
    char hex[65], why[200];
    digest(stream, hex);
    if (print) {
        printf("%s %s\n", what, hex);
        return;
    }
    if (strcmp(hex, want)) {
        snprintf(why, sizeof(why), "%s digest %s, expected %s", what, hex, want);
        fail(why);
    }
}

static int same(const Stream *a, const Stream *b)
{
    return a->count == b->count && !memcmp(a->frames, b->frames, a->count * 2 * sizeof(int16_t));
}

static int silent(const Stream *a)
{
    size_t i;
    for (i = 0; i < a->count * 2; i++)
        if (a->frames[i]) return 0;
    return 1;
}

/* --- 1: the presets -------------------------------------------------------- */

/* psx-spx, "SPU Reverb Examples": the name, the size, the registers. */
static const struct {
    const char *name;
    uint32_t size;
    uint16_t regs[32];
} published[SPU_REVERB_MODES] = {
    /* mode 0 last there: "Reverb off" */
    {"Reverb off", 0x10, {0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0000, 0x0000, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0001, 0x0000, 0x0000, 0x0001, 0x0001, 0x0001, 0x0001, 0x0000, 0x0000}},
    {"Room", 0x26C0, {0x007D, 0x005B, 0x6D80, 0x54B8, 0xBED0, 0x0000, 0x0000, 0xBA80, 0x5800, 0x5300, 0x04D6, 0x0333, 0x03F0, 0x0227, 0x0374, 0x01EF, 0x0334, 0x01B5, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x01B4, 0x0136, 0x00B8, 0x005C, 0x8000, 0x8000}},
    {"Studio Small", 0x1F40, {0x0033, 0x0025, 0x70F0, 0x4FA8, 0xBCE0, 0x4410, 0xC0F0, 0x9C00, 0x5280, 0x4EC0, 0x03E4, 0x031B, 0x03A4, 0x02AF, 0x0372, 0x0266, 0x031C, 0x025D, 0x025C, 0x018E, 0x022F, 0x0135, 0x01D2, 0x00B7, 0x018F, 0x00B5, 0x00B4, 0x0080, 0x004C, 0x0026, 0x8000, 0x8000}},
    {"Studio Medium", 0x4840, {0x00B1, 0x007F, 0x70F0, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0xB4C0, 0x5280, 0x4EC0, 0x0904, 0x076B, 0x0824, 0x065F, 0x07A2, 0x0616, 0x076C, 0x05ED, 0x05EC, 0x042E, 0x050F, 0x0305, 0x0462, 0x02B7, 0x042F, 0x0265, 0x0264, 0x01B2, 0x0100, 0x0080, 0x8000, 0x8000}},
    {"Studio Large", 0x6FE0, {0x00E3, 0x00A9, 0x6F60, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0xA680, 0x5680, 0x52C0, 0x0DFB, 0x0B58, 0x0D09, 0x0A3C, 0x0BD9, 0x0973, 0x0B59, 0x08DA, 0x08D9, 0x05E9, 0x07EC, 0x04B0, 0x06EF, 0x03D2, 0x05EA, 0x031D, 0x031C, 0x0238, 0x0154, 0x00AA, 0x8000, 0x8000}},
    {"Hall", 0xADE0, {0x01A5, 0x0139, 0x6000, 0x5000, 0x4C00, 0xB800, 0xBC00, 0xC000, 0x6000, 0x5C00, 0x15BA, 0x11BB, 0x14C2, 0x10BD, 0x11BC, 0x0DC1, 0x11C0, 0x0DC3, 0x0DC0, 0x09C1, 0x0BC4, 0x07C1, 0x0A00, 0x06CD, 0x09C2, 0x05C1, 0x05C0, 0x041A, 0x0274, 0x013A, 0x8000, 0x8000}},
    {"Space Echo", 0xF6C0, {0x033D, 0x0231, 0x7E00, 0x5000, 0xB400, 0xB000, 0x4C00, 0xB000, 0x6000, 0x5400, 0x1ED6, 0x1A31, 0x1D14, 0x183B, 0x1BC2, 0x16B2, 0x1A32, 0x15EF, 0x15EE, 0x1055, 0x1334, 0x0F2D, 0x11F6, 0x0C5D, 0x1056, 0x0AE1, 0x0AE0, 0x07A2, 0x0464, 0x0232, 0x8000, 0x8000}},
    {"Chaos Echo", 0x18040, {0x0001, 0x0001, 0x7FFF, 0x7FFF, 0x0000, 0x0000, 0x0000, 0x8100, 0x0000, 0x0000, 0x1FFF, 0x0FFF, 0x1005, 0x0005, 0x0000, 0x0000, 0x1005, 0x0005, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x1004, 0x1002, 0x0004, 0x0002, 0x8000, 0x8000}},
    {"Delay", 0x18040, {0x0001, 0x0001, 0x7FFF, 0x7FFF, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x1FFF, 0x0FFF, 0x1005, 0x0005, 0x0000, 0x0000, 0x1005, 0x0005, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x1004, 0x1002, 0x0004, 0x0002, 0x8000, 0x8000}},
    {"Half Echo", 0x3C00, {0x0017, 0x0013, 0x70F0, 0x4FA8, 0xBCE0, 0x4510, 0xBEF0, 0x8500, 0x5F80, 0x54C0, 0x0371, 0x02AF, 0x02E5, 0x01DF, 0x02B0, 0x01D7, 0x0358, 0x026A, 0x01D6, 0x011E, 0x012D, 0x00B1, 0x011F, 0x0059, 0x01A0, 0x00E3, 0x0058, 0x0040, 0x0028, 0x0014, 0x8000, 0x8000}},
};
static const char *const field_names[32] = {
    "dAPF1", "dAPF2", "vIIR", "vCOMB1", "vCOMB2", "vCOMB3", "vCOMB4", "vWALL", "vAPF1", "vAPF2", "mLSAME",
    "mRSAME", "mLCOMB1", "mRCOMB1", "mLCOMB2", "mRCOMB2", "dLSAME", "dRSAME", "mLDIFF", "mRDIFF", "mLCOMB3",
    "mRCOMB3", "mLCOMB4", "mRCOMB4", "dLDIFF", "dRDIFF", "mLAPF1", "mRAPF1", "mLAPF2", "mRAPF2", "vLIN", "vRIN"};

static void presets(void)
{
    char why[200];
    int mode, field;
    for (mode = 0; mode < SPU_REVERB_MODES; mode++) {
        if (SpuReverb_Presets[mode].mask != 0) fail("a preset's mask is not 0 (every register)");
        if (0x80000u - SpuReverb_Bases[mode] * 8u != published[mode].size) {
            snprintf(why, sizeof(why), "mode %d's work area is %#x bytes, psx-spx's %s %#x", mode,
                     (unsigned)(0x80000u - SpuReverb_Bases[mode] * 8u), published[mode].name, (unsigned)published[mode].size);
            fail(why);
        }
        for (field = 0; field < 32; field++) {
            const uint16_t ours = SpuReverb_Presets[mode].regs[field], theirs = published[mode].regs[field];
            /* The exe's mode 0 is all zero; psx-spx's "Reverb off" points
             * its addresses one unit on (its note: so zero-filling works).
             * Both have every volume 0. */
            const int expected_difference = mode == 0 && theirs == 1 && ours == 0 && field >= 10 && field < 30 &&
                                            field != 16 && field != 17 && field != 24 && field != 25;
            if (ours != theirs && !expected_difference) {
                snprintf(why, sizeof(why), "mode %d (%s) %s is %04x, psx-spx %04x", mode, published[mode].name,
                         field_names[field], ours, theirs);
                fail(why);
            }
        }
    }
}

/* --- 2: impulse responses -------------------------------------------------- */

static void impulses(void)
{
    static SpuReverb unit;
    int mode;
    for (mode = 0; mode < SPU_REVERB_MODES; mode++) {
        Stream stream = {0};
        uint16_t regs[32];
        long n;
        char what[32];
        SpuReverb_Reset(&unit);
        SpuReverb_ModeRegisters(SPU_REVERB_MODE_WORD(mode, mode == 7 || mode == 8 ? 127 : 0, mode == 7 ? 127 : 0), regs);
        SpuReverb_SetRegisters(&unit, regs);
        SpuReverb_SetBase(&unit, SpuReverb_Bases[mode]);
        unit.depth[0] = unit.depth[1] = 0x7fff;
        unit.enabled = 1;
        for (n = 0; n < 2 * 44100; n++) {
            int wet[2];
            int16_t pair[2];
            SpuReverb_Frame(&unit, n == 0 ? 32767 : 0, n == 1 ? 32767 : 0, wet);
            pair[0] = (int16_t)wet[0];
            pair[1] = (int16_t)wet[1];
            put(&stream, pair, 1);
        }
        if (mode == 0 ? !silent(&stream) : silent(&stream)) fail(mode ? "a mode gave no reverb" : "mode 0 was not silent");
        snprintf(what, sizeof(what), "impulse-%d", mode);
        check(what, &stream, IMPULSE[mode]);
        free(stream.frames);
    }
}

/* --- 3-6: through LIBSPU and the mixer ------------------------------------- */

/* Voice 0: a one-shot sample of 64 blocks (about 40 ms), then silence. */
static void make_sample(void)
{
    uint32_t seed = 4242;
    int b, i;
    for (b = 0; b < 64; b++) {
        uint8_t *block = Spu_Ram + 0x1000 + b * 16;
        seed = seed * 1664525u + 1013904223u;
        block[0] = (uint8_t)((seed >> 24) % 5 << 4 | 8);
        block[1] = b == 63 ? 1 : 0;
        for (i = 2; i < 16; i++) {
            seed = seed * 1664525u + 1013904223u;
            block[i] = (uint8_t)(seed >> 24);
        }
    }
}

enum { NO_REVERB = -1 };
/* A fresh SPU and library, the voice keyed on, and the reverb as `mode`
 * (NO_REVERB: never set up) at `depth`, sent the voice. */
static void scene(int mode, int depth)
{
    SpuReverbAttr attr;
    SpuInit();
    SpuSetReverb(SPU_OFF);
    SpuSetReverbVoice(SPU_OFF, 0xffffff);
    replace_mode = 0;
    make_sample();
    Spu_SetStart(0, 0x1000);
    Spu_SetPitch(0, 0x1000);
    Spu_SetVolume(0, 0x3fff, 0x2000);
    Spu_SetAdsr(0, 0x00ff, 0x9fc0);
    if (mode != NO_REVERB) {
        SpuSetReverb(SPU_ON);
        SpuSetReverbVoice(SPU_ON, 1);
        SpuSetReverbModeType(mode);
        attr.mask = SPU_REV_DEPTHL | SPU_REV_DEPTHR;
        attr.depth.left = attr.depth.right = (short)depth;
        SpuSetReverbModeParam(&attr);
    }
    Spu_KeyOn(1);
}

static void mix(Stream *stream, size_t frames, size_t chunk)
{
    static int16_t out[256 * 2];
    while (frames) {
        size_t count = frames < chunk ? frames : chunk;
        Spu_Mix(out, count);
        put(stream, out, count);
        frames -= count;
    }
}

#define SCENE_FRAMES (3 * 44100)

static void chunking(void)
{
    static const size_t sizes[] = {1, 44, 45, 256};
    Stream first = {0};
    unsigned i;
    Spu_SetReverbOutput(1);
    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        Stream stream = {0};
        scene(SPU_REV_MODE_STUDIO_C, 50 << 8);
        mix(&stream, SCENE_FRAMES, sizes[i]);
        if (i == 0) {
            first = stream;
            check("stream", &first, STREAM);
            continue;
        }
        if (!same(&first, &stream)) {
            char why[80];
            snprintf(why, sizeof(why), "mixed %u frames at a time, the stream differs", (unsigned)sizes[i]);
            fail(why);
        }
        free(stream.frames);
    }
    free(first.frames);
}

static void save_and_load(void)
{
    Stream whole = {0}, again = {0}, fresh = {0}, restored = {0};
    uint8_t *saved[CHUNKS];
    size_t sizes[CHUNKS];
    int c;
    const size_t at = 30000; /* the voice has stopped; the tail rings on */
    Spu_SetReverbOutput(1);
    scene(SPU_REV_MODE_HALL, 60 << 8);
    mix(&whole, at, 256);
    state(0);
    mix(&whole, SCENE_FRAMES - at, 256);
    /* scrambled: another mode and depth, a reset, other voices */
    scene(SPU_REV_MODE_SPACE, 0x7f00);
    mix(&again, 5000, 256);
    again.count = 0;
    state(1);
    mix(&again, SCENE_FRAMES - at, 256);
    if (again.count != SCENE_FRAMES - at || memcmp(again.frames, whole.frames + at * 2, again.count * 4))
        fail("loaded in the middle of the tail, the stream does not go on as it did");
    for (c = 0; c < CHUNKS; c++) {
        saved[c] = chunks[c].data ? malloc(chunks[c].size) : NULL;
        sizes[c] = chunks[c].size;
        if (saved[c]) memcpy(saved[c], chunks[c].data, sizes[c]);
    }
    state(1);
    state(0);
    for (c = 0; c < CHUNKS; c++) {
        if (sizes[c] != chunks[c].size || (saved[c] && memcmp(saved[c], chunks[c].data, sizes[c])))
            fail("a state saved, loaded and saved again changed");
        free(saved[c]);
    }
    /* A state from before the reverb: the driver's cache has Studio C at
     * 50, so the load must sound as Studio C at 50 << 8 set afresh. */
    forget_states();
    scene(SPU_REV_MODE_STUDIO_C, 50 << 8);
    mix(&fresh, SCENE_FRAMES, 256);
    scene(SPU_REV_MODE_ROOM, 0x2000);
    without_reverb = 1;
    state(0);
    without_reverb = 0;
    scene(SPU_REV_MODE_HALL, 0x7000);
    mix(&restored, 1000, 256);
    restored.count = 0;
    driver_mode = SPU_REV_MODE_STUDIO_C;
    driver_depth = 50;
    state(1);
    /* the voice was keyed on in the saved scene but not yet mixed: it
     * starts now, as in `fresh` */
    mix(&restored, SCENE_FRAMES, 256);
    if (!same(&fresh, &restored)) fail("a state from before the reverb did not take the driver's mode and depth");
    forget_states();
    free(whole.frames), free(again.frames), free(fresh.frames), free(restored.frames);
}

static void off_and_mute(void)
{
    Stream dry = {0}, off = {0}, on = {0}, muted = {0};
    Spu_SetReverbOutput(1);
    scene(NO_REVERB, 0);
    mix(&dry, SCENE_FRAMES, 256);
    Spu_SetReverbOutput(0);
    scene(SPU_REV_MODE_STUDIO_C, 0x7f00);
    mix(&off, SCENE_FRAMES, 256);
    Spu_SetReverbOutput(1);
    scene(SPU_REV_MODE_STUDIO_C, 0x7f00);
    mix(&on, SCENE_FRAMES, 256);
    if (!same(&dry, &off)) fail("with the setting off, the stream is not the dry one");
    if (same(&dry, &on)) fail("with the setting on, the stream is the dry one");
    scene(SPU_REV_MODE_STUDIO_C, 0x7f00);
    replace_mode = AUDIO_MIX_ACTIVE | AUDIO_MIX_MUTE_MUSIC;
    mix(&muted, SCENE_FRAMES, 256);
    replace_mode = 0;
    if (!silent(&muted)) fail("under a mod's music mute, the reverb still sounded");
    free(dry.frames), free(off.frames), free(on.frames), free(muted.frames);
}

static void mode_zeroes_depth(void)
{
    Stream dry = {0}, start = {0}, later = {0}, after = {0};
    SpuReverbAttr attr;
    Spu_SetReverbOutput(1);
    scene(NO_REVERB, 0);
    mix(&dry, SCENE_FRAMES, 256);
    /* the game's start-up: Studio A "at full depth" in one call */
    scene(NO_REVERB, 0);
    SpuSetReverb(SPU_ON);
    SpuSetReverbVoice(SPU_ON, 1);
    attr.mask = SPU_REV_MODE | SPU_REV_DEPTHL | SPU_REV_DEPTHR;
    attr.mode = SPU_REV_MODE_STUDIO_A;
    attr.depth.left = attr.depth.right = 0x7fff;
    SpuSetReverbModeParam(&attr);
    mix(&start, SCENE_FRAMES, 256);
    if (!same(&dry, &start)) fail("a mode set with a depth in the same call kept the depth");
    /* the depth first, then the mode: the mode zeroes it */
    scene(SPU_REV_MODE_STUDIO_A, 0x7fff);
    attr.mask = SPU_REV_MODE;
    attr.mode = SPU_REV_MODE_STUDIO_B;
    SpuSetReverbModeParam(&attr);
    mix(&later, SCENE_FRAMES, 256);
    if (!same(&dry, &later)) fail("setting the mode left the depth");
    /* and a depth on its own sounds */
    attr.mask = SPU_REV_DEPTHL | SPU_REV_DEPTHR;
    attr.depth.left = attr.depth.right = 0x7fff;
    scene(SPU_REV_MODE_STUDIO_B, 0);
    SpuSetReverbModeParam(&attr);
    mix(&after, SCENE_FRAMES, 256);
    if (same(&dry, &after)) fail("a depth set after the mode did not sound");
    attr.mask = SPU_REV_MODE;
    attr.mode = SPU_REV_MODE_MAX;
    if (SpuSetReverbModeParam(&attr) != -1 || SpuSetReverbModeType(SPU_REV_MODE_MAX) != -1)
        fail("a mode past the table was not refused");
    free(dry.frames), free(start.frames), free(later.frames), free(after.frames);
}

/* --- the retail exe -------------------------------------------------------- */

#define SECTOR 2048
#define RAW_SECTOR 2352
static FILE *disc;

static int sector(long lba, unsigned char *out)
{
    return fseek(disc, lba * RAW_SECTOR + 24, SEEK_SET) == 0 && fread(out, 1, SECTOR, disc) == SECTOR;
}

static uint32_t word(const unsigned char *at) { return at[0] | at[1] << 8 | at[2] << 16 | (uint32_t)at[3] << 24; }

/* A file in the root directory: its first sector and size. */
static int find(const char *name, long *lba, uint32_t *size)
{
    unsigned char data[SECTOR];
    uint32_t root_size, n;
    long root;
    size_t length = strlen(name);
    if (!sector(16, data)) return 0;
    root = (long)word(data + 156 + 2);
    root_size = word(data + 156 + 10);
    for (n = 0; n < (root_size + SECTOR - 1) / SECTOR; n++) {
        int at;
        if (!sector(root + (long)n, data)) return 0;
        for (at = 0; at < SECTOR && data[at]; at += data[at]) {
            if (data[at + 32] == length && !memcmp(data + at + 33, name, length)) {
                *lba = (long)word(data + at + 2);
                *size = word(data + at + 10);
                return 1;
            }
        }
    }
    return 0;
}

static int exe(void)
{
    const char *name = getenv("MEMORIES_DISC");
    unsigned char *image;
    long lba;
    uint32_t size, n, load;
    int mode, field;
    if (!name || !*name || !(disc = fopen(name, "rb"))) {
        printf("spu_reverb_test: no disc (MEMORIES_DISC), skipped\n");
        return 77;
    }
    if (!find("SLUS_014.11;1", &lba, &size) || size < 0x800) {
        fprintf(stderr, "spu_reverb_test: no SLUS_014.11 on the disc\n");
        return 1;
    }
    image = malloc((size + SECTOR - 1) / SECTOR * SECTOR);
    for (n = 0; n < (size + SECTOR - 1) / SECTOR; n++) {
        if (!sector(lba + (long)n, image + n * SECTOR)) {
            fprintf(stderr, "spu_reverb_test: the exe does not read\n");
            return 1;
        }
    }
    load = word(image + 0x18); /* the PS-X EXE header's load address; the text follows the 800h header */
#define AT(address) (image + 0x800 + ((address) - load))
    for (mode = 0; mode < SPU_REVERB_MODES; mode++) {
        const unsigned char *preset = AT(0x80093148u) + mode * 68;
        if (word(AT(0x80093118u) + mode * 4) != SpuReverb_Bases[mode]) {
            fprintf(stderr, "spu_reverb_test: mode %d's base is %04x in the exe, %04x here\n", mode,
                    (unsigned)word(AT(0x80093118u) + mode * 4), (unsigned)SpuReverb_Bases[mode]);
            failed = 1;
        }
        if (word(preset) != SpuReverb_Presets[mode].mask) failed = 1;
        for (field = 0; field < 32; field++) {
            const unsigned value = preset[4 + field * 2] | preset[5 + field * 2] << 8;
            if (value != SpuReverb_Presets[mode].regs[field]) {
                fprintf(stderr, "spu_reverb_test: mode %d %s is %04x in the exe, %04x here\n", mode, field_names[field],
                        value, SpuReverb_Presets[mode].regs[field]);
                failed = 1;
            }
        }
    }
#undef AT
    free(image);
    fclose(disc);
    if (!failed) printf("spu_reverb_test: the exe's ten presets and bases are the port's\n");
    return failed;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "exe")) return exe();
    print = argc > 1 && !strcmp(argv[1], "print");
    presets();
    impulses();
    chunking();
    save_and_load();
    off_and_mute();
    mode_zeroes_depth();
    if (!failed && !print) printf("spu_reverb_test: presets, ten impulse responses and the mixer's reverb as expected\n");
    return failed;
}
