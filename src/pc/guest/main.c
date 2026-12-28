#include "pc/compat/fs.h"
#include "image.h"
#include "state.h"
#include "pc/platform/platform.h"
#include "pc/platform/loading.h"
#include "pc/debug/log.h"
#include "pc/debug/symbols.h"
#include "pc/debug/crash.h"
#include "pc/debug/monitor.h"
#include "pc/debug/crash_test.h"
#include "pc/platform/settings.h"
#include "pc/platform/paths.h"
#include "pc/saves/save_transfer.h"
#include "pc/platform/mods_window.h"
#include "pc/debug/recorder.h"
#include "pc/mods/mods.h"
#include "pc/cards/card_art_cache.h"
#include "pc/mods/exports.h"
#include "pc/platform/game_files.h"
#include "pc/platform/update_check.h"
#include "pc/cards/cards.h"
#include "pc/text/entry_layout.h"
#include "pc/mods/lua_view.h"
#include "pc/mods/lua_model.h"
#include "pc/models/model_check.h"
#include "pc/text/language.h"
#include "pc/text/text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <errno.h>
#endif

/* MEMORIES_RESTART_ENV="NAME=value;NAME=;...": what a scripted check changes
 * in the environment the restarted game starts with (an empty value removes
 * the name), so that it can drive the game past a restart instead of the
 * new game replaying the old one's MEMORIES_INPUT. Applied once, by the
 * game that restarts; on Windows the monitor starts the game again with its
 * own environment, so it needs MEMORIES_NO_MONITOR=1 there. */
static void restart_environment(void)
{
    const char *script = getenv("MEMORIES_RESTART_ENV");
    size_t length;
    char *copy, *item, *next;
    if (!script || !*script) return;
    length = strlen(script);
    copy = malloc(length + 1);
    if (!copy) return;
    memcpy(copy, script, length + 1);
    unsetenv("MEMORIES_RESTART_ENV");
    for (item = copy; item; item = next) {
        char *equals;
        next = strchr(item, ';');
        if (next) *next++ = '\0';
        equals = strchr(item, '=');
        if (!equals || equals == item) continue;
        *equals = '\0';
        if (equals[1]) setenv(item, equals + 1, 1);
        else unsetenv(item);
    }
    free(copy);
}

/* The next restart keeps the control channel, on this port (Platform_RestartKeepsControl): a replay's jump before its
 * first checkpoint, whose client follows the restart (notes/agent-control.md, `seek`). The port is the one bound, so a
 * MEMORIES_CONTROL=0 (any free port) listens again where the client is. Taken by the restart that comes, or given up when
 * it fails. */
static unsigned restart_control_port;
void Platform_RestartKeepsControl(unsigned port) { restart_control_port = port; }

#ifndef __ANDROID__
/* The kept port, given up at the start of the restart that takes it: one that fails early leaves no later restart a port. */
static unsigned take_control_port(void)
{
    const unsigned port = restart_control_port;
    restart_control_port = 0;
    return port;
}

/* MEMORIES_CONTROL for the new game: the kept port, or none (no client follows a restart; MEMORIES_RESTART_ENV may name
 * one). */
static void restart_control(unsigned port)
{
    char text[16];
    if (port) {
        snprintf(text, sizeof(text), "%u", port);
        setenv("MEMORIES_CONTROL", text, 1);
    } else {
        unsetenv("MEMORIES_CONTROL");
    }
}
#endif

#ifdef _WIN32
#include "pc/platform/win32.h"
#include <fcntl.h>

int Platform_RestartGame(void)
{
    const unsigned port = take_control_port();
    Recorder_BeforeRestart(); /* TerminateProcess skips atexit: the recording's E line and its file */
    ModsWindow_StopJobs(); /* TerminateProcess skips atexit: no cut-off export is left behind */
    Menu_PauseTrial();
    restart_control(port);
    restart_environment();
    return Win32_Restart(port);
}
#else
#include <signal.h>
#include <sys/time.h>
#endif

static char **launch_argv;

#if !defined(_WIN32) && !defined(__ANDROID__) /* android.c: an app cannot re-execute itself */
int Platform_RestartGame(void)
{
    const unsigned control_port = take_control_port();
 #ifdef __APPLE__
    uint32_t capacity = 1024;
    char *path = malloc(capacity);
    if (!path) return -1;
    if (_NSGetExecutablePath(path, &capacity)) {
        free(path); path = malloc(capacity);
        if (!path) return -1;
        if (_NSGetExecutablePath(path, &capacity)) { free(path); errno = ENAMETOOLONG; return -1; }
    }
    char *executable = realpath(path, NULL);
    free(path);
    if (!executable) return -1; /* restart only a verified absolute pathname */
 #endif
    Recorder_BeforeRestart(); /* execv skips atexit: the recording's E line and its file */
    ModsWindow_StopJobs(); /* execv skips atexit: no cut-off export is left behind */
    Menu_PauseTrial();
    struct itimerval stopped = {0}, previous;
    struct sigaction ignored = {0}, old_action;
    ignored.sa_handler = SIG_IGN;
    sigemptyset(&ignored.sa_mask);
    sigaction(SIGALRM, &ignored, &old_action);
    setitimer(ITIMER_REAL, &stopped, &previous);
    restart_control(control_port);
    restart_environment();
    /* A restart must boot the game, not auto-load an old launch state. */
    unsetenv("MEMORIES_LOAD_STATE");
 #ifdef __APPLE__
    execv(executable, launch_argv);
    int saved_error = errno; free(executable); errno = saved_error;
 #else
    execv("/proc/self/exe", launch_argv);
 #endif
    perror("memories-pc: restart");
    sigaction(SIGALRM, &old_action, NULL);
    setitimer(ITIMER_REAL, &previous, NULL);
    return -1;
}
#endif

extern int Main_Init(void);

/* The game, once the port has its startup picture of the game data (a save
 * state's words the game never changed are told by it): a PAL language's
 * text entries come after it, so a state keeps its own (entry_layout.h). */
static int start_game(void)
{
    TextEntries_Start();
    return Main_Init();
}

/* The game's executable: the file named on the command line (development),
 * or SLUS_014.11 read out of the player's disc image. */
static int load_game(const char *named)
{
    char why[768];
    const char *disc;
    unsigned char *data;
    size_t size = 0;
    int result;
    if (named) return Memories_GuestLoadExe(named);
    result = GameFiles_Setup(why, sizeof(why));
    if (!result) return 1; /* Cancelling setup is a normal exit. */
    disc = result > 0 ? GameFiles_Disc(why, sizeof(why)) : NULL;
    if (!disc) {
        Platform_ShowError("Yu-Gi-Oh! Forbidden Memories", why);
        return -1;
    }
    data = GameFiles_ReadExecutable(disc, &size);
    if (!data) {
        snprintf(why, sizeof(why), "Could not read the game's executable from %s.", disc);
        Platform_ShowError("Yu-Gi-Oh! Forbidden Memories", why);
        return -1;
    }
    result = Memories_GuestLoadExeData(data, size, disc);
    free(data);
    return result;
}

/* The settings and the applied mods, for crash reports (monitor.h); again
 * whenever a setting changes. */
static void note_settings(SettingId changed, int value)
{
    /* Buffers as long as the lines are, so that every key is in them however many there are (a fixed buffer cut
     * the last keys off silently once the settings grew past it). Monitor_Fact holds as much as its block does. */
    size_t need = Settings_Line(NULL, 0) + 1;
    char *text = malloc(need);
    (void)changed;
    (void)value;
    if (text) {
        Settings_Line(text, need);
        Monitor_Fact("settings", "%s", text);
        free(text);
    }
    need = Mods_EnabledLine(NULL, 0) + 1;
    text = malloc(need);
    if (!text) return;
    Mods_EnabledLine(text, need);
    Monitor_Fact("mods", "%s", text[0] ? text : "none");
    free(text);
}

/* GCC's MIPS `main` prologue hook; nothing to construct natively. */
void Psx___main(void)
{
}

/* Paths_WatchUserDir: the last write under the user folder, for the facts. */
static void user_dir_fact(int writable, const char *why)
{
    if (writable) Monitor_Fact("user dir", "%s; writable: yes", Paths_UserDir());
    else Monitor_Fact("user dir", "%s; writable: no: %s", Paths_UserDir(), why);
}

/* The loading screen's window was closed (or Back pressed): out the way the
 * game's own exit goes (libetc.c, VSync), the clock first. */
static void quit_while_loading(void)
{
    Monitor_Shared()->exiting = 1; /* a slow shutdown is not a freeze */
    Platform_StopTimers();
    Mods_Shutdown();
    exit(0);
}

extern const char Memories_Version[];

/* `memories-pc --version`: the version, and nothing started. Without this the
 * argument was taken for a disc image's path and the game said it could not
 * open it. */
static int print_version(void)
{
#ifdef _WIN32
    if (Memories_ParentConsole()) return 0;
#endif
    printf("YFM Re-Decomp %s\n", Memories_Version[0] ? Memories_Version : "development build");
    fflush(stdout);
    return 0;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    /* main's narrow argv is lossy under a legacy Windows code page. */
    argv = Memories_Argv(&argc);
    if (!argv) return 1;
#endif
    const char *exe = argc > 1 ? argv[1] : NULL;
    if (exe && !strcmp(exe, "--version")) return print_version();
    launch_argv = argv;
    if (getenv("MEMORIES_MOD_EXPORTS")) {
        return Mods_PrintExports();   /* tools/pc/check_mod_exports.py */
    }
#ifdef _WIN32
    _set_fmode(_O_BINARY); /* disc images and states: no newline translation */
#endif
    if (getenv("MEMORIES_EXPORT_LANGUAGES")) {
        return Language_Export(getenv("MEMORIES_EXPORT_LANGUAGES"));   /* tools/pc/export_languages.py */
    }
    Settings_FirstStart();   /* before anything is written in the user directory */
    {
        /* This process may become the crash monitor, with the game its child. */
        int status;
        if (Monitor_Main(argc, argv, &status)) return status;
    }
    Log_Init();
    Symbols_Load();
    Mods_SetFunctionNames(Symbols_Lookup);   /* the functions code mods hook, in the Mods window */
    Crash_Init();
    Monitor_NoteSystem();
    /* Whether the player's files can be saved at all (an antivirus or
     * Controlled folder access blocking Documents), in every report and in
     * Help > System info: known from the game's own writes, never from a
     * test file, which such guards notify about or take for ransomware. */
    Monitor_Fact("user dir", "%s; writable: not tried yet", Paths_UserDir());
    Paths_WatchUserDir(user_dir_fact);
    CrashTest_Init();
    /* Guest globals are linked at fixed addresses: map before touching any. */
    if (Memories_GuestMap() != 0) {
        char why[1000];
        if (Platform_GuestMemoryHelp(why, sizeof(why))) Platform_ShowError("Yu-Gi-Oh! Forbidden Memories", why);
        return 1;
    }
    {
        int loaded = load_game(exe);
        if (loaded) return loaded > 0 ? 0 : 1;
    }
    if (Memories_ModulesInit() != 0) {
        return 1;
    }
    /* Saves imported before the restart (File > Import saves...) go in before anything reads the player's, a
     * recording from boot among them. */
    SaveTransfer_Apply(Paths_UserDir());
    /* A replay to play is read here, before Platform_Open loads the settings and applies the mods, and before
     * the text is built: it plays with the settings it was recorded with (recorder.h). The markers a restart
     * left are taken here too, by the game's own process: the monitor returned above and never gets this far. */
    Recorder_Prepare();
    /* Platform_Open begins the loading screen once its window is open, before
     * it reads the mods (loading.h). */
    Loading_SetQuit(quit_while_loading);
    /* A mod refused for memory as it is applied restarts the game once without it (mods.h), but not a start
     * that took a replay to play: the restart would lose it, so the mod goes off in place. A recording from boot
     * is asked for again by the restart (recorder.h). */
    Mods_SetRestart(Recorder_RestartForMods, Memories_StateBuildId());
    Mods_SetModelCheck(ModelCheck_Record); /* before the first model is wanted */
    if (Platform_Open("Yu-Gi-Oh! Forbidden Memories") != 0) {
        return 1;
    }
    Update_Start(); /* in the background; a newer release shows a notice */
    /* The mods are applied by now (Platform_Open reads the settings), and
     * the executable is in place: the cards they add come after its own. */
    Loading_Step("Text and fonts", 0, 0);
    Text_Build();   /* the mods' translations and fonts, which the cards' names may use */
    Cards_Build();
    MemoriesLuaView_Install(); /* the scripts may read them now */
    MemoriesLuaModels_Install(); /* and draw their models */
    /* A mod that went off in place left what it added (its cards): a recording from boot of this start
     * could not be played back, so it is not made. */
    if (Mods_RefusedInPlace()) Recorder_ModsRefusedInPlace();
    Mods_Applied();
    {
        char folder[1024];
        if (Paths_User(folder, sizeof(folder), "cache/card-art")) folder[0] = 0;
        ArtCache_Start(folder, Memories_StateBuildId(), Platform_InInterrupt);
    }
    Loading_Step("Sorting cards", 0, 0);
    Text_SortCards();
    Loading_Step("Starting the game", 0, 0);
    Loading_Finish();   /* the picture the game draws next replaces it */
    note_settings(SET_COUNT, 0);
    Settings_Observe(note_settings);
#ifndef _WIN32 /* the Windows runtime has no line buffering, and takes no size 0 */
    setvbuf(stdout, NULL, _IOLBF, 0);
#endif
    /* The game runs on a stack at a fixed address; see state.h. */
    return Memories_StateRunGame(start_game);
}
