/* What an install starts at (settings.h, Settings_FirstStart): 2x and Precise geometry's corners where no start of the
 * game left anything yet, else what it had. The user directory is asked once a process, so each case is a start of this
 * program of its own, `<test> start <resolution seen> <saved> <2x can be drawn> <precise geometry seen> <saved>`.
 * And 4x anti-aliasing on a phone (MEMORIES_TEST_PHONE), `<test> phone <2x can be drawn> <the samples' way> <anti-aliasing
 * seen> <saved> <its mark, saved>`; the watch over it afterwards is picture_guard_test.c's. */
#define _POSIX_C_SOURCE 200809L
#include "pc/platform/paths.h"
#include "pc/platform/picture_guard.h"
#include "pc/platform/settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "pc/compat/posix.h"
#include "scratch.h"
#include <unistd.h>

static char root[SCRATCH_MAX], user[SCRATCH_MAX + 32], settings[SCRATCH_MAX + 64];
static const char *self;
#ifdef __APPLE__
enum { FIRST = 0 }; /* not yet tried there */
#else
enum { FIRST = 2 };
#endif
#define NEW FIRST, FIRST    /* what Precise geometry is, and what is saved of it */
#define OLD 0, -1

/* chdir on a UTF-8 path: Windows' narrow call reads it in the ANSI code page, which the folder with odd letters of
 * tools/pc/test_path_layout.py does not survive. */
static int change_dir(const char *path)
{
#ifdef _WIN32
    wchar_t *wide = Memories_Utf8ToWide(path);
    int result = wide ? _wchdir(wide) : -1;
    free(wide);
    return result;
#else
    return chdir(path);
#endif
}

static void text_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "w");
    assert(file);
    fputs(text, file);
    assert(!fclose(file));
}

/* A key's number in settings.txt, -1 without it. */
static int saved(const char *key)
{
    char line[256];
    size_t length = strlen(key);
    int value = -1;
    FILE *file = fopen(settings, "r");
    while (file && fgets(line, sizeof(line), file))
        if (!strncmp(line, key, length) && line[length] == '=') value = atoi(line + length + 1);
    if (file) fclose(file);
    return value;
}

static int saved_scale(void) { return saved("internal_scale"); }

/* A start as main and the window have it; `picture`: whether 2x can be drawn, -1 when the last start died of it. */
static int start(int seen, int kept, int picture, int precise, int precise_kept)
{
    int fresh;
    Settings_FirstStart();
    Settings_Load();
    fresh = Settings_NewInstall();
    if (fresh && picture <= 0) Settings_StartAt(SET_INTERNAL_SCALE, 1);
    if (fresh && picture < 0) Settings_StartAt(SET_PGXP, 0);
    Settings_SetNewInstall(0);
    if (fresh) assert(Settings_Save());
    if (Settings_Get(SET_INTERNAL_SCALE) != seen || saved_scale() != kept)
        fprintf(stderr, "seen %d, not %d; saved %d, not %d\n", Settings_Get(SET_INTERNAL_SCALE), seen, saved_scale(), kept);
    assert(Settings_Get(SET_INTERNAL_SCALE) == seen && saved_scale() == kept && !Settings_NewInstall());
    if (Settings_Get(SET_PGXP) != precise || saved("pgxp") != precise_kept)
        fprintf(stderr, "precise geometry: seen %d, not %d; saved %d, not %d\n", Settings_Get(SET_PGXP), precise, saved("pgxp"), precise_kept);
    assert(Settings_Get(SET_PGXP) == precise && saved("pgxp") == precise_kept);
    return 0;
}

/* A phone's start (menu.c, Menu_FirstPicture): `way`, GlPicture_SamplesWay; -2, the run then dies with the picture shown. */
static int phone_start(int picture, int way, int seen, int kept, int mark_kept)
{
    int fresh, mark;
    Settings_FirstStart();
    Settings_Load();
    fresh = Settings_NewInstall();
    mark = Settings_GetStoredNamed(SETTINGS_MSAA_MARK, 0);
    if (mark && Settings_Stored(SET_MSAA) != SETTINGS_MSAA_NEW_INSTALL) mark = 0;
    if (mark && PictureGuard_Refuses(mark, fresh == 2, picture > 0, way == -2 ? 0 : way)) {
        Settings_StartAt(SET_MSAA, 0);
        mark = 0;
    }
    if (way == -2 && mark) mark = 2;
    if (mark) Settings_SetStoredNamed(SETTINGS_MSAA_MARK, mark);
    else Settings_RemoveStoredNamed(SETTINGS_MSAA_MARK);
    if (fresh) Settings_SetNewInstall(0);
    assert(Settings_Save());
    if (Settings_Get(SET_MSAA) != seen || saved("msaa") != kept || saved(SETTINGS_MSAA_MARK) != mark_kept)
        fprintf(stderr, "anti-aliasing: seen %d, not %d; saved %d, not %d; its mark %d, not %d\n", Settings_Get(SET_MSAA), seen, saved("msaa"),
                kept, saved(SETTINGS_MSAA_MARK), mark_kept);
    assert(Settings_Get(SET_MSAA) == seen && saved("msaa") == kept && saved(SETTINGS_MSAA_MARK) == mark_kept);
    return 0;
}

static void next_phone(const char *what, int picture, int way, int seen, int kept, int mark)
{
    char command[SCRATCH_MAX * 2];
    snprintf(command, sizeof(command), "\"%s\" phone %d %d %d %d %d", self, picture, way, seen, kept, mark);
    fflush(stdout);
    if (system(command)) {
        fprintf(stderr, "%s: wrong\n", what);
        exit(1);
    }
}

static void next(const char *what, int seen, int saved, int picture, int precise, int precise_saved)
{
    char command[SCRATCH_MAX * 2];
    snprintf(command, sizeof(command), "\"%s\" start %d %d %d %d %d", self, seen, saved, picture, precise, precise_saved);
    fflush(stdout);
    if (system(command)) {
        fprintf(stderr, "%s: wrong\n", what);
        exit(1);
    }
}

static void place(const char *name)
{
    snprintf(user, sizeof(user), "%s/%s", root, name);
    snprintf(settings, sizeof(settings), "%s/settings.txt", user);
    assert(!setenv("MEMORIES_USER_DIR", user, 1) && !setenv("FIRST_START_SETTINGS", settings, 1));
}

static void phones(void)
{
    char path[SCRATCH_MAX + 96];
    assert(!setenv("MEMORIES_TEST_PHONE", "1", 1));
    place("a phone");
    next_phone("a new install on a phone", 1, 0, 4, 4, 1);
    next_phone("its second start", 1, 0, 4, 4, 1);
    assert(saved_scale() == 2);
    next_phone("...a driver that lost the extension", 1, -1, 0, 0, -1);
    next_phone("...and has it again: it stays Off", 1, 0, 0, 0, -1);
    place("a phone's renderbuffers");
    next_phone("a new install whose samples do not stay in the tiles", 1, -1, 0, 0, -1);
    place("a phone without 2x");
    next_phone("a new install on a phone that cannot have 2x", 0, 0, 0, 0, -1);
    place("a phone whose driver dies");
    next_phone("a new install on a phone whose driver dies in a battle", 1, -2, 4, 4, 2);
    next_phone("...its next start", 1, 0, 0, 0, -1);
    place("a phone that died of it");
    assert(!mkdir(user, 0777));
    text_file(settings, "internal_scale=2\npgxp=2\nnew_install=2\nmsaa=4\nnew_install_msaa=1\n");
    next_phone("a new install on a phone whose first pictures died", 1, 0, 0, 0, -1);
    place("a phone's player");
    assert(!mkdir(user, 0777));
    text_file(settings, "internal_scale=2\npgxp=2\n");
    next_phone("a phone that has the game already", 1, 0, 0, 0, -1);
    place("a phone's player who took it");
    assert(!mkdir(user, 0777));
    text_file(settings, "internal_scale=2\nmsaa=4\n");
    next_phone("a player's own 4x, in renderbuffers", 1, -1, 4, 4, -1);
    place("a phone, changed by hand");
    assert(!mkdir(user, 0777));
    text_file(settings, "internal_scale=2\nmsaa=2\nnew_install_msaa=2\n");
    next_phone("another value under the mark: the player's", 1, -1, 2, 2, -1);
    place("a phone with saves alone");
    snprintf(path, sizeof(path), "%s/reports", user);
    assert(!mkdir(user, 0777) && !mkdir(path, 0777));
    next_phone("a phone's player with no settings file", 1, 0, 0, 0, -1);
    assert(!setenv("MEMORIES_ORIGINAL_LOOK", "1", 1));
    place("a phone, the console look");
    next_phone("a new install on a phone under the original look", 1, 0, 0, 4, 1);
    assert(!unsetenv("MEMORIES_ORIGINAL_LOOK"));
    next_phone("...and without it", 1, 0, 4, 4, 1);
    assert(!unsetenv("MEMORIES_TEST_PHONE"));
    place("a computer");
    next_phone("a new install on a computer", 1, 0, 0, 0, -1);
}

int main(int argc, char **argv)
{
    char path[SCRATCH_MAX + 96];
    if (argc == 7) {
        snprintf(settings, sizeof(settings), "%s", getenv("FIRST_START_SETTINGS"));
        if (!strcmp(argv[1], "phone")) return phone_start(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), atoi(argv[6]));
        return start(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), atoi(argv[6]));
    }
    self = argv[0];
    if (*self != '/' && *self != '\\' && self[1] != ':') { /* the cases change the folder */
        static char full[SCRATCH_MAX * 2], here[SCRATCH_MAX];
        assert(getcwd(here, sizeof(here)));
        snprintf(full, sizeof(full), "%s/%s", here, self);
        self = full;
    }
    unsetenv("MEMORIES_SETTINGS");
    unsetenv("MEMORIES_HEADLESS");
    unsetenv("MEMORIES_INTERNAL_SCALE");
    unsetenv("MEMORIES_ORIGINAL_LOOK");
    unsetenv("MEMORIES_PGXP");
    unsetenv("MEMORIES_MSAA");
    unsetenv("MEMORIES_TEST_PHONE");
    assert(scratch_dir(root, sizeof(root), "memories-first-start"));

    place("no folder yet");
    next("a new install", 2, 2, 1, NEW);
    next("a new install's second start", 2, 2, 1, NEW);
    next("...which finds no 2x picture any more: as for anyone who has 2x", 2, 2, 0, NEW);
    place("an empty folder");
    assert(!mkdir(user, 0777));
    next("a new install, its folder made", 2, 2, 1, NEW);
    place("no picture");
    next("a new install that cannot have 2x", 1, 1, 0, NEW);
    next("...once it could: it stays", 1, 1, 1, NEW);

    place("died of it");
    assert(!mkdir(user, 0777));
    snprintf(path, sizeof(path), "internal_scale=2\npgxp=%d\nnew_install=2\n", FIRST);
    text_file(settings, path);
    next("a new install whose first start died drawing", 1, 1, -1, 0, 0);
    place("kept");
    assert(!mkdir(user, 0777));
    text_file(settings, "internal_scale=2\npgxp=1\n");
    next("a player who has Precise geometry at Textures", 2, 2, 1, 1, 1);

    place("left at the disc");   /* the first start ended before its window: what is there is that start's own */
    Settings_FirstStart();       /* this process's one user directory */
    snprintf(path, sizeof(path), "%s/reports", user);
    assert(!mkdir(path, 0777) && saved_scale() == 2);
    next("a start after one that never had a window", 2, 2, 1, NEW);
    place("left at the disc, no picture");
    assert(!mkdir(user, 0777));
    text_file(settings, "internal_scale=2\nnew_install=1\n");
    next("...that cannot have 2x", 1, 1, 0, 0, 0);

    place("a card and a mod first");
    snprintf(path, sizeof(path), "%s/saves", user);
    assert(!mkdir(user, 0777) && !mkdir(path, 0777));
    snprintf(path, sizeof(path), "%s/saves/my.mcr", user);
    text_file(path, "card");
    snprintf(path, sizeof(path), "%s/mods", user);
    assert(!mkdir(path, 0777));
    next("a new install, a memory card and a mods folder put there first", 2, 2, 1, NEW);
    place("a save slot");
    snprintf(path, sizeof(path), "%s/saves", user);
    assert(!mkdir(user, 0777) && !mkdir(path, 0777));
    snprintf(path, sizeof(path), "%s/saves/slot10.sav", user);
    text_file(path, "save");
    next("a player's save slot", 1, -1, 1, OLD);
    place("a checkout's");
    snprintf(path, sizeof(path), "%s/cache", user);
    assert(!mkdir(user, 0777) && !mkdir(path, 0777));
    next("a player who ran it from a checkout", 1, -1, 1, OLD);

    place("played, never saved a setting");
    snprintf(path, sizeof(path), "%s/reports", user);
    assert(!mkdir(user, 0777) && !mkdir(path, 0777));
    next("a player with no settings file", 1, -1, 1, OLD);
    next("...again", 1, -1, 1, OLD);
    place("an old file");
    assert(!mkdir(user, 0777));
    text_file(settings, "volume=40\n");
    next("a settings file older than the setting", 1, -1, 1, OLD);
    place("an empty file");
    assert(!mkdir(user, 0777));
    text_file(settings, "");
    next("an empty settings file", 1, -1, 1, OLD);
    place("chose 1");
    assert(!mkdir(user, 0777));
    text_file(settings, "internal_scale=1\n");
    next("a player who has 1x", 1, 1, 1, OLD);
    place("chose 4");
    assert(!mkdir(user, 0777));
    text_file(settings, "internal_scale=4\n");
    next("a player who has 4x", 4, 4, 1, OLD);

    /* What builds before the user directory left in ./saves: carried over, and the player's. */
    snprintf(path, sizeof(path), "%s/old", root);
    assert(!mkdir(path, 0777) && !change_dir(path) && !mkdir("saves", 0777));
    text_file("saves/settings.txt", "volume=40\n");
    place("carried over");
    next("an old build's settings in ./saves", 1, -1, 1, OLD);
    assert(saved("volume") == 40);
    text_file("saves/settings.txt", "internal_scale=4\n");
    place("carried over with a scale");
    next("an old build's settings in ./saves, with 4x", 4, 4, 1, OLD);
    assert(!remove("saves/settings.txt") && !change_dir(root));
#ifndef _WIN32
    if (geteuid()) { /* root reads it all the same */
        place("cannot be looked at");
        assert(!mkdir(user, 0777));
        text_file(settings, "internal_scale=4\n");
        assert(!chmod(user, 0300)); /* its files opened by name, and not listed */
        next("a user directory that cannot be listed", 4, 4, 1, OLD);
        assert(!chmod(user, 0));
        next("a user directory that cannot be looked at", 1, -1, 1, OLD);
        assert(!chmod(user, 0777) && saved_scale() == 4);
    }
#endif

    place("a variable");
    assert(!setenv("MEMORIES_INTERNAL_SCALE", "4", 1));
    next("a new install under a variable", 4, 2, 1, NEW);
    place("a variable, no picture");
    next("...that cannot have 2x", 4, 1, 0, NEW);
    assert(!unsetenv("MEMORIES_INTERNAL_SCALE") && !setenv("MEMORIES_ORIGINAL_LOOK", "1", 1));
    place("the console look");
    next("a new install under the original look", 1, 2, 1, 0, FIRST);
    assert(!unsetenv("MEMORIES_ORIGINAL_LOOK") && !setenv("MEMORIES_PGXP", "1", 1));
    place("a variable of Precise geometry");
    next("a new install under Precise geometry's variable", 2, 2, 1, 1, FIRST);
    assert(!unsetenv("MEMORIES_PGXP"));
    place("turned off");
    assert(!mkdir(user, 0777));
    text_file(settings, "internal_scale=2\npgxp=0\n");
    next("a player who turned Precise geometry off", 2, 2, 1, 0, 0);
    assert(!setenv("MEMORIES_HEADLESS", "1", 1));
    place("headless");
    next("a headless game", 1, -1, 1, OLD);
    assert(!unsetenv("MEMORIES_HEADLESS"));
    snprintf(path, sizeof(path), "%s/named.txt", root);
    assert(!setenv("MEMORIES_SETTINGS", path, 1));
    place("named");
    next("a settings file named elsewhere", 1, -1, 1, OLD);
    assert(!unsetenv("MEMORIES_SETTINGS"));
    phones();
    puts("first_start_test: passed");
    return 0;
}
