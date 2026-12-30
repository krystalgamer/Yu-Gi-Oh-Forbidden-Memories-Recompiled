#include "pc/mods/mods.h"
#include "pc/guest/mips.h"
/* LIBETC/LIBAPI: callbacks, VSync, critical sections and the BIOS pad driver.
 * The VBlank "interrupt" is the platform's 60 Hz signal; everything reachable
 * from it must stay async-signal-safe (no stdio, no allocation, no Xlib). */
#include "port_ptr.h" /* PSXLONG: the Psy-Q long */
/* The declarations the game calls through: a definition below that disagrees
 * with one (a host `long` where the library has PSXLONG, say) is a compile
 * error rather than a value of the wrong width on LP64 hosts. Two of
 * libapi.h's BIOS calls share a name with the host C library's. */
#define rename Psx_rename
#define _get_errno Psx_get_errno
#include "psyq/libapi.h"
#undef rename
#undef _get_errno
#include "psyq/libetc.h"
#include "pc/sdk/krom.h" /* libapi_krom.c's prototypes, checked against libapi.h here */
#include "pc/platform/platform.h"
#include "pc/platform/button_layout.h"
#include "pc/platform/settings.h"
#include "pc/platform/menu.h"
#include "pc/platform/ai_trace.h"
#include "pc/platform/title_jump.h"
#include "pc/saves/deck_menu.h"
#include "pc/saves/save_menu.h"
#include "pc/render/soft_gpu.h"
#include "pc/sdk/disc.h"
#include "pc/sdk/display.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "pc/guest/state.h"
#include "pc/debug/log.h"
#include "pc/debug/monitor.h"
#include "pc/debug/control.h"
#include "pc/debug/recorder.h"
#include "pc/debug/replay_remote.h"
#include "pc/mods/mods.h"
#ifdef _WIN32
#include "pc/platform/win32.h"
#endif

static void (*vsync_callback)(void);
static PSXLONG (*counter_handler)(void);
static volatile int critical, started, pads_started, counter_running;
static volatile int pending_vblank, pending_tick;
static volatile uint64_t counter_period_us, counter_next_us, last_game_us, last_real_us;
static unsigned char *pad_buffer[2];
static unsigned last_vsync;
static volatile unsigned counter_calls; /* MEMORIES_TRACE_FRAMES: sequencer ticks delivered */
static FrameStats frame_stats;

const FrameStats *Memories_FrameStats(void) { return &frame_stats; }
void Memories_SetDrawStats(unsigned words, unsigned us)
{
    frame_stats.draw_words = words;
    frame_stats.draw_us = us;
}

static int in_tick;
int Memories_InTick(void) { return in_tick; }
static void tick(uint64_t game_now, uint64_t real_now);
static void run_tick(uint64_t game_now, uint64_t real_now)
{
    in_tick++;
    tick(game_now, real_now);
    in_tick--;
}
static void tick(uint64_t game_now, uint64_t real_now)
{
    int budget = 8; /* after a stall, catch up a little and drop the rest */
    Memories_DiscService(game_now);
    Memories_MdecService();
    if (!counter_running || !counter_handler || !counter_period_us) {
        Platform_SetTickDue(0);
        return;
    }
    if (!counter_next_us) {
        counter_next_us = real_now + counter_period_us;
    }
    while (real_now >= counter_next_us && budget--) {
        /* MEMORIES_TRACE=frames: how late the sequencer's ticks run against
         * when they were due, which is what the music's timing hears. */
        static unsigned late_max, late_over_5ms, late_over_20ms, late_ticks;
        static uint64_t late_total;
        unsigned late = (unsigned)(real_now - counter_next_us);
        late_total += late;
        late_max = late > late_max ? late : late_max;
        late_over_5ms += late > 5000;
        late_over_20ms += late > 20000;
        if (++late_ticks == 1000) {
            /* Run from the timer's handler: Log_Signal (log.c). */
            Log_Signal(LOG_FRAMES, "sequencer lateness over 1000 ticks: mean %ld us, max %ld us, %ld over 5 ms, %ld over 20 ms",
                       (long)(late_total / 1000), (long)late_max, (long)late_over_5ms, (long)late_over_20ms, 0, 0);
            late_ticks = late_max = late_over_5ms = late_over_20ms = 0;
            late_total = 0;
        }
        counter_next_us += counter_period_us;
        counter_calls++;
        counter_handler();
    }
    if (real_now >= counter_next_us) {
        counter_next_us = real_now + counter_period_us;
    }
    /* The wait sleeps no later than this (Windows). Under the virtual clock
     * real_now is virtual time, but that clock's waits never nap. */
    Platform_SetTickDue(counter_next_us);
}

static void run_vblank(void)
{
    uint16_t source[2], fixed[2], taken[2];
    int port, pad2 = Platform_PadConnected(1) || Control_PadConnected(1);
    /* Every source's bits, ORed: the keyboard, the controllers, the mouse,
     * MEMORIES_INPUT and a control client (control.h); the recorder notes
     * them here, or replaces them with a recording's (recorder.h). */
    for (port = 0; port < 2; port++) {
        source[port] = (uint16_t)(Platform_Pad(port) | Control_Pad(port));
        fixed[port] = (uint16_t)(Platform_PadFixedBits(port) | Control_Pad(port));
        /* What a script keeps for itself (yfm.input.take), but not from the save slot menu, which reads the game's pad: the
         * player could not leave it. */
        taken[port] = (uint16_t)(SaveMenu_Active() ? 0 : Mods_TakenPads(port));
    }
    Recorder_Pads(source, fixed, &pad2);
    Recorder_PadsTaken(taken);
    for (port = 0; port < 2 && pads_started; port++) {
        if (pad_buffer[port]) {
            /* Released while the deck slot screen reads the pad (deck_menu.h). */
            unsigned bits = DeckMenu_HoldsPads() ? 0 : source[port];
            MemoriesModEvent input = {MEMORIES_EVENT_INPUT, MEMORIES_BEFORE, port, (int)bits, 0, (int)bits, 0};
            Mods_Dispatch(&input);
            bits = (unsigned)(input.handled ? input.result : input.b) & 0xffffu;
            bits &= ~(unsigned)taken[port];
            /* View > Japanese buttons: Cross and Circle exchange here, the one
             * place every pad the game reads passes (button_layout.h). The
             * mods' before-hooks see the controller's own bits, as host->pad
             * does; after-hooks see what the game gets. */
            if (Settings_Get(SET_JP_BUTTONS)) bits = ButtonLayout_Apply((uint16_t)bits, fixed[port], 1);
            input.result = (int)bits; input.phase = MEMORIES_AFTER; Mods_Dispatch(&input);
            pad_buffer[port][0] = (port == 0 || pad2) ? 0x00 : 0xff; /* 0xff: no pad */
            pad_buffer[port][1] = 0x41;
            pad_buffer[port][2] = (unsigned char)~bits;
            pad_buffer[port][3] = (unsigned char)~(bits >> 8);
        }
    }
    if (vsync_callback) {
        vsync_callback();
    }
}

/* The clock changed between the host's time and virtual time
 * (Platform_SetVirtualClock): the sequencer's next tick keeps its distance. */
static void rebase_clock(uint64_t real_now)
{
    if (counter_next_us) {
        uint64_t phase = counter_next_us > last_real_us ? counter_next_us - last_real_us : 1;
        counter_next_us = real_now + (phase < counter_period_us ? phase : counter_period_us);
    }
    last_real_us = real_now;
    Platform_SetTickDue(counter_next_us);
}

static void on_tick(uint64_t game_now, uint64_t real_now)
{
    last_game_us = game_now;
    last_real_us = real_now;
    if (critical) {
        pending_tick = 1;
    } else {
        run_tick(game_now, real_now);
    }
}

static void on_vblank(void)
{
    if (critical) {
        pending_vblank = 1;
    } else {
        run_vblank();
    }
}

int EnterCriticalSection(void)
{
    int was_enabled = !critical;
    critical = 1;
    return was_enabled;
}

void ExitCriticalSection(void)
{
    critical = 0;
    if (pending_tick) {
        pending_tick = 0;
        run_tick(last_game_us, last_real_us);
    }
    if (pending_vblank) {
        pending_vblank = 0;
        run_vblank();
    }
}

/* A mod's host->pad (mods.h): the live sources, as run_vblank ORs them,
 * or the recording's while one plays. */
static unsigned short mods_pad(int port)
{
    return Recorder_HostPad(port, (uint16_t)(Platform_Pad(port) | Control_Pad(port)));
}

int ResetCallback(void)
{
    if (!started) {
        started = 1;
        Platform_OnClockRebase(rebase_clock);
        Recorder_Init(); /* before the first VBlank */
        Mods_PadSource = mods_pad;
        if (Platform_StartTimers(on_tick, on_vblank) != 0) {
            abort();
        }
    }
    return 0;
}

/* Root counter 2 drives the sound sequencer. Without the system-clock flag
 * SetRCnt selects sysclk/8 (mode 0x248), so the period is target*8/33.8688MHz:
 * 0xE000 gives 73.8 Hz. Other counters and events are accepted and inert. */
PSXLONG OpenEvent(unsigned PSXLONG descriptor, PSXLONG spec, PSXLONG mode, PSXLONG (*handler)(void))
{
    (void)spec; (void)mode;
    if (descriptor == 0xf2000002u) {
        counter_handler = handler;
    }
    return 0x100 + (PSXLONG)(descriptor & 0xff);
}

PSXLONG CloseEvent(PSXLONG event) { (void)event; return 1; }
PSXLONG EnableEvent(PSXLONG event) { (void)event; return 1; }
PSXLONG DisableEvent(PSXLONG event) { (void)event; return 1; }
PSXLONG TestEvent(PSXLONG event) { (void)event; return 0; }

PSXLONG SetRCnt(unsigned PSXLONG spec, unsigned short target, PSXLONG flags)
{
    if (spec == 0xf2000002u) {
        uint64_t divider = flags & 1 ? 1 : 8;
        counter_period_us = (uint64_t)(target ? target : 0x10000) * divider * 1000000u / 33868800u;
        counter_next_us = 0;
    }
    return 1;
}

PSXLONG GetRCnt(unsigned PSXLONG spec) { (void)spec; return 0; }
PSXLONG StartRCnt(unsigned PSXLONG spec) { if (spec == 0xf2000002u) { counter_running = 1; } return 1; }
PSXLONG StopRCnt(unsigned PSXLONG spec) { if (spec == 0xf2000002u) { counter_running = 0; } return 1; }

int StopCallback(void)
{
    return 0;
}

int VSyncCallback(void (*callback)(void))
{
    vsync_callback = callback;
    return 0;
}

/* mode 0: present, then wait for the next VBlank; n > 1: wait until n have
 * passed since the previous call; negative: just the running count. Returns
 * the elapsed time in horizontal lines (263 per NTSC field), which callers
 * compare to budgets.
 *
 * Mode 0 must wait for a VBlank after entry, never return at once because
 * one passed since the previous call: Graphics_SyncFrame resets the game's
 * own VBlank counter to -1 just before calling, and Input_UpdatePads takes
 * a counter that is still -1 afterwards as a lag frame and publishes every
 * press a second time on the next frame (doubled inputs at 300%). */
/* Entered through the assembly VSync, which records the caller's registers
 * for save states (src/pc/guest/state_i386.S). The present, the clock's
 * passes and the callbacks they run are all in vsync() below this frame, and
 * what they leave on the stack is cleared before the game gets it back
 * (platform.h, PLATFORM_SCRUB_DEAD_STACK). */
#define VSYNC_SCRUB_BYTES (256u * 1024u)
#define VSYNC_POLL_SCRUB_BYTES (8u * 1024u)
static int vsync(int mode, void *caller);

/* The process's way out once the window is closed or a control client said
 * `quit` (Platform_ShouldQuit): VSync's, and the one every wait that quit
 * cuts short goes to. Platform_WaitVBlank returns at once from then on and
 * brings no VBlank, so a loop that waits for the count to move (VSync(n),
 * MemCardSync, Graphics_SyncFrame) would spin at full speed for ever; each
 * calls this after the wait instead. The shutdown is what VSync always did,
 * not shortened: timers first, then the mods' hooks. Nothing the guest
 * does before a quit changes; the clock does not run on to bring the
 * VBlanks, as a paused game's would not either (rate 0). */
void LibEtc_ExitIfQuit(void)
{
    if (!Platform_ShouldQuit()) return;
    Monitor_Shared()->exiting = 1; /* a slow shutdown is not a freeze */
    /* The clock first: VBlank can hand a mod an INPUT event, and after
     * its shutdown hook the memory that callback uses may be gone. */
    Platform_StopTimers();
    Mods_Shutdown(); /* mods get a word in before the process goes */
    exit(0);
}

int Memories_VSync(int mode)
{
    int result = vsync(mode, __builtin_return_address(0));
    if (mode == 0) {
        PLATFORM_SCRUB_DEAD_STACK(VSYNC_SCRUB_BYTES); /* the one that presents */
    } else {
        PLATFORM_SCRUB_DEAD_STACK(VSYNC_POLL_SCRUB_BYTES); /* a poll: the games spin on it */
    }
    return result;
}

__attribute__((noinline)) static int vsync(int mode, void *caller)
{
    unsigned now, elapsed;
    /* The game's time between two calls here, whatever the mode: the
     * longest it runs without reaching a point where the clock could be
     * serviced (MEMORIES_TRACE=frames reports each over 20 ms). */
    static struct timespec service_left;
    struct timespec service_entry;
    clock_gettime(CLOCK_MONOTONIC, &service_entry);
    if (service_left.tv_sec && Log_Enabled(LOG_FRAMES)) {
        unsigned gap = (unsigned)((service_entry.tv_sec - service_left.tv_sec) * 1000000 +
                                  (service_entry.tv_nsec - service_left.tv_nsec) / 1000);
        if (gap > 20000) {
            LOG(LOG_FRAMES, "service gap at frame %u: %u us before VSync(%d)", Memories_PresentedFrames(), gap, mode);
        }
    }
    if (mode < 0 || mode == 1) Platform_PollTime();
    /* One VBlank between entry and return, as on the console: the game's
     * counter Graphics_SyncFrame just set to -1 must read 0 at
     * Input_UpdatePads, or the frame's presses are published twice
     * (Platform_LimitVBlanks). Held from before the count is read, so any
     * VBlank the limit lets through ends the wait below. */
    if (mode == 0) Platform_LimitVBlanks(1);
    now = Platform_VBlankCount();
    Platform_VSyncHeartbeat();
    if (mode < 0) {
        /* A paused game (rate 0) that polls this brings no VBlank for a
         * wait to cut short, so a `quit` or a closed window would only be
         * seen at the next VSync(0), which a paused game never reaches:
         * it ends here, as VSync(1) and the waits do. Only at rate 0: at
         * the others the poll returns as before (Platform_PollTime). */
        if (Platform_ClockRate() == 0) LibEtc_ExitIfQuit();
        clock_gettime(CLOCK_MONOTONIC, &service_left);
        return (int)now;
    }
    if (mode == 0) {
        struct timespec t0, t1;
        static struct timespec left;
        static struct timespec since;
        static unsigned frames, game_us, present_us, late, game_max, present_max;
        static unsigned ticks_then, vblanks_then, shown_then;
        /* MEMORIES_TRACE=frames: the time from one VSync(0) return to the
         * next, the frame time the player sees paced. */
        static unsigned intervals, interval_min = ~0u, interval_max;
        static double interval_sum, interval_squares;
        AiTrace_Frame(Memories_PresentedFrames());
        clock_gettime(CLOCK_MONOTONIC, &t0);
        Memories_PresentDisplay();
        TitleJump_Frame(Memories_PresentedFrames());
        DeckMenu_Frame(Memories_PresentedFrames());
        Recorder_Frame(Memories_PresentedFrames()); /* MEMORIES_REPLAY_HOLD_AT (tests) */
        clock_gettime(CLOCK_MONOTONIC, &t1);
        {
            unsigned p = (unsigned)((t1.tv_sec - t0.tv_sec) * 1000000 + (t1.tv_nsec - t0.tv_nsec) / 1000), g = 0;
            present_us += p;
            present_max = p > present_max ? p : present_max;
            if (left.tv_sec) {
                g = (unsigned)((t0.tv_sec - left.tv_sec) * 1000000 + (t0.tv_nsec - left.tv_nsec) / 1000);
                game_us += g;
                game_max = g > game_max ? g : game_max;
            }
            if (g > 20000 || p > 20000) {
                LOG(LOG_FRAMES, "spike at frame %u: game %u us, present %u us",
                    Memories_PresentedFrames(), g, p);
            }
        }
        /* VBlanks that passed with no game frame for them: those that got in
         * during the game's frame, and during the present that just ran. */
        if (Platform_VBlankCount() - last_vsync > 1) late += Platform_VBlankCount() - last_vsync - 1;
        Memories_MipsFrame(frames == 119 ? 120 : 0);   /* the interpreter's share, logged with these */
        if (++frames == 120) {
            double seconds = since.tv_sec ? (double)(t1.tv_sec - since.tv_sec) + (t1.tv_nsec - since.tv_nsec) / 1e9 : 0;
            frame_stats.game_us = game_us / 120;
            frame_stats.present_us = present_us / 120;
            frame_stats.game_max_us = game_max;
            frame_stats.present_max_us = present_max;
            frame_stats.missed_vblanks = late;
            frame_stats.fps_tenths = seconds > 0 ? (unsigned)(1200.0 / seconds + 0.5) : 0;
            frame_stats.shown_tenths =
                seconds > 0 ? (unsigned)((Memories_ShownFrames() - shown_then) * 10.0 / seconds + 0.5) : 0;
            frame_stats.windows++;
            if (Log_Enabled(LOG_FRAMES)) {
                LOG(LOG_FRAMES, "game %u us, present %u us per frame (max %u, %u); %u VBlanks missed in 120 frames",
                    game_us / 120, present_us / 120, game_max, present_max, late);
                if (seconds > 0) {
                    LOG(LOG_FRAMES, "clocks: rate %d, %.2f game frames/s, %.2f shown/s, %.2f VBlanks/s, %.2f sequencer ticks/s (period %llu us)",
                        Platform_ClockRate(), 120.0 / seconds, (Memories_ShownFrames() - shown_then) / seconds,
                        (Platform_VBlankCount() - vblanks_then) / seconds,
                        (counter_calls - ticks_then) / seconds, (unsigned long long)counter_period_us);
                }
                if (intervals) {
                    double mean = interval_sum / intervals;
                    double spread = interval_squares / intervals - mean * mean;
                    LOG(LOG_FRAMES, "frame interval over %u frames: mean %.0f us, deviation %.0f us, min %u us, max %u us",
                        intervals, mean, spread > 0 ? sqrt(spread) : 0.0, interval_min, interval_max);
                }
                {
                    /* The HUD's audio line while a replay records or plays (the stepped mixer's FIFO), for a run
                     * nobody watches: the counts are the totals since the FIFO started. */
                    unsigned queued, dropped, underruns, skipped;
                    if (Platform_AudioFifoStats(&queued, &dropped, &underruns, &skipped))
                        LOG(LOG_FRAMES, "audio FIFO %u ms queued, underruns %u, skipped %u frames, dropped %u", queued * 1000u / 44100u,
                            underruns, skipped, dropped);
                }
#ifdef _WIN32
                {
                    unsigned lost, undone, skipped;
                    Win32_ClockRepairs(&lost, &undone, &skipped);
                    LOG(LOG_FRAMES, "clock repairs: %u lost redirects, %u interrupted faults, %u ticks deferred past a kernel entry",
                        lost, undone, skipped);
                }
#endif
            }
            since = t1;
            ticks_then = counter_calls;
            vblanks_then = Platform_VBlankCount();
            shown_then = Memories_ShownFrames();
            frames = game_us = present_us = late = game_max = present_max = 0;
            intervals = interval_max = 0;
            interval_min = ~0u;
            interval_sum = interval_squares = 0;
        }
        Platform_WaitVBlank(now);
        Platform_LimitVBlanks(-1);
        {
            struct timespec previous = left;
            clock_gettime(CLOCK_MONOTONIC, &left);
            if (previous.tv_sec) {
                int64_t micros = (int64_t)(left.tv_sec - previous.tv_sec) * 1000000 +
                                 (left.tv_nsec - previous.tv_nsec) / 1000;
                unsigned interval = micros > 0xFFFFFFFFll ? 0xFFFFFFFFu : (unsigned)micros; /* a long pause */
                intervals++;
                interval_sum += interval;
                interval_squares += (double)interval * interval;
                interval_min = interval < interval_min ? interval : interval_min;
                interval_max = interval > interval_max ? interval : interval_max;
                {
                    /* The host's time, not the VBlanks counted: those stand still while the clock is held
                     * (Platform_ClockHold), and a frame of a battle that takes too long misses none. */
                    extern volatile unsigned char gGraphics_bSyncVBlankTarget; /* game/main.h: 1 on a screen of 30 frames a second */
                    Menu_PictureFrame(interval, 1u + gGraphics_bSyncVBlankTarget);
                }
            }
        }
        Memories_StatePoint(Memories_PresentedFrames());
        Recorder_Point(Memories_PresentedFrames()); /* MEMORIES_RECORD, MEMORIES_PLAY */
        Control_Point(); /* MEMORIES_CONTROL: the client's turn, at the same point */
        /* The replay remote's presses, at the same point (a jump may load: does not return then). After the channel: a
         * client's jump that landed at this point is answered first, before a press waiting for it starts another. */
        ReplayRemote_Point();
    } else if (mode > 1) {
        /* A wait that quit cuts short brings no VBlank: without the second
         * test this spun at full speed from the quit on, never reaching the
         * exit below (a pause outside VSync(0)'s own wait, then `quit` or a
         * closed window). Platform_WaitVBlank's other callers end the same
         * way, through LibEtc_ExitIfQuit. */
        while (Platform_VBlankCount() - last_vsync < (unsigned)mode && !Platform_ShouldQuit()) {
            Platform_WaitVBlank(Platform_VBlankCount());
        }
    }
    elapsed = Platform_VBlankCount() - last_vsync;
    if (mode != 1) {
        last_vsync = Platform_VBlankCount();
    }
    LibEtc_ExitIfQuit();
    clock_gettime(CLOCK_MONOTONIC, &service_left);
    if (mode == 1) return AiTrace_VSync1((int)(elapsed * 263u), caller);
    return (int)(elapsed * 263u);
}

/* A loaded state resumes in the VSync(0) that saved it, from its state
 * point, and returns to the game from there (state.c): the rest of
 * VSync(0) above is done here. States are taken before last_vsync moves on
 * to the VBlank just waited for, so a load left it a frame or more behind:
 * the CPU duelist, which thinks until VSync(1) says the frame's time is up
 * (AiScript_Run), stopped after one step in the first frame after the load
 * and played a frame later than in the game that saved it. And VSync(0)
 * said one field had passed when the frame had taken more. */
int LibEtc_StateResumed(void)
{
    unsigned elapsed = Platform_VBlankCount() - last_vsync;
    last_vsync = Platform_VBlankCount();
    return (int)(elapsed * 263u);
}

void GsInitVcount(void)
{
}

void SetMem(PSXLONG size)
{
    (void)size;
}

PSXLONG InitPAD(char *first, PSXLONG first_length, char *second, PSXLONG second_length)
{
    pad_buffer[0] = first_length >= 4 ? (unsigned char *)first : NULL;
    pad_buffer[1] = second_length >= 4 ? (unsigned char *)second : NULL;
    return 1;
}

PSXLONG StartPAD(void)
{
    pads_started = 1;
    return 1;
}

void ChangeClearPAD(PSXLONG value)
{
    (void)value;
}

/* Callbacks are game functions and the pad buffers are guest addresses. The
 * timer's phase goes in "libetc-clock", apart so that states without it keep
 * loading "libetc": how far off the sound driver's next tick is from the last
 * clock tick, which a load puts after the loading process's own last tick.
 * The clock's microseconds are the process's, so the distance is kept, not
 * the time. Without it (an older state) the counter starts a period after
 * the next tick, as it always did, and the music's notes fall on other
 * frames than in the game that saved it. */
void LibEtc_State(MemoriesState *state)
{
    const MemoriesStateField fields[] = {{&vsync_callback, sizeof(vsync_callback)},
                                         {&counter_handler, sizeof(counter_handler)},
                                         {(void *)&pads_started, sizeof(pads_started)},
                                         {(void *)&counter_running, sizeof(counter_running)},
                                         {(void *)&counter_period_us, sizeof(counter_period_us)},
                                         {pad_buffer, sizeof(pad_buffer)}, {&last_vsync, sizeof(last_vsync)}};
    int64_t phase = counter_next_us ? (int64_t)(counter_next_us - last_real_us) : 0;
    MemoriesStateField clock = {&phase, sizeof(phase)};
    if (Memories_StateChunk(state, "libetc", fields, sizeof(fields) / sizeof(fields[0]))) {
        counter_next_us = 0;
        critical = pending_tick = pending_vblank = 0;
    }
    if (Memories_StateChunk(state, "libetc-clock", &clock, 1) && phase > 0 &&
        (uint64_t)phase <= counter_period_us) {
        counter_next_us = last_real_us + (uint64_t)phase;
    }
    Platform_SetTickDue(counter_next_us); /* a loaded state's next tick, for the wait */
}
