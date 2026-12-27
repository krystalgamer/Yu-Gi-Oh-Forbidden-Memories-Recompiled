#define _POSIX_C_SOURCE 200809L
#include "pc/platform/settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pc/compat/posix.h"
#include "scratch.h"
#include <unistd.h>

static int contains(const char *path, const char *wanted)
{
    FILE *file = fopen(path, "r");
    char text[8192];
    size_t length;
    assert(file);
    length = fread(text, 1, sizeof(text) - 1, file);
    text[length] = '\0';
    fclose(file);
    return strstr(text, wanted) != NULL;
}

static int told, told_id, told_value;

static void observed(SettingId id, int value)
{
    told++;
    told_id = (int)id;
    told_value = value;
}

/* The file's whole text, for "the save left it as it was". */
static size_t slurp(const char *path, char *text, size_t size)
{
    FILE *file = fopen(path, "rb");
    size_t length;
    assert(file);
    length = fread(text, 1, size - 1, file);
    text[length] = '\0';
    fclose(file);
    return length;
}

/* A replay's hold on the settings (settings.h): over the player's value, never saved, kept over a reload, and
 * gone when the replay is over. Runs on a settings file the caller has written. */
static void overrides(const char *path)
{
    static char before[16384], after[16384];
    int id, replay_class = 0;
    Settings_Observe(observed);
    assert(!setenv("MEMORIES_CARD_BROWSE", "0", 1));
    Settings_Set(SET_CARD_DROPS, 2);
    Settings_Set(SET_JP_BUTTONS, 0);
    Settings_Set(SET_ASPECT, 0);
    assert(Settings_Save());
    Settings_Load();
    assert(Settings_Get(SET_CARD_DROPS) == 2 && Settings_Get(SET_CARD_BROWSE) == 0 && !Settings_Overridden(SET_CARD_DROPS));
    slurp(path, before, sizeof(before));
    /* Every G and P setting is in the replay's class, no host one is. */
    for (id = 0; id < SET_COUNT; id++) replay_class += Settings_InReplay((SettingId)id);
    assert(replay_class == 18);
    assert(Settings_InReplay(SET_CARD_DROPS) && Settings_InReplay(SET_LANGUAGE) && Settings_InReplay(SET_ASPECT) &&
           Settings_InReplay(SET_HD_TEXT) && Settings_InReplay(SET_DUEL_HUD_EDGES) && Settings_InReplay(SET_CHEAT_SHOW_HAND));
    assert(!Settings_InReplay(SET_MASTER_VOLUME) && !Settings_InReplay(SET_SPEED) && !Settings_InReplay(SET_XBR) &&
           !Settings_InReplay(SET_FUSION_HELPER) && !Settings_InReplay(SET_COUNT) && !Settings_InReplay((SettingId)-1));
    assert(Settings_IdForKey("card_drops") == SET_CARD_DROPS && Settings_IdForKey("volume") == SET_MASTER_VOLUME &&
           Settings_IdForKey("not_a_setting") == -1 && Settings_IdForKey(NULL) == -1);
    /* An override is the value, at once, and is told to the observers. It beats a variable. */
    told = 0;
    Settings_Override(SET_CARD_DROPS, 7);
    Settings_Override(SET_CARD_BROWSE, 1);   /* MEMORIES_CARD_BROWSE=0 loses to it (said on stderr, once) */
    Settings_Override(SET_ASPECT, 2);
    Settings_Override(SET_JP_BUTTONS, 0);    /* the same as the player's: nothing to tell */
    assert(Settings_Get(SET_CARD_DROPS) == 7 && Settings_Get(SET_CARD_BROWSE) == 1 && Settings_Get(SET_ASPECT) == 2);
    assert(told == 3 && told_id == SET_ASPECT && told_value == 2);   /* the last to change, with its value */
    assert(Settings_Overridden(SET_JP_BUTTONS) && !Settings_Overridden(SET_HD_TEXT));
    Settings_Override(SET_CARD_DROPS, 500);  /* clamped to the setting's range, as a Set is */
    assert(Settings_Get(SET_CARD_DROPS) == 99);
    Settings_Override(SET_CARD_DROPS, 7);
    /* ...and is never saved: the file is what it was, byte for byte. */
    assert(Settings_Save());
    slurp(path, after, sizeof(after));
    assert(!strcmp(before, after));
    /* A Set on an overridden setting is the player's choice for later: saved, and not what the game sees. */
    told = 0;
    Settings_Set(SET_CARD_DROPS, 3);
    assert(Settings_Get(SET_CARD_DROPS) == 7 && told == 0);
    assert(Settings_Save() && contains(path, "card_drops=3\n") && !contains(path, "card_drops=7") &&
           contains(path, "aspect=0\n") && contains(path, "card_browse=0\n"));
    /* A reload (Game > Reload settings) keeps the replay's values over what the file says. */
    Settings_Load();
    assert(Settings_Get(SET_CARD_DROPS) == 7 && Settings_Get(SET_CARD_BROWSE) == 1 && Settings_Get(SET_ASPECT) == 2);
    assert(Settings_Save() && contains(path, "card_drops=3\n") && contains(path, "card_browse=0\n"));
    /* The settings line (a recording started during a play, a crash report) says what the game runs with. */
    {
        char line[2048];
        Settings_Line(line, sizeof(line));
        assert(strstr(line, "card_drops=7 ") && strstr(line, " aspect=2 "));
    }
    /* The replay is over and the game goes on: the player's values are back (their Set, the file, the
     * variable), each told once. */
    told = 0;
    assert(Settings_DropOverrides() == 4);
    assert(Settings_Get(SET_CARD_DROPS) == 3 && Settings_Get(SET_CARD_BROWSE) == 0 && Settings_Get(SET_ASPECT) == 0);
    assert(told == 3 && told_id == SET_CARD_BROWSE && told_value == 0);   /* the last, by id */
    assert(!Settings_Overridden(SET_CARD_DROPS) && !Settings_Overridden(SET_JP_BUTTONS));
    assert(Settings_DropOverrides() == 0);
    Settings_Set(SET_CARD_DROPS, 4);
    assert(Settings_Get(SET_CARD_DROPS) == 4 && Settings_Save());
    /* The next reload is the player's too. */
    Settings_Load();
    assert(Settings_Get(SET_CARD_DROPS) == 4 && Settings_Get(SET_ASPECT) == 0);
    assert(!unsetenv("MEMORIES_CARD_BROWSE"));
    Settings_Set(SET_CARD_DROPS, 2);
    assert(Settings_Save());
}

/* A replay's mod settings (Settings_OverrideNamed, Settings_OverrideNamedPrefix): the game sees them, the player's
 * own are not seen under a held prefix, a write under them stays in the replay's copy, and none of it is ever
 * saved. */
static void count_keys(const char *key, int value, void *context)
{
    (void)value;
    if (!strncmp(key, "mod.held", 8)) ++*(int *)context;
}

static void named_visit(const char *key, int value, void *context)
{
    char *seen = context;
    size_t length = strlen(seen);
    snprintf(seen + length, 400 - length, "%s=%d;", key, value);
}

static void named_overlay(const char *player)
{
    static char before[16384], after[16384];
    char seen[400] = "", path[1100];
    int count = 0;
    /* A file of its own: the one the test has been writing holds a thousand keys. */
    snprintf(path, sizeof(path), "%s.named", player);
    unlink(path);
    assert(!setenv("MEMORIES_SETTINGS", path, 1));
    Settings_Load();
    Settings_SetNamed("mod.held", 0);               /* the player's own: off */
    Settings_SetNamed("mod.held.order", 5);
    Settings_SetNamed("mod.held.mine", 9);          /* an option the replay does not have */
    Settings_SetNamed("mod.other", 1);
    assert(Settings_Save());
    slurp(path, before, sizeof(before));
    assert(!Settings_NamedOverridden());
    /* The replay says mod "held" is on with order 2 and one option; nothing of the player's under "mod.held." is seen. */
    Settings_OverrideNamedPrefix("mod.held.");
    Settings_OverrideNamed("mod.held", 1);
    Settings_OverrideNamed("mod.held.order", 2);
    Settings_OverrideNamed("mod.held.level", 3);
    assert(Settings_NamedOverridden());
    assert(Settings_GetNamed("mod.held", -1) == 1 && Settings_GetNamed("mod.held.order", -1) == 2 &&
           Settings_GetNamed("mod.held.level", -1) == 3);
    assert(Settings_GetNamed("mod.held.mine", -1) == -1);       /* hidden: reads as not set */
    assert(Settings_GetNamed("mod.other", -1) == 1);            /* another mod's: the player's */
    /* The game's view for a start state's signature: the replay's values, the player's others, nothing hidden. */
    Settings_VisitNamed(count_keys, &count);
    assert(count == 3);
    Settings_VisitNamed(named_visit, seen);
    assert(strstr(seen, "mod.other=1;") && strstr(seen, "mod.held.level=3;") && !strstr(seen, "mod.held.mine") &&
           !strstr(seen, "mod.held=0") && !strstr(seen, "mod.held.order=5"));
    /* A mod's own writes during the play: the replay's copy, a key it did not list included. */
    Settings_SetNamed("mod.held.level", 4);
    Settings_SetNamed("mod.held.token", 77);
    assert(Settings_GetNamed("mod.held.level", -1) == 4 && Settings_GetNamed("mod.held.token", -1) == 77);
    Settings_RemoveNamed("mod.held.level");
    assert(Settings_GetNamed("mod.held.level", -1) == -1);
    /* Never saved, and the player's own are as they were, byte for byte, after a save and a reload. */
    assert(Settings_Save());
    slurp(path, after, sizeof(after));
    assert(!strcmp(before, after) && !contains(path, "mod.held.token") && contains(path, "mod.held.mine=9\n"));
    Settings_Load();
    assert(Settings_GetNamed("mod.held", -1) == 1 && Settings_GetNamed("mod.held.order", -1) == 2);
    /* The Stored functions (what the files that keep the player's settings aside use) see the player's alone. */
    assert(Settings_GetStoredNamed("mod.held", -1) == 0 && Settings_GetStoredNamed("mod.held.mine", -1) == 9 &&
           Settings_GetStoredNamed("mod.held.token", -1) == -1);
    count = 0;
    Settings_VisitStoredNamed(count_keys, &count);
    assert(count == 3 && Settings_GetNamed("mod.held.order", -1) == 2);
    Settings_SetStoredNamed("mod.held.stored", 6);
    Settings_RemoveStoredNamed("mod.held.mine");
    assert(Settings_GetNamed("mod.held.stored", -1) == -1 && Settings_GetStoredNamed("mod.held.stored", -1) == 6);
    assert(Settings_Save() && contains(path, "mod.held.stored=6\n") && !contains(path, "mod.held.mine"));
    /* A file is someone's: the replay's values are a few thousand at most, however many words it has (a scan per
     * insert would otherwise make a long file take for ever). */
    {
        int i;
        for (i = 0; i < 9000; i++) {
            char key[40];
            snprintf(key, sizeof(key), "mod.cap.k%d", i);
            Settings_OverrideNamed(key, i);
        }
        assert(Settings_GetNamed("mod.cap.k100", -1) == 100 && Settings_GetNamed("mod.cap.k8999", -1) == -1);
        for (i = 0; i < 2000; i++) {
            char prefix[40];
            snprintf(prefix, sizeof(prefix), "mod.mask%d.", i);
            Settings_OverrideNamedPrefix(prefix);
        }
        Settings_SetNamed("mod.mask1999.x", 1);   /* past the cap of prefixes: the player's own, stored */
        assert(Settings_GetStoredNamed("mod.mask1999.x", -1) == 1 && Settings_GetStoredNamed("mod.mask3.x", -1) == -1);
    }
    /* Not released by a reload or a save: the process that played a replay keeps its mods (settings.h). */
    Settings_Load();
    assert(Settings_GetNamed("mod.held.order", -1) == 2);
    unlink(path);
    assert(!setenv("MEMORIES_SETTINGS", player, 1));
    Settings_Load();
}

static int asked, asked_id, asked_value, answer;

static int hold(SettingId id, int value)
{
    asked++;
    asked_id = (int)id;
    asked_value = value;
    return answer;
}

/* A recording's hold on a change (settings.h, Settings_Hold): asked after the clamp, before the value or the
 * observers change; the player's choice is in what a save writes at once; Settings_SetNow makes it later; an
 * overridden setting is never asked. Run after overrides(), which registered the observer. */
static void holding(const char *path)
{
    int mark, start;
    Settings_Hold(hold);
    told = 0;
    answer = 1;
    Settings_Set(SET_CARD_BROWSE, 7);   /* clamps to 1 */
    mark = asked;
    assert(asked_id == SET_CARD_BROWSE && asked_value == 1);
    assert(Settings_Get(SET_CARD_BROWSE) == 0 && !told);   /* held: the value and the observers wait */
    assert(Settings_GetPending(SET_CARD_BROWSE) == 1);     /* what a menu row shows and steps from */
    assert(Settings_Save() && contains(path, "card_browse=1\n"));   /* the player's choice is saved at once */
    /* A second toggle, which the menu makes from the pending value, undoes the first (read from Settings_Get it asked for the
     * same value again and the row stayed unticked). */
    Settings_Set(SET_CARD_BROWSE, !Settings_GetPending(SET_CARD_BROWSE));
    assert(asked == mark + 1 && asked_value == 0 && Settings_GetPending(SET_CARD_BROWSE) == 0 && Settings_Get(SET_CARD_BROWSE) == 0);
    Settings_Set(SET_CARD_BROWSE, !Settings_GetPending(SET_CARD_BROWSE));
    assert(Settings_GetPending(SET_CARD_BROWSE) == 1);
    /* Two slider steps while one is held are two steps, not one. */
    start = Settings_Get(SET_CARD_DROPS);
    Settings_Set(SET_CARD_DROPS, Settings_GetPending(SET_CARD_DROPS) + 5);
    Settings_Set(SET_CARD_DROPS, Settings_GetPending(SET_CARD_DROPS) + 5);
    assert(Settings_GetPending(SET_CARD_DROPS) == start + 10 && Settings_Get(SET_CARD_DROPS) == start && !told);
    Settings_SetNow(SET_CARD_DROPS, start + 10);
    assert(Settings_Get(SET_CARD_DROPS) == start + 10 && Settings_GetPending(SET_CARD_DROPS) == start + 10 && told == 1);
    Settings_SetNow(SET_CARD_DROPS, start);   /* back, for what follows */
    assert(Settings_Get(SET_CARD_DROPS) == start && told == 2);
    Settings_SetNow(SET_CARD_BROWSE, 1);
    assert(Settings_Get(SET_CARD_BROWSE) == 1 && Settings_GetPending(SET_CARD_BROWSE) == 1 && told == 3 &&
           told_id == SET_CARD_BROWSE && told_value == 1);
    mark = asked;   /* SetNow does not ask */
    Settings_SetNow(SET_CARD_BROWSE, 1);
    assert(asked == mark);
    answer = 0;   /* asked and refused: applied as ever */
    Settings_Set(SET_CARD_BROWSE, 0);
    assert(asked == mark + 1 && Settings_Get(SET_CARD_BROWSE) == 0 && Settings_GetPending(SET_CARD_BROWSE) == 0 && told == 4);
    /* A setting under a replay's override is not asked: the player's choice is stored, the replay's is not changed. */
    answer = 1;
    mark = asked;
    Settings_Override(SET_CARD_BROWSE, 1);
    told = 0;
    Settings_Set(SET_CARD_BROWSE, 0);
    assert(asked == mark && Settings_Get(SET_CARD_BROWSE) == 1 && !told);
    assert(Settings_Save() && contains(path, "card_browse=0\n"));
    Settings_SetNow(SET_CARD_BROWSE, 1);   /* the player's value is what is stored, the replay's what is read */
    assert(Settings_Get(SET_CARD_BROWSE) == 1 && Settings_Save() && contains(path, "card_browse=1\n"));
    Settings_SetNow(SET_CARD_BROWSE, 0);
    assert(Settings_DropOverrides() == 1 && Settings_Get(SET_CARD_BROWSE) == 0);
    /* A reload forgets what was held (the values it was to change are the file's again). The file holds the other value, so
     * that a pending value that survived the load would show. */
    assert(Settings_Save() && contains(path, "card_browse=0\n"));
    Settings_Set(SET_CARD_BROWSE, 1);
    assert(Settings_GetPending(SET_CARD_BROWSE) == 1 && Settings_Get(SET_CARD_BROWSE) == 0);
    Settings_Load();
    assert(Settings_Get(SET_CARD_BROWSE) == 0 && Settings_GetPending(SET_CARD_BROWSE) == 0);
    mark = asked;
    Settings_Hold(NULL);
    Settings_Set(SET_CARD_BROWSE, 1);   /* nobody to ask */
    assert(Settings_Get(SET_CARD_BROWSE) == 1 && asked == mark);
    Settings_Set(SET_CARD_BROWSE, 0);
    assert(Settings_Save());
}

int main(void)
{
    char directory[SCRATCH_MAX], path[SCRATCH_MAX + 16];
    FILE *file;
    assert(scratch_dir(directory, sizeof(directory), "memories-settings"));
    snprintf(path, sizeof(path), "%s/settings.txt", directory);
    file = fopen(path, "wb");
    assert(file);
    fputs("volume=40\nmusic_volume=70\nunknown=7\npgxp=2\nhd_hud=1\n", file);
    assert(!fclose(file));
    assert(!setenv("MEMORIES_SETTINGS", path, 1));
    /* A replay is read before the settings are (Recorder_Prepare): an override registered ahead of the first
     * load is still there after it, over what the file and the defaults say, and the file's other values load. */
    Settings_Override(SET_CARD_DROPS, 9);
    Settings_Override(SET_ASPECT, 2);
    Settings_Load();
    assert(Settings_Get(SET_CARD_DROPS) == 9 && Settings_Get(SET_ASPECT) == 2 && Settings_Overridden(SET_CARD_DROPS));
    assert(Settings_Get(SET_MASTER_VOLUME) == 40 && Settings_Get(SET_MUSIC_VOLUME) == 70);
    assert(Settings_DropOverrides() == 2);
    assert(Settings_Get(SET_CARD_DROPS) == 1 && Settings_Get(SET_ASPECT) == 0);   /* what the load made of the file */
    Settings_Load();
    assert(Settings_Get(SET_MASTER_VOLUME) == 40);
    assert(Settings_Get(SET_MUSIC_VOLUME) == 70);
    assert(Settings_Get(SET_SFX_VOLUME) == 100);
    /* Off, "Textures" and "Textures and positions". */
    assert(Settings_Get(SET_PGXP) == 2);
    assert(!setenv("MEMORIES_PGXP", "1", 1));
    Settings_Load();
    assert(Settings_Get(SET_PGXP) == 1);
    assert(!setenv("MEMORIES_PGXP", "3", 1));
    Settings_Load();
    assert(Settings_Get(SET_PGXP) == 2);
    assert(!unsetenv("MEMORIES_PGXP"));
    Settings_Set(SET_PGXP, 3);
    assert(Settings_Get(SET_PGXP) == 2);
    Settings_Set(SET_ASPECT, 2);
    assert(Settings_Get(SET_ASPECT) == 2);
    Settings_Set(SET_ASPECT, 3);
    assert(Settings_Get(SET_ASPECT) == 2);
    Settings_Set(SET_SPEED, 999);
    assert(Settings_Get(SET_SPEED) == 400);
    assert(Settings_Get(SET_FPS) == 0);
    Settings_Set(SET_FPS, -5);
    assert(Settings_Get(SET_FPS) == -1);
    Settings_Set(SET_FPS, 144);
    assert(Settings_Get(SET_FPS) == 144);
    /* The settings as one line of key=value words (a crash report's fact and a replay's F line): every key
     * with a value, whole, whatever the length; a short buffer is cut but told how long the line is. */
    {
        size_t length = Settings_Line(NULL, 0), words = 0, keyed = 0;
        char *line = malloc(length + 1), *at, small[12];
        int id;
        assert(line && length > 100);
        assert(Settings_Line(line, length + 1) == length && strlen(line) == length);
        for (id = 0; id < SET_COUNT; id++) {
            char word[80];
            const char *key = Settings_Key((SettingId)id);
            if (!key) continue;
            keyed++;
            snprintf(word, sizeof(word), "%s=%d", key, Settings_Get((SettingId)id));
            /* "volume=100" is also the end of "music_volume=100": a word is a whole one. */
            for (at = strstr(line, word); at && !((at == line || at[-1] == ' ') && (at[strlen(word)] == ' ' || !at[strlen(word)]));)
                at = strstr(at + 1, word);
            assert(at);
        }
        for (at = line; *at; at++) words += at == line || at[-1] == ' ';
        assert(words == keyed && !strstr(line, "  ") && line[length - 1] != ' ');
        assert(Settings_Line(small, sizeof(small)) == length && strlen(small) == sizeof(small) - 1 &&
               !memcmp(small, line, sizeof(small) - 1));
        small[0] = 'x';
        assert(Settings_Line(small, 1) == length && small[0] == '\0');
        assert(Settings_Line(NULL, 0) == length);
        free(line);
    }
    Settings_Set(SET_SFX_VOLUME, 65);
    assert(Settings_Save());
    assert(contains(path, "master_volume=40\n"));
    assert(contains(path, "volume=40\n"));
    assert(contains(path, "sfx_volume=65\n"));
    assert(contains(path, "unknown=7\n"));
    assert(contains(path, "pgxp=2\n"));
    /* A retired id keeps its number for code mods (settings.h), but has no
     * key: its old line is carried through as any other unknown one. */
    assert(SET_HD_TEXT == 32 && SET_CARD_DROPS == 38 && Settings_Key(SET_HD_HUD) == NULL);
    Settings_Set(SET_HD_HUD, 1);
    assert(Settings_Get(SET_HD_HUD) == 0 && Settings_GetNamed("hd_hud", -1) == 1);
    /* In a replay (it moves every frame of a play from boot), and off in one that predates it (recorder.c). */
    assert(Settings_InReplay(SET_SKIP_INTRO) && Settings_Default(SET_SKIP_INTRO) == 0);
    /* In a replay too (the duel's song is in guest RAM, and another one is loaded from the disc at the duel's
     * start), off by default: a Free Duel is as it was. */
    assert(Settings_InReplay(SET_CAMPAIGN_DUEL_MUSIC) && Settings_Default(SET_CAMPAIGN_DUEL_MUSIC) == 0);
    Settings_Set(SET_CAMPAIGN_DUEL_MUSIC, 1);
    assert(Settings_Get(SET_CAMPAIGN_DUEL_MUSIC) == 1 && Settings_Save() && contains(path, "campaign_duel_music=1\n"));
    Settings_Set(SET_CAMPAIGN_DUEL_MUSIC, 0);
    assert(Settings_Save() && contains(path, "campaign_duel_music=0\n"));
    assert(contains(path, "hd_hud=1\n"));
    /* A removed key reads as never set, and the save leaves it out; the
     * others keep their values. */
    Settings_SetNamed("mod.gone", 5);
    Settings_SetNamed("mod.kept", 6);
    Settings_RemoveNamed("mod.gone");
    Settings_RemoveNamed("mod.never-there");
    assert(Settings_GetNamed("mod.gone", -1) == -1 && Settings_GetNamed("mod.kept", -1) == 6);
    assert(Settings_GetNamed("hd_hud", -1) == 1);
    assert(Settings_Save()); Settings_Load();
    assert(!contains(path, "mod.gone=") && contains(path, "mod.kept=6\n") && Settings_GetNamed("mod.gone", -1) == -1);
    for (int i = 0; i < 1024; i++) {
        char key[200]; snprintf(key, sizeof(key), "mod.a_very_long_mod_id_that_used_to_exceed_the_old_key_limit.option_%d", i);
        Settings_SetNamed(key, i);
    }
    assert(Settings_Save()); Settings_Load();
    for (int i = 0; i < 1024; i++) {
        char key[200]; snprintf(key, sizeof(key), "mod.a_very_long_mod_id_that_used_to_exceed_the_old_key_limit.option_%d", i);
        assert(Settings_GetNamed(key, -1) == i);
    }
    /* Names that could not read back as themselves are refused. */
    Settings_SetNamed("mod.bad=name", 1);
    Settings_SetNamed("mod.x\nvolume", 99);
    assert(Settings_GetNamed("mod.bad=name", -1) == -1 && Settings_GetNamed("mod.x\nvolume", -1) == -1);
    assert(Settings_Save()); Settings_Load();
    assert(Settings_Get(SET_MASTER_VOLUME) != 99 && !contains(path, "bad="));
    assert(!*Settings_LastError() && !Settings_TakeNewError());
    overrides(path);
    holding(path);
    named_overlay(path);
    unlink(path);
    assert(!setenv("MEMORIES_SETTINGS", "/dev/null/settings", 1));
    assert(!Settings_Save());
    /* A failed save says where and why ("...settings: <the system's
     * reason>."), told once until the reason changes or a save succeeds. */
    {
        const char *error = Settings_LastError(), *reason = strstr(error, "settings: ");
        printf("%s\n", error);
        assert(!strncmp(error, "Could not save settings to ", 27));
        assert(strstr(error, "null") && reason && strlen(reason) > strlen("settings: ") + 1);
        assert(error[strlen(error) - 1] == '.');
        assert(Settings_TakeNewError() == error && !Settings_TakeNewError());
        assert(!Settings_Save() && !Settings_TakeNewError()); /* the same reason: not news */
    }
    assert(!setenv("MEMORIES_SETTINGS", path, 1));
    assert(Settings_Save() && !*Settings_LastError() && !Settings_TakeNewError());
    unlink(path);
    return 0;
}
