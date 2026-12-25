/* The campaign map's patches of a mod after a Save in the in-game editor
 * (mods.c, Mods_RereadCards and Mods_ReapplyMapPatches): what the disc then
 * gives for the map's two tables, and Mods_DiscSignature, are those of a
 * game just started with the same files. Every case makes that comparison
 * with this program run again ("fresh"). */
#define _POSIX_C_SOURCE 200809L /* as mods_test.c, included below */
#include "pc/compat/fs.h"
#include "pc/mods/mods.h"
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WA_FILE "\\DATA\\WA_MRG.MRG;1"
#define WA_LBA 20000
#define OTHER_FILE "\\DATA\\OTHER.BIN;1"
#define OTHER_LBA 35000
#define OTHER_SIZE 4096u
#define TABLE_A (8153L * 2048 + 0x11A8)
#define TABLE_B (8311L * 2048 + 0x11A8)
#define TABLE_SIZE (16 * 66)

/* --- a disc of two files, in place of mods_test.c's ------ */

int Memories_DiscReadSectors(int lba, int sectors, void *out)
{
    unsigned char *bytes = out;
    int i;
    for (i = 0; i < sectors * 2048; i++) bytes[i] = (unsigned char)((lba + i / 2048) * 7 + i % 2048);
    return sectors;
}
int Memories_DiscSectorCount(void) { return 40000; }
int Memories_DiscOriginalFileInfo(const char *path, int *lba, unsigned *size)
{
    const int other = !strcmp(path, OTHER_FILE);
    if (!other && strcmp(path, WA_FILE)) return -1;
    if (lba) *lba = other ? OTHER_LBA : WA_LBA;
    if (size) *size = other ? OTHER_SIZE : 9000u * 2048u;
    return 0;
}
int Memories_DiscFileInfo(const char *path, int *lba, unsigned *size)
{
    int retail;
    if (Memories_DiscOriginalFileInfo(path, &retail, size)) return -1;
    if (lba) *lba = retail;
    Mods_DiscFileInfo(retail, lba, size);
    return 0;
}
int Memories_DiscFileStart(const char *path)
{
    int lba = -1;
    return Memories_DiscFileInfo(path, &lba, NULL) ? -1 : lba;
}

#define MODS_REAL_DISC
#define main original_mods_test
#include "mods_test.c"
#undef main

/* --- the mods ---------------------------------------------------------- */

typedef struct Seen { unsigned signature; unsigned char table[3][2048]; } Seen;
static const char *program;

/* One "data" entry of one run. */
static const char *run(long at, const char *bytes)
{
    static char text[4][160];
    static int next;
    char *out = text[next++ % 4];
    snprintf(out, sizeof(text[0]), "{\"file\":\"\\\\DATA\\\\WA_MRG.MRG;1\",\"patch\":[{\"at\":\"0x%lX\",\"bytes\":\"%s\"}]}", at, bytes);
    return out;
}

/* Mod `id`'s mod.json with up to two entries; none leaves "data" out. */
static void save(const char *id, const char *first, const char *second)
{
    char relative[64], text[600];
    snprintf(relative, sizeof(relative), "mods/%s/mod.json", id);
    snprintf(text, sizeof(text), "{\"id\":\"%s\",\"name\":\"%s\",\"version\":\"1.0\",\"enabled\":true%s%s%s%s%s}", id, id,
             first ? ",\"data\":[" : "", first ? first : "", second ? "," : "", second ? second : "", first ? "]" : "");
    write_text(relative, text);
}

static void start(void)
{
    char path[SCRATCH_MAX + 32];
    snprintf(path, sizeof(path), "%s/mods", root);
    assert(!setenv("MEMORIES_MODS_DIR", path, 1));
    assert(!setenv("MEMORIES_USER_DIR", root, 1));
    snprintf(path, sizeof(path), "%s/settings", root);
    assert(!setenv("MEMORIES_SETTINGS", path, 1));
    Settings_Load();
    Mods_Load();
    assert(Mods_Active(find("one")) && Mods_Active(find("two")) && Mods_Active(find("three")));
}

/* As the drive gives them: the disc's sector, then the mods' bytes over it. */
static Seen look(void)
{
    static const int sectors[3] = {WA_LBA + 8155, WA_LBA + 8313, OTHER_LBA};
    Seen seen;
    int i;
    memset(&seen, 0, sizeof(seen));
    seen.signature = Mods_DiscSignature();
    for (i = 0; i < 3; i++) {
        Memories_DiscReadSectors(sectors[i], 1, seen.table[i]);
        Mods_DiscSector(sectors[i], seen.table[i]);
    }
    return seen;
}
static int a(int offset) { return look().table[0][0x1A8 + offset]; }
static int b(int offset) { return look().table[1][0x1A8 + offset]; }

/* The running tables are those of a game that starts now. */
static void check(const char *name)
{
    char command[2 * SCRATCH_MAX + 1200], path[SCRATCH_MAX + 32];
    Seen here = look(), fresh;
    FILE *file;
#ifdef _WIN32
    snprintf(command, sizeof(command), "\"\"%s\" fresh \"%s\"\"", program, root); /* cmd takes one pair away */
#else
    snprintf(command, sizeof(command), "\"%s\" fresh \"%s\"", program, root);
#endif
    fflush(stdout);
    assert(!system(command));
    snprintf(path, sizeof(path), "%s/fresh.bin", root);
    file = fopen(path, "rb");
    assert(file);
    assert(fread(&fresh, sizeof(fresh), 1, file) == 1);
    fclose(file);
    if (fresh.signature != here.signature || memcmp(fresh.table, here.table, sizeof(fresh.table))) {
        printf("%s: not as a fresh start (signature %08X, fresh %08X)\n", name, here.signature, fresh.signature);
        exit(1);
    }
    printf("ok %s\n", name);
}

/* A Save the running game takes. */
static void taken(const char *id, const char *name)
{
    char why[300] = "";
    if (!Mods_RereadCards(find(id), why, sizeof(why))) {
        printf("%s: refused: %s\n", name, why);
        exit(1);
    }
    assert(Mods_ReapplyMapPatches(find(id)) == 1);
    check(name);
}

/* One it does not take: the reason is given and nothing moved. */
static void refused(const char *id, const char *name)
{
    char why[300] = "";
    Seen before = look(), after;
    if (Mods_RereadCards(find(id), why, sizeof(why)) || !why[0]) {
        printf("%s: taken\n", name);
        exit(1);
    }
    after = look();
    assert(!memcmp(&before, &after, sizeof(before)));
    printf("ok %s\n", name);
}

/* Mod "cast"'s, with these duelists. */
static void save_duelists(const char *list)
{
    char text[600];
    snprintf(text, sizeof(text), "{\"id\":\"cast\",\"name\":\"cast\",\"version\":\"1.0\",\"enabled\":true,\"duelists\":%s}", list);
    write_text("mods/cast/mod.json", text);
}

/* Which changes of the duelists a Save may bring: a face, or an entry that is nothing else (duelists_test.c has what
 * the game makes of them). */
static void duelists(void)
{
    char why[300] = "";
#define EX "{\"id\":\"x\",\"copy\":\"Heishin\",\"name\":\"Ex\""
#define TEANA "{\"replace\":\"Teana\",\"portrait\":\"a.png\"}"
    static const char *const good[] = {"[" EX ",\"portrait\":\"a.png\"}]", "[" EX ",\"portrait\":\"b.png\"}," TEANA "]",
        "[" EX "}," TEANA ",{\"replace\":\"Jono\"}]", "[" EX "}]"};
    static const char *const bad[] = {"[{\"id\":\"x\",\"copy\":\"Heishin\",\"name\":\"Ey\"}]", "[" EX ",\"slot\":44}]", "[]", "[" TEANA "," EX "}]", "[" EX "}," EX "}]",
        "[" EX "},{\"replace\":\"Teana\",\"name\":\"Tea\"}]", "[" EX "},{\"replace\":2}]", "[" EX "},3]", "\"duelists.json\""};
    int i;
    for (i = 0; i < 4; i++) {
        save_duelists(good[i]);
        if (!Mods_RereadCards(find("cast"), why, sizeof(why))) {
            printf("%s: refused: %s\n", good[i], why);
            exit(1);
        }
    }
    save_duelists("[" EX "}], \"guardian_stars\": {\"stars\": [{\"id\": 11, \"name\": \"Fire\"}]}"); /* and the stars, any change */
    if (!Mods_RereadCards(find("cast"), why, sizeof(why))) {
        printf("the stars: refused: %s\n", why);
        exit(1);
    }
    for (i = 0; i < 9; i++) {
        save_duelists(bad[i]);
        refused("cast", bad[i]);
    }
}

int main(int argc, char **argv)
{
    /* By sector number: of no file, so the map's file is only named while some mod patches the map. */
    const char *outside = "{\"lba\":20000,\"patch\":[{\"at\":\"0x10\",\"bytes\":\"0A\"}]}";
    const char *other = "{\"file\":\"\\\\DATA\\\\OTHER.BIN;1\",\"patch\":[{\"at\":\"0x20\",\"bytes\":\"0C\"}]}";
    program = argv[0];
    if (argc == 3 && !strcmp(argv[1], "fresh")) {
        Seen seen;
        snprintf(root, sizeof(root), "%s", argv[2]);
        start();
        seen = look();
        write_file("fresh.bin", &seen, sizeof(seen));
        return 0;
    }
    assert(scratch_dir(root, sizeof(root), "memories-map-live"));
    make_dir("mods");
    make_dir("mods/one");
    make_dir("mods/three");
    make_dir("mods/two"); /* the last one loaded: its bytes win */
    save("one", run(TABLE_A + 4, "11 22 33 44"), NULL);
    save("two", run(TABLE_A + 6, "AA BB"), NULL);
    save("three", run(TABLE_A + 100, "01 02"), outside);
    make_dir("mods/zed"); /* of another file, after them all: which file comes first is in the signature */
    save("zed", other, NULL);
    make_dir("mods/cast");
    save_duelists("[{\"id\":\"x\",\"copy\":\"Heishin\",\"name\":\"Ex\"}]");
    start();
    check("start");
    assert(a(4) == 0x11 && a(6) == 0xAA && a(100) == 0x01);

    save("one", run(TABLE_A + 4, "51 52 53 54"), run(TABLE_B + 10, "61 62"));
    taken("one", "changed, and one added in the other table");
    assert(a(4) == 0x51 && a(6) == 0xAA && b(10) == 0x61);

    save("two", run(TABLE_A + 4, "BA BB"), NULL);
    taken("two", "moved");
    assert(a(4) == 0xBA && a(6) == 0x53);

    save("two", NULL, NULL);
    taken("two", "removed");
    assert(a(4) == 0x51);

    save("two", run(TABLE_A + 6, "CA CB"), NULL);
    taken("two", "added where none was");
    assert(a(6) == 0xCA);

    /* Added again with none left to take the place of, they still go before the later mod's. */
    save("one", NULL, NULL);
    taken("one", "the first mod's removed");
    save("one", run(TABLE_A + 4, "71 72 73 74"), NULL);
    taken("one", "the first mod's added again");
    assert(a(4) == 0x71 && a(6) == 0xCA);

    save("one", run(TABLE_A + TABLE_SIZE - 1, "01 02"), NULL);
    refused("one", "a run past the table's end");
    save("one", run(TABLE_A - 1, "01"), NULL);
    refused("one", "a run before the table");
    save("one", "{\"lba\":100,\"patch\":[{\"at\":\"0x0\",\"bytes\":\"01\"}]}", NULL);
    refused("one", "a run by sector number");
    save("one", run(TABLE_A + TABLE_SIZE - 2, "01 02"), NULL);
    taken("one", "a run at the table's very end");

    save("three", run(TABLE_A + 100, "03 04"), outside);
    taken("three", "the map's, beside a patch of something else");
    assert(a(100) == 0x03);
    save("three", run(TABLE_A + 100, "03 04"), "{\"lba\":20000,\"patch\":[{\"at\":\"0x10\",\"bytes\":\"0B\"}]}");
    refused("three", "that other patch");

    save("three", outside, NULL);
    taken("three", "the map's removed, the other patch left");
    save("three", run(TABLE_A + 100, "05"), outside);
    taken("three", "the map's back, before the other patch");
    save("three", outside, run(TABLE_A + 100, "05"));
    taken("three", "the map's after the other patch");
    save("three", other, NULL);
    refused("three", "another file's patch in its place");
    save("three", outside, run(TABLE_A + 100, "05"));
    save("one", NULL, NULL);
    taken("one", "one with none");
    save("two", NULL, NULL);
    taken("two", "two with none");
    save("three", outside, NULL);
    taken("three", "the map's file named by none");
    save("two", run(TABLE_A + 6, "DA DB"), NULL);
    taken("two", "the map's file named again, before the last mod's");
    save("one", run(TABLE_A + 6, "EA EB"), NULL);
    taken("one", "and by a mod before it");
    assert(a(6) == 0xDA);

    duelists();
    return 0;
}
