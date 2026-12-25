/* A mod's card numbers changed, and the running game re-reads them:
 * mods.c's Mods_RereadCards takes the mod.json again, and cards.c's
 * Cards_Refresh re-runs the card build in a mode that only rewrites the
 * numeric tables (src/pc/platform/editor_data.c does the same after an
 * editor Save).
 *
 * What this checks: after a reread the tables must be exactly what a fresh
 * start with the new mod.json has, and a change to anything but a card's
 * numbers must be refused, leaving the tables as they were. Both halves are
 * asked of the same executable in separate processes, because Mods_Load and
 * Cards_Build run once a process: "fresh" builds a case's mods and dumps the
 * tables, "refresh" builds a case, copies a second case's mod.json over it,
 * rereads and refreshes, and dumps what is left. No arguments runs the driver:
 * it makes random cases, has the two modes run on them, and compares. A seed
 * whose case changes only "attack", "defense", "level", "attribute" and
 * "stars" must say "applied" and end up where a fresh start with the new file
 * does; a seed that also changes a name, a type, an entry, a count, a
 * manifest key or the mod's "fusions" must say "refused" and end up where the old file left it.
 *
 * The dump is by content, never by address: a table of pointers is written as
 * the bytes it points to, and a glyph string up to its 0xFF terminator. */
#define _POSIX_C_SOURCE 200809L /* before any header: cards.c's strdup */
#include <stdint.h>
#include <stdarg.h>

/* The disc's tables, here. cards.c reads them at fixed addresses. */
static unsigned test_stats[722];
static short test_sort_keys[722];
static unsigned char test_level_attr[723];
static unsigned short test_name_offsets[723];
static unsigned char test_text_bank[16] = {0xFF};
static unsigned test_glyphs[256];
#define RETAIL_STATS ((uintptr_t)test_stats)
#define RETAIL_SORT_KEYS ((uintptr_t)test_sort_keys)
#define RETAIL_LEVEL_ATTR ((uintptr_t)test_level_attr)
#define RETAIL_NAME_OFFSETS ((uintptr_t)test_name_offsets)
#define TEXT_BANK ((uintptr_t)test_text_bank)
#define GLYPH_TABLE ((uintptr_t)test_glyphs)

#include "../../src/pc/cards/cards.c"
#include "pc/debug/symbols.h"
#include "pc/mods/exports.h"
#include "scratch.h"
#include <assert.h>
#include <sys/stat.h>
#include <unistd.h>

int gCard_nCount = CARD_COUNT, gCard_nExtraOwner;
unsigned short gCard_awBaseId[CARD_TABLE_ID_END], gDuel_awPlayerDeck[1024];
unsigned char gCard_abExtraChest[CARD_TABLE_ID_END], gCard_abExtraSeen[(CARD_TABLE_ID_END + 7) / 8];
unsigned char gCard_abPairChest[2][CARD_TABLE_ID_END], gCard_abPairPending[2][CARD_TABLE_ID_END];
int gDuel_adwCardStats[CARD_TABLE_ID_END];
short gCard_asNameSortKey[CARD_TABLE_ID_END];
unsigned char gDuel_abCardLevelAttr[CARD_TABLE_ID_END];

/* --- what the mod loader reaches (as tests/pc/cards_order_test.c) ---------- */

int Log_Enabled(LogChannel channel) { (void)channel; return 0; }
int Log_Wanted(LogChannel channel) { (void)channel; return 0; }
void Log_Printf(LogChannel channel, const char *format, ...) { (void)channel; (void)format; }
unsigned short Platform_Pad(int port) { (void)port; return 0; }
int Symbols_Add(const SymbolsEntry *entries, size_t count) { (void)entries; (void)count; return 0; }
int Memories_DiscReadSectors(int lba, int sectors, void *out)
{
    (void)lba;
    memset(out, 0, (size_t)sectors * 2048);
    return sectors;
}
int Memories_DiscSectorCount(void) { return 10000; }
int Memories_DiscOriginalFileInfo(const char *path, int *lba, unsigned *size)
{
    (void)path; (void)lba; (void)size;
    return -1;
}
int Memories_DiscFileInfo(const char *path, int *lba, unsigned *size)
{
    (void)path; (void)lba; (void)size;
    return -1;
}
int Memories_DiscFileStart(const char *path) { (void)path; return -1; }
const MemoriesModExport Memories_ModExports[] = {{"gRuntime_pSharedWorkBase", (void *)0x80010000u}};
const unsigned Memories_ModExportCount = 1;

/* --- what cards.c reaches that these checks never get to ------------------ */

int Campaign_TestStoryFlag(int flag) { (void)flag; return 0; }
/* A "PNG" here is a few letters; one that begins with an x, or is not there, is none. */
static int picture(const char *path, char *text, size_t size)
{
    FILE *file = fopen(path, "rb");
    size_t length = file ? fread(text, 1, size - 1, file) : 0;
    if (file) fclose(file);
    text[length] = 0;
    return length && text[0] != 'x';
}
int CardArt_Crop(const char *path, int w, int h, int *x, int *y, int *cw, int *ch, int *width, int *height)
{
    char text[32];
    (void)w; (void)h;
    *x = *y = 0;
    *cw = *ch = *width = *height = 10;
    return picture(path, text, sizeof(text));
}
int CardArt_FromImage(const char *path, unsigned char *record, char *why, size_t why_size)
{
    (void)path; (void)record; (void)why; (void)why_size;
    return 0;
}
int CardArt_FromImageSeeThrough(const char *path, unsigned char *record, char *why, size_t why_size)
{
    (void)path; (void)record; (void)why; (void)why_size;
    return 0;
}
int CardArt_ThumbnailFromImageSeeThrough(const char *path, unsigned char *record, char *why, size_t why_size)
{
    (void)path; (void)record; (void)why; (void)why_size;
    return 0;
}
int CardArt_HasHoles(const char *path)
{
    (void)path;
    return 0;
}
int CardArt_ThumbnailFromImage(const char *path, unsigned char *record, char *why, size_t why_size)
{
    (void)path; (void)record; (void)why; (void)why_size;
    return 0;
}
int CardArt_FieldArtFromImage(const char *path, unsigned char *record, char *why, size_t why_size)
{
    (void)why; (void)why_size;
    return picture(path, (char *)record, 32);
}
int CardArt_TitleFromImage(const char *path, unsigned char *plate, char *why, size_t why_size)
{
    char text[32];
    (void)why; (void)why_size;
    if (!picture(path, text, sizeof(text))) return 0;
    snprintf((char *)plate, CARD_TITLE_BYTES, "PNG %s %s", strrchr(path, '/') + 1, text);
    return 1;
}
/* A plate is the words it says, so that one drawn from another name shows in the dump. */
int CardArt_TitleFromName(const char *name, unsigned char *plate)
{
    snprintf((char *)plate, CARD_TITLE_BYTES, "%s", name);
    return 1;
}
int CardLayout_FullBleed(void) { return 0; }
int CardLayout_StyleOf(int card_id, CardLayoutStyle *style) { (void)card_id; (void)style; return 0; }
void CardLayoutArt_Prewarm(void) {}
int CardNotes_Tag(const char *text, const char *key, char *out, size_t size)
{
    (void)text; (void)key; (void)out; (void)size;
    return 0;
}
void Duelists_Build(void) {}
uint32_t Glyphs_Character(int code) { return (uint32_t)code; }
/* '~' and '`' are glyphs of the port's, of the same first byte; the second one of '~' is 0xFF, the byte that ends a text; '^' is one the game has not. */
int Glyphs_Code(uint32_t character) { return character == '~' ? 0x1FF : character == '`' ? 0x1FE : character < 0x80 && character != '^' ? (int)character : -1; }
uint32_t Glyphs_NextCharacter(const char **text) { return (unsigned char)*(*text)++; }
void Library_UpdateCardUsedFlag(int flag) { (void)flag; }
int Memories_Rand(void) { return 0; }
void Starter_Build(void) {}
void Packs_Build(void) {}
void Tower_Build(void) {}
const UiConfig *UiConfig_Load(void) { return NULL; }
unsigned Packs_Signature(void) { return 0; }
void Tables_Build(void) {}
long Tables_Limit(const char *name) { (void)name; return -1; }
int Tables_StatCapEither(void) { return 9999; }
int Text_Overridden(int id) { (void)id; return 0; }
/* As translation.c's: once a disc card has a name of a mod's, every card is put in the order of the names, over the
 * disc's keys. The game runs it after the build (main.c) and Cards_Refresh after its own. */
static int by_shown_name(const void *left, const void *right)
{
    const int a = *(const int *)left, b = *(const int *)right;
    const unsigned char *x = Cards_NameText(a), *y = Cards_NameText(b);
    for (; x && y && *x == *y && *x != 0xFF; x++, y++) {}
    if (x && y && *x != *y) return *x < *y ? -1 : 1;
    if (!x != !y) return x ? -1 : 1;
    return a - b;
}
void Text_SortCards(void)
{
    static int order[CARD_TABLE_ID_END];
    int id, renamed = 0;
    for (id = 1; id <= CARD_COUNT; id++) renamed |= Cards_NameText(id) != NULL;
    if (!renamed) return;
    for (id = 0; id < gCard_nCount; id++) order[id] = id + 1;
    qsort(order, (size_t)gCard_nCount, sizeof(order[0]), by_shown_name);
    for (id = 0; id < gCard_nCount; id++) gCard_asNameSortKey[order[id] - 1] = (short)(id + 1);
}
const unsigned char *Text_Resolve(int id, const unsigned char *retail) { (void)id; return retail; }
void TextureDump_Written(const void *destination, unsigned bytes) { (void)destination; (void)bytes; }
int TexturePack_AddMade(const void *pixels, int words, int rows, int bpp, const void *clut, int clut_entries,
                        const char *file, int x, int y, int w, int h)
{
    (void)pixels; (void)words; (void)rows; (void)bpp; (void)clut; (void)clut_entries; (void)file;
    (void)x; (void)y; (void)w; (void)h;
    return 0;
}
int TexturePack_AddMadeSeeThrough(const void *pixels, int words, int rows, int bpp, const void *clut,
                                  int clut_entries, const char *file, int x, int y, int w, int h)
{
    (void)pixels; (void)words; (void)rows; (void)bpp; (void)clut; (void)clut_entries; (void)file;
    (void)x; (void)y; (void)w; (void)h;
    return 0;
}
int Language_Current(void) { return 0; }
const char *Language_Code(int which) { (void)which; return "en-us"; }
/* The custom type icon bank (type_icons.c): neither mod here declares a
 * "card_types" icon, so a no-op stands in for it. */
void TypeIcons_Clear(void) {}

/* --- fixtures ------------------------------------------------------------- */

static char root[SCRATCH_MAX];

static void set_root(const char *dir)
{
    snprintf(root, sizeof(root), "%s", dir);
}

static void write_text(const char *relative, const char *text)
{
    char path[2048];
    FILE *file;
    snprintf(path, sizeof(path), "%s/%s", root, relative);
    file = fopen(path, "wb");
    assert(file);
    assert(fwrite(text, 1, strlen(text), file) == strlen(text));
    assert(!fclose(file));
}

static void make_dir(const char *relative)
{
    char path[2048];
    snprintf(path, sizeof(path), "%s/%s", root, relative);
    assert(!mkdir(path, 0777));
}

/* --- the dump ------------------------------------------------------------ */

static void t_hex(FILE *file, const void *data, size_t count)
{
    const unsigned char *bytes = data;
    size_t i;
    for (i = 0; i < count; i++) fprintf(file, "%02x", bytes[i]);
}

/* A table of bytes: its bytes, or "-" where there is nothing there. */
static void t_bytes(FILE *file, const char *what, int id, const void *data, size_t count)
{
    fprintf(file, "%s[%d]=", what, id);
    if (data) t_hex(file, data, count);
    else fprintf(file, "-");
    fprintf(file, "\n");
}

/* A glyph string (cards.c): its bytes up to the 0xFF that ends them. */
static void t_text(FILE *file, const char *what, int id, const unsigned char *text)
{
    size_t i;
    fprintf(file, "%s[%d]=", what, id);
    if (!text) fprintf(file, "-");
    else for (i = 0; i < 256 && text[i] != 0xFF; i++) {
        /* The bytes after a code may be 0xFF themselves: one after F0 to F5, two after F8. */
        int more = text[i] >= 0xF0 && text[i] <= 0xF5 ? 1 : text[i] == 0xF8 ? 2 : 0;
        fprintf(file, "%02x", text[i]);
        while (more--) fprintf(file, "%02x", text[++i]);
    }
    fprintf(file, "\n");
}

static void t_str(FILE *file, const char *what, int id, const char *text)
{
    fprintf(file, "%s[%d]=%s\n", what, id, text ? text : "-");
}

static void t_int(FILE *file, const char *what, int id, long value)
{
    fprintf(file, "%s[%d]=%ld\n", what, id, value);
}

/* An entry's effect list (monster_effects.c), shared by its cards: the bytes
 * of `count` records, never the pointer. */
static void t_effects(FILE *file, const char *what, int id, const void *data, size_t record, int count)
{
    fprintf(file, "%s[%d]=", what, id);
    if (data) t_hex(file, data, record * (size_t)count);
    else fprintf(file, "-");
    fprintf(file, "\n");
}

/* A card's pictures: the PNGs the cache makes them from, and that it has them as they are now, not as they were. */
static void t_art(FILE *file, int id)
{
    const int handle = art_handles[id];
    const char *art = NULL, *thumbnail = NULL;
    fprintf(file, "art[%d]=", id);
    if (handle) {
        ArtCache_Paths(handle, &art, &thumbnail);
        fprintf(file, "%s %s %d %s", art ? strrchr(art, '/') + 1 : "-", thumbnail ? strrchr(thumbnail, '/') + 1 : "-",
                ArtCache_SeeThrough(handle),
                ArtCache_Find(art, thumbnail, ArtCache_SeeThrough(handle)) == handle ? "as it is" : "as it was");
    }
    fprintf(file, "\n");
}

static void dump_tables(FILE *file)
{
    int id, i, use;
    for (id = 1; id <= gCard_nCount; id++) {
        t_int(file, "stats", id, gDuel_adwCardStats[id - 1]);
        t_int(file, "sort_key", id, gCard_asNameSortKey[id - 1]);
        t_int(file, "level_attr", id, gDuel_abCardLevelAttr[id]);
        t_int(file, "base_id", id, gCard_awBaseId[id]);
        t_str(file, "identity", id, identities[id]);
        t_text(file, "name", id, names[id]);
        t_text(file, "description", id, descriptions[id]);
        t_str(file, "notes", id, card_notes[id]);
        t_bytes(file, "plate", id, plates[id], CARD_TITLE_BYTES);
        t_int(file, "plate_picture", id, plate_pictures[id]);
        t_art(file, id);
        t_int(file, "art_parts", id, art_parts[id]);
        t_str(file, "field_art", id, (const char *)field_art_records[id]);
        t_int(file, "model_id", id, model_ids[id]);
        t_int(file, "effect_id", id, effect_ids[id]);
        t_int(file, "ai_effect_id", id, ai_effect_ids[id]);
        t_int(file, "trap_threshold", id, (long)trap_thresholds[id]);
        t_int(file, "frame", id, frames[id]);
        t_str(file, "frame_style", id, frame_style_names[id][0] ? frame_style_names[id] : NULL);
        t_int(file, "attribute_id", id, attribute_ids[id]);
        t_int(file, "extended_type", id, extended_types[id]);
        t_int(file, "tag_mask", id, (long)tag_masks[id]);
        t_int(file, "fusion_groups", id, (long)fusion_groups[id]);
        t_int(file, "has_fusion_groups", id, has_fusion_groups[id]);
        t_int(file, "password", id, (long)passwords[id]);
        t_int(file, "own_password", id, own_password[id]);
        t_int(file, "finish", id, card_finishes[id]);
        t_str(file, "replaced", id, id < CARD_ID_END ? replaced[id] : NULL);
        t_int(file, "variant_base", id, variant_base[id]);
        t_int(file, "variant_permille", id, variant_permille[id]);
        t_int(file, "variant_opponents", id, variant_opponents[id]);
        t_str(file, "variant_label", id, variant_label[id]);
        t_int(file, "monster_effect_count", id, monster_effect_counts[id]);
        t_int(file, "card_effect_count", id, card_effect_counts[id]);
        t_int(file, "card_effect_replaces", id, card_effect_replaces[id]);
        t_effects(file, "monster_effects", id, monster_effects[id], sizeof(MonsterEffect), monster_effect_counts[id]);
        t_effects(file, "monster_effects_ex", id, monster_effects_ex[id], sizeof(MonsterEffectEx),
                  monster_effect_counts[id]);
        t_effects(file, "card_effects", id, card_effects[id], sizeof(MonsterEffect), card_effect_counts[id]);
        t_effects(file, "card_effects_ex", id, card_effects_ex[id], sizeof(MonsterEffectEx), card_effect_counts[id]);
    }
    t_int(file, "card_count", 0, gCard_nCount);
    for (i = 0; i < EXODIA_PIECE_COUNT; i++) t_int(file, "not_exodia", i, not_exodia[i]);
    t_int(file, "tag_count", 0, tag_count);
    t_int(file, "no_star", 0, Stars_NoStarUsed());
    for (i = 0; i < tag_count && i < MAX_TAGS; i++) t_str(file, "tag", i, tag_names[i]);
    for (use = 0; use < 2; use++) {
        int total = variant_start[use][CARD_ID_END];
        fprintf(file, "variants[%d]=", use);
        if (!variants[use]) fprintf(file, "-");
        else for (i = 0; i < total; i++) fprintf(file, "%s%u", i ? "," : "", variants[use][i]);
        fprintf(file, "\n");
        for (i = 0; i <= CARD_ID_END; i++) t_int(file, use ? "variant_start_b" : "variant_start_a", i,
                                                  variant_start[use][i]);
    }
    {
        int last = gCard_nCount + 1 <= CARD_TABLE_ID_END ? gCard_nCount + 1 : CARD_TABLE_ID_END, total;
        total = family_start[last];
        for (i = 0; i <= last; i++) t_int(file, "family_start", i, family_start[i]);
        fprintf(file, "family_members=");
        if (!family_members) fprintf(file, "-");
        else for (i = 0; i < total; i++) fprintf(file, "%s%u", i ? "," : "", family_members[i]);
        fprintf(file, "\n");
    }
    fprintf(file, "card_signature=%08x\n", Mods_CardSignature());
    /* What a save state checks: made after a Save, it loads in the next run. */
    fprintf(file, "signature=%08x\n", Mods_Signature());
    for (i = 0; i < Mods_Count(); i++) {
        fprintf(file, "drops[%s]=%08x\n", Mods_Id(i), Json_Hash(1, Json_Member(Mods_LiveManifest(i), "drops")));
        fprintf(file, "decks[%s]=%08x\n", Mods_Id(i), Json_Hash(1, Json_Member(Mods_LiveManifest(i), "decks")));
    }
    for (i = 0; i < Mods_Count(); i++) fprintf(file, "cards_hash[%s]=%08x\n", Mods_Id(i), Mods_CardsHash(i));
}

static FILE *open_dump(const char *path)
{
    FILE *file = fopen(path, "wb");
    assert(file);
    return file;
}

/* --- the random cases ---------------------------------------------------- */

#define T_MAX_ENTRIES 8
#define T_KEYS 12    /* the five numbers, the name, the text and the pictures' five */
#define T_EXTRAS 7

enum { T_OTHER_NONE, T_OTHER_FINISH, T_OTHER_TYPE, T_OTHER_ENTRY, T_OTHER_COUNT, T_OTHER_MANIFEST, T_OTHER_FUSIONS };

/* The keys outside those: always the same in the two files, so a
 * refresh has to keep them. */
enum {
    T_EXTRA_EFFECT,
    T_EXTRA_MODEL,
    T_EXTRA_FRAME,
    T_EXTRA_TAGS,
    T_EXTRA_TRAP_THRESHOLD,
    T_EXTRA_FUSION_GROUPS,
    T_EXTRA_PASSWORD
};

typedef struct {
    int kind;   /* 0: replace, 1: copy, 2: a copy that is a variant */
    int base, mod, count, count2;
    unsigned extra;             /* 1 << T_EXTRA_...: the keys outside the numbers, the same in both files */
    int v1[T_KEYS], v2[T_KEYS]; /* per key: 0 left out, else the value's number */
    int plain_remove_second; /* 1 = skip this entry in F2 (for remove operation) */
    int plain_second_only;   /* 1 = write this entry only in F2 (for add operation) */
    int noid;                /* 1 = omit the "id" key when writing this copy entry */
    int copy_is_string;      /* 1 = write "copy":"..." instead of "copy":%d */
    char copy_str[64];       /* the string to write for copy (e.g. "refa:k1:1") */
} TEntry;

typedef struct {
    int entries;
    TEntry entry[T_MAX_ENTRIES];
    int pools[2][2];                   /* per file and mod: which "drops" and "decks" it has, 0 for none */
    unsigned painted[2];               /* per mod: 1 << n, the pictures painted over between the two files */
    int other, other_entry, other_mod; /* the seed kind 4's change that is no number */
    int seed_kind;         /* 0-2: numbers only, 3: refused as now, 4-5: plain, 6: noid */
    int plain_op;          /* 0 none, 1 add, 2 remove, 3 move (for kinds 4-5) */
    int plain_base;        /* card N whose plain replace changed (for kinds 4-5) */
    int plain_attack;      /* attack value A for add (kind 4) */
    int plain_mod;         /* mod where plain op occurs (for kinds 4-5) */
    int plain_index;       /* entry index for remove/move (for kinds 4-5) */
    int plain_to;          /* target position for add/move (for kinds 4-5) */
    int expected_refused;  /* computed: 1=expected refused, 0=expected applied */
    int noid_mod;          /* mod for noid kind (kind 6) */
    int noid_plain_idx;    /* plain replace index to insert before (kind 6) */
    int noid_copy_idx;     /* copy without id index to shift (kind 6) */
} TCase;

/* The six retail attributes (attributes.c) and the disc's guardian stars
 * (stars.c: 1 Mars ... 8 Sun 9 Moon 10 Venus), a pair at a time. */
static const char *const t_attributes[] = {"Light", "Dark", "Earth", "Water", "Fire", "Wind"};
static const char *const t_stars[] = {"", "Mars", "Jupiter", "Saturn", "Uranus", "Pluto",
                                      "Neptune", "Mercury", "Sun", "Moon", "Venus"};
static const int t_pairs[7][2] = {{8, 9}, {1, 10}, {2, 7}, {3, 4}, {5, 8}, {6, 9}, {0, 0}};

/* Names and texts, as the "name" and "description" keys have them: one that numbers its cards, an empty one (as if left
 * out), one of a letter the game has not (the codes of two of them are the same, their plates are not), and codes whose
 * bytes are the end's (0xFF). */
#define T_NAMES 9
#define T_TEXTS 7
static const char *const t_names[T_NAMES] = {"Ant", "Bee {n} of {id}", "", "Cat", "Cat^", "Dog~", "Dog`",
                                             "Dog~s", "Zebra {n}"};
static const char *const t_texts[T_TEXTS] = {"A short one.", "", "{f8 0A FF}Red", "{f8 0A FE}Red", "{f8 0A FF}Blue", "Wide ~ and ~~",
                                             "One that runs past twenty letters, and so takes a second line."};

/* The mods' pictures: four files, the last no PNG until it is painted over, one that is not there, one outside the mod. */
#define T_FILES 4
#define T_PICTURES 6
static const char *const t_pictures[T_PICTURES] = {"p0.png", "p1.png", "p2.png", "p3.png", "gone.png", "../p0.png"};

static unsigned long t_rng;

static unsigned t_rnd(unsigned below)
{
    t_rng = t_rng * 1103515245u + 12345u;
    return (unsigned)((t_rng >> 16) & 0x7FFFu) % below;
}

static int t_value(int key)
{
    switch (key) {
    case 0: case 1: return 1 + (int)t_rnd(401);   /* attack and defense: 0 to 4000, in tens */
    case 2: return 1 + (int)t_rnd(12);            /* level */
    case 3: return 1 + (int)t_rnd(6);             /* an attribute */
    case 4: return 1 + (int)t_rnd(7);             /* a pair of stars, or none */
    case 5: return 1 + (int)t_rnd(T_NAMES);
    case 6: return 1 + (int)t_rnd(T_TEXTS);
    case 9: return 1 + (int)t_rnd(2);             /* art_transparent: yes or no */
    default: return 1 + (int)t_rnd(T_PICTURES);
    }
}

static int t_other_value(int key, int was)
{
    int value = t_value(key), tries;
    for (tries = 0; value == was && tries < 8; tries++) value = t_value(key);
    return value;
}

static int has_non_plain_replace(TCase *c, int n);

/* Put a zeroed entry at `at`, the entries from there on moving up one place.
 * An entry's id and extras come from its index, and both files are written
 * after build_case, so shifting the array is safe: the entry's mark says which
 * file has it. 0 when the array is full. */
static int insert_entry(TCase *c, int at)
{
    if (c->entries >= T_MAX_ENTRIES) return 0;
    memmove(&c->entry[at + 1], &c->entry[at], (size_t)(c->entries - at) * sizeof(c->entry[0]));
    memset(&c->entry[at], 0, sizeof(c->entry[0]));
    c->entries++;
    if (c->plain_index >= at) c->plain_index++;
    return 1;
}

/* Where the editor puts a plain replace: anywhere in its mod's list, and every
 * second time at the head of it, before the copies. */
static int plain_at(TCase *c)
{
    int at = (int)t_rnd((unsigned)c->entries + 1);
    if (t_rnd(2) == 0) at = 0;
    return at;
}

/* Whether the two files give `number` its plain replaces at different places:
 * a place is how many entries before it are no plain replace, counted mod 0's
 * entries then mod 1's, as the build walks them. That is what Cards_Refresh
 * compares, so it is what the case has to expect. */
static int plain_changed(const TCase *c, int number)
{
    int mod, i, which, place[2][T_MAX_ENTRIES + 1], count[2];
    for (which = 0; which < 2; which++) {
        int passed = 0;
        count[which] = 0;
        for (mod = 0; mod < 2; mod++) {
            for (i = 0; i < c->entries; i++) {
                const TEntry *e = &c->entry[i];
                if (e->mod != mod) continue;
                /* F1 has no entry only F2 was given, F2 none only F1 was. */
                if (which == 0 ? e->plain_second_only : e->plain_remove_second) continue;
                /* A plain replace: a replace that names nothing but numbers. */
                if (e->kind == 0 && e->extra == 0) {
                    if (e->base == number && count[which] <= T_MAX_ENTRIES)
                        place[which][count[which]++] = passed;
                } else {
                    passed++;
                }
            }
        }
    }
    if (count[0] != count[1]) return 1;
    for (i = 0; i < count[0]; i++) if (place[0][i] != place[1][i]) return 1;
    return 0;
}

static void build_case(TCase *c, unsigned seed)
{
    int i, k;
    /* The driver keeps one TCase for every seed: nothing of the previous
     * case may survive, every field the kinds below add starts at zero. */
    memset(c, 0, sizeof(*c));
    t_rng = seed * 2654435761u + 1u;
    c->entries = 3 + (int)t_rnd(6);
    c->other = T_OTHER_NONE;
    c->other_entry = 0;
    c->other_mod = 0;
    for (i = 0; i < c->entries; i++) {
        TEntry *e = &c->entry[i];
        unsigned pick = t_rnd(6);
        e->mod = (int)t_rnd(2);
        e->kind = pick < 2 ? 0 : pick < 5 ? 1 : 2;
        /* A variant is not made of an Exodia piece (cards.c refuses those, and
         * they are 17 to 21), so its base is one of the sixteen below them. */
        /* Shared bases are common, so that a copy or a replace of one meets
         * the other in most seeds; a variant keeps to the sixteen below
         * Exodia's pieces. */
        e->base = 1 + (int)t_rnd(e->kind == 2 ? 16 : 8);
        e->count = e->kind && t_rnd(4) == 0 ? 2 : 1;
        e->count2 = e->count;
        /* The keys outside those, chosen once and written the
         * same in both files: each bit with one chance in three. */
        e->extra = 0;
        for (k = 0; k < T_EXTRAS; k++) if (t_rnd(3) == 0) e->extra |= 1u << k;
        /* A password on a card two entries make is the same password twice,
         * which the password table refuses: a replace's only. */
        if (e->kind) e->extra &= ~(1u << T_EXTRA_PASSWORD);
        for (k = 0; k < T_KEYS; k++) e->v1[k] = t_rnd(2) ? t_value(k) : 0;
    }
    for (i = 0; i < 2; i++) c->painted[i] = t_rnd(1u << T_FILES);
    /* The opponents' pools change with no refusal of their own; whoever reads them has a test of its own (tables_test.c). */
    for (i = 0; i < 4; i++) c->pools[i / 2][i % 2] = (int)t_rnd(4);
    /* F2: in each entry, each of the keys is kept, changed, added or
     * removed on its own. */
    for (i = 0; i < c->entries; i++) {
        for (k = 0; k < T_KEYS; k++) {
            unsigned what = t_rnd(4);
            int was = c->entry[i].v1[k];
            if (!was) c->entry[i].v2[k] = what == 1 || what == 2 ? t_value(k) : 0;
            else if (what == 0) c->entry[i].v2[k] = was;
            else if (what == 3) c->entry[i].v2[k] = 0;
            else c->entry[i].v2[k] = t_other_value(k, was);
        }
    }
    /* Seed kind distribution: seed % 7
 * 0-2: numbers, names, texts and pictures (refresh applies)
 * 3: refused as before (other change)
 * 4-5: plain (plain replace added/removed/moved)
 * 6: noid (copy without id + plain replace, identity check)
 */
    c->seed_kind = seed % 7;
    c->plain_op = 0;
    c->plain_base = 0;
    c->plain_attack = 0;
    c->plain_mod = 0;
    c->plain_index = 0;
    c->plain_to = 0;
    c->noid_mod = 0;
    c->noid_plain_idx = 0;
    c->noid_copy_idx = 0;
    c->expected_refused = 0;

    /* Cap the entry count for the noid kind to ensure room for the plain replace insert.
     * T_MAX_ENTRIES is 8; at most 7 entries means the insert (adding 1) always fits. */
    if (c->seed_kind == 6 && c->entries > T_MAX_ENTRIES - 1)
        c->entries = T_MAX_ENTRIES - 1;

    /* Is there any non-plain entry in F2 whose "replace" is a retail card N?
     * N is plain_replace's base (kind==0, extra==0 means plain). */

    switch (c->seed_kind) {
        case 0: case 1: case 2:
            /* No other change, refresh applies */
            c->expected_refused = 0;
            break;
        case 3:
            /* Refused as before: use the "other" mechanism */
            {
                int pick = -1;
                c->other = 1 + (int)t_rnd(6);
                for (i = 0; i < c->entries && pick < 0; i++)
                    /* Removing a plain replace is allowed now, so F2 must leave a non-plain entry out */
                    if (c->other != T_OTHER_COUNT || c->entry[i].kind)
                        if (c->other != T_OTHER_ENTRY || c->entry[i].kind || c->entry[i].extra) pick = i;
                if (pick < 0) {
                    c->other = T_OTHER_FINISH;
                    pick = 0;
                }
                c->other_entry = pick;
                c->other_mod = c->entry[pick].mod;
                if (c->other == T_OTHER_COUNT) c->entry[pick].count2 = c->entry[pick].count + 1;
                c->expected_refused = 1;
            }
            break;
        case 4: case 5: {
            /* Plain kind: add/remove/move a plain replace in F2 */
            int op = (int)t_rnd(3); /* 0=add, 1=remove, 2=move */
            c->plain_op = op;
            int applied = 0;

            /* Pick a random mod for the operation */
            c->plain_mod = (int)t_rnd(2); /* mod 0 or 1 */

            if (op == 0) {
                /* Add a plain replace {"replace": N, ...} where the editor puts
                 * one: before the copies, not after them.
                 * N: mostly 1..8, sometimes 17..21 (Exodia). */
                int at = plain_at(c);
                c->plain_attack = 1 + (int)t_rnd(400); /* attack in tens */
                if (t_rnd(10) == 0) {
                    c->plain_base = 17 + (int)t_rnd(5); /* 17..21 Exodia */
                } else {
                    c->plain_base = 1 + (int)t_rnd(8); /* 1..8 */
                }

                if (insert_entry(c, at)) {
                    /* The new entry is F2's alone (plain_second_only):
                     * kind=0 (replace), extra=0 => plain replace. Each key but
                     * attack is there half the time, the rest left out. */
                    TEntry *new_e = &c->entry[at];
                    new_e->kind = 0;
                    new_e->mod = c->plain_mod;
                    new_e->base = c->plain_base;
                    new_e->count = 1;
                    new_e->count2 = 1;
                    new_e->extra = 0;
                    new_e->plain_remove_second = 0;
                    new_e->plain_second_only = 1;
                    new_e->v1[0] = 0;
                    new_e->v2[0] = c->plain_attack;
                    for (k = 1; k < T_KEYS; k++) {
                        new_e->v1[k] = 0;
                        new_e->v2[k] = t_rnd(2) ? t_value(k) : 0;
                    }
                    applied = 1;
                }
            } else if (op == 1) {
                /* Remove one of the mod's plain replaces from F2: any of them,
                 * not always the first. */
                int pick = -1, seen = 0;
                for (i = 0; i < c->entries; i++) {
                    TEntry *e = &c->entry[i];
                    if (e->mod == c->plain_mod && e->kind == 0 && e->extra == 0) seen++;
                }
                if (seen) {
                    int wanted = (int)t_rnd((unsigned)seen);
                    for (i = 0; i < c->entries; i++) {
                        TEntry *e = &c->entry[i];
                        if (e->mod != c->plain_mod || e->kind != 0 || e->extra != 0) continue;
                        if (wanted-- == 0) {
                            pick = i;
                            break;
                        }
                    }
                }
                c->plain_index = pick;
                if (c->plain_index >= 0) {
                    c->entry[c->plain_index].plain_remove_second = 1;
                    c->plain_base = c->entry[c->plain_index].base;
                    applied = 1;
                } else {
                    c->plain_op = 0;
                    c->expected_refused = 0;
                    break;
                }
            } else {
                /* Move a plain replace elsewhere in F2: it leaves its place and
                 * the same one comes back where the editor would put it. */
                c->plain_index = -1;
                for (i = 0; i < c->entries; i++) {
                    TEntry *e = &c->entry[i];
                    if (e->mod == c->plain_mod && e->kind == 0 && e->extra == 0) {
                        c->plain_index = i;
                        break;
                    }
                }
                if (c->plain_index >= 0) {
                    int at = plain_at(c);
                    int mod = c->entry[c->plain_index].mod;
                    int base = c->entry[c->plain_index].base;
                    int v1[T_KEYS], v2[T_KEYS];
                    for (k = 0; k < T_KEYS; k++) {
                        v1[k] = c->entry[c->plain_index].v1[k];
                        v2[k] = c->entry[c->plain_index].v2[k];
                    }
                    /* insert_entry may move the original up one place. */
                    if (insert_entry(c, at)) {
                        TEntry *new_e = &c->entry[at];
                        new_e->kind = 0;
                        new_e->mod = mod;
                        new_e->base = base;
                        new_e->count = 1;
                        new_e->count2 = 1;
                        new_e->extra = 0;
                        new_e->plain_remove_second = 0;
                        new_e->plain_second_only = 1;
                        for (k = 0; k < T_KEYS; k++) {
                            new_e->v1[k] = v1[k];
                            new_e->v2[k] = v2[k];
                        }
                        /* The original is F1's alone now, the twin F2's alone --
                         * even when they end up in the same place, at + 1 being
                         * where it stood. */
                        c->entry[c->plain_index].plain_remove_second = 1;
                        c->plain_base = base;
                        applied = 1;
                    }
                }
                if (!applied) {
                    c->plain_op = 0;
                    c->expected_refused = 0;
                    break;
                }
            }

            /* What the case says, from the two files themselves: refused when
             * the plain replaces of N land elsewhere, and N is a piece of Exodia
             * or another entry replaces it. A move that leaves N where it was is
             * no change, so it is applied. */
            (void)applied;
            c->expected_refused = plain_changed(c, c->plain_base) &&
                                  ((c->plain_base >= 17 && c->plain_base <= 21) ||
                                   has_non_plain_replace(c, c->plain_base));
            break;
        }
        case 6:
            /* Noid kind: copy entry WITHOUT "id" (its identity depends on its
             * index) placed after a plain replace that F2 inserts before it in
             * the same mod -> expected refused (the identity check).
             * The entry count was capped above to leave room for the insert. */
            c->noid_mod = (int)t_rnd(2); /* mod 0 or 1 */

            /* Pick (or create) a copy entry without "id" in the chosen mod. */
            c->noid_copy_idx = -1;
            for (i = 0; i < c->entries; i++) {
                if (c->entry[i].mod == c->noid_mod && c->entry[i].kind == 1) {
                    c->noid_copy_idx = i;
                    break;
                }
            }
            if (c->noid_copy_idx < 0) {
                /* No copy entry in the chosen mod: create one, if there is room
                 * for both it and the plain replace inserted before it. */
                if (c->entries >= T_MAX_ENTRIES - 1) {
                    c->expected_refused = 0;
                } else {
                    c->noid_copy_idx = c->entries;
                    TEntry *new_e = &c->entry[c->entries];
                    new_e->kind = 1;
                    new_e->mod = c->noid_mod;
                    new_e->base = 1 + (int)t_rnd(8);
                    new_e->count = 1;
                    new_e->count2 = 1;
                    new_e->extra = 0;
                    new_e->plain_remove_second = 0;
                    new_e->plain_second_only = 0;
                    new_e->copy_is_string = 0;
                    new_e->noid = 0;
                    new_e->copy_str[0] = '\0';
                    for (k = 0; k < T_KEYS; k++) {
                        new_e->v1[k] = 0;
                        new_e->v2[k] = 0;
                    }
                    c->entries++;
                }
            }
            if (c->noid_copy_idx >= 0 && c->entries < T_MAX_ENTRIES) {
                /* Mark the copy as noid: entry_json will omit its "id" field */
                c->entry[c->noid_copy_idx].noid = 1;
                /* Insert a plain replace before it in F2 only: add a plain replace
                 * entry as plain_second_only so F2 gets it before the copy.
                 * It is {"replace": N, "attack": A} with N in 1..8. */
                /* Shift entries after noid_copy_idx to make room */
                memmove(&c->entry[c->noid_copy_idx + 1],
                        &c->entry[c->noid_copy_idx],
                        (size_t)(c->entries - c->noid_copy_idx) * sizeof(TEntry));
                TEntry *new_e = &c->entry[c->noid_copy_idx];
                new_e->kind = 0;
                new_e->mod = c->noid_mod;
                new_e->base = 1 + (int)t_rnd(8); /* N in 1..8 */
                new_e->count = 1;
                new_e->count2 = 1;
                new_e->extra = 0;
                new_e->plain_remove_second = 0;
                new_e->plain_second_only = 1;
                new_e->copy_is_string = 0;
                new_e->noid = 0;
                new_e->copy_str[0] = '\0';
                for (k = 0; k < T_KEYS; k++) new_e->v1[k] = new_e->v2[k] = 0;
                new_e->v1[0] = new_e->v2[0] = 10; /* "attack": A */
                c->entries++;
                /* The copy was shifted down one; update its index */
                c->noid_copy_idx++;
                /* Only after the insert succeeded: the noid copy's identity
                 * changed (it moved past the plain replace), so refused. */
                c->expected_refused = 1;
            } else {
                c->expected_refused = 0;
            }
            break;
    }

    /* A Save that is refused leaves a picture painted over as the game has it, which no start has. */
    if (c->expected_refused) c->painted[0] = c->painted[1] = 0;

    /* Requirement 3: a variant whose "copy" names a card its own mod adds, by
     * identity ("refa:k1:1"): the string must name a copy that is in the SAME
     * mod and EARLIER in that mod's list, in both files.  The copy it names
     * must lose its "id" to nothing (a noid copy writes none), must not be
     * dropped from F2 and must not be moved by the plain kinds (those only
     * touch a plain replace, kind 1 is never one), so only such a copy is a
     * candidate; with none, the variant keeps its numeric copy. */
    for (i = 0; i < c->entries; i++) {
        int ci = -1;
        if (c->entry[i].kind != 2) continue;
        for (k = i - 1; k >= 0 && ci < 0; k--) {
            TEntry *e = &c->entry[k];
            if (e->mod != c->entry[i].mod) continue;      /* same mod only */
            if (e->kind != 1 || e->noid) continue;        /* a copy that writes its "id" */
            if (e->plain_remove_second || e->plain_second_only) continue; /* in both files */
            if (c->other == T_OTHER_ENTRY && c->other_entry == k) continue; /* goes in F2 */
            ci = k;
        }
        if (ci < 0) continue;
        snprintf(c->entry[i].copy_str, sizeof(c->entry[i].copy_str), "%s:k%d:1",
                 c->entry[ci].mod ? "refb" : "refa", ci + 1);
        c->entry[i].copy_is_string = 1;
    }
}

static int has_non_plain_replace(TCase *c, int n)
{
    int i;
    for (i = 0; i < c->entries; i++) {
        TEntry *e = &c->entry[i];
        /* Present in F2? */
        if (e->plain_remove_second) continue; /* removed in F2 */
        /* Non-plain replace? kind==0 (replace), extra != 0 (not plain). */
        if (e->kind == 0 && e->extra != 0 && e->base == n) return 1;
    }
    return 0;
}

static size_t t_put(char *out, size_t size, size_t at, const char *format, ...)
{
    va_list arguments;
    int written;
    if (at + 1 >= size) return at;
    va_start(arguments, format);
    written = vsnprintf(out + at, size - at, format, arguments);
    va_end(arguments);
    return written > 0 ? at + (size_t)written : at;
}

static size_t key_json(char *out, size_t size, size_t at, const int *keys)
{
    int k;
    for (k = 0; k < T_KEYS; k++) {
        if (!keys[k]) continue;
        switch (k) {
        case 0: at = t_put(out, size, at, ",\"attack\":%d", (keys[k] - 1) * 10); break;
        case 1: at = t_put(out, size, at, ",\"defense\":%d", (keys[k] - 1) * 10); break;
        case 2: at = t_put(out, size, at, ",\"level\":%d", keys[k]); break;
        case 3: at = t_put(out, size, at, ",\"attribute\":\"%s\"", t_attributes[keys[k] - 1]); break;
        case 5: at = t_put(out, size, at, ",\"name\":\"%s\"", t_names[keys[k] - 1]); break;
        case 6: at = t_put(out, size, at, ",\"description\":\"%s\"", t_texts[keys[k] - 1]); break;
        case 7: at = t_put(out, size, at, ",\"art\":\"%s\"", t_pictures[keys[k] - 1]); break;
        case 8: at = t_put(out, size, at, ",\"thumbnail\":\"%s\"", t_pictures[keys[k] - 1]); break;
        case 9: at = t_put(out, size, at, ",\"art_transparent\":%s", keys[k] == 1 ? "true" : "false"); break;
        case 10: at = t_put(out, size, at, ",\"field_art\":\"%s\"", t_pictures[keys[k] - 1]); break;
        case 11: at = t_put(out, size, at, ",\"title\":\"%s\"", t_pictures[keys[k] - 1]); break;
        default:
            if (!t_pairs[keys[k] - 1][0] && !t_pairs[keys[k] - 1][1])
                at = t_put(out, size, at, ",\"stars\":[\"none\",\"none\"]");
            else
                at = t_put(out, size, at, ",\"stars\":[\"%s\",\"%s\"]", t_stars[t_pairs[keys[k] - 1][0]],
                           t_stars[t_pairs[keys[k] - 1][1]]);
            break;
        }
    }
    return at;
}

/* The frames cards.c accepts by name (frame_names and frame_color_names). */
static const char *const t_frames[] = {"Gold", "Green", "Blue"};
/* The fusion groups it takes by name (Cards_FusionGroupNamed). */
static const char *const t_fusion_groups[] = {"Elf", "Female"};

/* An entry's keys outside those: the same in both files, each
 * value worked out from the entry's index so that it is deterministic. Every
 * value is one cards.c takes, so a refresh has to keep it as it was. */
static size_t extra_json(char *out, size_t size, size_t at, const TEntry *e, int index)
{
    if (e->extra & (1u << T_EXTRA_EFFECT))
        at = t_put(out, size, at, ",\"effect\":%d", 1 + index % 20);
    if (e->extra & (1u << T_EXTRA_MODEL))
        at = t_put(out, size, at, ",\"model\":%d", 1 + (index * 3) % 20);
    if (e->extra & (1u << T_EXTRA_FRAME))
        at = t_put(out, size, at, ",\"frame\":\"%s\"", t_frames[index % 3]);
    if (e->extra & (1u << T_EXTRA_TAGS)) {
        if (index % 2) at = t_put(out, size, at, ",\"tags\":[\"red\"]");
        else at = t_put(out, size, at, ",\"tags\":[\"blue\",\"red\"]");
    }
    if (e->extra & (1u << T_EXTRA_TRAP_THRESHOLD))
        at = t_put(out, size, at, ",\"trap_threshold\":%d", (index * 500) % 3001);
    if (e->extra & (1u << T_EXTRA_FUSION_GROUPS))
        at = t_put(out, size, at, ",\"fusion_groups\":[\"%s\"]", t_fusion_groups[index % 2]);
    if (e->extra & (1u << T_EXTRA_PASSWORD))
        at = t_put(out, size, at, ",\"password\":\"12345678\"");
    return at;
}

static size_t entry_json(char *out, size_t size, size_t at, const TCase *c, int index, int second)
{
    const TEntry *e = &c->entry[index];
    const int *keys = second ? e->v2 : e->v1;
    int count = second ? e->count2 : e->count;
    if (e->kind && e->copy_is_string) {
        at = t_put(out, size, at, "{\"copy\":\"%s\"", e->copy_str);
    } else {
        at = t_put(out, size, at, "{\"%s\":%d", e->kind ? "copy" : "replace", e->base);
    }
    if (e->kind && !e->noid) at = t_put(out, size, at, ",\"id\":\"%c%d\"", e->kind == 2 ? 'v' : 'k', index + 1);
    if (e->kind == 2) at = t_put(out, size, at, ",\"variant_permille\":100");
    if (count != 1) at = t_put(out, size, at, ",\"count\":%d", count);
    if (second && c->other == T_OTHER_FINISH && c->other_entry == index) at = t_put(out, size, at, ",\"finish\":\"glossy\"");
    if (second && c->other == T_OTHER_TYPE && c->other_entry == index) at = t_put(out, size, at, ",\"type\":1");
    /* A few entries carry an "ai_effect" naming the retail card of their base's
     * type: 5 (a Magic card) for base 5, 6 (a Trap card) for base 6.  The same
     * in both files, as the extras are, and never on a plain replace, which has numbers only. */
    if (!e->kind && !e->extra) { /* plain */ }
    else if (e->base == 5) at = t_put(out, size, at, ",\"ai_effect\":5");
    else if (e->base == 6) at = t_put(out, size, at, ",\"ai_effect\":6");
    at = extra_json(out, size, at, e, index);
    at = key_json(out, size, at, keys);
    return t_put(out, size, at, "}");
}

static void mod_json(char *out, size_t size, const TCase *c, int mod, int second)
{
    size_t at = 0;
    int i, first = 1;
    out[0] = '\0';
    at = t_put(out, size, at, "{\"id\":\"%s\"", mod ? "refb" : "refa");
    if (second && c->other == T_OTHER_MANIFEST && c->other_mod == mod) at = t_put(out, size, at, ",\"version\":\"2\"");
    /* Both files carry the list, and only its content changes: the list's
     * presence alone already changes the manifest, a change inside it is what
     * only the fusions' own hash sees. */
    if (c->other == T_OTHER_FUSIONS && c->other_mod == mod)
        at = t_put(out, size, at, ",\"fusions\":[{\"with\":1,\"result\":%d}]", second ? 3 : 2);
    if (c->pools[second][mod] & 1) at = t_put(out, size, at, ",\"drops\":{\"2\":{\"pow\":{\"%d\":500}}}", 10 + second);
    if (c->pools[second][mod] & 2) at = t_put(out, size, at, ",\"decks\":{\"all\":{\"%d\":700}}", 20 + second);
    at = t_put(out, size, at, ",\"cards\":[");
    for (i = 0; i < c->entries; i++) {
        if (c->entry[i].mod != mod) continue;
        /* Skip entries marked to be removed in F2 */
        if (second && c->entry[i].plain_remove_second) continue;
        /* Skip entries marked to appear only in F2 when writing F1 */
        if (!second && c->entry[i].plain_second_only) continue;
        if (second && c->other == T_OTHER_ENTRY && c->other_entry == i) continue; /* the entry goes */
        if (!first) at = t_put(out, size, at, ",");
        first = 0;
        at = entry_json(out, size, at, c, i, second);
    }
    t_put(out, size, at, "]}");
}

/* The case in `root`: mods/refa and mods/refb, both on. */
static void write_case(const TCase *c, int second)
{
    char json[8192], relative[64];
    int mod;
    for (mod = 0; mod < 2; mod++) {
        mod_json(json, sizeof(json), c, mod, second);
        snprintf(relative, sizeof(relative), "mods/%s/mod.json", mod ? "refb" : "refa");
        write_text(relative, json);
        for (int n = 0; n < T_FILES; n++) {
            const int painted = second && c->painted[mod] >> n & 1;
            snprintf(relative, sizeof(relative), "mods/%s/p%d.png", mod ? "refb" : "refa", n);
            snprintf(json, sizeof(json), "%s%d%d", painted ? "new" : n == T_FILES - 1 ? "x" : "old", mod, n);
            write_text(relative, json);
        }
    }
    write_text("settings.txt", "mod.refa=1\nmod.refb=1\n");
}

/* --- the modes ----------------------------------------------------------- */

static void load_mods(const char *dir)
{
    char path[2048];
    snprintf(path, sizeof(path), "%s/mods", dir);
    assert(!setenv("MEMORIES_MODS_DIR", path, 1));
    snprintf(path, sizeof(path), "%s/settings.txt", dir);
    assert(!setenv("MEMORIES_SETTINGS", path, 1));
    assert(!setenv("MEMORIES_USER_DIR", dir, 1));
    Settings_Load();
    Mods_Load();
    assert(Mods_LoadedCount() == 2);
    assert(Mods_Active(Mods_Loaded(0)) && Mods_Active(Mods_Loaded(1)));
}

static void set_test_stats(void)
{
    /* Fill test_stats and test_level_attr for ids 1..722 so that cards.c's
     * add_entry sees varied types (not all monster) and the Magic/Trap branch
     * can run.  The function is called identically in both modes so the disc
     * is identical in every process. */
    for (int id = 1; id <= 722; id++) {
        unsigned stats;
        unsigned char level_attr;
        int level, attribute;

        if (id == 5) {
            /* Magic: type 20 (bits 26-30), atk=0, def=0, no stars */
            stats = (20u << 26);
        } else if (id == 6) {
            /* Trap: type 21 (bits 26-30), atk=0, def=0, no stars */
            stats = (21u << 26);
        } else if (id == 7) {
            /* Ritual: type 22 (bits 26-30), atk=0, def=0, no stars */
            stats = (22u << 26);
        } else if (id == 8) {
            /* Equip: type 23 (bits 26-30), atk=0, def=0, no stars */
            stats = (23u << 26);
        } else {
            /* Monster: type = id % 20 (0..19) in bits 26-30.
             * attack/defense in tens stored in bits 0-8 / 9-17.
             * stars in bits 18-25. */
            int mtype = id % 20;          /* 0..19, monster type */
            int attack = id % 401;        /* 0..400, stored as attack/10 in bits 0-8 */
            int defense = id % 251;       /* 0..250, stored as defense/10 in bits 9-17 */
            int stars_val = id % 9;       /* 0..8, 0 = no star */
            stats = (unsigned)(mtype << 26);  /* type in bits 26-30 */
            stats |= (unsigned)attack;        /* bits 0-8: attack */
            stats |= (unsigned)(defense << 9); /* bits 9-17: defense */
            /* stars: first star in bits 22-25, second in bits 18-21.
             * Use stars_val; 0 means no star. */
            if (stars_val > 0) {
                stats |= (unsigned)(stars_val << 22);
                /* Clear second star bits so only one star is set. */
                stats &= ~(0xFu << 18);
            }
        }
        /* level_attr: low nibble = level (1..12), high nibble = attribute (1..6). */
        level = (id % 12) + 1;      /* 1..12 */
        attribute = (id % 6) + 1;   /* 1..6 */
        level_attr = (unsigned char)(level | (attribute << 4));
        test_stats[id - 1] = stats;
        test_level_attr[id] = level_attr;
    }
}

static long whole_file(const char *path, char *buffer, size_t size)
{
    FILE *file = fopen(path, "rb");
    size_t read;
    if (!file) return -1;
    read = fread(buffer, 1, size, file);
    fclose(file);
    return (long)read;
}

/* A file of the mod's as NEXT has it; one that is the same already is left alone, as an editor leaves it. */
static void copy_file(const char *next, const char *dir, const char *id, const char *name)
{
    char from[2048], to[2048], text[8192], now[8192];
    long length;
    FILE *file;
    snprintf(from, sizeof(from), "%s/mods/%s/%s", next, id, name);
    snprintf(to, sizeof(to), "%s/mods/%s/%s", dir, id, name);
    length = whole_file(from, text, sizeof(text));
    assert(length > 0 && (size_t)length < sizeof(text));
    if (whole_file(to, now, sizeof(now)) == length && !memcmp(now, text, (size_t)length)) return;
    file = fopen(to, "wb");
    assert(file);
    assert(fwrite(text, 1, (size_t)length, file) == (size_t)length);
    assert(!fclose(file));
}

static void copy_mod(const char *next, const char *dir, const char *id)
{
    copy_file(next, dir, id, "mod.json");
    for (int n = 0; n < T_FILES; n++) copy_file(next, dir, id, t_pictures[n]);
}

/* fresh DIR OUT */
static int mode_fresh(const char *dir, const char *out)
{
    FILE *file;
    set_test_stats();
    load_mods(dir);
    Cards_Build();
    Text_SortCards();
    file = open_dump(out);
    dump_tables(file);
    assert(!fclose(file));
    return 0;
}

/* A Save: NEXT's files over DIR's, taken as src/pc/platform/editor_data.c's project_apply does, for every active mod
 * rather than one. What it did, and the tables after it, go to OUT. Returns whether it applied. */
static int save(const char *dir, const char *next, const char *out)
{
    int accepted[16], index, all = 1, applied = 0;
    const int count = Mods_Count();
    char why[512] = "no mod's cards were reread", message[512];
    FILE *file;
    assert(count > 0 && count <= (int)(sizeof(accepted) / sizeof(accepted[0])));
    for (index = 0; index < count; index++) accepted[index] = 0;
    for (index = 0; index < count; index++) if (Mods_Active(index)) copy_mod(next, dir, Mods_Id(index));
    for (index = 0; index < count; index++) {
        if (!Mods_Active(index)) continue;
        if (Mods_RereadCards(index, message, sizeof(message))) {
            accepted[index] = 1;
        } else {
            if (all) snprintf(why, sizeof(why), "%s", message);
            all = 0;
        }
    }
    if (all) {
        applied = Cards_Refresh(message, sizeof(message));
        /* A second Save right after the first ends in the same place. */
        if (applied) applied = Cards_Refresh(message, sizeof(message));
        if (!applied) snprintf(why, sizeof(why), "%s", message);
    }
    if (!applied)
        for (index = 0; index < count; index++) if (accepted[index]) Mods_RereadUndo(index);
    file = open_dump(out);
    fprintf(file, "%s%s\n", applied ? "applied" : "refused: ", applied ? "" : why);
    dump_tables(file);
    assert(!fclose(file));
    return applied;
}

/* refresh DIR NEXT OUT [BACK OUT2]: a start with DIR's files, a Save of NEXT's, and one of BACK's after it. */
static int mode_refresh(const char *dir, const char *next, const char *out, const char *back, const char *out2)
{
    set_test_stats();
    load_mods(dir);
    load_mods(dir);
    Cards_Build();
    Text_SortCards();
    ArtCache_Start("", 0, NULL); /* as main.c does after the build: what comes now, a Save brings */
    if (save(dir, next, out) && back) save(dir, back, out2);
    return 0;
}

/* --- the driver ---------------------------------------------------------- */

static char *slurp(const char *path, size_t *length)
{
    char *text;
    FILE *file = fopen(path, "rb");
    assert(file);
    assert(!fseek(file, 0, SEEK_END));
    *length = (size_t)ftell(file);
    assert(!fseek(file, 0, SEEK_SET));
    text = malloc(*length + 1);
    assert(text);
    assert(fread(text, 1, *length, file) == *length);
    text[*length] = '\0';
    assert(!fclose(file));
    return text;
}

/* The first line of each that differs, side by side. */
static void report(const char *expected, size_t expected_length, const char *got, size_t got_length)
{
    size_t at = 0, left, right, start, end;
    while (at < expected_length && at < got_length && expected[at] == got[at]) at++;
    left = at < expected_length ? at : expected_length;
    right = at < got_length ? at : got_length;
    start = left;
    while (start > 0 && expected[start - 1] != '\n') start--;
    end = start;
    while (end < expected_length && expected[end] != '\n') end++;
    fprintf(stderr, "  a fresh start has: %.*s\n", (int)(end - start), expected + start);
    start = right;
    while (start > 0 && got[start - 1] != '\n') start--;
    end = start;
    while (end < got_length && got[end] != '\n') end++;
    fprintf(stderr, "  the refresh has:   %.*s\n", (int)(end - start), got + start);
}

static int compare(int seed, int refused, const char *fresh_path, const char *refresh_path)
{
    size_t expected_length, got_length;
    char *expected = slurp(fresh_path, &expected_length);
    char *got = slurp(refresh_path, &got_length);
    char *body = strchr(got, '\n');
    size_t line, body_length;
    int bad = 0;
    if (!body) {
        fprintf(stderr, "seed %d: the refresh dump has no line saying what it did\n", seed);
        bad = 1;
    } else {
        line = (size_t)(body - got);
        body++;
        body_length = got_length - (size_t)(body - got);
        if (refused ? line < 8 || strncmp(got, "refused:", 8) != 0 : line != 7 || strncmp(got, "applied", 7) != 0) {
            fprintf(stderr, "seed %d: expected %s, the refresh said \"%.*s\"\n", seed,
                    refused ? "a refusal" : "that it applied", (int)line, got);
            bad = 1;
        } else if (body_length != expected_length || memcmp(body, expected, expected_length) != 0) {
            fprintf(stderr, "seed %d: the tables are not a fresh start's\n", seed);
            report(expected, expected_length, body, body_length);
            bad = 1;
        }
    }
    free(expected);
    free(got);
    return bad;
}

/* One mode of this executable, in a process of its own (paths in quotes). */
static void run(const char *command_line, int seed)
{
    int status;
#ifdef _WIN32
    /* cmd /c takes the first and the last quote of a line that begins with one: a pair more, for it. */
    char line[8300];
    snprintf(line, sizeof(line), "\"%s\"", command_line);
    command_line = line;
#endif
    status = system(command_line);
    if (status) {
        fprintf(stderr, "seed %d: %s: exit %d\n", seed, command_line, status);
        exit(1);
    }
}

static int driver(const char *self)
{
    char one[SCRATCH_MAX], two[SCRATCH_MAX], first_files[SCRATCH_MAX], command[8192];
    char fresh_path[2048], refresh_path[2048], start_path[2048], back_path[2048];
    TCase *c = malloc(sizeof(*c));
    const char *env = getenv("CARDS_REFRESH_SEEDS");
    const char *first_env = getenv("CARDS_REFRESH_FIRST"); /* the first seed, to run a range apart */
    int seeds = 300, first = 1, seed;
    assert(c);
    if (env && *env && atoi(env) > 0) seeds = atoi(env);
    if (first_env && atoi(first_env) > 0) first = atoi(first_env);
    assert(scratch_dir(root, sizeof(root), "memories-card-refresh"));
    make_dir("one");
    make_dir("two");
    make_dir("first");
    snprintf(one, sizeof(one), "%s/one", root);
    snprintf(two, sizeof(two), "%s/two", root);
    snprintf(first_files, sizeof(first_files), "%s/first", root);
    set_root(one);
    make_dir("mods");
    make_dir("mods/refa");
    make_dir("mods/refb");
    set_root(two);
    make_dir("mods");
    make_dir("mods/refa");
    make_dir("mods/refb");
    set_root(first_files);
    make_dir("mods");
    make_dir("mods/refa");
    make_dir("mods/refb");
    snprintf(fresh_path, sizeof(fresh_path), "%s/fresh.txt", root);
    snprintf(refresh_path, sizeof(refresh_path), "%s/refresh.txt", root);
    snprintf(start_path, sizeof(start_path), "%s/start.txt", root);
    snprintf(back_path, sizeof(back_path), "%s/back.txt", root);
    for (seed = first; seed < first + seeds; seed++) {
        build_case(c, (unsigned)seed);
        int refused = c->expected_refused;
        /* One case in two is also saved back to what it was: the second Save starts from tables a Save made. */
        int back = !refused && seed % 2;
        set_root(one);
        write_case(c, 0);
        set_root(two);
        write_case(c, 1);
        set_root(first_files);
        write_case(c, 0);
        set_root(root);
        if (back) {
            snprintf(command, sizeof(command), "\"%s\" fresh \"%s\" \"%s\"", self, one, start_path);
            run(command, seed);
        }
        /* A refusal is expected to leave the old file's tables: F1's own dump
         * comes first, because the refresh mode writes F2 over DIR. */
        snprintf(command, sizeof(command), "\"%s\" fresh \"%s\" \"%s\"", self, refused ? one : two, fresh_path);
        run(command, seed);
        snprintf(command, sizeof(command), "\"%s\" refresh \"%s\" \"%s\" \"%s\"", self, one, two, refresh_path);
        if (back) snprintf(command + strlen(command), sizeof(command) - strlen(command), " \"%s\" \"%s\"", first_files, back_path);
        run(command, seed);
        if (compare(seed, refused, fresh_path, refresh_path) || (back && compare(seed, 0, start_path, back_path))) {
            char json[8192];
            int mod, second;
            fprintf(stderr, "cards refresh: seed %d differs%s\n", seed,
                    refused ? " (a change other than a number was expected to be refused)" : "");
            /* The seed's two files, as the cases built them: what the mismatch
             * was made of. */
            for (second = 0; second < 2; second++) {
                for (mod = 0; mod < 2; mod++) {
                    mod_json(json, sizeof(json), c, mod, second);
                    fprintf(stderr, "F%d %s: %s\n", second + 1, mod ? "refb" : "refa", json);
                }
            }
            free(c);
            return 1;
        }
    }
    free(c);
    printf("cards refresh: %d seeds: ok\n", seeds);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 1) return driver(argv[0]);
    if (argc == 4 && !strcmp(argv[1], "fresh")) return mode_fresh(argv[2], argv[3]);
    if (argc == 5 && !strcmp(argv[1], "refresh")) return mode_refresh(argv[2], argv[3], argv[4], NULL, NULL);
    if (argc == 7 && !strcmp(argv[1], "refresh")) return mode_refresh(argv[2], argv[3], argv[4], argv[5], argv[6]);
    fprintf(stderr, "usage: %s [fresh DIR OUT | refresh DIR NEXT OUT [BACK OUT2]]\n", argv[0]);
    return 2;
}
