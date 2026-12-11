/* A mod refused for lack of memory (mods.c, mod_budget.c): the game restarts once and
 * only when that is on the disk, the mod is off and says why, nothing else is held
 * up, and turning it on again lifts it. Mods_Load scans once, so each case is a process
 * of its own. */
#define main original_mods_test
#include "pc/compat/fs.h"
#include "mods_test.c"
#undef main
#include "pc/mods/mod_budget.h"

static int restarts;
static int fake_restart(void)
{
    restarts++;
    return 0;
}

static int mod_named(const char *id)
{
    for (int i = 0; i < Mods_Count(); i++)
        if (!strcmp(Mods_Id(i), id)) return i;
    assert(!"no such mod");
    return -1;
}

static void setup(const char *user)
{
    char path[1024];
    make_dir("mods");
    make_dir("mods/big");
    write_text("mods/big/mod.json", "{\"id\":\"big\",\"enabled\":true,\"fusions\":[{\"with\":[1,2],\"result\":3}]}");
    make_dir("mods/needs-big");
    write_text("mods/needs-big/mod.json", "{\"id\":\"needs-big\",\"enabled\":true,\"requires\":[\"big\"]}");
    make_dir("mods/small");
    write_text("mods/small/mod.json", "{\"id\":\"small\",\"enabled\":true}");
    snprintf(path, sizeof(path), "%s/mods", root);
    assert(!setenv("MEMORIES_MODS_DIR", path, 1));
    assert(!setenv("MEMORIES_USER_DIR", user, 1));
    snprintf(path, sizeof(path), "%s/settings", root);
    assert(!setenv("MEMORIES_SETTINGS", path, 1));
}

int main(int argc, char **argv)
{
    char listed[1024], error[256];
    int enabled[MODS_MAX] = {0};
    assert(argc == 2 && scratch_dir(root, sizeof(root), "memories-refused"));
    Mods_SetRestart(fake_restart, 7);
    if (!strcmp(argv[1], "budget")) {
        /* The mod too big stays off, and what needs it sets nothing aside. */
        setup(root);
        assert(!setenv("MEMORIES_MOD_BUDGET_MB", "1", 1));
        write_text("mods/big/mod.json", "{\"id\":\"big\",\"enabled\":true,\"pad\":\"");
        {
            char path[1024];
            FILE *file;
            snprintf(path, sizeof(path), "%s/mods/big/mod.json", root);
            assert((file = fopen(path, "ab")) != NULL);
            /* A quarter of it is over the megabyte the mods are given. */
            for (int i = 0; i < 110000; i++) assert(fputs("0123456789012345678901234567890123456789", file) >= 0);
            assert(fputs("\"}", file) >= 0 && !fclose(file));
        }
        Settings_Load();
        Mods_Load();
        assert(Mods_Refused(mod_named("big")) && !Mods_Active(mod_named("big")) && !Mods_Enabled(mod_named("big")));
        assert(strstr(Mods_Status(mod_named("big")), "too big") && !Mods_Failed(mod_named("big")));
        assert(!Mods_Active(mod_named("needs-big")) && Mods_Active(mod_named("small")));
        assert(!restarts);
        /* Neither stops another change; the setting of each stays on. */
        for (int i = 0; i < Mods_Count(); i++) enabled[i] = Mods_Enabled(i);
        assert(Mods_Validate(enabled, error, sizeof(error)));
        assert(Settings_GetNamed("mod.big", 1) == 1 && Settings_GetNamed("mod.needs-big", 1) == 1);
        /* Turned on again, the big one leaves what needs it refused and unticked: still nothing stops a change,
         * and ticking that one too lifts its refusal as well. */
        Mods_SetEnabled(mod_named("big"), 1);
        for (int i = 0; i < Mods_Count(); i++) enabled[i] = Mods_Enabled(i);
        assert(enabled[mod_named("big")] && !enabled[mod_named("needs-big")]);
        assert(Mods_Validate(enabled, error, sizeof(error)));
        Mods_SetEnabled(mod_named("needs-big"), 1);
        assert(!Mods_Refused(mod_named("needs-big")));
        for (int i = 0; i < Mods_Count(); i++) enabled[i] = Mods_Enabled(i);
        assert(Mods_Validate(enabled, error, sizeof(error)));
    } else if (!strcmp(argv[1], "replay-budget")) {
        /* A replay that names only the big one, which is too big at the scan; what needs it is on in the player's
         * settings. After the play (its settings laid off, the settings read again: Mods_Load once more) what
         * needs it is neither on nor in the way: the mods window's choice (Mods_Enabled) validates, and no
         * change is taken while the replay's mods are held. */
        char path[1024];
        FILE *file;
        setup(root);
        assert(!setenv("MEMORIES_MOD_BUDGET_MB", "1", 1));
        write_text("mods/big/mod.json", "{\"id\":\"big\",\"enabled\":true,\"pad\":\"");
        snprintf(path, sizeof(path), "%s/mods/big/mod.json", root);
        assert((file = fopen(path, "ab")) != NULL);
        for (int i = 0; i < 110000; i++) assert(fputs("0123456789012345678901234567890123456789", file) >= 0);
        assert(fputs("\"}", file) >= 0 && !fclose(file));
        Mods_ReplayBegin(0);
        assert(!Mods_ReplayAdd("big", 0, 0, 0, "1", NULL, 0));
        Settings_Load();
        Mods_Load();
        assert(Mods_Refused(mod_named("big")) && !Mods_Active(mod_named("big")));
        assert(!Mods_Active(mod_named("needs-big")) && !Mods_Enabled(mod_named("needs-big")));
        Mods_ReplayOver();
        Settings_DropOverrides();
        Settings_Load();
        Mods_Load();
        assert(!Mods_Active(mod_named("needs-big")) && !Mods_Enabled(mod_named("needs-big")));
        assert(!Mods_Active(mod_named("big")) && !Mods_Enabled(mod_named("big")));
        for (int i = 0; i < Mods_Count(); i++) enabled[i] = Mods_Enabled(i);
        assert(Mods_Validate(enabled, error, sizeof(error)));
        Mods_SetEnabled(mod_named("big"), 1);   /* held: nothing changes until the game restarts */
        assert(Mods_Refused(mod_named("big")) && !Mods_Enabled(mod_named("big")));
        snprintf(listed, sizeof(listed), "%s/refused-mods.txt", root);
        assert(access(listed, F_OK) != 0);
    } else if (!strcmp(argv[1], "restart")) {
        setup(root);
        Settings_Load();
        Mods_Load();
        assert(Mods_Active(mod_named("big")));
        /* The first time it restarts: the fake comes back, as a failed restart would. */
        assert(!Mods_RefusedInPlace());
        Mods_RefuseApplying("big", "not enough memory for its fusions");
        assert(restarts == 1 && !Mods_Active(mod_named("big")) && Mods_Refused(mod_named("big")));
        assert(Mods_RefusedInPlace() == 1);   /* the fake came back: on without it, which main.c is told */
        assert(strstr(Mods_Status(mod_named("big")), "not enough memory") && !Mods_Failed(mod_named("big")));
        /* A second one, with the restart still on the disk, does not. */
        Mods_RefuseApplying("small", "not enough memory for its fusions");
        assert(restarts == 1 && !Mods_Active(mod_named("small")));
        snprintf(listed, sizeof(listed), "%s/refused-mods.txt", root);
        assert(ModBudget_Restarted(listed));
        Mods_Applied();
        assert(!ModBudget_Restarted(listed));
        /* A refused mod stops no other change. */
        for (int i = 0; i < Mods_Count(); i++) enabled[i] = Mods_Enabled(i);
        assert(!enabled[mod_named("big")]);
        assert(Mods_Validate(enabled, error, sizeof(error)));
        /* Turned on again it is tried at the next start: the line goes. */
        {
            FILE *file;
            char text[2048] = "";
            Mods_SetEnabled(mod_named("big"), 1);
            assert(!Mods_Refused(mod_named("big")));
            assert((file = fopen(listed, "rb")) != NULL);
            text[fread(text, 1, sizeof(text) - 1, file)] = 0;
            fclose(file);
            assert(!strstr(text, "big\t") && strstr(text, "small\t"));
        }
    } else if (!strcmp(argv[1], "replay")) {
        /* A replay plays (Recorder_Prepare took its marker): a refusal never restarts, the mod
         * goes off in place, and the replay's differences say it is refused, not waiting. */
        char differences[1024];
        setup(root);
        Mods_ReplayBegin(0);
        assert(!Mods_ReplayAdd("big", 0, 0, 0, "1", NULL, 0));
        assert(!Mods_ReplayAdd("small", 0, 0, 0, "1", NULL, 0));
        Settings_Load();
        Mods_Load();
        assert(Mods_Active(mod_named("big")) && !Mods_ReplayDifferences(NULL, 0));
        Mods_RefuseApplying("big", "not enough memory for its fusions");
        assert(!restarts && !Mods_Active(mod_named("big")) && Mods_Refused(mod_named("big")));
        assert(Mods_RefusedInPlace() == 1);
        snprintf(listed, sizeof(listed), "%s/refused-mods.txt", root);
        assert(!ModBudget_Restarted(listed));
        /* Nothing written down: the player's own next start tries the mod as before. */
        assert(access(listed, F_OK) != 0);
        assert(Mods_ReplayDifferences(differences, sizeof(differences)) == 1);
        assert(strstr(differences, "mod big 1: recorded, here it is refused: not enough memory for its fusions"));
    } else if (!strcmp(argv[1], "unwritable")) {
        /* A full disk, a folder it may not write: no line, no restart, however often. */
        make_dir("refused-mods.txt.tmp");
        setup(root);
        Settings_Load();
        Mods_Load();
        Mods_RefuseApplying("big", "not enough memory for its fusions");
        Mods_RefuseApplying("small", "not enough memory for its fusions");
        assert(!restarts && !Mods_Active(mod_named("big")) && !Mods_Active(mod_named("small")));
        assert(Mods_Refused(mod_named("big")));
    } else {
        return 2;
    }
    printf("mods refused (%s): ok\n", argv[1]);
    return 0;
}
