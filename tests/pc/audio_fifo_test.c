/* The stepped mixer's FIFO to an audio device (src/pc/audio/fifo.h), with
 * the software SPU (src/pc/audio/spu.c) as the game thread drives it while a
 * replay records or plays (platform_common.c, mix_owed_frames).
 *
 *  1. The game's side does not depend on the device. A seeded schedule keys
 *     voices and changes their envelopes and pitches between steps; each
 *     1 ms step mixes the 44.1 frames it owes and pushes them, as the
 *     virtual clock's steps do. What the game's sound driver would read
 *     after each step (every voice's envelope and key status) and every frame
 *     mixed are hashed. The same run is made with no consumer, with a
 *     consumer thread taking 256 frames every 5.8 ms of real time (SDL's
 *     callback), and with one taking random amounts as fast as it can: the
 *     three digests must be the same.
 *  2. The consumer's side: frames come out in the order they went in, with
 *     gaps only where the ring was full (dropped at the push) or the latency
 *     was cut (skipped at the pop), and silence only on an underrun.
 *  3. Stopping and starting again (platform_common.c, stepped_audio): once
 *     AudioFifoGate_Switch(off) has returned, no consumer is inside the FIFO
 *     any more, so the reset the next start makes cannot meet a pop. A
 *     consumer thread calls the gate as a device does, and the game side
 *     switches on, fills the ring and switches off, over and over; after
 *     each off the ring must stand still, and a reset leaves it empty.
 *  4. The fades at an underrun's edges (AudioFifo_Fade), through the gate as
 *     a device calls it, in pops shorter than a fade: the first frames after
 *     a silence fade in over AUDIO_FIFO_FADE frames; where the queue runs dry
 *     (a pop that empties it exactly, then pops that find nothing) the last
 *     frame fades out over as many, then silence; a queue that plays again in
 *     the middle of a fade-out fades in from where it stood.
 *  5. The joins: where the device's own mixer hands over to the FIFO (switch
 *     on, with the queue empty and with it already primed), where the FIFO
 *     hands back (switch off, also after a silence: the mixer fades in), and
 *     across a skip past AUDIO_FIFO_MOST (also from digital silence at full
 *     level), and an off and on again between two calls of the device (the
 *     gate reads "on" both times; its switch count tells), the last frame the
 *     device heard crossfades into the next over AUDIO_FIFO_FADE frames, with
 *     no step bigger than the fade's. A skip's two channels differ in the test.
 *  6. The pacer's rule (AudioFifo_PaceGrid, the function platform_common.c's
 *     pace() calls, so this is the game's own decision): a simulated game
 *     paced to the VBlank grid against a device that pops 256 frames at a
 *     time, its clock off real time by up to 0.3 %, with stalls of 50 and
 *     90 ms. The fill the pacer sees must come back to AUDIO_FIFO_TARGET's
 *     band and stay there, with no skip. The same against a device that pulls
 *     1024 frames at once (AAudio on a phone): the band widens to that burst
 *     (AudioFifo_Burst), and the period is nudged less than with the narrow
 *     band, which hunts after each pull's swing. The burst is the latest pull
 *     that played (one pull of 4096 after a stall does not hold the band
 *     wide), a reset clears it, the band stops at AUDIO_FIFO_BAND_MOST, and
 *     devices that pull 2048 and 4096 at once are still nudged both ways.
 *  7. A drop (AudioFifo_Drop, a replay's seek): what was queued is not heard,
 *     the device crossfades from its last frame and fades out on the dry
 *     queue, and the frames pushed after the drop play once primed again. */
#include "pc/audio/fifo.h"
#include "pc/audio/replace.h"
#include "pc/audio/spu.h"
#include "pc/debug/log.h"
#include "pc/guest/state.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* --- what spu.c links to ----------------------------------------------------- */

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
int Memories_StateChunk(MemoriesState *state, const char *tag, const MemoriesStateField *fields, size_t count)
{
    (void)state, (void)tag, (void)fields, (void)count;
    return 0;
}
int AudioReplace_MixBegin(void) { return 0; }
void AudioReplace_MixFrame(int out[6]) { memset(out, 0, 6 * sizeof(*out)); }
void AudioReplace_MixEnd(void) {}

/* --- the game's side ---------------------------------------------------------- */

static uint64_t fnv(uint64_t hash, const void *data, size_t size)
{
    const uint8_t *p = data;
    while (size--) hash = (hash ^ *p++) * 0x100000001b3ull;
    return hash;
}

static uint32_t seed;
static uint32_t rnd(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static AudioFifo fifo;
static volatile int game_done;
enum { NONE, STEADY, GREEDY };

static void nap_us(long us)
{
    struct timespec nap = {0, us * 1000};
    nanosleep(&nap, NULL);
}

static void *consumer(void *how)
{
    static int16_t out[1024 * 2];
    uint32_t local = 99;
    while (!__atomic_load_n(&game_done, __ATOMIC_ACQUIRE)) {
        if ((intptr_t)how == STEADY) {
            AudioFifo_Pop(&fifo, out, 256);
            nap_us(5805);
        } else {
            local = local * 1103515245u + 12345u;
            AudioFifo_Pop(&fifo, out, 1 + (local >> 16) % 1024);
        }
    }
    return NULL;
}

/* 24 short samples at 0x1000 + 0x400 * v, odd ones looping. */
static void make_samples(void)
{
    unsigned v, b, i;
    for (v = 0; v < 24; v++) {
        uint8_t *at = Spu_Ram + 0x1000 + v * 0x400;
        for (b = 0; b < 64; b++) {
            uint8_t *block = at + b * 16;
            block[0] = (uint8_t)((rnd() % 5) << 4 | (rnd() % 16));
            block[1] = b == 0 ? 4 : b == 63 ? (v & 1 ? 3 : 1) : 0;
            for (i = 2; i < 16; i++) block[i] = (uint8_t)rnd();
        }
    }
}

/* A second of game time a run: steps of 1 ms, each mixing what it owes
 * (441 ten-thousandths of a frame a microsecond, as mix_owe counts). */
static uint64_t run(int how, unsigned seconds)
{
    static int16_t buffer[256 * 2];
    uint64_t hash = 0xcbf29ce484222325ull;
    uint32_t fraction = 0;
    unsigned step, v;
    pthread_t thread;
    seed = 4242;
    Spu_Reset();
    make_samples();
    AudioFifo_Reset(&fifo);
    game_done = 0;
    if (how != NONE && pthread_create(&thread, NULL, consumer, (void *)(intptr_t)how)) {
        fprintf(stderr, "audio_fifo_test: no thread\n");
        exit(1);
    }
    for (step = 0; step < seconds * 1000; step++) {
        uint32_t total = fraction + 441u * 1000u, owed = total / 10000u;
        fraction = total % 10000u;
        if (rnd() % 8 == 0) {
            unsigned voice = rnd() % 24;
            Spu_SetStart(voice, 0x1000 + (rnd() % 24) * 0x400);
            Spu_SetPitch(voice, (uint16_t)(0x800 + rnd() % 0x1000));
            Spu_SetVolume(voice, 0x2000, 0x2000);
            Spu_SetAdsr(voice, (uint16_t)rnd(), (uint16_t)rnd());
            Spu_KeyOn(1u << voice);
        }
        if (rnd() % 16 == 0) Spu_KeyOff(1u << (rnd() % 24));
        while (owed) {
            size_t count = owed < 256 ? owed : 256;
            Spu_Mix(buffer, count);
            AudioFifo_Push(&fifo, buffer, count);
            hash = fnv(hash, buffer, count * 2 * sizeof(int16_t));
            owed -= (uint32_t)count;
        }
        /* What the sound driver reads at the step's tick. */
        for (v = 0; v < 24; v++) {
            int16_t envelope = Spu_Envelope(v);
            int status = Spu_KeyStatus(v);
            hash = fnv(hash, &envelope, sizeof(envelope));
            hash = fnv(hash, &status, sizeof(status));
        }
        /* The game's own pace against the device's: a burst, then a breath. */
        if (how == STEADY && step % 17 == 16) nap_us(2000);
    }
    __atomic_store_n(&game_done, 1, __ATOMIC_RELEASE);
    if (how != NONE) pthread_join(thread, NULL);
    return hash;
}

/* --- the consumer's side ------------------------------------------------------ */

static volatile int producing;
static void *producer(void *unused)
{
    static int16_t frames[300 * 2];
    uint32_t next = 1, local = 7;
    unsigned i, round;
    (void)unused;
    for (round = 0; round < 20000; round++) {
        size_t count;
        local = local * 1103515245u + 12345u;
        count = 1 + (local >> 16) % 300;
        /* Frame n as two words, never both zero (silence). */
        for (i = 0; i < count; i++, next++) {
            frames[i * 2] = (int16_t)(next & 0x7fff);
            frames[i * 2 + 1] = (int16_t)(0x4000 | (next >> 15 & 0x3fff));
        }
        AudioFifo_Push(&fifo, frames, count);
        if (round % 64 == 0) nap_us(1000);
    }
    __atomic_store_n(&producing, 0, __ATOMIC_RELEASE);
    return NULL;
}

static int order_check(void)
{
    static int16_t out[512 * 2];
    pthread_t thread;
    uint32_t last = 0;
    int failed = 0;
    unsigned long long frames = 0, silent = 0;
    unsigned after = 0;
    AudioFifo_Reset(&fifo);
    producing = 1;
    if (pthread_create(&thread, NULL, producer, NULL)) return 1;
    /* Once the producer is done, a few more pops: what is left under
     * AUDIO_FIFO_PRIME after an underrun stays queued, as a device's would. */
    while (__atomic_load_n(&producing, __ATOMIC_ACQUIRE) || (fifo.head != fifo.tail && after++ < 64)) {
        unsigned i;
        AudioFifo_Pop(&fifo, out, 512);
        for (i = 0; i < 512; i++, frames++) {
            uint16_t left = (uint16_t)out[i * 2], right = (uint16_t)out[i * 2 + 1];
            uint32_t n;
            if (!left && !right) {
                silent++;
                continue;
            }
            if ((right & 0xc000) != 0x4000 || left > 0x7fff) {
                fprintf(stderr, "audio_fifo_test: frame %llu is %04x/%04x, not one pushed\n", frames, left, right);
                return 1;
            }
            /* Forward only: the next frame, or later ones past those
             * dropped at the push or skipped at the pop. */
            n = left | (uint32_t)(right & 0x3fff) << 15;
            if (n <= last) failed = 1;
            last = n;
        }
        nap_us(500);
    }
    pthread_join(thread, NULL);
    if (failed) fprintf(stderr, "audio_fifo_test: a frame came out of order\n");
    if (!silent && !fifo.underruns) {
        fprintf(stderr, "audio_fifo_test: the consumer never ran dry, so its silence was not tried\n");
        failed = 1;
    }
    printf("audio_fifo_test: %llu frames out, %llu silent; %u dropped, %u skipped, %u underruns\n", frames, silent,
           fifo.dropped, fifo.skipped, fifo.underruns);
    return failed;
}

static AudioFifoGate gate;
static volatile int churning;
static unsigned own_mixes;

static int16_t own_left, own_right; /* what the device's own mixer gives, in every frame: silence unless a test says */

static void own_mix(int16_t *out, size_t count)
{
    size_t i;
    for (i = 0; i < count; i++) {
        out[i * 2] = own_left;
        out[i * 2 + 1] = own_right;
    }
    own_mixes++;
}

/* A device that asks again as soon as it was answered: its first call goes on until the switch has flipped the gate, and its second
 * begins at once and goes on until the switch has come back, which it has to, as only the first was under way. */
static AudioFifoGate busy_gate;
static unsigned busy_calls;
static int busy_switched, busy_late;

static void busy_mix(int16_t *out, size_t count)
{
    const uint32_t state = __atomic_load_n(&busy_gate.state, __ATOMIC_SEQ_CST);
    unsigned waits = 0;
    memset(out, 0, count * 2 * sizeof(*out));
    if (__atomic_add_fetch(&busy_calls, 1, __ATOMIC_SEQ_CST) == 1) {
        while (__atomic_load_n(&busy_gate.state, __ATOMIC_SEQ_CST) == state) nap_us(50);
        return;
    }
    while (!__atomic_load_n(&busy_switched, __ATOMIC_SEQ_CST) && waits++ < 5000) nap_us(1000);
    if (!__atomic_load_n(&busy_switched, __ATOMIC_SEQ_CST)) busy_late = 1;
}

static void *busy_device(void *unused)
{
    static int16_t out[64 * 2];
    (void)unused;
    AudioFifoGate_Call(&busy_gate, &fifo, out, 64, busy_mix);
    AudioFifoGate_Call(&busy_gate, &fifo, out, 64, busy_mix);
    return NULL;
}

/* Three tries: where the system takes the processor from the switch right after its flip, the second call is already there when it looks,
 * and it waits for that one, rightly. A switch that waits for calls that began later does so each time. */
static int busy_check(void)
{
    int tries;
    for (tries = 0; tries < 3; tries++) {
        pthread_t thread;
        memset(&busy_gate, 0, sizeof(busy_gate));
        busy_calls = 0, busy_switched = 0, busy_late = 0;
        if (pthread_create(&thread, NULL, busy_device, NULL)) return 1;
        while (!__atomic_load_n(&busy_calls, __ATOMIC_SEQ_CST)) nap_us(50);
        AudioFifoGate_Switch(&busy_gate, 0);
        __atomic_store_n(&busy_switched, 1, __ATOMIC_SEQ_CST);
        pthread_join(thread, NULL);
        if (!busy_late) return 0;
    }
    fprintf(stderr, "audio_fifo_test: a switch waited for a call that began after it\n");
    return 1;
}

static void *device(void *unused)
{
    static int16_t out[2048 * 2];
    (void)unused;
    while (__atomic_load_n(&churning, __ATOMIC_ACQUIRE)) AudioFifoGate_Call(&gate, &fifo, out, 2048, own_mix);
    return NULL;
}

static int churn_check(void)
{
    static int16_t frames[1024 * 2];
    pthread_t thread;
    unsigned round, bad = 0;
    memset(frames, 1, sizeof(frames));
    churning = 1;
    if (pthread_create(&thread, NULL, device, NULL)) return 1;
    for (round = 0; round < 3000; round++) {
        uint32_t head, tail, underruns, skipped;
        unsigned i;
        /* The start: reset (the device is on its own mixer), then on. */
        AudioFifo_Reset(&fifo);
        AudioFifoGate_Switch(&gate, 1);
        /* The game's frames, enough to be primed and taken, and more than
         * MOST, so a pop is long (it skips, then copies) when the stop comes. */
        for (i = 0; i < 10; i++) AudioFifo_Push(&fifo, frames, 1024);
        if (round % 3) nap_us(rnd() % 200);
        /* The stop. */
        AudioFifoGate_Switch(&gate, 0);
        head = fifo.head;
        tail = fifo.tail;
        underruns = AudioFifo_Underruns(&fifo);
        skipped = AudioFifo_Skipped(&fifo);
        nap_us(100);
        if (head != fifo.head || tail != fifo.tail || underruns != AudioFifo_Underruns(&fifo) ||
            skipped != AudioFifo_Skipped(&fifo)) {
            bad++;
        }
    }
    __atomic_store_n(&churning, 0, __ATOMIC_RELEASE);
    pthread_join(thread, NULL);
    AudioFifo_Reset(&fifo);
    if (!own_mixes) {
        fprintf(stderr, "audio_fifo_test: the device never ran its own mixer, so the stops were not tried\n");
        return 1;
    }
    if (fifo.head || fifo.tail || fifo.primed || AudioFifo_Underruns(&fifo) || AudioFifo_Skipped(&fifo)) {
        fprintf(stderr, "audio_fifo_test: a reset left the ring not empty\n");
        return 1;
    }
    if (bad) fprintf(stderr, "audio_fifo_test: a consumer was still in the FIFO after %u stops\n", bad);
    else printf("audio_fifo_test: 3000 stops and starts, the ring still after each stop\n");
    return bad != 0;
}

/* --- the fades at an underrun's edges --------------------------------------------- */

static int fade_failed;

static void fade_expect(const int16_t *out, unsigned at, int left, int right, const char *what)
{
    if (out[at * 2] != left || out[at * 2 + 1] != right) {
        fprintf(stderr, "audio_fifo_test: %s: frame %u is %d/%d, not %d/%d\n", what, at, out[at * 2],
                out[at * 2 + 1], left, right);
        fade_failed = 1;
    }
}

/* `count` frames through the gate, as a device asks, in pops of `chunk`. */
static void fade_pop(int16_t *out, size_t count, size_t chunk)
{
    size_t done;
    for (done = 0; done < count; done += chunk)
        AudioFifoGate_Call(&gate, &fifo, out + done * 2, count - done < chunk ? count - done : chunk, own_mix);
}

static int fade_check(void)
{
    static int16_t frames[AUDIO_FIFO_PRIME * 2], out[4096 * 2];
    const int left = 12000, right = -9000, fade = (int)AUDIO_FIFO_FADE;
    unsigned i, mixes = own_mixes;
    /* A device that has heard nothing before (the churn's device thread is gone). */
    memset(&gate, 0, sizeof(gate));
    own_left = own_right = 0;
    for (i = 0; i < AUDIO_FIFO_PRIME; i++) {
        frames[i * 2] = (int16_t)left;
        frames[i * 2 + 1] = (int16_t)right;
    }
    /* The last frame differs, so the fade out is seen to start from it. */
    frames[(AUDIO_FIFO_PRIME - 1) * 2] = 6400;
    frames[(AUDIO_FIFO_PRIME - 1) * 2 + 1] = -3200;
    AudioFifo_Reset(&fifo);
    AudioFifoGate_Switch(&gate, 1);
    /* From silence: a fade in, in pops of 10. */
    AudioFifo_Push(&fifo, frames, AUDIO_FIFO_PRIME);
    fade_pop(out, 100, 10);
    for (i = 0; i < 100; i++) {
        int level = i < AUDIO_FIFO_FADE ? (int)i + 1 : fade;
        fade_expect(out, i, left * level / fade, right * level / fade, "fade in");
    }
    /* The rest of the queue exactly, then pops of 7 that find nothing: the
     * last frame fades out, then silence. */
    fade_pop(out, AUDIO_FIFO_PRIME - 100, 256);
    fade_expect(out, AUDIO_FIFO_PRIME - 101, 6400, -3200, "the last frame");
    fade_pop(out, 200, 7);
    for (i = 0; i < 200; i++) {
        int level = i < AUDIO_FIFO_FADE ? fade - 1 - (int)i : 0;
        fade_expect(out, i, 6400 * level / fade, -3200 * level / fade, "fade out");
    }
    if (AudioFifo_Underruns(&fifo) != 1) {
        fprintf(stderr, "audio_fifo_test: fade: %u underruns, not 1\n", AudioFifo_Underruns(&fifo));
        fade_failed = 1;
    }
    /* Dry again with 10 frames left, then 20 frames of fade out... */
    AudioFifo_Push(&fifo, frames, AUDIO_FIFO_PRIME);
    fade_pop(out, AUDIO_FIFO_PRIME - 10, 256);
    fade_pop(out, 30, 5);
    for (i = 0; i < 30; i++) {
        int level = i < 10 ? fade : fade - (int)(i - 9);
        int l = i < 9 ? left : 6400, r = i < 9 ? right : -3200;
        fade_expect(out, i, l * level / fade, r * level / fade, "fade out cut short");
    }
    /* ...and the queue plays again: it fades in from 44/64, in pops of 3. */
    AudioFifo_Push(&fifo, frames, AUDIO_FIFO_PRIME);
    fade_pop(out, 40, 3);
    for (i = 0; i < 40; i++) {
        int level = fade - 20 + (int)i + 1;
        if (level > fade) level = fade;
        fade_expect(out, i, left * level / fade, right * level / fade, "fade in from a fade out");
    }
    AudioFifoGate_Switch(&gate, 0);
    AudioFifo_Reset(&fifo);
    if (own_mixes != mixes) {
        fprintf(stderr, "audio_fifo_test: fade: the gate ran its own mixer\n");
        fade_failed = 1;
    }
    if (!fade_failed) {
        printf("audio_fifo_test: fades in and out over %u frames, across pops, and from a fade cut short\n",
               AUDIO_FIFO_FADE);
    }
    return fade_failed;
}

/* --- the joins: the device's mixer to the FIFO and back, and a skip ---------------- */

/* The expected frame k (1 to AUDIO_FIFO_FADE) of a crossfade from `from` to `to`, as fifo.h makes it. */
static int join_at(int from, int to, unsigned k)
{
    return (from * (int)(AUDIO_FIFO_FADE - k) + to * (int)k) / (int)AUDIO_FIFO_FADE;
}

/* No step from one frame to the next, `before` included, above `bound`. */
static void join_smooth(const int16_t *out, size_t count, int before_left, int before_right, int bound, const char *what)
{
    size_t i;
    int left = before_left, right = before_right;
    for (i = 0; i < count; i++) {
        int dl = out[i * 2] - left, dr = out[i * 2 + 1] - right;
        if (dl < 0) dl = -dl;
        if (dr < 0) dr = -dr;
        if (dl > bound || dr > bound) {
            fprintf(stderr, "audio_fifo_test: %s: frame %zu steps by %d/%d, over %d\n", what, i, dl, dr, bound);
            fade_failed = 1;
            return;
        }
        left = out[i * 2];
        right = out[i * 2 + 1];
    }
}

static int join_check(void)
{
    static int16_t frames[5000 * 2], out[1024 * 2];
    const int a_left = 12000, a_right = -9000, own_l = 10000, own_r = -8000, p = 4000, p_r = -2500, q = -15000,
                    q_r = 9000; /* a skip's two channels differ, so a swap of them is seen */
    const unsigned fade = AUDIO_FIFO_FADE;
    unsigned i, skipped;
    fade_failed = 0;
    memset(&gate, 0, sizeof(gate));
    own_left = (int16_t)own_l, own_right = (int16_t)own_r;
    /* 1. Switch on: the device mixer was playing, the FIFO has nothing yet. The
     * mixer's last frame fades out, as the FIFO's own silence would after a
     * frame of its own, and no step is bigger than the fade's. */
    fade_pop(out, 64, 64); /* off: the device mixer's frames */
    AudioFifo_Reset(&fifo);
    AudioFifoGate_Switch(&gate, 1);
    fade_pop(out, 200, 10);
    for (i = 0; i < 200; i++) {
        int level = i < fade ? join_at(own_l, 0, i + 1) : 0, level_r = i < fade ? join_at(own_r, 0, i + 1) : 0;
        fade_expect(out, i, level, level_r, "switch on, the FIFO empty");
    }
    join_smooth(out, 200, own_l, own_r, own_l / (int)fade + 1, "switch on, the FIFO empty");
    /* 2. Switch on with the FIFO already primed (a device thread that was late): the
     * mixer's last frame joins the FIFO's first, which fade in from silence. */
    AudioFifoGate_Switch(&gate, 0);
    fade_pop(out, 64, 64); /* the FIFO was silent (the ramp is over): the mixer comes back faded in, not at full level */
    for (i = 0; i < fade; i++) fade_expect(out, i, join_at(0, own_l, i + 1), join_at(0, own_r, i + 1), "switch off, after a silence");
    AudioFifo_Reset(&fifo);
    for (i = 0; i < AUDIO_FIFO_PRIME; i++) {
        frames[i * 2] = (int16_t)a_left;
        frames[i * 2 + 1] = (int16_t)a_right;
    }
    AudioFifo_Push(&fifo, frames, AUDIO_FIFO_PRIME);
    AudioFifoGate_Switch(&gate, 1);
    fade_pop(out, 200, 8);
    for (i = 0; i < fade; i++) {
        unsigned k = i + 1;
        int faded_l = a_left * (int)k / (int)fade, faded_r = a_right * (int)k / (int)fade;
        fade_expect(out, i, join_at(own_l, faded_l, k), join_at(own_r, faded_r, k), "switch on, the FIFO primed");
    }
    fade_expect(out, 100, a_left, a_right, "switch on, the FIFO primed, after the fades");
    /* The steepest step: the mixer's frame going out while the FIFO's, itself fading in, comes up. */
    join_smooth(out, 200, own_l, own_r, (own_l + 2 * a_left) / (int)fade + 2, "switch on, the FIFO primed");
    /* 3. Switch off: the FIFO's last frame (steady, at full level) fades into the
     * device mixer's first, which now gives something else. */
    own_left = -5000, own_right = 7000;
    for (i = 0; i < 3000; i++) {
        frames[i * 2] = (int16_t)a_left;
        frames[i * 2 + 1] = (int16_t)a_right;
    }
    AudioFifo_Push(&fifo, frames, 3000);
    fade_pop(out, 1000, 100); /* the FIFO plays on at full level, 3848 frames left */
    AudioFifoGate_Switch(&gate, 0);
    fade_pop(out, 200, 9);
    for (i = 0; i < 200; i++) {
        unsigned k = i < fade ? i + 1 : fade;
        fade_expect(out, i, join_at(a_left, -5000, k), join_at(a_right, 7000, k), "switch off");
    }
    join_smooth(out, 200, a_left, a_right, (a_left + 5000) / (int)fade + 1, "switch off");
    /* 4. A skip: the queue went past AUDIO_FIFO_MOST (a game at Turbo), so a
     * pop drops the oldest frames; what the device heard (p) joins the
     * frames after the drop (q) over a fade, not in one step. */
    own_left = own_right = 0;
    memset(&gate, 0, sizeof(gate));
    AudioFifo_Reset(&fifo);
    AudioFifoGate_Switch(&gate, 1);
    for (i = 0; i < 3000; i++) frames[i * 2] = (int16_t)p, frames[i * 2 + 1] = (int16_t)p_r;
    AudioFifo_Push(&fifo, frames, 3000);
    fade_pop(out, 300, 300); /* heard: p, at full level, 2700 frames left */
    for (i = 0; i < 5000; i++) frames[i * 2] = (int16_t)q, frames[i * 2 + 1] = (int16_t)q_r;
    AudioFifo_Push(&fifo, frames, 5000); /* 7700 queued: over MOST */
    fade_pop(out, 200, 200);
    skipped = AudioFifo_Skipped(&fifo);
    if (skipped != 7700u - AUDIO_FIFO_PRIME) {
        fprintf(stderr, "audio_fifo_test: join: %u frames skipped, not %u\n", skipped, 7700u - AUDIO_FIFO_PRIME);
        fade_failed = 1;
    }
    for (i = 0; i < 200; i++) {
        unsigned k = i < fade ? i + 1 : fade;
        fade_expect(out, i, join_at(p, q, k), join_at(p_r, q_r, k), "skip");
    }
    join_smooth(out, 200, p, p_r, (p - q) / (int)fade + 1, "skip");
    /* 5. A skip from digital silence at full level (the level is up, the frames are
     * zero) to loud frames is joined too: only a level of 0 leaves it to the fade in. */
    AudioFifoGate_Switch(&gate, 0);
    AudioFifo_Reset(&fifo);
    memset(&gate, 0, sizeof(gate));
    AudioFifoGate_Switch(&gate, 1);
    memset(frames, 0, 3000 * 2 * sizeof(int16_t));
    AudioFifo_Push(&fifo, frames, 3000);
    fade_pop(out, 300, 300); /* heard: zeros, at full level */
    for (i = 0; i < 5000; i++) frames[i * 2] = (int16_t)q, frames[i * 2 + 1] = (int16_t)q_r;
    AudioFifo_Push(&fifo, frames, 5000);
    fade_pop(out, 200, 200);
    for (i = 0; i < 200; i++) {
        unsigned k = i < fade ? i + 1 : fade;
        fade_expect(out, i, join_at(0, q, k), join_at(0, q_r, k), "skip from silence at full level");
    }
    /* 6. Off and on again between two calls of the device (record stop, then
     * record X, both inside one callback's 6 to 46 ms): the gate reads "on"
     * before and after, so only its switch count tells that the FIFO was reset
     * in between. What the device last heard (a) joins the new recording's
     * first frames, which fade in from silence, and does not drop to zero. */
    AudioFifoGate_Switch(&gate, 0);
    AudioFifo_Reset(&fifo);
    memset(&gate, 0, sizeof(gate));
    AudioFifoGate_Switch(&gate, 1);
    for (i = 0; i < 3000; i++) frames[i * 2] = (int16_t)a_left, frames[i * 2 + 1] = (int16_t)a_right;
    AudioFifo_Push(&fifo, frames, 3000);
    fade_pop(out, 300, 300); /* from silence: the fade in, over */
    fade_expect(out, 299, a_left, a_right, "before the off and on");
    AudioFifoGate_Switch(&gate, 0);
    AudioFifo_Reset(&fifo);
    AudioFifoGate_Switch(&gate, 1); /* no call of the device between the two */
    for (i = 0; i < AUDIO_FIFO_PRIME; i++) frames[i * 2] = (int16_t)q, frames[i * 2 + 1] = (int16_t)q_r;
    AudioFifo_Push(&fifo, frames, AUDIO_FIFO_PRIME);
    fade_pop(out, 200, 50);
    for (i = 0; i < 200; i++) {
        unsigned k = i < fade ? i + 1 : fade;
        int faded_l = q * (int)k / (int)fade, faded_r = q_r * (int)k / (int)fade;
        fade_expect(out, i, join_at(a_left, faded_l, k), join_at(a_right, faded_r, k), "off and on between two calls");
    }
    join_smooth(out, 200, a_left, a_right, (a_left - 2 * q) / (int)fade + 4, "off and on between two calls");
    AudioFifoGate_Switch(&gate, 0);
    AudioFifo_Reset(&fifo);
    own_left = own_right = 0;
    if (!fade_failed) {
        printf("audio_fifo_test: switch on (empty and primed), switch off, a skip and an off and on between two calls "
               "are crossfaded over %u frames\n", AUDIO_FIFO_FADE);
    }
    return fade_failed;
}

/* --- the pacer's rule ------------------------------------------------------------- */

/* A minute of a game paced to the VBlank grid by AudioFifo_PaceGrid, the
 * function pace() calls for the grid, the stall's restart and the FIFO's
 * nudge, so the test runs the game's own decision (16683 us
 * at 100 %; a stall over 100 ms starts the grid again), each VBlank's frames
 * mixed just before it, against a device that pops 256 frames every 5.8 ms
 * of its own clock, `drift` ppm fast. Frames take 4 to 10 ms on the host;
 * stalls of 50 and 90 ms come at 20 s and 40 s, the second long enough to
 * run the device dry. The fill the pacer sees, from 10 s to 20 s after the
 * start and after each stall, goes into *low and *high, and how many of
 * those VBlanks' periods the rule moved into *nudged. Returns the fill at
 * the end.
 *
 * `pull` is the device's: 256 frames (most desktops) or 1024 at once (SDL's ALSA backend, AAudio on
 * a phone, sdl.c). `rule` 0 is the plain grid; 1 the pacer as the game runs it,
 * whose band is the device's burst where that is wider (AudioFifo_Burst); 2 the
 * pacer with the band held at AUDIO_FIFO_BAND, as it was before the burst.
 * `first`, when not 0, is the device's pull at the first stall's end instead
 * (a device that fills its own buffer at once after a stall). The nudges up
 * (a longer period) and down go into pace_up and pace_down. */
static unsigned pace_up, pace_down;

static uint32_t pace_run_first(int rule, long drift, unsigned pull, unsigned first, unsigned *low, unsigned *high,
                               unsigned *skips, unsigned *nudged)
{
    static int16_t frames[1024 * 2], out[4096 * 2];
    const uint64_t period0 = 16683;
    uint64_t now = 0, pace_next = 0;
    double device_step = pull * 1e6 / 44100.0 / (1.0 + drift / 1e6), device_due = 0;
    uint32_t fraction = 0, queued = 0;
    unsigned n;
    memset(frames, 0, sizeof(frames));
    AudioFifo_Reset(&fifo);
    *low = ~0u;
    *high = 0;
    *nudged = 0;
    pace_up = pace_down = 0;
    for (n = 0; n < 60u * 60u; n++) {
        uint64_t work = 4000 + (n * 7919u) % 6000, wake;
        uint32_t total, owed;
        if (n == 20u * 60u) work += 50000;
        if (n == 40u * 60u) work += 90000;
        now += work;
        if (first && n == 20u * 60u + 1u) AudioFifo_Pop(&fifo, out, first);
        while (device_due <= (double)now) {
            AudioFifo_Pop(&fifo, out, pull);
            device_due += device_step;
        }
        total = fraction + 441u * (uint32_t)period0;
        owed = total / 10000u;
        fraction = total % 10000u;
        AudioFifo_Push(&fifo, frames, owed);
        /* pace(): the very decision it makes, AudioFifo_PaceGrid. */
        queued = AudioFifo_Queued(&fifo);
        wake = AudioFifo_PaceGrid(&pace_next, now, period0, rule != 0, queued, rule == 1 ? AudioFifo_Burst(&fifo) : 0);
        if (n % 1200u >= 600u) {
            if (queued < *low) *low = queued;
            if (queued > *high) *high = queued;
            if (pace_next - wake != period0) ++*nudged;
            if (pace_next - wake > period0) pace_up++;
            if (pace_next - wake < period0) pace_down++;
        }
        if (now < wake) now = wake;
    }
    *skips = AudioFifo_Skipped(&fifo);
    return queued;
}

static uint32_t pace_run(int rule, long drift, unsigned pull, unsigned *low, unsigned *high, unsigned *skips,
                         unsigned *nudged)
{
    return pace_run_first(rule, drift, pull, 0, low, high, skips, nudged);
}

/* The burst is the latest pull that played, not a high-water mark, and the band it makes is capped: one big pull after
 * a stall does not widen the band for good, and a device that pulls more than AUDIO_FIFO_BAND_MOST at once is still
 * paced both ways. */
static int burst_check(void)
{
    static int16_t frames[8192 * 2], out[4096 * 2];
    const uint64_t period = 16683;
    unsigned low, high, skips, nudged, plain_low, plain_high, plain_skips, plain_nudged, up, down, i;
    int catch_up, failed = 0;
    memset(frames, 0, sizeof(frames));
    AudioFifo_Reset(&fifo);
    AudioFifo_Push(&fifo, frames, 6000);   /* under AUDIO_FIFO_MOST: nothing skipped, and 1904 left for the 256 */
    AudioFifo_Pop(&fifo, out, 4096);
    if (AudioFifo_Burst(&fifo) != 4096) failed = 1;
    AudioFifo_Pop(&fifo, out, 256);
    if (AudioFifo_Burst(&fifo) != 256) failed = 1;
    AudioFifo_Reset(&fifo);
    if (AudioFifo_Burst(&fifo) != 0) failed = 1;
    if (failed) fprintf(stderr, "audio_fifo_test: the burst is not the latest pull that played, or a reset left it\n");
    /* The band: AUDIO_FIFO_BAND up to 512 frames a pull, the pull up to AUDIO_FIFO_BAND_MOST, and no wider. */
    if (AudioFifo_PacePeriod(AUDIO_FIFO_TARGET + AUDIO_FIFO_BAND, 256, period, &catch_up) != period ||
        AudioFifo_PacePeriod(AUDIO_FIFO_TARGET + AUDIO_FIFO_BAND + 1, 256, period, &catch_up) <= period ||
        AudioFifo_PacePeriod(AUDIO_FIFO_TARGET + 1024, 1024, period, &catch_up) != period ||
        AudioFifo_PacePeriod(AUDIO_FIFO_TARGET - 1024, 1024, period, &catch_up) != period ||
        AudioFifo_PacePeriod(AUDIO_FIFO_TARGET + AUDIO_FIFO_BAND_MOST + 1, 4096, period, &catch_up) <= period ||
        AudioFifo_PacePeriod(AUDIO_FIFO_TARGET - AUDIO_FIFO_BAND_MOST - 1, 4096, period, &catch_up) >= period ||
        AudioFifo_PacePeriod(AUDIO_FIFO_TARGET - AUDIO_FIFO_BAND_MOST - 1, 1u << 30, period, &catch_up) >= period) {
        fprintf(stderr, "audio_fifo_test: the band is not max(%u, the pull) capped at %u\n", AUDIO_FIFO_BAND,
                AUDIO_FIFO_BAND_MOST);
        failed = 1;
    }
    /* A device that pulls 256 at a time but 4096 at once at the end of the first stall: once its pulls are 256 again the
     * band is AUDIO_FIFO_BAND again, not held wide. */
    pace_run_first(1, 0, 256, 4096, &low, &high, &skips, &nudged);
    if (AudioFifo_Burst(&fifo) != 256 || skips) {
        fprintf(stderr, "audio_fifo_test: after one pull of 4096 the burst is %u (%u skipped)\n", AudioFifo_Burst(&fifo),
                skips);
        failed = 1;
    }
    printf("audio_fifo_test: pacer, a pull of 4096 after the first stall, then 256: fill %u..%u, %u nudged, burst %u\n", low,
           high, nudged, AudioFifo_Burst(&fifo));
    /* Devices that pull 2048 and 4096 at once: the band stops at AUDIO_FIFO_BAND_MOST, and the pacer still nudges both
     * ways (it is not dead). */
    for (i = 2048; i <= 4096; i *= 2) {
        pace_run(1, 0, i, &low, &high, &skips, &nudged);
        up = pace_up;
        down = pace_down;
        pace_run(0, 0, i, &plain_low, &plain_high, &plain_skips, &plain_nudged);
        printf("audio_fifo_test: pacer, device pulls %u: fill %u..%u, %u skipped, %u nudged (%u up, %u down); without the "
               "rule %u..%u, %u skipped\n", i, low, high, skips, nudged, up, down, plain_low, plain_high,
               plain_skips);
        if (!up || !down) {
            fprintf(stderr, "audio_fifo_test: a device that pulls %u was nudged %u up and %u down: the pacer is dead\n", i,
                    up, down);
            failed = 1;
        }
    }
    return failed;
}

static int pace_check(void)
{
    static const long drifts[] = {0, 50, -50, 3000, -3000};
    static const unsigned pulls[] = {256, 1024};
    unsigned i, p;
    int failed = 0;
    for (p = 0; p < sizeof(pulls) / sizeof(*pulls); p++) {
        const unsigned pull = pulls[p], band = pull > AUDIO_FIFO_BAND ? pull : AUDIO_FIFO_BAND;
        for (i = 0; i < sizeof(drifts) / sizeof(*drifts); i++) {
            unsigned low, high, skips, nudged, plain_low, plain_high, plain_skips, plain_nudged, narrow_low, narrow_high,
                narrow_skips, narrow_nudged;
            uint32_t end = pace_run(1, drifts[i], pull, &low, &high, &skips, &nudged);
            uint32_t plain = pace_run(0, drifts[i], pull, &plain_low, &plain_high, &plain_skips, &plain_nudged);
            pace_run(2, drifts[i], pull, &narrow_low, &narrow_high, &narrow_skips, &narrow_nudged);
            printf("audio_fifo_test: pacer, device pulls %u, %+ld ppm: fill %u..%u (end %u), %u skipped, %u of 1800 "
                   "periods nudged (burst %u); band %u: %u nudged; without the rule %u..%u (end %u), %u skipped\n",
                   pull, drifts[i], low, high, end, skips, nudged, AudioFifo_Burst(&fifo), AUDIO_FIFO_BAND, narrow_nudged,
                   plain_low, plain_high, plain, plain_skips);
            /* The band, give or take one device pull. */
            if (low + pull + band < AUDIO_FIFO_TARGET || high > AUDIO_FIFO_TARGET + band + pull || skips) {
                fprintf(stderr, "audio_fifo_test: the pacer kept the fill at %u..%u (%u skipped), not near %u\n", low,
                        high, skips, AUDIO_FIFO_TARGET);
                failed = 1;
            }
            /* The burst is the device's pull. */
            if (AudioFifo_Burst(&fifo) != pull) {
                fprintf(stderr, "audio_fifo_test: the burst is %u for a device that pulls %u\n", AudioFifo_Burst(&fifo), pull);
                failed = 1;
            }
            /* And the run is one that needs it: without the rule, the stall that
             * ran the device dry left the fill higher (the latency's creep). */
            if (!drifts[i] && plain_high <= AUDIO_FIFO_TARGET + band + pull) {
                fprintf(stderr, "audio_fifo_test: without the rule the fill stayed at %u..%u: the stalls tried nothing\n",
                        plain_low, plain_high);
                failed = 1;
            }
            /* Pulls of 256: the burst leaves the band as it was, nudge for nudge. Pulls of 1024 from a device whose clock
             * is near real time: the band at the burst hunts less than the old one, which reads each pull's swing as the
             * fill leaving it (a clock 0.3 % off needs a nudge every third VBlank whatever the band). */
            if (pull <= AUDIO_FIFO_BAND ? nudged != narrow_nudged : labs(drifts[i]) <= 50 && nudged * 4 > narrow_nudged) {
                fprintf(stderr, "audio_fifo_test: %u periods nudged with the burst's band, %u with %u\n", nudged,
                        narrow_nudged, AUDIO_FIFO_BAND);
                failed = 1;
            }
        }
    }
    return failed;
}

/* 7. The drop of a replay's seek. */
static int drop_check(void)
{
    static int16_t frames[3000 * 2], out[256 * 2];
    const int16_t a = 11000, b = -7000;
    uint32_t skipped_before;
    size_t i, take;
    AudioFifo_Reset(&fifo);
    for (i = 0; i < 3000; i++) frames[i * 2] = frames[i * 2 + 1] = a;
    AudioFifo_Push(&fifo, frames, 3000);
    take = AudioFifo_Pop(&fifo, out, 256);
    AudioFifo_Fade(&fifo, out, take, 256);
    if (take != 256 || out[255 * 2] != a) {
        fprintf(stderr, "audio_fifo_test: drop: the queue did not play before it (%u)\n", (unsigned)take);
        return 1;
    }
    /* Dropped with nothing after it: silence, the last frame faded out, and nothing of what was queued comes. */
    skipped_before = AudioFifo_Skipped(&fifo);
    AudioFifo_Drop(&fifo);
    take = AudioFifo_Pop(&fifo, out, 256);
    AudioFifo_Fade(&fifo, out, take, 256);
    if (take || AudioFifo_Queued(&fifo) || AudioFifo_Skipped(&fifo) - skipped_before != 3000 - 256 || out[0] == 0 ||
        out[AUDIO_FIFO_FADE * 2] != 0 || out[255 * 2] != 0) {
        fprintf(stderr, "audio_fifo_test: drop: %u taken, %u queued, %u skipped, out %d .. %d\n", (unsigned)take,
                AudioFifo_Queued(&fifo), AudioFifo_Skipped(&fifo) - skipped_before, out[0], out[255 * 2]);
        return 1;
    }
    /* What is pushed after plays once primed, faded in: the drop is not taken again. */
    for (i = 0; i < 3000; i++) frames[i * 2] = frames[i * 2 + 1] = b;
    AudioFifo_Push(&fifo, frames, 3000);
    take = AudioFifo_Pop(&fifo, out, 256);
    AudioFifo_Fade(&fifo, out, take, 256);
    if (take != 256 || out[255 * 2] != b || AudioFifo_Queued(&fifo) != 3000 - 256) {
        fprintf(stderr, "audio_fifo_test: drop: the frames after it did not play (%u taken, last %d)\n", (unsigned)take, out[255 * 2]);
        return 1;
    }
    for (i = 0; i < 256; i++) {
        if (out[i * 2] > 0) {
            fprintf(stderr, "audio_fifo_test: drop: a frame from before it was heard after it (%u: %d)\n", (unsigned)i, out[i * 2]);
            return 1;
        }
    }
    /* 13 hours of sound later (the counts 2^31 frames past the drop, which no pop moves): no drop is read again. */
    AudioFifo_Reset(&fifo);
    AudioFifo_Push(&fifo, frames, 100);
    AudioFifo_Drop(&fifo);
    take = AudioFifo_Pop(&fifo, out, 256);   /* read past it */
    fifo.head = fifo.tail = 100u + 0x80000100u;
    for (i = 0; i < 3000; i++) frames[i * 2] = frames[i * 2 + 1] = a;
    AudioFifo_Push(&fifo, frames, 3000);
    skipped_before = AudioFifo_Skipped(&fifo);
    take = AudioFifo_Pop(&fifo, out, 256);
    if (take != 256 || AudioFifo_Skipped(&fifo) != skipped_before || AudioFifo_Queued(&fifo) != 3000 - 256) {
        fprintf(stderr, "audio_fifo_test: drop: an old drop was taken again 2^31 frames on (%u taken, %u skipped)\n", (unsigned)take,
                AudioFifo_Skipped(&fifo) - skipped_before);
        return 1;
    }
    printf("audio_fifo_test: a drop skips what was queued, fades out, and plays what comes after\n");
    return 0;
}

int main(void)
{
    uint64_t alone, steady, greedy;
    setvbuf(stdout, NULL, _IONBF, 0);
    alone = run(NONE, 20);
    steady = run(STEADY, 20);
    greedy = run(GREEDY, 20);
    printf("audio_fifo_test: game side %016llx alone, %016llx with a steady device, %016llx with a greedy one\n",
           (unsigned long long)alone, (unsigned long long)steady, (unsigned long long)greedy);
    if (alone != steady || alone != greedy) {
        fprintf(stderr, "audio_fifo_test: the game's side depends on how the device drains\n");
        return 1;
    }
    if (order_check()) return 1;
    if (busy_check()) return 1;
    if (churn_check()) return 1;
    if (fade_check()) return 1;
    if (join_check()) return 1;
    if (drop_check()) return 1;
    if (burst_check()) return 1;
    return pace_check();
}
