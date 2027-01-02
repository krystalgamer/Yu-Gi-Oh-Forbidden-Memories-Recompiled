/* A mod that reads a key of the other mods' manifests ("on_for", mods.c turn_on_for_others): on where one of them has it, unless
 * the player chose, with nothing of that stored; told from the player's choice by its "on_for_others" setting, which a recording
 * holds; and what its script reads and says (yfm.manifests, yfm.note).
 * In a modpack every mod is on, which is the pack's doing: the same as if the others had turned it on, unless none has the key.
 *   mods_on_for_test CASE   each a start of its own */
#define main original_mods_test
#include "mods_test.c"
#undef main

static void mod(const char *id, const char *rest)
{
    char path[128], manifest[1024];
    snprintf(path, sizeof(path), "mods/%s", id);
    make_dir(path);
    snprintf(path, sizeof(path), "mods/%s/mod.json", id);
    snprintf(manifest, sizeof(manifest), "{\"id\":\"%s\",\"name\":\"%s\",%s}", id, id, rest);
    write_text(path, manifest);
}

static int stored(const char *key) { return Settings_GetStoredNamed(key, -1); }
static int told(void) { return Mods_Setting("reader", "on_for_others", 0); }

#define READER "{\"id\":\"reader\",\"name\":\"reader\",\"on_for\":\"ai_levels\",\"settings\":[{\"key\":\"others\",\"default\":0,\"max\":2}]}"
static void packed(const char *folder, const char *text, char hex[65])
{
    char file[256], path[1300];
    snprintf(file, sizeof(file), "modpacks/Pack/%s/mod.json", folder);
    write_text(file, text);
    snprintf(path, sizeof(path), "%s/%s", root, file);
    assert(Mods_Sha256File(path, hex));
}

#define NO_LEVELS "{\"id\":\"levels\",\"name\":\"levels\"}"
static void pack_files(int locked, const char *second)
{
    char reader[65], levels[65], other[65], json[2048];
    packed("one", READER, reader);
    packed("two", second, levels);
    packed("three", "{\"id\":\"other\",\"name\":\"other\"}", other);
    snprintf(json, sizeof(json),
             "{\"name\":\"Pack\",\"locked\":%s,\"mods\":[{\"id\":\"reader\",\"folder\":\"one\",\"settings\":{\"others\":1}},"
             "{\"id\":\"levels\",\"folder\":\"two\"},{\"id\":\"other\",\"folder\":\"three\"}],"
             "\"files\":{\"one/mod.json\":\"%s\",\"two/mod.json\":\"%s\",\"three/mod.json\":\"%s\"}}",
             locked ? "true" : "false", reader, levels, other);
    write_text("modpacks/Pack/modpack.json", json);
}

/* A pack of the reader and two more, in a user directory whose player has the reader on. */
static int pack(const char *way)
{
    const int locked = !strcmp(way, "pack_locked"), bare = !strcmp(way, "pack_bare"), again = !strcmp(way, "pack_again");
    char path[1024], error[200];
    int enabled[MODS_MAX] = {0}, i;
    make_dir("modpacks");
    make_dir("modpacks/Pack");
    make_dir("modpacks/Pack/one");
    make_dir("modpacks/Pack/two");
    make_dir("modpacks/Pack/three");
    pack_files(locked, bare ? NO_LEVELS : "{\"id\":\"levels\",\"name\":\"levels\",\"ai_levels\":{\"Simon\":\"easy\"}}");
    write_text("modpacks/selected.txt", "Pack");
    assert(!setenv("MEMORIES_USER_DIR", root, 1));
    snprintf(path, sizeof(path), "%s/none", root);
    assert(!setenv("MEMORIES_PROGRAM_DIR", path, 1));
    snprintf(path, sizeof(path), "%s/settings", root);
    assert(!setenv("MEMORIES_SETTINGS", path, 1));
    unsetenv("MEMORIES_MODS_DIR");
    /* A later launch of the pack reads what its first one saved, here with what the player chose since. */
    if (again) write_text("modpacks/Pack/.settings-applied", "");
    write_text("settings", "mod.reader=1\nmod.other=0\n");
    Settings_Load();
    Mods_Load();
    assert(!strcmp(Mods_ModpackLaunched(), "Pack") && Mods_Count() == 3 && Mods_Enabled(find("reader")) && Mods_Enabled(find("levels")));
    if (again) {
        assert(!told() && stored("mod.reader") == 1);   /* the player turned it off and on again: theirs */
        return 0;
    }
    assert(Mods_Enabled(find("other")) && stored("mod.other") == 1 && stored("mod.reader") == -1);
    assert(told() == !bare && Mods_Setting("reader", "others", 0) == 1);   /* and the pack's own word for everybody */
    /* One more start on what was saved, and what the player says from then on. */
    Settings_Load();
    Mods_Load();
    assert(Mods_Enabled(find("reader")) && told() == !bare && stored("mod.reader") == -1);
    for (i = 0; i < Mods_Count(); i++) enabled[i] = Mods_Enabled(i);
    enabled[find("levels")] = 0;
    assert(Mods_Apply(enabled, error, sizeof(error)) && Mods_Enabled(find("reader")) && told() == !bare);
    if (locked) return 0;
    /* The next start with that one off: its key still says what the pack is for. */
    assert(Settings_Save());
    Settings_Load();
    Mods_Load();
    assert(Mods_Enabled(find("reader")) && !Mods_Enabled(find("levels")) && told() == !bare);
    if (!bare) {   /* its key taken out while the game runs: the reader is for everybody then, and stays on */
        write_text("modpacks/Pack/two/mod.json", NO_LEVELS);
        if (!Mods_RereadCards(find("levels"), error, sizeof(error))) fprintf(stderr, "%s\n", error), abort();
        Mods_Load();
        assert(Mods_Enabled(find("reader")) && !told());
    }
    Mods_SetEnabled(find("reader"), 0);
    Settings_Load();   /* the one just set is not saved */
    Settings_SetStoredNamed("mod.reader", 0);
    Mods_Load();
    assert(!Mods_Enabled(find("reader")) && !told());
    return 0;
}

int main(int argc, char **argv)
{
    const char *const way = argc > 1 ? argv[1] : "";
    const int asked = !strcmp(way, "asked"), nobody = !strcmp(way, "nobody"), off = !strcmp(way, "off"), own = !strcmp(way, "own"),
              variable = !strcmp(way, "variable"), replay = !strcmp(way, "replay"), file = !strcmp(way, "file"), live = !strcmp(way, "live");
    char path[1024], line[4096], error[200];
    int reader, enabled[MODS_MAX] = {0}, i;
    assert(asked + nobody + off + own + variable + replay + file + live == !!strncmp(way, "pack", 4));
    assert(scratch_dir(root, sizeof(root), "memories-on-for"));
    if (!strncmp(way, "pack", 4)) {
        pack(way);
        printf("mods on for others (%s): ok\n", way);
        return 0;
    }
    make_dir("mods");
    mod("reader", "\"on_for\":\"ai_levels\",\"script\":\"main.lua\",\"settings\":[{\"key\":\"power\",\"default\":3,\"min\":0,\"max\":9}]");
    write_text("mods/reader/main.lua",
               "function frame()\n"
               "  local all, said = yfm.manifests('ai_levels'), {}\n"
               "  for _, one in ipairs(all) do\n"
               "    said[#said + 1] = one.id\n"
               "    if one.id == 'zeta' then\n"
               "      local v = one.value\n"
               "      assert(v.Simon == 'easy' and v.Teana.level == 40 and v.Teana.effects == false and v.list[1] == 1 and v.list[2][1] == 'x')\n"
               "      assert(v.nothing == nil and v.twice == 1)\n"
               "      yfm.note('one line', one.id)\n"
               "    end\n"
               "  end\n"
               "  assert(#yfm.manifests('none') == 0 and yfm.manifests('name')[1].value ~= nil and not pcall(yfm.manifests))\n"
               "  yfm.note('read ' .. table.concat(said, ' '))\n"
               "end\n");
    /* In load order, not the folders': the second goes first. One that is off and one whose key is empty are none. */
    mod("alpha", "\"enabled\":true,\"priority\":5,\"ai_levels\":{\"all\":\"hard\"}");
    mod("zeta", "\"enabled\":true,\"ai_levels\":{\"Simon\":\"easy\",\"Teana\":{\"level\":40,\"effects\":false},\"list\":[1,[\"x\"]],"
                "\"nothing\":null,\"twice\":1,\"twice\":2}");
    mod("away", "\"ai_levels\":{\"all\":\"easy\"}");
    mod("empty", "\"enabled\":true,\"ai_levels\":{}");
    snprintf(path, sizeof(path), "%s/mods", root);
    assert(!setenv("MEMORIES_MODS_DIR", path, 1));
    assert(!setenv("MEMORIES_USER_DIR", root, 1));
    snprintf(path, sizeof(path), "%s/settings", root);
    assert(!setenv("MEMORIES_SETTINGS", path, 1));
    if (live) write_text("mods/alpha/mod.json", "{\"id\":\"alpha\",\"name\":\"alpha\",\"enabled\":true}");
    write_text("settings", nobody || live ? (live ? "mod.zeta=0\n" : "mod.alpha=0\nmod.zeta=0\n") : off ? "mod.reader=0\n" : own ? "mod.reader=1\n" :
               file ? "mod.reader=1\nmod.reader.on_for_others=1\n" : "");   /* what tools/pc/replay.py makes of a recording */
    if (variable) assert(!setenv("MEMORIES_MOD_READER", "0", 1));
    Settings_Load();
    if (replay) {   /* a play of a recording that a mod's levels turned it on in, on a machine whose player had it off */
        Mods_ReplayBegin(0);
        assert(!Mods_ReplayAdd("reader", 0, 0, 0, "", NULL, 0) && !Mods_ReplayAdd("zeta", 0, 0, 0, "", NULL, 0));
        assert(Mods_ReplaySetting("mod.reader.on_for_others", 1));
    }
    Mods_Load();
    reader = find("reader");
    for (i = 0; i < Mods_Count(); i++) assert(!Mods_Failed(i) && !strstr(Mods_Status(i), "unknown key"));
    assert(!Mods_LookOnly(find("zeta")) && Mods_RequiresRestart(find("zeta")) && !Mods_RequiresRestart(find("empty")));
    if (live) {   /* the editor's Save puts the first level of all in a mod that is on, and takes it out again */
        static const char *const texts[] = {"{\"id\":\"alpha\",\"name\":\"alpha\",\"enabled\":true,\"ai_levels\":{\"all\":\"hard\"}}",
                                            "{\"id\":\"alpha\",\"name\":\"alpha\",\"enabled\":true}"};
        assert(!Mods_Active(reader) && !told());
        for (i = 0; i < 2; i++) {
            write_text("mods/alpha/mod.json", texts[i]);
            if (!Mods_RereadCards(find("alpha"), error, sizeof(error))) fprintf(stderr, "%s\n", error), abort();
            Mods_OnForRefresh();
            assert(Mods_Active(reader) == !i && Mods_Enabled(reader) == !i && told() == !i && stored("mod.reader") == -1);
            if (i) break;
            Mods_DrawFrame();
            assert(strstr(Mods_Status(reader), "read alpha empty"));
        }
        printf("mods on for others (live): ok\n");
        return 0;
    }
    if (nobody || off || variable) {
        assert(!Mods_Enabled(reader) && !Mods_Active(reader) && !told());
        assert(stored("mod.reader") == (off ? 0 : -1));
        printf("mods on for others (%s): ok\n", way);
        return 0;
    }
    assert(Mods_Enabled(reader) && Mods_Active(reader));
    if (file) {
        assert(told());
        printf("mods on for others (file): ok\n");
        return 0;
    }
    assert(told() == !own && stored("mod.reader.on_for_others") == -1 && stored("mod.reader") == (own ? 1 : -1));
    /* A recording says which it was. */
    assert(Mods_ReplaySettingsLine(line, sizeof(line)) < sizeof(line) && strstr(line, "mod.reader.power=3"));
    assert(!!strstr(line, " mod.reader.on_for_others=1") == !own);
    Mods_DrawFrame();
    Mods_DrawFrame();
    assert(!strcmp(Mods_Status(reader), replay ? "read zeta" : "read empty zeta alpha") && strstr(Mods_Status(find("zeta")), "one line"));
    if (replay) {
        printf("mods on for others (replay): ok\n");
        return 0;
    }
    /* A change of another mod in the window, and a save, make no choice of it; nor does a reload of the settings. */
    for (i = 0; i < Mods_Count(); i++) enabled[i] = Mods_Enabled(i);
    enabled[find("empty")] = 0;
    assert(Mods_Apply(enabled, error, sizeof(error)) && Settings_Save());
    Mods_DrawFrame();
    assert(strstr(Mods_Status(reader), "read zeta alpha"));   /* the one turned off is none from then on */
    Settings_Load();
    Mods_Load();
    assert(Mods_Active(reader) && told() == !own && stored("mod.reader") == (own ? 1 : -1) && stored("mod.reader.on_for_others") == -1);
    /* Off and on again in the window: the player's own from then on. */
    enabled[reader] = 0;
    assert(Mods_Apply(enabled, error, sizeof(error)) && !Mods_Active(reader) && stored("mod.reader") == 0 && !told());
    Settings_Load();
    Mods_Load();
    assert(!Mods_Active(reader) && !told());
    enabled[reader] = 1;
    assert(Mods_Apply(enabled, error, sizeof(error)) && Mods_Active(reader) && stored("mod.reader") == 1 && !told());
    printf("mods on for others (%s): ok\n", way);
    return 0;
}
