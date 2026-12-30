#ifndef MEMORIES_PC_PLATFORM_H
#define MEMORIES_PC_PLATFORM_H
#include <stdint.h>
#include <stddef.h>

/* Window, keyboard and frame clock. Everything except Platform_Pad and
 * Platform_VBlankCount must be called from the main thread only.
 * MEMORIES_HEADLESS=1 skips the window; MEMORIES_SCALE picks the zoom. */
int Platform_Open(const char *title);
/* The loading screen's two ends (loading.h): `line` on a dark window, with a
 * bar done/total when total is not 0, and the window's events handled so it
 * stays responsive. Platform_ShowLoading returns 0 when drawn, 1 when the
 * player asked to quit (the close button, a phone's Back), -1 where there is
 * no window to draw on. Platform_EndLoading lets go of what it made. */
int Platform_ShowLoading(const char *line, unsigned done, unsigned total);
void Platform_EndLoading(void);
/* A problem the player has to fix before the game can start:
 * a message box where there is a window system to show
 * one (and not MEMORIES_HEADLESS), and standard error always. */
void Platform_ShowError(const char *title, const char *message);
/* First-run welcome and native ROM picker, before Platform_Open.
 * 1: UTF-8 path selected, 0: cancelled, -1: unavailable/failed (why). */
int Platform_SelectDisc(char *path, size_t size, char *why, size_t why_size);
void Platform_OpenMods(void);
/* The in-game editor's panel (editor_window.h): inside the window on every platform. */
void Platform_OpenEditor(void);
void Platform_EditCard(void);
/* Android only (android.c; sdl.c hands them to ModsWindow_SetImport there):
 * a mod's .zip through the system's file picker, for the Mods panel's
 * Import mod... Platform_PickModZip opens the picker and returns at once (0,
 * or -1 with why); Platform_PickedModZip is 0 while it is open, 1 once a
 * file was chosen, -1 when none was, -2 on a failure (why);
 * Platform_FetchModZip then copies the chosen file to `path` in the mods
 * folder (1; 0 with why), on the import's thread (import_job.h), never the
 * game's: it adds the bytes copied to *done, sets *total to the file's size
 * when the provider gives it, and a nonzero *cancel stops it, the copy
 * removed (all three atomic). MEMORIES_IMPORT_ZIP=<file> takes that file
 * instead of opening the picker (tests). */
int Platform_PickModZip(char *why, size_t why_size);
int Platform_PickedModZip(char *why, size_t why_size);
int Platform_FetchModZip(char *path, size_t size, char *why, size_t why_size, unsigned *done, unsigned *total,
                         const int *cancel);
/* Android only (android.c): a picture for a card's art, from the gallery or
 * the files. Platform_PickPicture opens the picker and returns at once (0, or
 * -1 with why); Platform_PickedPicture is 0 while it is open, 1 once a picture
 * was chosen (its URI in `path`), -1 when none was, -2 on a failure (why);
 * Platform_FetchPicture then makes the picture a PNG and copies it into the
 * mod `mod_directory` under `stem` ("card-058", or "new-<key>" for a card a
 * mod adds), `relative` naming it as PictureImport does (1; 0 with why).
 * MEMORIES_PICK_PICTURE=<uri or file> takes that picture instead of opening
 * the picker (tests). */
int Platform_PickPicture(char *why, size_t why_size);
int Platform_PickedPicture(char *path, size_t size, char *why, size_t why_size);
int Platform_FetchPicture(const char *mod_directory, const char *stem, const char *path, char *relative,
                          size_t relative_size, char *why, size_t why_size);
/* Android only: a .zip the player opened with the game, from "Open with" or
 * Share in another app (OpenWith.java writes the document's URI to a record
 * in the internal files folder). Platform_OpenedModWaiting is whether there
 * is one; Platform_TakeOpenedMod takes it (removes the record) and makes the
 * next Platform_PickModZip answer with it at once (1; 0 with why: the
 * sender's refusal, or a record too old). */
int Platform_OpenedModWaiting(void);
int Platform_TakeOpenedMod(char *why, size_t why_size);
/* The file taken is not imported after all: the next Platform_PickModZip
 * opens the picker again. */
void Platform_DropOpenedMod(void);
/* Android only (android.c; sdl.c hands them to ModsWindow_SetFolderPicker and
 * ModsWindow_SetFolderAccess there): the Mods panel's Mods folder... The
 * system's folder picker (SDL has none there) answers with the folder's path
 * on the phone's storage: Platform_PickModsFolder opens it and returns at
 * once (0, or -1 with why); Platform_PickedModsFolder is 0 while it is open,
 * 1 with the path, -1 when none was chosen, -2 on a failure (why). The game
 * reads the folder with plain file calls, which needs All files access:
 * Platform_ModsFolderAccess says whether it is held (1) or not (0), and
 * Platform_AskModsFolderAccess opens the system's page for it (0, or -1 with
 * why), answered by Platform_AskedModsFolderAccess: 0 while it is up, 1
 * granted, -1 refused, -2 failed (why). MEMORIES_PICK_FOLDER=<path> takes that
 * folder instead of opening the picker, and counts access as held (tests). */
int Platform_PickModsFolder(char *why, size_t why_size);
int Platform_PickedModsFolder(char *path, size_t size, char *why, size_t why_size);
int Platform_ModsFolderAccess(void);
/* Whether this device has a page to give the right on (0: it cannot, and the
 * panel says so instead of asking), the right's name for the messages ("All
 * files access", before Android 11 "Storage"), and the folder the picker
 * chose when the last process was ended with it open (1 with the path), which
 * menu.c takes before the mods are scanned. */
int Platform_ModsFolderCanAsk(void);
const char *Platform_ModsFolderRight(void);
int Platform_TakePendingModsFolder(char *path, size_t size);
int Platform_AskModsFolderAccess(char *why, size_t why_size);
int Platform_AskedModsFolderAccess(char *why, size_t why_size);
/* Android only (android.c; sdl.c hands it to HdPack_SetNet there): the
 * network for the Mods panel's HD pack... (src/pc/mods/hd_pack.h), Java's
 * HttpURLConnection on the download's own thread. */
struct HdNet;
const struct HdNet *Platform_HdNet(void);
void Platform_OpenControls(void);
/* Starts editing the on-screen touch controls' layout over the game (View >
 * Touch controls > Edit touch layout, touch_pad.h): the game pauses under
 * it, and its Done or Cancel gives the clock back. Nothing where there is
 * no touch pad (the x11 backend). */
void Platform_EditTouchLayout(void);
/* Show a folder in the system's file manager; 0 on success. */
int Platform_OpenFolder(const char *path);
/* Open a web address in the player's browser; 0 on success. */
int Platform_OpenUrl(const char *url);
/* Re-exec with the original arguments; returns only on failure. A restart drops MEMORIES_CONTROL (no client follows it),
 * unless Platform_RestartKeepsControl(port) was called before it: then the new game listens on that port, the one bound
 * (a replay's jump before its first checkpoint, whose client follows; notes/agent-control.md, `seek`). Desktop only;
 * Android's restart ignores it. */
int Platform_RestartGame(void);
void Platform_RestartKeepsControl(unsigned port);
/* Show a VRAM rectangle (15-bit, or packed 24-bit RGB bytes) and pump events. */
void Platform_Present(const uint16_t *vram, int stride, int x, int y, int w, int h, int rgb24);
/* Nonzero when the window shows a 16:9 picture, which the game then draws
 * into wider buffers (SoftGpu_SetWidescreen). */
int Platform_Widescreen(void);
/* The scaled picture instead (soft_gpu.h): 0x00RRGGBB pixels, `scale` of
 * them per game pixel each way, so the window is laid out for w/scale by
 * h/scale. Returns 0 where the backend cannot show it. */
int Platform_PresentPicture(const uint32_t *pixels, int stride, int x, int y, int w, int h, int scale);
/* With pixels NULL the picture is the one the backend's own renderer drew
 * from the GPU's record (gl_picture.h); x, y, w and h are picture pixels
 * still. Platform_ReadPicture reads w x h of that picture as 0x00RRGGBB
 * (frame dumps); 0 where there is no such renderer. */
int Platform_ReadPicture(uint32_t *out, int x, int y, int w, int h);
/* Widescreen: the widened picture of display area x,y,w,h (words), wide_w
 * words across, that the backend's own renderer drew (gl_picture.h,
 * GlPicture_WideTexture); 0 where there is none, and the caller shows
 * another. Platform_ReadWidePicture reads it whole (wide_w x h words at the
 * scale) as 0x00RRGGBB, for frame dumps; 0 when the backend's picture is
 * not that size. */
int Platform_PresentWidePicture(int x, int y, int w, int h, int wide_w, int scale);
int Platform_ReadWidePicture(uint32_t *out, int x, int y, int w, int h, int wide_w, int scale);
int Platform_ShouldQuit(void);
int Platform_StateSlot(void);
void Platform_SetStateSlot(int slot);
/* Display settings are applied at the next present. The SDL backend supports
 * resizable/window-mode controls; legacy X11 deliberately reports no support. */
void Platform_ApplyDisplaySettings(void);
int Platform_HasWindowModes(void);
/* Whether the window may use the desktop OpenGL renderer (gl_picture.c and
 * present_pass.c: desktop GL, #version 130 shaders). 0 where the system's
 * GL is GLES (Android), whose context SDL would hand over all the same; the
 * SDL renderer (opengles2) then presents, in an OpenGL ES 3.0 context where
 * the device has one, with gl_picture.c drawing in it (sdl.c, es_wanted),
 * else showing the software GPU's picture. */
int Platform_HasDesktopGL(void);
#ifdef __ANDROID__
/* Android (android.c): the activity's orientation, Video > Screen rotation
 * (SET_SCREEN_ROTATION): 0 either landscape by the sensor, 1 only as the
 * system's auto-rotate allows. sdl.c applies it with the display settings. */
void Android_ApplyScreenRotation(int follow_system);
#endif
/* The fixed-address guest memory could not be mapped (image.c says where on
 * standard error): 1 with a message for the player in `why` where the
 * platform can say what it means, 0 where it has nothing to add (the
 * desktops: that failure is a bug report, not the player's to fix). */
int Platform_GuestMemoryHelp(char *why, size_t size);
#ifdef __ANDROID__
/* android.c: the display's density as the system has it now, in window
 * pixels per dp (densityDpi / 160), or 0 before the first read. SDL's
 * content scale is the density the app started with: the activity takes a
 * density change itself (Display size in the system settings;
 * package_android.py's CONFIG_CHANGES), and SDL hears nothing of it. */
float Android_Density(void);
/* Reads the density again, at most once a second (a Java call: on the
 * thread's own stack only, as sdl.c's pump is); 1 when it changed since the
 * last read. */
int Android_DensityChanged(void);
/* The system bars' backgrounds made transparent (SystemBars.java). The status
 * bar is hidden over the game, but the activity's old theme
 * (Theme.NoTitleBar.Fullscreen) makes the window paint its inset black over
 * the picture where a device keeps it (AYN Thor: the menu bar's top 55 px,
 * issue #466). Once, after the window is made: SDL's window style changes
 * leave the colours alone. */
void Android_ClearSystemBars(void);
#endif
/* Save the source picture, or the composed window when `window_image` is set. */
void Platform_Screenshot(int window_image);
/* Help > System info: puts `text` on the system clipboard; 0 where the
 * backend cannot. */
int Platform_CopyText(const char *text);
#ifdef __ANDROID__
/* android_report.c: once the window is open (sdl.c's Platform_Open), the
 * newest crash or hang report a Share or Save has not taken care of yet is
 * offered in a notice: Share (the system's share sheet), Save to Downloads
 * (Android 10+) or Not now. Nothing when there is none, and never in a
 * scripted or headless run. Desktops have no such thing. */
void Android_OfferCrashReport(void);
/* android_report.c: a start that failed before the window opened (the
 * guest memory could not be mapped). `message`, for the player, is shown in
 * the system's message box with Share, Save to Downloads (Android
 * 10+) and Close; the report is the app's version, the device, `message`
 * and `details` (the player's paths taken out). 1 once the player closed
 * it, 0 when no box could be shown (or a headless run): the caller then
 * shows `message` its own way. */
int Android_OfferStartupReport(const char *title, const char *message, const char *details);
/* android.c: SDL_ShowMessageBox in the system's own alert
 * (src/pc/platform/android/MessageBox.java), whose message scrolls and
 * whose buttons stay on the dialog: SDL's box stacks a tall message over
 * its buttons and pushes them out of a landscape screen with a large font.
 * Up to three buttons; SDL's box when that cannot be shown. Same result and
 * `button` as SDL_ShowMessageBox. */
struct SDL_MessageBoxData;
int Android_ShowMessageBox(const struct SDL_MessageBoxData *data, int *button);
/* android_report.c: a file of the app's replays/ (replays/received/ too) sent on, as the crash report is
 * (notes/replays.md, "Android"). Android_ShareFile opens the system's share sheet with it attached, through
 * ReportProvider's replays root (a content:// URI the chosen app is granted to read; no copy is made), `mime` its type
 * and `subject` the share's subject: 1, or 0 with why. Android_SaveToDownloads copies it into the phone's Downloads
 * (MediaStore, Android 10 and later: Android_DownloadsOffered says whether this device has it): 1 with the name
 * Downloads gave it in `saved`, or 0 with why. On the game's thread (the Java calls run on its own stack). */
int Android_DownloadsOffered(void);
int Android_ShareFile(const char *path, const char *mime, const char *subject, char *why, size_t why_size);
int Android_SaveToDownloads(const char *path, const char *mime, char *saved, size_t saved_size, char *why,
                            size_t why_size);
/* android.c: a replay taken in from outside the app (notes/replays.md, "Android"): the document File > Play
 * replay... chose in the system's picker (Platform_ChooseReplay), one opened with the game from another app
 * (open-replay.txt, Platform_TakeOpenedReplay) or a replay that reached the Mods import (Platform_ReceiveReplayFile,
 * the copy it made, moved in at once, or copied from another volume). Each is copied into replays/received/ on a
 * thread of its own, refused past REPLAY_RECEIVED_BYTES; Platform_ChosenReplay then answers with the copy (1), as on
 * the desktop. While a copy
 * runs, Platform_ReplayCopying is 1 with its bytes so far and in all (0 when not known), and
 * Platform_StopReplayCopy stops it (its copy removed). Platform_ReplayPending: the picker has answered, or a copy
 * runs or has ended, and Platform_ChosenReplay has not taken it yet (sdl.c draws the menu again for it). */
int Platform_ReplayPending(void);
int Platform_ReplayCopying(unsigned *done, unsigned *total);
void Platform_StopReplayCopy(void);
int Platform_OpenedReplayWaiting(void);
int Platform_TakeOpenedReplay(char *why, size_t why_size);
int Platform_ReceiveReplayFile(const char *path, char *why, size_t why_size);
#endif
/* PS1 digital pad bits, active high (Select 0x0001 ... Square 0x8000).
 * Async-signal-safe: it only reads a word written by Platform_Present. */
uint16_t Platform_Pad(int port);
/* Whether the port has a pad: port 0 always (the keyboard), port 1 when a
 * second controller is connected. Async-signal-safe. */
int Platform_PadConnected(int port);
/* The mouse in the window's own pixels (what the port's overlay menus draw
 * in) and the buttons it holds (bit 0 left, 1 right, 2 middle): 1 when there
 * is one for them to use, 0 when the window has no input focus, the pointer
 * is a touch's, on the menu bar, or a menu, a notice or a panel has it, or a
 * mod has captured it. Main thread. See overlay_pointer.h. */
int Platform_WindowPointer(int *x, int *y, unsigned *buttons);
/* The part of Platform_Pad(port) the player's own keys and controllers did
 * not press: scripted input and, on port 0, the mouse. Game > Japanese
 * buttons leaves these alone (button_layout.h). Async-signal-safe. */
uint16_t Platform_PadFixedBits(int port);
/* Port 0's bits from the window's own devices only, as ControlsRuntime reads them (the keyboard and the touch pad as
 * bound, and the controllers): Platform_Pad(0) without MEMORIES_INPUT and without the mouse. The replay remote's pad
 * (replay_remote.h). Desktop backends only. Main thread. */
uint16_t Platform_DevicePad(void);
/* Controllers (gamepad_evdev.c): polled once a frame on the main thread. */
void Gamepad_Poll(unsigned frame);
uint16_t Gamepad_Bits(int port);
int Gamepad_Connected(int port);
/* Advance scripted test input (MEMORIES_INPUT) to this presented frame. */
void Platform_Frame(unsigned frame);
/* Poll only window/input events while a paused VBlank wait owns the main thread. */
void Platform_PumpEvents(void);
/* The scripted pad bits in force at a frame (platform_common.c), for the
 * first pad (MEMORIES_INPUT) and the second (MEMORIES_INPUT2), and whether
 * the second is scripted at all. */
uint16_t Platform_ScriptedBits(unsigned frame);
uint16_t Platform_ScriptedBits2(unsigned frame);
int Platform_ScriptedPad2(void);

/* The frame clock, in three independent parts (platform_common.c):
 *
 * 1. The game clock. A 1 kHz SIGALRM on the main thread stands in for the
 *    console's interrupts; handlers run between instructions of the game,
 *    like the originals. `tick` runs every millisecond with the accelerated
 *    game clock and monotonic real time (time-based game services use
 *    game_us, music sequencing uses real_us so the score keeps its tempo);
 *    `vblank` fires at 59.94 Hz of game time. Handlers must be
 *    async-signal-safe. The speed setting scales game time: percent of real
 *    time, 0 paused, -1 uncapped (a VBlank whenever the game waits for one).
 * 2. Presentation. Independently of the game clock, at most one game frame
 *    per present period reaches the window: the cap is a frame rate, 0 for
 *    the display's refresh rate, -1 for every game frame.
 * 3. Display vsync (backend). A blocking vsync present can only pace the game
 *    while game frames come no faster than the display refreshes; above that
 *    the backend presents without blocking and the cap alone limits presents.
 */
int Platform_StartTimers(void (*tick)(uint64_t game_us, uint64_t real_us), void (*vblank)(void));
/* Wait while the VBlank count still equals `count` (the caller's count at entry).
 * Once Platform_ShouldQuit is set it returns at once and brings no VBlank: a
 * loop that waits for the count to move calls LibEtc_ExitIfQuit after it. */
void Platform_WaitVBlank(unsigned count);
/* The shutdown a quit ends in (timers, the mods' hooks, exit(0)); returns
 * when no quit was asked. VSync's, and every wait loop's way out of one. */
void LibEtc_ExitIfQuit(void);
/* No more ticks or VBlanks: called before the game exits, so that none
 * interrupts the C runtime while it shuts down. */
void Platform_StopTimers(void);
/* A VSync that does not wait (the running count): in a deterministic run it
 * lets 1 ms of game time pass, since a loop polling it is waiting for time
 * (movie playback waits for its strips that way). Nothing otherwise, except
 * paused (rate 0) on the real clock: the pause's wait, as Platform_OnPaused
 * says. */
void Platform_PollTime(void);
/* The game's code runs on the fixed game stack (state.h), and so does the
 * host code it calls: the clock's pass (advance, the tick and VBlank
 * handlers, the disc and MDEC work), the VSync's present. What such a call
 * leaves below the game's frame is read as garbage by a local the game never
 * wrote (the padding bytes of a primitive, the ones the GPU ignores), and
 * the clock's temporaries are the time of day: one lockstep run recorded a
 * different padding byte each time (MEMORIES_DETERMINISTIC=1).
 * PLATFORM_SCRUB_DEAD_STACK(bytes), last in a function a game call enters
 * (a wrapper, so that the host code's frames are all below it), zeroes
 * `bytes` of the stack below the function's own frame, with the cooperative
 * clock and on the game stack; anywhere else it does nothing. Under the
 * interrupt clock (MEMORIES_CLOCK=interrupt) it never scrubs: a tick lands
 * between the scrub and the game's next read of that stack, and dirties it again. */
int Platform_DeadStackScrubbable(const void *frame, size_t bytes);
/* A state load resumes in the VSync's caller, past the wrapper that scrubs: this does the same
 * for it. Zeroes `bytes` of the game stack below `sp` (the stack below the restored frames is
 * the session before the load's). Cooperative clock only; stays clear of the stack's guard
 * pages. Called from the process stack, not the game's. */
void Platform_ScrubGameStackBelow(uintptr_t sp, size_t bytes);
/* The zeroing is rep stos on x86, where the game stack is: a loop of volatile
 * stores (what keeps the compiler from dropping stores to memory that is never
 * read) ran about 19 us for a 256 KiB span, once a frame, and rep stos runs at the
 * memory system's speed, about 5 us. It is inline asm, never a call to memset: a
 * call's return address would be left just past the span, where a local of the
 * game that deep reads it. Elsewhere the loop. */
#if defined(__i386__) || defined(__x86_64__)
#define PLATFORM_ZERO_DEAD_STACK_(bytes) \
    do { \
        void *scrub_ = __builtin_alloca(bytes); \
        size_t scrub_n_ = (bytes) / 4u; \
        __asm__ volatile("rep stosl" : "+D"(scrub_), "+c"(scrub_n_) : "a"(0) : "memory", "cc"); \
    } while (0)
#else
#define PLATFORM_ZERO_DEAD_STACK_(bytes) \
    do { \
        volatile uint32_t *scrub_ = (volatile uint32_t *)__builtin_alloca(bytes); \
        size_t scrub_i_; \
        for (scrub_i_ = 0; scrub_i_ < (bytes) / sizeof(uint32_t); scrub_i_++) scrub_[scrub_i_] = 0; \
    } while (0)
#endif
#define PLATFORM_SCRUB_DEAD_STACK(bytes) \
    do { \
        if (Platform_DeadStackScrubbable(__builtin_frame_address(0), (bytes))) { \
            PLATFORM_ZERO_DEAD_STACK_(bytes); \
        } \
    } while (0)
/* Run what the cooperative clock owes (ticks, VBlanks) at a point where the
 * console would have taken them while the game waited (DrawSync). Never
 * steps time itself; nothing under the interrupt clock or in a
 * deterministic run. */
void Platform_ServiceClock(void);
/* At most `count` more VBlanks from the clock (-1: no limit); VSync(0) holds
 * the clock to one while it waits, as on the console. */
void Platform_LimitVBlanks(int count);
/* The tick handler's next timed work (the sequencer's next tick), in the
 * real microseconds it is given; 0 for none. The cooperative clock's wait
 * on Windows sleeps between services and wakes in time for it. */
void Platform_SetTickDue(uint64_t real_us);
unsigned Platform_VBlankCount(void);
/* Holds the clock while a mod is told of a loaded state (state.c): what it reads from the disc then, with the game's
 * own loader, polls the clock, and each VBlank that took would be one the saved game never had. Held, no time passes, no
 * tick runs and no VBlank comes; released, the counters are as they were. Code that waits for a VBlank ends the hold:
 * it gets one, as it did before there was a hold. One at a time, on the game's thread. */
typedef struct {
    unsigned vblank, virtual_remainder;
    uint64_t virtual_now, next_vblank;
} PlatformClock;
void Platform_ClockHold(PlatformClock *saved);
void Platform_ClockRelease(const PlatformClock *saved);
void Platform_SetClockRate(int percent);
int Platform_ClockRate(void);
/* A replay's seek runs to its target (recorder.c, Recorder_Seek): on, the audio device is given none of the frames
 * the game mixes (what it had queued is dropped, and it fades out on its dry queue: fifo.h, AudioFifo_Drop); off, at
 * the landing, it is fed again (it primes and fades in) and the pacer's grid starts from now, as after a pause, so
 * it does not try to catch up the time the run took. What the game mixes and sees is the same either way. */
void Platform_SetFastForward(int on);
/* Game frames per second at the current speed; 0 when paused or uncapped. */
float Platform_GameHz(void);
void Platform_StepFrame(void);
/* The control channel (src/pc/debug/control.c). Attached, a client decides
 * when the game runs: the freeze watchdog is off, and the virtual clock in a
 * window neither paces nor pauses. Held, the game waits for the client;
 * the time it waited counts for nothing when it goes on. */
void Platform_ControlAttach(int attached);
void Platform_ControlHold(int held);
/* 1 in the clock's interrupt (MEMORIES_CLOCK=interrupt, MEMORIES_PROFILE), where the
 * game's interrupt code cuts into anything: no lock, no malloc, no file. Never with the
 * default clock, whose interrupt work runs where the game calls in. */
int Platform_InInterrupt(void);
/* Waiting for a client before one is attached (the watchdog still on):
 * a heartbeat for the freeze watches. */
void Platform_ControlIdle(void);
/* The control channel's turn while the game is paused (rate 0): `serve` is
 * called, on the game's thread, from each pass of the pause's wait (the
 * clock's pause loop in pace(), a wait for a VBlank that cannot come, and a
 * poll of VSync(-1) or VSync(1) on the real clock, Platform_PollTime),
 * after the window's events were pumped. It runs between two VBlanks, at no
 * state point, and must neither advance the clock nor change what the guest
 * sees (control.c, serve_paused, says what it does). NULL: none. */
void Platform_OnPaused(void (*serve)(void));
/* The virtual clock runs (MEMORIES_DETERMINISTIC=1, or the frame-dump
 * combination): what a recording needs to be played back. */
int Platform_VirtualClock(void);
/* A replay records or plays (src/pc/debug/recorder.c): the virtual clock
 * from this VSync on, or the clock the run had again. From the game thread
 * at a VSync. The tick handler's own schedule, kept in the clock's time, is
 * moved with it through `rebase`, given the clock's new now. */
void Platform_SetVirtualClock(int on);
void Platform_OnClockRebase(void (*rebase)(uint64_t now));
/* End the game at the next VSync, as closing the window does (no prompt). */
void Platform_RequestQuit(void);
void Platform_SetPresentCap(int fps);
int Platform_PresentCap(void);
/* Whether the game runs as a player has it from the start, so that the time its frames take says something of the machine:
 * on the host's time at 100 %, every frame shown, on a display that takes 60 a second, and no control client, seek or
 * replay's clock deciding when it goes on. */
int Platform_PlainPace(void);
/* MEMORIES_TEST_SLOW_PICTURE=<us>[,cpu][,held][,<from>-<to>], for tests: each picture (from one presented frame to another)
 * takes that much longer, waiting as for a GPU, or on the CPU. On the host's time it does (sdl.c, show); on the virtual clock,
 * where no picture takes any time, the watch over a new install's anti-aliasing is told so (menu.c), and a control client is
 * then no reason to look away unless `held`. 0 without the variable; else 1, and what this frame's takes. */
int Platform_TestPicture(unsigned *us, int *cpu);
/* Present period from the cap and the display refresh, in microseconds; 0 for every frame. */
unsigned Platform_PresentPeriodUs(void);
/* Whether the game frame about to be shown should reach the window. Main thread. */
int Platform_PresentDue(void);
/* Whether a blocking vsync present may pace the game at the current speed. */
int Platform_VSyncPacesGame(void);
/* The backend reports each vsynced present; at 100% on a 60 Hz display the
 * game's VBlank is re-phased to the display so the two rates do not beat. */
void Platform_NotifyPresent(uint64_t real_now_us, int vsynced);
/* The backend's presents wait for the display (swap interval 1), or not. */
void Platform_SetVSync(int on);
void Platform_SetVBlankPeriod(unsigned us);
void Platform_SetPresentRefresh(float hz);
float Platform_PresentRefresh(void);
void Platform_VSyncHeartbeat(void);

/* Start a 44.1 kHz stereo output thread that pulls from `mix`. Failure is not
 * fatal; MEMORIES_NO_AUDIO=1 or headless mode skips it. */
#include <stddef.h>
int Platform_StartAudio(void (*mix)(int16_t *frames, size_t count));
/* The device-less mixer thread (platform_common.c): silent, or dumping to a
 * file. Backends use it for MEMORIES_NO_AUDIO, MEMORIES_DUMP_AUDIO and when
 * no device opens. Under MEMORIES_DETERMINISTIC=1 (not on Android) it starts
 * no thread: the game thread mixes as the virtual clock steps. */
int Platform_StartSilentAudio(void (*mix)(int16_t *frames, size_t count), const char *dump_path);
void Platform_AudioStats(int *queued_frames, unsigned *underruns);
/* A device's thread (or the silent sink's) mixes through this: the mix the
 * backend started, or, while the stepped mixer runs, the game thread's frames
 * from the FIFO (src/pc/audio/fifo.h). A backend names its mix first, before
 * its thread or device starts. */
void Platform_AudioThreadStarted(void (*mix)(int16_t *frames, size_t count));
void Platform_ThreadMix(int16_t *out, size_t frames);
/* While a replay records or plays: the game thread mixes the SPU as the
 * virtual clock steps and the device plays those frames, so the game's sound
 * driver reads the voices at the same game instants whenever the device
 * drains. From the game thread; asked before the sound starts, it starts so. */
void Platform_SetSteppedAudio(int on);
/* File > Play replay...: the system's file dialog for a .yfmreplay, answered
 * on its own thread. Platform_ChosenReplay, asked each frame: 1 with the
 * file, -1 cancelled, -2 with why, 0 nothing (yet). Main thread. */
void Platform_ChooseReplay(void);
int Platform_ChosenReplay(char *path, size_t size, char *why, size_t why_size);
/* File > Import saves... and Export saves... (save_transfer.h; Import takes a memory card file too, save_slots.h). Import: the system's dialog for a file, answered
 * once by Platform_ChosenSavesImport, asked each frame: 1 with a path to read (on Android the document copied to
 * imports/incoming.yfmsaves, on a thread), -2 with why, else 0 or -1. Export, on the desktop only (a phone's goes
 * to the share sheet): where to write it. */
void Platform_ChooseSavesImport(void);
int Platform_ChosenSavesImport(char *path, size_t size, char *why, size_t why_size);
void Platform_ChooseSavesExport(void);
int Platform_ChosenSavesExport(char *path, size_t size, char *why, size_t why_size);
/* While the stepped mixer's FIFO is on (a replay records or plays): 1, with
 * the frames queued (the latency), those dropped at a full ring, the
 * device's underruns and the frames it skipped (src/pc/audio/fifo.h); 0 and
 * nothing filled in otherwise. The HUD's audio line. */
int Platform_AudioFifoStats(unsigned *queued_frames, unsigned *dropped, unsigned *underruns, unsigned *skipped);
#endif
