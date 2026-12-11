/* A replay's mod set (mods.h, Mods_ReplayBegin; notes/replays.md, "Mods"): the mods the replay names are on and
 * the others off, but a look-only mod of a play from boot, which stays the player's; the player's own options
 * of a mod the replay holds are not seen; nothing is saved; and while it is held, no mod can be changed.
 * `here` is a replay from a start state, where every active mod's manifest is part of what the state checks. */
#define main original_mods_test
#include "pc/compat/fs.h"
#include "mods_test.c"
#undef main

#define DATA_MOD_HASH 0xD1494CBAu   /* data-mod as it is written below, on any target (nothing of the code or the folder in it) */

static void slurp(const char *path, char *text, size_t size)
{
    FILE *file = fopen(path, "rb");
    size_t length;
    assert(file);
    length = fread(text, 1, size - 1, file);
    text[length] = '\0';
    fclose(file);
}

/* The texture and audio loaders of the menu and the sound player, as they say yes. */
static int pack_load(const char *directory, unsigned rank, int (*part)(const char *, void *), void *context,
                     char *problems, size_t size)
{
    (void)directory; (void)rank; (void)part; (void)context;
    if (problems && size) problems[0] = '\0';
    return 1;
}
static void pack_unload(void) {}
static int assets_load(const char *directory, const JsonValue *assets, unsigned rank,
                       int (*part)(const char *, void *), void *context, char *problems, size_t size)
{
    (void)assets;
    return pack_load(directory, rank, part, context, problems, size);
}
static int asset_folder_load(const char *directory, unsigned rank, int (*part)(const char *, void *), void *context,
                             char *problems, size_t size)
{
    return pack_load(directory, rank, part, context, problems, size);
}

static void mod(const char *id, const char *extra)
{
    char folder[128], manifest[1024];
    snprintf(folder, sizeof(folder), "mods/%s", id);
    make_dir(folder);
    snprintf(manifest, sizeof(manifest), "{\"id\":\"%s\",\"name\":\"%s\",\"version\":\"1.0 beta\"%s%s}", id, id,
             extra[0] ? "," : "", extra);
    snprintf(folder, sizeof(folder), "mods/%s/mod.json", id);
    write_text(folder, manifest);
}

int main(int argc, char **argv)
{
    static char before[4096], after[4096];
    char path[1024], lines[2048], error[200];
    int here = argc > 1 && !strcmp(argv[1], "here"), i, enabled[MODS_MAX] = {0};
    Mods_SetTexturePack(pack_load, pack_unload);
    Mods_SetAssets(assets_load, asset_folder_load);
    assert(scratch_dir(root, sizeof(root), here ? "memories-replay-here" : "memories-replay"));
    make_dir("mods");
    mod("data-mod", "\"data\":[{\"lba\":5000,\"patch\":[{\"at\":0,\"bytes\":\"AA\"}]}],"
                    "\"settings\":[{\"key\":\"level\",\"default\":1,\"min\":0,\"max\":9},"
                    "{\"key\":\"rate\",\"default\":2,\"min\":0,\"max\":5}]");
    /* Two data mods of one rank, the replay listing the later folder first: loaded in the replay's order. */
    mod("aaa-first", "\"data\":[{\"lba\":5004,\"patch\":[{\"at\":0,\"bytes\":\"EE\"}]}]");
    mod("zzz-second", "\"data\":[{\"lba\":5005,\"patch\":[{\"at\":0,\"bytes\":\"FF\"}]}]");
    /* The code's fingerprint is compared on the recording's target and not on another; two mods that must load in an
     * order the replay does not list (ord-b needs ord-a first). */
    mod("code-same", "\"data\":[{\"lba\":5006,\"patch\":[{\"at\":0,\"bytes\":\"11\"}]}]");
    mod("code-other", "\"data\":[{\"lba\":5007,\"patch\":[{\"at\":0,\"bytes\":\"22\"}]}]");
    mod("ord-a", "\"data\":[{\"lba\":5008,\"patch\":[{\"at\":0,\"bytes\":\"33\"}]}]");
    mod("ord-b", "\"after\":[\"ord-a\"],\"data\":[{\"lba\":5009,\"patch\":[{\"at\":0,\"bytes\":\"44\"}]}]");
    mod("other-data", "\"data\":[{\"lba\":5001,\"patch\":[{\"at\":0,\"bytes\":\"BB\"}]}]");
    /* A texture pack and named images change the frames' hashes (mods.c, Mods_LookOnly): they count. */
    mod("texture-pack", "\"textures\":\"images\"");
    make_dir("mods/texture-pack/images");
    mod("image-assets", "\"assets\":{}");
    mod("look-audio", "\"audio\":{}");
    /* "replay_data" is metadata too: it keeps the mod's mod-data/ out of replays and never makes the mod count. */
    mod("look-meta", "\"replay_data\":false,\"settings\":[{\"key\":\"tone\",\"default\":1,\"min\":0,\"max\":3}]");
    mod("roster", "\"description\":\"decks in a folder\"");
    make_dir("mods/roster/decks");
    mod("unknown-key", "\"limits\":{}");
    mod("not-in-replay", "\"min_api\":1");   /* look-only, and the player's, which the replay does not name */
    /* A file that calls a mod with data look-only, a variable that turns one on, and a mod that does not load. */
    mod("liar", "\"data\":[{\"lba\":5002,\"patch\":[{\"at\":0,\"bytes\":\"CC\"}]}]");
    mod("env-on", "\"data\":[{\"lba\":5003,\"patch\":[{\"at\":0,\"bytes\":\"DD\"}]}]");
    make_dir("mods/broken-look");
    write_text("mods/broken-look/mod.json", "{ \"id\": \"broken-look\", ");
    snprintf(path, sizeof(path), "%s/mods", root);
    assert(!setenv("MEMORIES_MODS_DIR", path, 1));
    assert(!setenv("MEMORIES_USER_DIR", root, 1));
    snprintf(path, sizeof(path), "%s/settings", root);
    assert(!setenv("MEMORIES_SETTINGS", path, 1));
    /* The player's own settings: the data mod off with options of its own, another data mod on, two look-only
     * mods on and one off. */
    write_text("settings", "mod.data-mod=0\nmod.data-mod.level=9\nmod.data-mod.mine=4\nmod.other-data=1\n"
                           "mod.texture-pack=1\nmod.image-assets=0\nmod.look-audio=1\nmod.look-meta=0\nmod.not-in-replay=1\n"
                           "mod.roster=1\nmod.unknown-key=1\nmod.liar=0\nmod.liar.mine=3\nmod.env-on=0\nmod.env-on.mine=6\n");
    assert(!setenv("MEMORIES_MOD_ENV_ON", "1", 1));
    Settings_Load();
    assert(Settings_Save());   /* as the game writes it: what a save during the play is compared with */
    slurp(path, before, sizeof(before));
    /* What the replay says, before the mods are read (Recorder_Prepare). */
    Mods_ReplayBegin(here);
    assert(Mods_ReplayHeld());
    assert(!Mods_ReplayAdd("data-mod", 0x1234u, 1, 0, "1.0 beta", NULL, 0));         /* another hash than here: told */
    assert(!Mods_ReplayAdd("look-audio", 0, 0, 1, "", NULL, 0));
    assert(!Mods_ReplayAdd("look-meta", 0, 0, 1, "", NULL, 0));
    assert(!Mods_ReplayAdd("texture-pack", 0, 0, 0, "", NULL, 0));
    assert(!Mods_ReplayAdd("liar", 0, 0, 1, "", NULL, 0));                          /* a counted mod the file calls look-only */
    assert(!Mods_ReplayAdd("broken-look", 0, 0, 1, "", NULL, 0));
    assert(Mods_ReplayAdd("bad\nid", 0, 0, 0, "", NULL, 0) < 0 && Mods_ReplayAdd("a b", 0, 0, 0, "", NULL, 0) < 0);
    assert(Mods_ReplayAdd("data-mod", 0x9999u, 1, 0, "9", NULL, 0) < 0);            /* an id the file repeats: the first stands */
    assert(!Mods_ReplayAdd("gone-mod", 0xabcdu, 1, 0, "2.5", NULL, 0));             /* not installed here */
    assert(Mods_ReplayAdd("", 0, 0, 0, "", NULL, 0) < 0 && Mods_ReplayAdd("a-very-long-id-that-cannot-be-a-mod-id-at-all-because-it-is-over-sixty-four-bytes",
                                                                 0, 0, 0, "", NULL, 0) < 0);
    assert(!Mods_ReplayAdd("zzz-second", 0, 0, 0, "", NULL, 0) && !Mods_ReplayAdd("aaa-first", 0, 0, 0, "", NULL, 0));
    assert(Mods_ReplaySetting("mod.data-mod.level", 2));
    assert(!Mods_ReplayAdd("code-same", 0, 0, 0, "", Mods_CodeTarget(), 0xABCDu));   /* a code fingerprint, here (a data mod: 0) */
    assert(!Mods_ReplayAdd("code-other", 0, 0, 0, "", "another-target", 0xABCDu));  /* ...of another target: not compared */
    assert(!Mods_ReplayAdd("ord-b", 0, 0, 0, "", NULL, 0) && !Mods_ReplayAdd("ord-a", 0, 0, 0, "", NULL, 0));
    assert(Mods_ReplaySetting("mod.data-mod.rate", 77));                  /* the manifest allows 0 to 5: played as it was */
    assert(!Mods_ReplaySetting("mod.data-mod.rate", 3));                  /* a repeated key: the first stands */
    assert(Mods_ReplaySetting("mod.data-mod.order", 0));
    assert(!Mods_ReplaySetting("mod.look-audio.x", 1) == !here);        /* a look-only mod's, from boot: the player's */
    assert(!Mods_ReplaySetting("mod.nobody.level", 1) && !Mods_ReplaySetting("data-mod.level", 1));
    Mods_Load();
    /* Look-only, by the rule: nothing in the manifest but metadata and the presentation keys. */
    assert(Mods_LookOnly(find("look-audio")) && Mods_LookOnly(find("look-meta")) && Mods_LookOnly(find("not-in-replay")));
    assert(!Mods_LookOnly(find("texture-pack")) && !Mods_LookOnly(find("image-assets")));
    assert(Mods_ReplayDataOptOut(find("look-meta")) && !Mods_ReplayDataOptOut(find("look-audio")) && !Mods_ReplayDataOptOut(find("data-mod")));
    assert(!Mods_ReplayDataOptOut(-1) && !Mods_ReplayDataReadCount(-1) && !Mods_ReplayDataReadAt(-1, 0) && !Mods_ReplayDataReadOverflow(-1));
    assert(!Mods_ReplayDataReadCount(find("data-mod")) && !Mods_ReplayDataReadAt(find("data-mod"), 0) &&
           !Mods_ReplayDataReadOverflow(find("data-mod")));   /* a data mod has no code to open a file */
    /* What host_open_data tells the record of a mod's reads (Mods_ReplayDataNoteOpen: a data mod has no code to open files). */
    {
        char real[1024], folder[1024];
        const int mod = find("data-mod");
        const ModsDataRead *read;
        unsigned i;
        snprintf(folder, sizeof(folder), "%s/note-open", root);
        make_dir("note-open");
        snprintf(real, sizeof(real), "%s/a.ini", folder);
        write_text("note-open/a.ini", "abc");
        assert(mod >= 0 && !Mods_ReplayDataReadCount(mod));
        /* looked for and not found: a record of "not there" */
        Mods_ReplayDataNoteOpen(mod, "none.ini", "/no/such/none.ini", "r", 0);
        assert(Mods_ReplayDataReadCount(mod) == 1 && (read = Mods_ReplayDataReadAt(mod, 0)) != NULL && !strcmp(read->name, "none.ini") &&
               read->size == -1);
        /* read: what the file is; read again: the record is replaced */
        Mods_ReplayDataNoteOpen(mod, "a.ini", real, "r", 1);
        assert(Mods_ReplayDataReadCount(mod) == 2 && (read = Mods_ReplayDataReadAt(mod, 1)) != NULL && read->size == 3);
        write_text("note-open/a.ini", "abcdef");
        Mods_ReplayDataNoteOpen(mod, "a.ini", real, "rb", 1);
        assert(Mods_ReplayDataReadCount(mod) == 2 && Mods_ReplayDataReadAt(mod, 1)->size == 6);
        /* read, then gone (the player deleted it) and a re-read fails: what it read stays, so F8 sees the file gone */
        Mods_ReplayDataNoteOpen(mod, "a.ini", "/no/such/a.ini", "r", 0);
        assert(Mods_ReplayDataReadCount(mod) == 2 && Mods_ReplayDataReadAt(mod, 1)->size == 6);
        /* a failed write-open changes nothing; a successful one, "w" or "r+", clears the record; the failed read after it is a new one */
        Mods_ReplayDataNoteOpen(mod, "a.ini", real, "w", 0);
        assert(Mods_ReplayDataReadCount(mod) == 2);
        Mods_ReplayDataNoteOpen(mod, "a.ini", real, "r+", 1);
        assert(Mods_ReplayDataReadCount(mod) == 1 && !strcmp(Mods_ReplayDataReadAt(mod, 0)->name, "none.ini"));
        Mods_ReplayDataNoteOpen(mod, "none.ini", "/no/such/none.ini", "w", 1);   /* it made the file it looked for: its own now */
        assert(Mods_ReplayDataReadCount(mod) == 0);
        /* names in other letters: one record where the file system says so, two elsewhere */
        Mods_ReplayDataNoteOpen(mod, "Config.ini", real, "r", 1);
        Mods_ReplayDataNoteOpen(mod, "config.ini", real, "r", 1);
#if defined(_WIN32) || defined(__APPLE__)
        assert(Mods_ReplayDataReadCount(mod) == 1);
        Mods_ReplayDataNoteOpen(mod, "CONFIG.INI", real, "w", 1);
        assert(Mods_ReplayDataReadCount(mod) == 0);
#else
        assert(Mods_ReplayDataReadCount(mod) == 2);
#endif
        /* a nested name is not kept (a folder inside is not copied); too many files is an overflow */
        Mods_ReplayDataNoteOpen(mod, "sub/x.ini", real, "r", 1);
        for (i = 0; i < 70; i++) {
            char name[32];
            snprintf(name, sizeof(name), "f%02u.ini", i);
            Mods_ReplayDataNoteOpen(mod, name, "/no/such", "r", 0);
        }
        assert(Mods_ReplayDataReadCount(mod) <= 64 && Mods_ReplayDataReadOverflow(mod));
    }
    assert(!Mods_LookOnly(find("data-mod")) && !Mods_LookOnly(find("roster")) && !Mods_LookOnly(find("unknown-key")));
    /* On: the mod the replay names. Off: the player's own other data mod, the roster and the unknown key. */
    assert(Mods_Active(find("data-mod")) && !Mods_Active(find("other-data")));
    assert(!Mods_Active(find("roster")) && !Mods_Active(find("unknown-key")));
    /* Look-only: from boot as the player has it; from a state, as the replay has it (named: on, not named: off). */
    assert(Mods_Active(find("look-audio")));
    assert(Mods_Active(find("look-meta")) == here);
    assert(Mods_Active(find("not-in-replay")) == !here);
    /* A mod that is on and has data or code has the replay's options and no others, whatever turned it on: the file
     * that called it look-only, or a variable. What it writes stays the replay's. */
    assert(Mods_Active(find("liar")) && Mods_Active(find("env-on")) && !Mods_Active(find("broken-look")));
    assert(Settings_GetNamed("mod.liar.mine", -1) == -1 && Settings_GetNamed("mod.env-on.mine", -1) == -1);
    Settings_SetNamed("mod.liar.token", 5);
    Settings_SetNamed("mod.env-on.token", 6);
    assert(Settings_GetNamed("mod.liar.token", -1) == 5 && Settings_GetStoredNamed("mod.liar.token", -1) == -1 &&
           Settings_GetStoredNamed("mod.env-on.token", -1) == -1 && Settings_GetStoredNamed("mod.liar.mine", -1) == 3);
    /* A texture pack counts: the replay names it, so it is on; the images' mod it does not name, off. */
    assert(Mods_Active(find("texture-pack")) && !Mods_Active(find("image-assets")));
    /* The replay's options, not the player's; the player's own are not seen, but another mod's are. */
    assert(Settings_GetNamed("mod.data-mod.level", -1) == 2 && Mods_Setting("data-mod", "level", -5) == 2);
    /* A value the manifest does not allow is played as the recording had it: the recorded game ran with it. */
    assert(Settings_GetNamed("mod.data-mod.rate", -1) == 77 && Mods_Setting("data-mod", "rate", -5) == 77);
    /* Equal ranks load in the replay's order, not the folders': zzz-second was listed first. */
    assert(Mods_Active(find("aaa-first")) && Mods_Active(find("zzz-second")));
    assert(Mods_Sequence(find("zzz-second")) < Mods_Sequence(find("aaa-first")));
    assert(Mods_ReplayPosition(find("zzz-second")) < Mods_ReplayPosition(find("aaa-first")));
    assert(Settings_GetNamed("mod.data-mod.mine", -1) == -1 && Settings_GetNamed("mod.data-mod.order", -1) == 0);
    assert(Settings_GetNamed("mod.other-data", -1) == 0 && Settings_GetNamed("mod.data-mod", -1) == 1);
    assert(Settings_GetStoredNamed("mod.data-mod", -1) == 0 && Settings_GetStoredNamed("mod.data-mod.level", -1) == 9);
    /* A mod's own write goes into the replay's copy. */
    Settings_SetNamed("mod.data-mod.token", 7);
    assert(Settings_GetNamed("mod.data-mod.token", -1) == 7 && Settings_GetStoredNamed("mod.data-mod.token", -1) == -1);
    /* The player's file is as it was: a save, then the bytes. */
    assert(Settings_Save());
    slurp(path, after, sizeof(after));
    assert(!strcmp(before, after) && !strstr(after, "token"));
    /* What differs from the recording: a mod that is not here and one with another hash, and from a state the mods
     * that are on and the replay does not name; a look-only mod from boot is not counted. */
    /* The hash of data-mod, the mod that is not installed, the variable's mod, the code that is not the recorded one (the
     * target is ours), the order of ord-a and ord-b, the four entries the file made up that were left out. */
    assert(Mods_ReplayDifferences(lines, sizeof(lines)) == (here ? 7 : 6));
    assert(strstr(lines, "its code is not the recorded one (0000abcd, here 00000000)"));
    assert(!strstr(lines, "mod code-other"));
    assert(strstr(lines, "mods loaded in another order: ord-a before ord-b, recorded the other way round"));
    assert(!strstr(lines, "zzz-second before") && !strstr(lines, "which it does not allow"));
    assert(strstr(lines, "4 entries of the file were left out"));
    assert(strstr(lines, "mod env-on: on here, not in the recording"));
    /* A mod that does not load is not compared as a look-only one from boot; from a state it is a difference. */
    assert(!!strstr(lines, "mod broken-look") == here);
    assert(strstr(lines, "mod gone-mod 2.5: recorded, not installed here") && strstr(lines, "mod data-mod: recorded 00001234 1.0 beta, here "));
    /* The mods it turned on or off against the player's own choice: the data mod, the other data mod, the roster
     * and the unknown key, and the one the player had off: the texture pack stays on, the image assets were off; from
     * a state also the look-only mods that differ (the other one the player had on, the one it had off). */
    assert(Mods_ReplayChanged() == (here ? 15 : 13));
    /* The identity of a mod is the same each time, and not another mod's. */
    assert(Mods_ReplayHash(find("data-mod")) == DATA_MOD_HASH);   /* made apart, in a run of its own: hash_json of the manifest, the options */
    assert(Mods_ReplayHash(find("data-mod")) != Mods_ReplayHash(find("other-data")));
    assert(Mods_ReplayHash(find("look-audio")) != Mods_ReplayHash(find("look-meta")));
    /* The recording's own lines: each active mod, in the order it was put in place. */
    {
        char set[1024], options[1024];
        assert(Mods_ReplaySetLine(set, sizeof(set)) < sizeof(set) && strstr(set, "data-mod=") && strstr(set, "/data/1.0%20beta"));
        assert(strstr(set, "look-audio=") && strstr(set, "/look/"));
        assert(Mods_ReplaySettingsLine(options, sizeof(options)) < sizeof(options) && strstr(options, "mod.data-mod.order=0") &&
               strstr(options, "mod.data-mod.level=2") && strstr(options, "mod.data-mod.token=7"));
    }
    /* No mod can be changed while the replay's are held, and nothing is written. */
    for (i = 0; i < Mods_Count(); i++) enabled[i] = Mods_Active(i);
    enabled[find("other-data")] = 1;
    assert(!Mods_Apply(enabled, error, sizeof(error)) && strstr(error, "Mods cannot change while a replay plays"));
    Mods_SetEnabled(find("other-data"), 1);
    assert(!Mods_Active(find("other-data")) && !Mods_OptionSet(find("data-mod"), 0, 5));
    assert(!Mods_ProfileSave("replay-test") && strstr(Mods_ProfileSaveError(), "Mods cannot change"));
    /* After the play stops with the game going on, the mods are still the replay's, and the refusal says what to do. */
    Mods_ReplayOver();
    assert(!Mods_Apply(enabled, error, sizeof(error)) && strstr(error, "restart the game first") &&
           !strstr(error, "while a replay plays"));
    /* A reload of the settings (Game > Reload settings) says the same again. */
    Settings_Load();
    Mods_Load();
    assert(Mods_Active(find("data-mod")) && !Mods_Active(find("other-data")) && Settings_GetNamed("mod.data-mod.level", -1) == 2);
    assert(Settings_Save());
    slurp(path, after, sizeof(after));
    assert(!strcmp(before, after));
    {   /* Where a save, a memory card and a mod's data go while the replay's mods are held, which is also after the play
         * stops with the game going on: the replay's own copy, never the player's folders. */
        char progress[1024], data[1024], out[1024];
        snprintf(progress, sizeof(progress), "%s/playing/progress", root);
        snprintf(data, sizeof(data), "%s/playing", root);
        Paths_SetProgressDir(progress);
        Paths_SetModDataDir(data);
        assert(!Paths_User(out, sizeof(out), "saves/slot01.sav") && strstr(out, "playing/progress/saves/slot01.sav"));
        assert(!Paths_User(out, sizeof(out), "memcard1.mcd") && strstr(out, "playing/progress/memcard1.mcd"));
        assert(!Paths_User(out, sizeof(out), "decks/ABCD.txt") && strstr(out, "playing/progress/decks/"));
        assert(!Paths_User(out, sizeof(out), "mod-data/data-mod/a.ini") && strstr(out, "playing/mod-data/data-mod/a.ini"));
        assert(!Paths_User(out, sizeof(out), "settings.txt") && !strstr(out, "playing"));
        assert(!Paths_User(out, sizeof(out), "mods/x") && !strstr(out, "playing"));
        Paths_SetProgressDir(NULL);
        Paths_SetModDataDir(NULL);
        assert(!Paths_User(out, sizeof(out), "mod-data/data-mod/a.ini") && !strstr(out, "playing"));
    }
    printf("mods replay (%s): ok\n", here ? "from a state" : "from boot");
    return 0;
}
