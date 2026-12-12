/* The saves transfer (src/pc/saves/save_transfer.h) on made-up files: what an export holds, what an import
 * refuses, and its start: cut at every step and finished by the next one, with the old progress whole in the
 * backup. */
#define _POSIX_C_SOURCE 200809L
#include "pc/compat/posix.h"
#include "pc/guest/sha256.h"
#include "pc/mods/import.h"
#include "pc/platform/paths.h"
#include "pc/saves/save_transfer.h"
#include "scratch.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#undef assert   /* kept in a Release build */
#define assert(what)                                                                  \
    do {                                                                              \
        if (!(what)) {                                                                \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #what);        \
            exit(1);                                                                  \
        }                                                                             \
    } while (0)

static char root[SCRATCH_MAX], why[600], summary[400], text[800], mods[1000];

/* "<root>/<name>", in one of a few buffers. */
static const char *at(const char *name)
{
    static char paths[8][1200];
    static int next;
    char *path = paths[next++ % 8];
    snprintf(path, sizeof(paths[0]), "%s/%s", root, name);
    return path;
}

static void put(const char *name, const void *data, size_t size)
{
    char folder[1200];
    FILE *file;
    snprintf(folder, sizeof(folder), "%s", at(name));
    *strrchr(folder, '/') = '\0';
    Paths_MakeDirs(folder);
    file = fopen(at(name), "wb");
    assert(file);
    assert(fwrite(data, 1, size, file) == size);
    assert(!fclose(file));
}

static void put_text(const char *name, const char *data) { put(name, data, strlen(data)); }

static int has(const char *name, const char *data)
{
    char read[300];
    size_t got;
    FILE *file = fopen(at(name), "rb");
    if (!file) return 0;
    got = fread(read, 1, sizeof(read) - 1, file);
    fclose(file);
    read[got] = '\0';
    return !data || !strcmp(read, data);
}

static int there(const char *name)
{
    struct stat info;
    return !stat(at(name), &info);
}

/* A slot file: sound when the state's last byte is 0x5A (the game's own check is SaveData_ValidateIntegrity). */
static int sound(unsigned char *state) { return state[0x67F] == 0x5A; }
static void put_slot(const char *name, const char *player, int good)
{
    static unsigned char image[0x2000];
    int i;
    memset(image, 0, sizeof(image));
    for (i = 0; player[i]; i++) {   /* full-width letters, as the game writes them */
        unsigned code = 0x8260 + (unsigned)(player[i] - 'A');
        image[0x200 + 0x40C + 2 * i] = (unsigned char)code;
        image[0x200 + 0x40D + 2 * i] = (unsigned char)(code >> 8);
    }
    image[0x200 + 0x67F] = good ? 0x5A : 0;
    put(name, image, sizeof(image));
}

static int count(const char *folder)
{
    DIR *directory = opendir(at(folder));
    struct dirent *item;
    int n = 0;
    if (!directory) return 0;
    while ((item = readdir(directory)) != NULL) n += item->d_name[0] != '.';
    closedir(directory);
    return n;
}

/* The one backup of `user`, and a file in it. */
static const char *in_backup(const char *user, const char *name)
{
    static char path[900];
    char folder[300], found[100] = "";
    DIR *directory;
    struct dirent *item;
    snprintf(folder, sizeof(folder), "%s/backups", user);
    directory = opendir(at(folder));
    assert(directory);
    while ((item = readdir(directory)) != NULL)
        if (item->d_name[0] != '.') snprintf(found, sizeof(found), "%.99s", item->d_name);
    closedir(directory);
    snprintf(path, sizeof(path), "%s/%s/%s", folder, found, name);
    return path;
}

static void remove_tree(const char *name) { Mods_ImportRemoveTree(at(name)); }

/* --- moves that fail, or that the process does not live to see --- */

static int moves, cut_at, fail_at, fail_with;
static int hook(const char *from, const char *to)
{
    (void)from;
    (void)to;
    moves++;
    if (cut_at && moves == cut_at) return -1;
    return fail_at && moves == fail_at ? fail_with : 0;
}
static void hooks(int cut, int fail, int with)
{
    moves = 0;
    cut_at = cut;
    fail_at = fail;
    fail_with = with;
    SaveTransfer_TestMove = hook;
}

/* --- the two players --- */

static void old_player(const char *user)
{
    char name[300];
#define OLD(path, data) (snprintf(name, sizeof(name), "%s/" path, user), put_text(name, data))
    snprintf(name, sizeof(name), "%s/saves/slot01.sav", user);
    put_slot(name, "OLD", 1);
    OLD("cards", "a file where the import has a folder");
    OLD("tower/1234.txt", "old tower");            /* the import has no tower/ */
    OLD("mod-data/alpha/notes.ini", "old alpha");
    OLD("mod-data/beta/kept.ini", "beta");         /* a mod the import does not name */
    OLD("settings.txt", "volume");
    OLD("states/slot1.state", "state");
}

static void new_player(const char *user)
{
    char name[300];
    snprintf(name, sizeof(name), "%s/saves/slot01.sav", user);
    put_slot(name, "YUGI", 1);
    snprintf(name, sizeof(name), "%s/saves/slot03.sav", user);
    put_slot(name, "KAIBA", 1);
    snprintf(name, sizeof(name), "%s/saves/slot04.sav", user);
    put_slot(name, "BROKEN", 0);                   /* damaged: it travels as it is */
    OLD("saves/.cards-imported", "");
    OLD("saves/slot05.sav.partial", "half");
    OLD("cards/0A0B.txt", "new cards");
    OLD("mod-data/alpha/notes.ini", "new alpha");
    OLD("mod-data/alpha/deep/er/my file.txt", "deep");
    OLD("mod-data/gamma_2/data.bin", "gamma");
    OLD("mod-data/not an id/x.txt", "x");          /* cannot go: said */
    OLD("settings.txt", "other volume");
    OLD("states/slot1.state", "other state");
}

static void check_new(const char *user)
{
    char name[300];
#define NEW(path, data) (snprintf(name, sizeof(name), "%s/" path, user), has(name, data))
#define GONE(path) (snprintf(name, sizeof(name), "%s/" path, user), !there(name))
    assert(NEW("saves/slot03.sav", NULL) && NEW("saves/slot04.sav", NULL) && NEW("saves/.cards-imported", ""));
    assert(NEW("cards/0A0B.txt", "new cards"));
    assert(GONE("tower"));
    assert(NEW("mod-data/alpha/notes.ini", "new alpha") && NEW("mod-data/alpha/deep/er/my file.txt", "deep"));
    assert(NEW("mod-data/gamma_2/data.bin", "gamma") && NEW("mod-data/beta/kept.ini", "beta"));
    assert(NEW("settings.txt", "volume") && NEW("states/slot1.state", "state"));
    assert(GONE("imports/pending.txt") && GONE("imports/staged"));
    snprintf(name, sizeof(name), "%s/backups", user);
    assert(count(name) == 1);
    assert(has(in_backup(user, "saves/slot01.sav"), NULL) && !there(in_backup(user, "saves/slot03.sav")));
    assert(has(in_backup(user, "cards"), "a file where the import has a folder"));
    assert(has(in_backup(user, "tower/1234.txt"), "old tower"));
    assert(has(in_backup(user, "mod-data/alpha/notes.ini"), "old alpha"));
    assert(!there(in_backup(user, "mod-data/beta")) && !there(in_backup(user, "settings.txt")));
}

static int prepare(const char *user, const char *file)
{
    why[0] = summary[0] = '\0';
    return SaveTransfer_Prepare(at(user), at(file), sound, summary, sizeof(summary), why, sizeof(why));
}

static void stage(const char *user, const char *file)
{
    if (!prepare(user, file)) fprintf(stderr, "not prepared: %s\n", why);
    assert(!why[0]);
    assert(SaveTransfer_Commit(at(user), why, sizeof(why)));
}

static int told(const char *part)
{
    assert(SaveTransfer_TakeNotice(text, sizeof(text), mods, sizeof(mods)));
    if (!strstr(text, part)) fprintf(stderr, "told: %s\n", text);
    return strstr(text, part) != NULL;
}

/* --- files made by hand --- */

/* A .yfmsaves of one entry: its manifest names `listed` with the hash of `hashed`. */
static void forge(const char *file, int format, const char *entry, const char *data, const char *listed,
                  const char *hashed)
{
    char manifest[900], hash[65];
    uint8_t digest[32];
    int i;
    ModsZipOut *zip = Mods_ZipCreate(at(file), why, sizeof(why));
    assert(zip);
    Sha256((const unsigned char *)hashed, strlen(hashed), digest);
    for (i = 0; i < 32; i++) snprintf(hash + 2 * i, 3, "%02x", digest[i]);
    snprintf(manifest, sizeof(manifest), "yfm-saves %d\r\nmods \r\nfile %s %u %s\r\n", format, hash,
             (unsigned)strlen(data), listed);
    if (entry) assert(Mods_ZipAddData(zip, entry, data, strlen(data), why, sizeof(why)));
    assert(Mods_ZipAddData(zip, "saves.txt", manifest, strlen(manifest), why, sizeof(why)));
    assert(Mods_ZipFinish(zip, why, sizeof(why)));
}

static void refused(const char *file, const char *part)
{
    assert(!prepare("victim", file));
    if (!strstr(why, part)) fprintf(stderr, "refused: %s\n", why);
    assert(strstr(why, part));
    assert(!there("victim/imports/staged") && !there("victim/imports/checking"));
    assert(has("victim/saves/slot01.sav", NULL) && has("victim/tower/1234.txt", "old tower"));
}

int main(void)
{
    char name[300];
    int steps, cut;
    scratch_dir(root, sizeof(root), "memories-save-transfer");

    /* Nothing saved: no file. */
    Paths_MakeDirs(at("empty"));
    assert(!SaveTransfer_Export(at("empty"), at("empty.yfmsaves"), "", why, sizeof(why)));
    assert(strstr(why, "no saved progress") && !there("empty.yfmsaves") && !there("empty.yfmsaves.partial"));

    new_player("new");
    assert(SaveTransfer_Export(at("new"), at("new.yfmsaves"), "alpha gamma_2", why, sizeof(why)));
    assert(strstr(why, "1 file of your mods could not go") && !there("new.yfmsaves.partial"));

    /* Checked and staged, and nothing of the player's touched before the start; then dropped. */
    old_player("victim");
    assert(prepare("victim", "new.yfmsaves"));
    assert(!strcmp(summary, "3 saves (YUGI, KAIBA)"));
    assert(has("victim/tower/1234.txt", "old tower") && there("victim/imports/staged/saves/slot03.sav"));
    assert(!there("victim/imports/staged/saves/slot05.sav.partial"));
    assert(!there("victim/imports/staged/mod-data/not an id") && !there("victim/imports/staged/settings.txt"));
    assert(!SaveTransfer_Apply(at("victim")));   /* not agreed to */
    SaveTransfer_Cancel(at("victim"));
    assert(!there("victim/imports/staged"));

    /* Refused, with nothing changed. */
    refused("nothing-there.yfmsaves", "Could not read");
    put_text("text.yfmsaves", "not a zip");
    assert(!prepare("victim", "text.yfmsaves") && why[0]);
    forge("future.yfmsaves", 2, "progress/saves/slot01.sav", "x", "progress/saves/slot01.sav", "x");
    refused("future.yfmsaves", "newer version");
    forge("hash.yfmsaves", 1, "progress/saves/slot01.sav", "x", "progress/saves/slot01.sav", "y");
    refused("hash.yfmsaves", "damaged");
    forge("unlisted.yfmsaves", 1, "progress/saves/slot01.sav", "x", "progress/saves/slot02.sav", "x");
    refused("unlisted.yfmsaves", "damaged");
    forge("missing.yfmsaves", 1, NULL, "x", "progress/saves/slot02.sav", "x");
    refused("missing.yfmsaves", "damaged");
    forge("settings.yfmsaves", 1, "progress/settings.txt", "x", "progress/settings.txt", "x");
    refused("settings.yfmsaves", "not saved progress");
    forge("outside.yfmsaves", 1, "settings.txt", "x", "settings.txt", "x");
    refused("outside.yfmsaves", "not saved progress");
    forge("loose.yfmsaves", 1, "progress/mod-data/x.txt", "x", "progress/mod-data/x.txt", "x");
    refused("loose.yfmsaves", "not saved progress");
    {
        ModsZipOut *zip = Mods_ZipCreate(at("mod.yfmsaves"), why, sizeof(why));
        assert(zip && Mods_ZipAddData(zip, "mod.json", "{}", 2, why, sizeof(why)) && Mods_ZipFinish(zip, why, sizeof(why)));
        refused("mod.yfmsaves", "not a saves file");
    }

    /* The start, whole, and how many steps it has. */
    stage("victim", "new.yfmsaves");
    assert(!prepare("victim", "new.yfmsaves") && strstr(why, "Another import waits"));
    hooks(0, 0, 0);
    assert(SaveTransfer_Apply(at("victim")) == 1);
    steps = moves;
    check_new("victim");
    assert(told("backups/saves-") && !strcmp(mods, "alpha gamma_2"));
    assert(!SaveTransfer_TakeNotice(text, sizeof(text), mods, sizeof(mods)));
    assert(!SaveTransfer_Apply(at("victim")));
    assert(steps > 8);

    /* The process ends before each step, once and twice running. */
    for (cut = 1; cut <= steps; cut++) {
        int again;
        for (again = 0; again < 2; again++) {
            snprintf(name, sizeof(name), "cut%d-%d", cut, again);
            old_player(name);
            stage(name, "new.yfmsaves");
            hooks(cut, 0, 0);
            assert(SaveTransfer_Apply(at(name)) == -2);
            if (again) {
                hooks(1, 0, 0);
                assert(SaveTransfer_Apply(at(name)) == -2);
            }
            hooks(0, 0, 0);
            assert(SaveTransfer_Apply(at(name)) == 1);
            snprintf(name, sizeof(name), "cut%d-%d", cut, again);
            check_new(name);
            assert(told("Your saves were imported"));
            remove_tree(name);
        }
    }

    /* A move that fails: at once, nothing has changed and the import is dropped; later, the next start goes on,
       and what was saved in between is in the backup too. */
    old_player("fail");
    stage("fail", "new.yfmsaves");
    hooks(0, 1, EIO);
    assert(SaveTransfer_Apply(at("fail")) == -1);
    assert(told("Your progress is as it was") && !mods[0]);
    assert(has("fail/tower/1234.txt", "old tower") && has("fail/saves/slot01.sav", NULL));
    assert(!there("fail/imports/pending.txt") && !count("fail/backups"));
    stage("fail", "new.yfmsaves");
    hooks(0, steps - 1, EIO);   /* the last move: all but tower/ is done */
    assert(SaveTransfer_Apply(at("fail")) == -1);
    assert(told("open it again to finish") && there("fail/imports/pending.txt"));
    hooks(0, 0, 0);
    assert(SaveTransfer_Apply(at("fail")) == 1);
    check_new("fail");
    assert(told("Your saves were imported"));

    old_player("between");
    stage("between", "new.yfmsaves");
    hooks(0, 2, EIO);   /* saves/ is out and the new one not in */
    assert(SaveTransfer_Apply(at("between")) == -1 && told("to finish") && !there("between/saves"));
    put_text("between/saves/slot07.sav", "played meanwhile");
    hooks(0, 0, 0);
    assert(SaveTransfer_Apply(at("between")) == 1 && told("imported"));
    check_new("between");
    assert(!there("between/saves/slot07.sav"));
    assert(has(in_backup("between", "saves-2/slot07.sav"), "played meanwhile"));

    /* The first names are new to the player, so nothing is in the backup when a later one fails: what is in place
       already makes it an import to finish, not one to drop. */
    put_text("later/tower/1234.txt", "old tower");
    stage("later", "new.yfmsaves");
    hooks(0, 5, EIO);   /* saves, cards and the two mod-data folders are in; tower/ does not move */
    assert(SaveTransfer_Apply(at("later")) == -1 && there("later/saves/slot03.sav") && has("later/tower/1234.txt", "old tower"));
    assert(told("open it again to finish") && there("later/imports/pending.txt"));
    hooks(0, 1, EIO);   /* and again: still not dropped */
    assert(SaveTransfer_Apply(at("later")) == -1 && told("to finish") && there("later/imports/pending.txt"));
    hooks(0, 0, 0);
    assert(SaveTransfer_Apply(at("later")) == 1 && told("backups/saves-"));
    assert(has(in_backup("later", "tower/1234.txt"), "old tower") && !there("later/tower") && has("later/cards/0A0B.txt", "new cards"));

    /* A folder that is not the game's own is renewed, then moved. */
    old_player("foreign");
    stage("foreign", "new.yfmsaves");
    hooks(0, 1, EACCES);
    assert(SaveTransfer_Apply(at("foreign")) == 1 && told("imported"));
    check_new("foreign");
    assert(there("foreign/saves.unwritable"));   /* the old one, kept */

    /* A marker without its saves moves nothing. */
    old_player("lost");
    stage("lost", "new.yfmsaves");
    remove_tree("lost/imports/staged");
    hooks(0, 0, 0);
    assert(SaveTransfer_Apply(at("lost")) == -1 && !moves);
    assert(told("not there any more"));
    assert(has("lost/tower/1234.txt", "old tower") && !there("lost/imports/pending.txt") && !count("lost/backups"));

    /* A player with nothing yet: no backup is made. */
    Paths_MakeDirs(at("fresh"));
    stage("fresh", "new.yfmsaves");
    assert(SaveTransfer_Apply(at("fresh")) == 1);
    assert(told("Your saves were imported.") && !strstr(text, "backups") && !count("fresh/backups"));
    assert(has("fresh/cards/0A0B.txt", "new cards"));

    /* The newest three stay, of the names the game gives; in a folder the player chose, all do. */
    old_player("keep");
    for (cut = 1; cut <= 5; cut++) {
        snprintf(name, sizeof(name), "keep/backups/saves-2020010%d-000000/x", cut);
        put_text(name, "x");
        snprintf(name, sizeof(name), "keep/exports/saves-2020010%d-000000.yfmsaves", cut);
        put_text(name, "x");
        snprintf(name, sizeof(name), "mine/saves-2020010%d-000000.yfmsaves", cut);
        put_text(name, "x");
    }
    put_text("keep/backups/my own/x", "x");
    put_text("keep/exports/my own.yfmsaves", "x");
    SaveTransfer_NewName(text, sizeof(text));
    snprintf(name, sizeof(name), "keep/exports/%.100s", text);
    assert(SaveTransfer_Export(at("keep"), at(name), "", why, sizeof(why)));
    assert(there(name) && count("keep/exports") == 4 && there("keep/exports/my own.yfmsaves"));
    assert(there("keep/exports/saves-20200105-000000.yfmsaves") && !there("keep/exports/saves-20200103-000000.yfmsaves"));
    snprintf(name, sizeof(name), "mine/%.100s", text);
    assert(SaveTransfer_Export(at("keep"), at(name), "", why, sizeof(why)) && count("mine") == 6);
    stage("keep", "new.yfmsaves");
    assert(SaveTransfer_Apply(at("keep")) == 1 && told("imported"));
    assert(count("keep/backups") == 4 && there("keep/backups/my own/x"));
    assert(there("keep/backups/saves-20200105-000000") && !there("keep/backups/saves-20200103-000000"));

    Mods_ImportRemoveTree(root);
    puts("save transfer: ok");
    return 0;
}
