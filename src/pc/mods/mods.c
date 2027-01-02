/* The mod system (mods.h): finding mods, applying them, and the services
 * they are given (modapi.h).
 *
 * A mod is a directory with a mod.json in it. The release's own mods sit in
 * `mods/` beside the executable; a player's own go in the mods directory of
 * their user directory (paths.h), and win when both hold the same id. The
 * manifest names the mod, says whether it needs a restart, and carries two
 * kinds of content, either or both:
 *
 *  - code: one object file, the same on every system, which the game's own
 *    loader (object_loader.c) links in when the mod is first applied and
 *    keeps for as long as the game runs (unloading one while the game holds
 *    pointers into it is how a port crashes for no visible reason);
 *  - data overrides, which replace or patch what the disc delivers, so that
 *    a mod of card statistics or artwork needs no code at all.
 *
 * What a mod may reach is the host table in modapi.h. There is no network
 * call in it and no way to name a file outside the mod's own directory and
 * its private data directory: Paths_Contained refuses absolute paths, "..",
 * and drive letters. A mod's code is still native code in this process,
 * which is what makes a mod like 3D Monsters possible at all, so the window
 * shows where each mod came from and the notes say plainly that installing
 * one is trusting it. */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE   /* MAP_ANONYMOUS, MAP_FIXED_NOREPLACE */
#include "pc/compat/fs.h"
#include "mods.h"
#include "modapi.h"
#include "exports.h"
#include "object_loader.h"
#include "json.h"
#include "manifest_code.h"
#include "events.h"
#include "hooks.h"
#include "model_rows.h"
#include "lua_runtime.h"
#include "lua_yfm.h"
#include "lua_view.h"
#include "lua_game.h"
#include "lua_model.h"
#include "pc/audio/replace.h"
#include "pc/platform/paths.h"
#include "pc/platform/settings.h"
#include "pc/platform/platform.h"
#include "pc/platform/menu.h"
#include "pc/platform/loading.h"
#include "pc/debug/log.h"
#include "pc/debug/symbols.h"
#include "pc/sdk/disc.h"
#include "pc/sdk/display.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <limits.h>
#include <png.h>
#include <pthread.h>
#include <signal.h>
#ifdef __SSE2__
#include <emmintrin.h>
#endif
#include "pc/compat/mman.h"
#include "pc/memory.h" /* the mods' packet area */
#include "pc/models/model_check.h" /* what a bigger model draws into of it */
#include "pc/models/skins.h"
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#define ID_MAX 64
#define NAME_MAX_ 96
#define PATH_MAX_ 1024
#define STATUS_MAX 512
#define SECTOR 2048
#define REGIONS_MAX 64
#define PATCHES_MAX 1024
/* One MODEL.MRG record (Model_LoadMonsterMerge, src/game/model.h). */
#define MODEL_RECORD_SECTORS 0x114
/* Where a native extra reads a mod's model's record (host_disc_read): model
 * i from MODEL_SECTORS + i records on, past every position the drive can
 * address, so no file of the disc moves for them. */
#define MODEL_SECTORS 0x1000000
#define MODELS_MAX 0x7FFF        /* model ids 0x8000 up, kept plus one in a u16 (pc/cards/cards.h) */
#define MODEL_WINDOWS 2          /* the battle's two model slots */
/* A bigger model's file: its model data (the record's first stage, 96
 * sectors on the disc) is MODEL_GEOMETRY_MAX sectors at most, and the
 * record's other stages, MODEL_TAIL_SECTORS, follow it. The battle parses
 * that data in an arena of the slot's past guest RAM (MODEL_ARENA_BASE,
 * held free by guest/image.c), the third arena for checking one first. */
#define MODEL_STAGE0_SECTORS 96
#define MODEL_TAIL_SECTORS (MODEL_RECORD_SECTORS - MODEL_STAGE0_SECTORS)
#define MODEL_GEOMETRY_MAX 512
/* A model's own texture pages ("texture_pages"), after the record's other
 * stages: 64x256 halfwords of VRAM each, 16 sectors, the slot drawing from
 * a texture bank of its own (src/pc/cards/battle_models.h). */
#define MODEL_PAGE_SECTORS 16
#define MODEL_PAGES_MAX 8
#ifndef MODEL_ARENA_BASE        /* a test's own (tests/pc/disc_test.c) */
#define MODEL_ARENA_BASE 0x90A00000u
#endif
#define MODEL_ARENA_SIZE 0x180000u
#define MODEL_ARENAS (MODEL_WINDOWS + 1)

#define OBJECT_MAX (64u << 20)   /* object_loader.c's own limit */

typedef struct {
    char id[ID_MAX];
    char name[NAME_MAX_];
    char directory[PATH_MAX_];
    char library[NAME_MAX_];     /* empty when the mod is data only */
    char status[STATUS_MAX];
    char warnings[STATUS_MAX];   /* what the manifest got wrong: shown again whenever status is reset */
    int mips_modules;            /* its control modules the MIPS interpreter would run (check_model_modules) */
    char mips_where[160];        /* and where they are, for its one warning */
    int mips_more;               /* places past what mips_where holds */
    int native_modules;          /* its control modules a code mod's C runs (mod API 29) */
    char native_owner[ID_MAX];   /* the first one's mod */
    int native_more;             /* another mod's C runs others */
    char modules[STATUS_MAX];    /* its module note (Mods_ModuleNote) */
    char mips_said[STATUS_MAX];  /* the MIPS warning last said on stderr */
    const char *origin;         /* "shipped", "folder" or "installed", for the window */
    int restart;                 /* the manifest asks for a fresh process */
    int replay_data;             /* "replay_data": false keeps its mod-data/ out of the replays made with it (1: default) */
    int data_told;               /* the recorder had its turn with that folder (code_starts) */
    ModsDataRead *data_reads;    /* the files of its mod-data/ it has read: what they were when it last opened each (replays) */
    unsigned data_read_count;
    int data_read_overflow;      /* it read more than the record holds */
    int default_enabled;
    int enabled;                 /* the player's choice, from the settings */
    int active;                  /* and whether it is in place right now */
    int failed;
    int initialized;
    int data_prepared;
    int broken;                  /* it failed to load; it cannot be applied */
    int removed;                 /* its folder was deleted while the game runs (Mods_Forget) */
    int *runtime_options;
    unsigned sequence;
    unsigned code_hash;
    LoadedObject object;         /* the mod's code, once loaded */
    MemoriesMod hooks;
    MemoriesModHost host;
    JsonDocument *manifest;
    JsonDocument *live_manifest; /* what "drops", "decks" and "ui" are read from after a Save; NULL: the manifest */
    JsonDeferred fusions; /* "fusions", read from the file as it is used */
    const JsonValue *data;       /* the "data" array, applied when enabled */
    long long file_size, file_time; /* of mod.json: what a refusal names */
    JsonDeferred cards;          /* "cards", read from the file for Cards_Build and gone */
    JsonDocument *cards_read;    /* while Cards_Build reads them */
    int refused;                 /* mod_budget.h: off for this run, and says why */
    char refusal[160];           /* that why, for a replay's differences (Mods_ReplayDifferences) */
    const JsonValue *models;     /* the "models" array: battle models the mod adds */
    char textures[PATH_MAX_];    /* a texture pack directory inside the mod, or empty */
    const JsonValue *assets;     /* named image replacements from mod.json, or NULL */
    char asset_dir[PATH_MAX_];   /* "assets": a directory whose PNGs are named by their path */
    const JsonValue *audio;      /* the "audio" object: replacement sounds (src/pc/audio/replace.h) */
    char script[PATH_MAX_];      /* "script": a Lua script, relative to the mod's directory (lua_runtime.h) */
    unsigned script_hash;        /* its bytes */
    MemoriesLua *lua;            /* its state, while the mod is applied and it had no error */
    int script_game;             /* "script_game": it reaches the game's own functions and variables (yfm.game) */
    unsigned char *script_state; /* its yfm.state as a save state has it, then as it was declared; NULL: it has none */
    int sounds;                  /* its code added sounds of its own (host->sound_add) */
    unsigned hud_hidden;         /* MEMORIES_HUD_* parts it hides (host->hide_hud) */
    int packets_refused;         /* it was refused packet area, which is said once (host_packet_area) */
    unsigned script_hud;         /* the same of its script (yfm.hud.hide), which its end takes back */
    unsigned script_pads[2];     /* the buttons its script keeps from the game (yfm.input.take) */
    int stopping;                /* its script's stop() was called: not again, from inside it either */
} Mod;

/* One stretch of the disc a mod replaces, and one run of patched bytes
 * inside a sector. Both are read from interrupt context (Mods_DiscSector),
 * so they are built before they are published and nothing frees them while
 * `overrides_live` is set. */
typedef struct {
    int mod, lba, sectors, file;
    unsigned char *image;    /* the replacement file, mapped read-only */
    size_t image_size, mapped;
    unsigned hash;
} Region;

typedef struct {
    int mod, lba, offset, length, file;
    unsigned char *bytes;
} Patch;

/* File identities remain retail LBAs; only readers see the virtual positions.
 * A patch's lba is file-relative when file >= 0, physical otherwise. */
typedef struct {
    int retail_lba, retail_sectors, lba, sectors, reserved;
    unsigned retail_size, size;
} DiscFile;
static DiscFile disc_files[REGIONS_MAX];
static int disc_file_count, disc_layout_frozen, preparing_data;

static Mod mods[MODS_MAX];
static int mod_count;
/* Each mod's settings as it was started with (Mods_RuntimeOption), taken once and kept. Here and not on the heap: on
 * arm64 a heap block is in every save state, and a play from here's start state, saved in another process, freed the
 * block under mods[] when a saved block's token met it (issue #573). For the whole session, every mod started in it:
 * twice the settings a replay carries (REPLAY_OPTIONS_MAX); a mod past it fails to start, as when the block's malloc
 * failed. */
#define RUNTIME_OPTIONS_MAX 8192
static int runtime_option_pool[RUNTIME_OPTIONS_MAX];
static int runtime_options_used;
static unsigned activation_sequence;
static unsigned change_count;   /* Mods_Changes */
static int scanned;
static int shut_down;   /* Mods_Shutdown has run: no mod code is called again */

static Region regions[REGIONS_MAX];
static int region_count;
/* The models mods add ("models"): only their files' names, sizes and hashes
 * are kept. A record is read when it is wanted, into the window of the
 * battle slot that loads it (Mods_ModelWindow) or for a native extra
 * (host_disc_read, at Mods_ModelSector). */
#include "saved_text.inc"
#include "pc/free_duel/face_entry.h"
#include "mod_budget.h"
#include "link.h"
typedef struct {
    int mod;
    char *name;
    /* A save state holds this block and not the manifest: nothing here may
     * point into one once the cards are built, when `base` becomes `base_card`.
     * (A load leaves a live one as it is, but makes one that is gone again.) */
    const JsonValue *base;
    int base_card, base_set;
    char *path;
    unsigned size, hash;
    int stale;      /* its file was found gone or changed: not read again until the next launch */
    int geometry;   /* sectors of model data of a model bigger than a record; 0 for a record */
    int pages;      /* its own texture pages, after the record's other stages */
    int sound;      /* looked over (Mods_SetModelCheck): 1 good, -1 not, 0 not yet */
    int uses;       /* of a script's own file: how many have it (Mods_ModelFileDone) */
    int skin;       /* it has no record, only a .glb over its base's body (pc/models/skins.h): it loads as its base, and nothing is wrong */
} ModModel;
static ModModel *models;
static ModModel model_files[MODS_MODEL_FILES]; /* a script's own (Mods_ModelFile); a free one has no path */
/* Their paths, not of the heap: they come as the game runs, and a state's load puts the translated build's heap back. */
static char model_file_paths[MODS_MODEL_FILES][PATH_MAX_];
static int model_count, model_capacity;
static int models_settled; /* Mods_ModelsSettle was called: the cards are built */
static unsigned char *arenas[MODEL_ARENAS];
/* The battle slots whose window holds a bigger model that has not been
 * parsed yet (Mods_ModelPending). */
static int pending[MODEL_WINDOWS];
/* The texture pages of the model in each battle slot's window. */
static unsigned char *window_pages[MODEL_WINDOWS];
static int window_page_count[MODEL_WINDOWS];
/* The battle slots' windows: MODEL_RECORD_SECTORS sectors each from
 * window_lba, past the disc and the files it relocates, where the drive
 * reads the record the slot's last load asked for. Mods_DiscSector reads
 * them from interrupt context: the buffers are allocated once, with the
 * first model, and only written while no transfer runs. */
static unsigned char *window_data[MODEL_WINDOWS];
static int window_model[MODEL_WINDOWS] = {-1, -1};
static int window_lba = -1;
static int read_model(int model, int first, int count, unsigned char *out);
static Patch patches[PATCHES_MAX];
static int patch_count;
static int published_regions, published_patches;
/* The mods applied at startup, in the order they were loaded. */
static int loaded[MODS_MAX], loaded_count;
static volatile int overrides_live;
static int override_low, override_high;
static void activate(int index, int on);
/* A script mod's callbacks (lua_runtime.h, at the bottom of this file). */
static void script_pictures_bury(void);
static void lua_call_script(int i, const char *name);
/* The mods are called from inside a frame that is being drawn, or a state that is being applied: none of the game's own can be
 * drawn from there (yfm.game.call). */
static int no_frame;
static void lua_release_script(int i);
static void lua_stop_script(int i);
static void lua_start_script(int i);
static unsigned read_script_hash(const Mod *mod);

static unsigned hash_bytes(unsigned hash, const void *data, size_t size)
{
    const unsigned char *bytes = data;
    for (size_t i = 0; i < size; i++) hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}

static void say(const char *format, ...)
{
    char message[512];
    va_list arguments;
    if (!Log_Wanted(LOG_MODS)) return;
    va_start(arguments, format);
    vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    LOG(LOG_MODS, "%s", message);
}

/* A manifest's id, name and file names are cut to fit their fields, between
 * two UTF-8 characters. */
static void copy_text(char *out, size_t size, const char *text)
{
    size_t length = strlen(text);
    if (length >= size) length = Menu_TextFit(text, size - 1);
    memcpy(out, text, length);
    out[length] = '\0';
}

static void note(Mod *mod, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(mod->status, sizeof(mod->status), format, arguments);
    va_end(arguments);
    Menu_TextTrim(mod->status);
    fprintf(stderr, "memories-pc: mod %s: %s\n", mod->id, mod->status);
}

/* Something the player should see that does not stop the mod: added to its
 * status after whatever is there, so several warnings show together. With
 * `lasting` it is also kept in `warnings`, which status goes back to when
 * the mod is applied again (a manifest's problems do not go away). */
static void warn(Mod *mod, int lasting, const char *format, ...)
{
    char message[STATUS_MAX];
    va_list arguments;
    size_t length;
    va_start(arguments, format);
    vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    fprintf(stderr, "memories-pc: mod %s: warning: %s\n", mod->id, message);
    length = strlen(mod->status);
    snprintf(mod->status + length, sizeof(mod->status) - length, "%s%s", length ? "; " : "", message);
    Menu_TextTrim(mod->status);
    if (lasting) {
        length = strlen(mod->warnings);
        snprintf(mod->warnings + length, sizeof(mod->warnings) - length, "%s%s", length ? "; " : "", message);
        Menu_TextTrim(mod->warnings);
    }
}

/* --- settings -------------------------------------------------------- */

/* The setting of a mod with "on_for" that says the other mods turned it on, not the player (turn_on_for_others). */
#define MODS_ON_FOR_OTHERS "on_for_others"

/* Both names return 0 when they do not fit: a cut name would be another
 * setting, so the caller treats it as unset. A mod id always fits (ID_MAX);
 * a key a mod passes may not. */
static int setting_key(char *out, size_t size, const char *id, const char *key)
{
    int length = key ? snprintf(out, size, "mod.%s.%s", id, key) : snprintf(out, size, "mod.%s", id);
    return length >= 0 && (size_t)length < size;
}

/* MEMORIES_MOD_<ID>, or MEMORIES_MOD_<ID>_<KEY> for one of its settings,
 * uppercased, with everything that is not a letter or a digit turned into an
 * underscore: MEMORIES_MOD_3D_MONSTERS=0 for a test run. */
static int environment_name(char *name, size_t size, const char *id, const char *key)
{
    size_t i;
    int length = snprintf(name, size, "MEMORIES_MOD_%s%s%s", id, key ? "_" : "", key ? key : "");
    if (length < 0 || (size_t)length >= size) return 0;
    for (i = strlen("MEMORIES_MOD_"); name[i]; i++) {
        name[i] = isalnum((unsigned char)name[i]) ? (char)toupper((unsigned char)name[i]) : '_';
    }
    return 1;
}

static int environment_choice(const char *id, int fallback)
{
    char name[ID_MAX + 16];
    const char *text;
    if (!environment_name(name, sizeof(name), id, NULL)) return fallback;
    text = getenv(name);
    return text && *text ? atoi(text) != 0 : fallback;
}

/* --- the host table -------------------------------------------------- */

static Mod *owner(const MemoriesModHost *host)
{
    return host ? (Mod *)host->reserved : NULL;
}

static int host_applied(const MemoriesModHost *host)
{
    Mod *mod = owner(host);
    return mod && mod->enabled;
}

static void host_log(const MemoriesModHost *host, const char *format, ...)
{
    char message[512];
    va_list arguments;
    Mod *mod = owner(host);
    if (!Log_Enabled(LOG_MODS)) return; /* a mod may log every frame: traced only */
    va_start(arguments, format);
    vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    LOG(LOG_MODS, "%s: %s", mod ? mod->id : "mod", message);
}

static int host_log_enabled(const MemoriesModHost *host)
{
    (void)host;
    return Log_Enabled(LOG_MODS);
}

static FILE *host_open_asset(const MemoriesModHost *host, const char *relative)
{
    Mod *mod = owner(host);
    char path[PATH_MAX_];
    if (!mod || !Paths_Contained(relative)) return NULL;
    if (snprintf(path, sizeof(path), "%s/%s", mod->directory, relative) >= (int)sizeof(path)) return NULL;
    return fopen(path, "rb");
}

/* What a replay needs to know of a mod's own folder (Mods_ReplayDataReadAt): for each file the mod opened for reading, what it
 * was then (modification time and size), the last time it was opened and found; for a file it looked for and did not find,
 * that it was not there (size -1: a mod that kept its defaults because it had no ini has read that, and an ini the player adds
 * after is a change). A file the mod opens for writing, "w", "a" or with a "+", is its own from then on (its record goes: a
 * mod that saves its config is not a mod whose file changed under it; a failed open of that kind changes nothing), and one it
 * opened and never wrote, is the one it read; a failed re-open of a file it read keeps what it read (the file has gone).
 * Names are compared as the file system does (no case on Windows and macOS). Only the files right in the folder are kept
 * (the others are not copied); too many is an overflow. */
#define DATA_READ_MAX 64

static int same_data_name(const char *a, const char *b)
{
#if defined(_WIN32) || defined(__APPLE__)
    for (; *a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b); a++, b++) {}
    return !*a && !*b;
#else
    return !strcmp(a, b);
#endif
}

static void note_data_open(Mod *mod, const char *relative, const char *path, const char *mode, int opened)
{
    struct stat info;
    unsigned i;
    int writing = strpbrk(mode, "wa+") != NULL, absent = !opened;
    if (strchr(relative, '/') || strchr(relative, '\\') || strlen(relative) >= sizeof(mod->data_reads[0].name)) return;
    for (i = 0; i < mod->data_read_count; i++)
        if (same_data_name(mod->data_reads[i].name, relative)) break;
    if (writing) {
        if (opened && i < mod->data_read_count) mod->data_reads[i] = mod->data_reads[--mod->data_read_count];
        return;
    }
    if (opened && (stat(path, &info) || !S_ISREG(info.st_mode))) absent = 1;   /* a folder or a file that went: not a file read */
    /* A file the mod read and now cannot open (the player deleted it): keep what it read, so F8 sees the file gone and the mod
     * changed; the mod may still hold what it read, and a play's mod would find nothing. */
    if (absent && i < mod->data_read_count && mod->data_reads[i].size >= 0) return;
    if (i == mod->data_read_count) {
        if (i == DATA_READ_MAX || (!mod->data_reads && !(mod->data_reads = calloc(DATA_READ_MAX, sizeof(*mod->data_reads))))) {
            mod->data_read_overflow = 1;
            return;
        }
        mod->data_read_count++;
        snprintf(mod->data_reads[i].name, sizeof(mod->data_reads[i].name), "%s", relative);
    }
    mod->data_reads[i].modified = absent ? 0 : (long long)info.st_mtime;
    mod->data_reads[i].size = absent ? -1 : (long long)info.st_size;
}

static FILE *host_open_data(const MemoriesModHost *host, const char *relative, const char *mode)
{
    Mod *mod = owner(host);
    FILE *file;
    char relative_path[PATH_MAX_], path[PATH_MAX_];
    if (!mod || !Paths_Contained(relative) || !mode) return NULL;
    if (snprintf(relative_path, sizeof(relative_path), "mod-data/%s/%s", mod->id, relative) >= (int)sizeof(relative_path)) {
        return NULL;
    }
    if (Paths_User(path, sizeof(path), relative_path)) return NULL;
    file = fopen(path, mode);
    note_data_open(mod, relative, path, mode, file != NULL);
    return file;
}

static int host_setting(const MemoriesModHost *host, const char *key, int fallback)
{
    Mod *mod = owner(host);
    char name[256];
    const char *text;
    if (!mod || !key || !*key) return fallback;
    text = environment_name(name, sizeof(name), mod->id, key) ? getenv(name) : NULL;
    if (text && *text) return (int)strtol(text, NULL, 0);
    if (!setting_key(name, sizeof(name), mod->id, key)) return fallback;
    return Settings_GetNamed(name, fallback);
}

static void host_set_setting(const MemoriesModHost *host, const char *key, int value)
{
    Mod *mod = owner(host);
    char name[256];
    /* The same keys a declared setting may have: a mod cannot write its own
     * load order, or a key the manager would refuse to show. */
    if (!mod || !Mods_SettingKeyValid(key) || !setting_key(name, sizeof(name), mod->id, key)) return;
    Settings_SetNamed(name, value);
}

static int host_disc_file_start(const MemoriesModHost *host, const char *iso_path)
{
    (void)host;
    return iso_path ? Memories_DiscFileStart(iso_path) : -1;
}

static int host_disc_read(const MemoriesModHost *host, int lba, int sectors, void *out)
{
    (void)host;
    if (!out || sectors <= 0) return 0;
    if (lba >= MODEL_SECTORS) return Mods_ModelRead(lba, sectors, out);
    return Memories_DiscReadSectors(lba, sectors, out);
}

int Mods_ModelRead(int lba, int sectors, void *out)
{
    int first;
    if (!out || sectors <= 0 || lba < MODEL_SECTORS) return 0;
    first = (lba - MODEL_SECTORS) % MODEL_RECORD_SECTORS;
    if (sectors > MODEL_RECORD_SECTORS - first) sectors = MODEL_RECORD_SECTORS - first;
    return read_model((lba - MODEL_SECTORS) / MODEL_RECORD_SECTORS, first, sectors, out);
}

unsigned short (*Mods_PadSource)(int port);

static unsigned short host_pad(const MemoriesModHost *host, int port)
{
    (void)host;
    return Mods_PadSource ? Mods_PadSource(port) : Platform_Pad(port);
}

static uint64_t host_now_us(const MemoriesModHost *host)
{
    struct timespec now;
    (void)host;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000u + (uint64_t)now.tv_nsec / 1000u;
}

static void *host_map_fixed(const MemoriesModHost *host, uintptr_t address, size_t size)
{
    void *wanted = (void *)address, *got;
    if (!owner(host) || !address || address % 0x10000u || !size || address + size < address) return NULL;
    /* On Windows compat/mman.h's VirtualAlloc, which refuses an address
     * that is already taken; the 64-bit game holds the mod arenas' range
     * from the start (image.c), and the mmap there gives it back first. */
    got = Memories_MapFixed(wanted, size, PROT_READ | PROT_WRITE, MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS,
                            -1, 0);
    return got == MAP_FAILED ? NULL : got;
}

/* The mods' packet area (API 22, src/pc/memory.h), mapped on the first ask: a packet's own pointer and its link agree there. A
 * mod that is refused is named, once: what it draws then goes into the game's buffer, which a big model runs past. */
static void *host_packet_area(const MemoriesModHost *host, size_t bytes)
{
    static int tried;
    Mod *mod = owner(host);
    void *area;
    if (!mod) return NULL;
    if (!tried) {
        tried = 1;
        if (Memories_MapModPackets()) {
            LOG(LOG_MODS, "packet area for mods at physical 0x%x, %u KiB", (unsigned)Memories_ModPacketPhysical,
                (unsigned)(Memories_ModPacketSize / 1024));
        } else {
            fprintf(stderr, "memories-pc: mods: no room for the mods' packet area: they use the game's\n");
        }
    }
    area = Memories_TakeModPackets(bytes);
    if (!area && bytes && !mod->packets_refused) {
        mod->packets_refused = 1;
        if (!Memories_ModPacketBase) Mods_Note(mod->id, "no room in memory for the mods' polygons: it has only the game's");
        else Mods_Note(mod->id, "asked for %u KiB of polygons in a frame that has %u KiB left", (unsigned)(bytes / 1024),
                       (unsigned)((Memories_ModPacketSize - Memories_ModPacketsUsed()) / 1024));
    }
    return area;
}

static int (*card_resolver)(const char *);
static unsigned card_signature;
void Mods_SetCardSignature(unsigned signature) { card_signature = signature; }
unsigned Mods_CardSignature(void) { return card_signature; }
static unsigned pack_signature;
void Mods_SetPackSignature(unsigned signature) { pack_signature = signature; }
unsigned Mods_PackSignature(void) { return pack_signature; }
void Mods_SetCardResolver(int (*resolve_card)(const char *)) { card_resolver = resolve_card; }
static int host_card_id(const MemoriesModHost *host, const char *identity)
{ (void)host; return card_resolver ? card_resolver(identity) : 0; }
static int (*duelist_resolver)(const char *);
void Mods_SetDuelistResolver(int (*resolve)(const char *)) { duelist_resolver = resolve; }
static int host_duelist_id(const MemoriesModHost *host, const char *identity)
{
    /* Duelists_Find answers -1 for one it does not have; the API says 0, as
       card_id does. */
    int id;
    (void)host;
    if (!duelist_resolver) return 0;
    id = duelist_resolver(identity);
    return id > 0 ? id : 0;
}
static long (*limit_source)(const char *);
void Mods_SetLimitSource(long (*source)(const char *)) { limit_source = source; }
long Mods_Limit(const char *name, long fallback)
{
    long value = limit_source && name ? limit_source(name) : -1;
    return value < 0 ? fallback : value;
}
static long host_limit(const MemoriesModHost *host, const char *name)
{ (void)host; return limit_source && name ? limit_source(name) : -1; }
static const char *(*menu_item_source)(int);
void Mods_SetMenuItemSource(const char *(*source)(int)) { menu_item_source = source; }
static const char *host_menu_item(const MemoriesModHost *host, int index)
{ (void)host; return menu_item_source ? menu_item_source(index) : NULL; }
/* Mods_SetAudioClips: the audio replacement's clips. */
static int (*clip_add)(int, const char *, const int16_t *, size_t, int, unsigned);
static int (*clip_play)(int, int, int, int);
static void (*clip_free)(int, int);
static int host_sound_add(const MemoriesModHost *host, const int16_t *samples, size_t frames, int channels,
                          unsigned rate)
{
    Mod *mod = owner(host);
    /* Only while applied: turning the mod off frees them (Mods_Apply), and
     * from MemoriesModInit, which runs once, they would not come back. */
    int sound = mod && mod->active && clip_add ? clip_add((int)(mod - mods), mod->id, samples, frames, channels, rate)
                                               : -1;
    if (sound > 0) mod->sounds = 1;
    return sound;
}
static int host_sound_play(const MemoriesModHost *host, int sound, int volume, int pan)
{
    Mod *mod = owner(host);
    return mod && mod->active && clip_play ? clip_play((int)(mod - mods), sound, volume, pan) : 0;
}
static void host_sound_free(const MemoriesModHost *host, int sound)
{
    Mod *mod = owner(host);
    if (mod && clip_free) clip_free((int)(mod - mods), sound);
}
/* The mouse (API 23): the window's own (Mods_SetMouse), and the mod that
 * asked for it captured, or for Escape, which lets both go when it is
 * turned off. Only that mod is given the Escape presses. */
static void (*mouse_motion)(int *, int *, unsigned *, int);
static void (*mouse_capture)(int);
static int mouse_captor = -1;
static void host_mouse(const MemoriesModHost *host, int *dx, int *dy, unsigned *buttons)
{
    Mod *mod = owner(host);
    int x = 0, y = 0;
    unsigned held = 0;
    if (mod && mod->active && mouse_motion) mouse_motion(&x, &y, &held, (int)(mod - mods) == mouse_captor);
    if (dx) *dx = x;
    if (dy) *dy = y;
    if (buttons) *buttons = held;
}
static void host_capture_mouse(const MemoriesModHost *host, int mode)
{
    Mod *mod = owner(host);
    int index = mod ? (int)(mod - mods) : -1;
    if (mode < 0 || mode > 2) mode = 1; /* any other truth value is 1, as it was */
    if (!mod || (mode && !mod->active)) return;
    if (mode) {
        mouse_captor = index;
    } else if (mouse_captor == index) {
        mouse_captor = -1;
    } else {
        return; /* another mod has it */
    }
    if (mouse_capture) mouse_capture(mode);
}
static void release_mouse(int index)
{
    if (mouse_captor == index) {
        mouse_captor = -1;
        if (mouse_capture) mouse_capture(0);
    }
}
void Mods_SetMouse(void (*motion)(int *dx, int *dy, unsigned *buttons, int escape), void (*capture)(int mode))
{
    mouse_motion = motion;
    mouse_capture = capture;
}
/* The pointer and the wheel (API 24): the window's own (Mods_SetPointer), and
 * the mod that took the wheel, which is given back when it is turned off. */
static int (*pointer_read)(int *, int *, unsigned *);
static int (*wheel_read)(void);
static void (*wheel_take)(int);
static int wheel_owner = -1;
static int host_pointer(const MemoriesModHost *host, int *x, int *y, unsigned *buttons)
{
    Mod *mod = owner(host);
    int px = 0, py = 0;
    unsigned held = 0;
    int inside = mod && mod->active && (int)(mod - mods) != mouse_captor && pointer_read && pointer_read(&px, &py, &held);
    if (x) *x = inside ? px : 0;
    if (y) *y = inside ? py : 0;
    if (buttons) *buttons = inside ? held : 0;
    return inside;
}
static int host_wheel(const MemoriesModHost *host)
{
    Mod *mod = owner(host);
    return mod && mod->active && (int)(mod - mods) == wheel_owner && wheel_read ? wheel_read() : 0;
}
static void host_take_wheel(const MemoriesModHost *host, int on)
{
    Mod *mod = owner(host);
    int index = mod ? (int)(mod - mods) : -1;
    if (!mod || (on && !mod->active)) return;
    if (on) {
        wheel_owner = index;
    } else if (wheel_owner == index) {
        wheel_owner = -1;
    } else {
        return; /* another mod has it */
    }
    if (wheel_take) wheel_take(on != 0);
}
static void release_wheel(int index)
{
    if (wheel_owner == index) {
        wheel_owner = -1;
        if (wheel_take) wheel_take(0);
    }
}
void Mods_SetPointer(int (*pointer)(int *x, int *y, unsigned *buttons), int (*wheel)(void), void (*take)(int on))
{
    pointer_read = pointer;
    wheel_read = wheel;
    wheel_take = take;
}
/* Typed text (API 28): the window's own (Mods_SetText), and the mod that took
 * the keyboard, which is given back when it is turned off. */
static void (*text_capture_fn)(int);
static int (*text_next_fn)(void);
static int text_owner = -1;
static void host_text_capture(const MemoriesModHost *host, int on)
{
    Mod *mod = owner(host);
    int index = mod ? (int)(mod - mods) : -1;
    if (!mod || (on && !mod->active)) return;
    if (on) {
        /* A new owner starts with nothing waiting: keys typed for the mod that had the keyboard (or sent with the
         * control channel's `key` while none had it) are not this one's. */
        if (text_owner != index && text_next_fn)
            while (text_next_fn()) {
            }
        text_owner = index;
    } else if (text_owner == index) {
        text_owner = -1;
    } else {
        return; /* another mod has it */
    }
    if (text_capture_fn) text_capture_fn(on >= 2 ? 2 : on != 0);
}
static int host_text_key(const MemoriesModHost *host)
{
    Mod *mod = owner(host);
    return mod && mod->active && (int)(mod - mods) == text_owner && text_next_fn ? text_next_fn() : 0;
}
static void release_text(int index)
{
    if (text_owner == index) {
        text_owner = -1;
        if (text_capture_fn) text_capture_fn(0);
    }
}
void Mods_SetText(void (*capture)(int on), int (*next)(void))
{
    text_capture_fn = capture;
    text_next_fn = next;
}
/* The parts of the port's HUD the applied mods hide (host->hide_hud). */
static void host_hide_hud(const MemoriesModHost *host, unsigned mask)
{
    Mod *mod = owner(host);
    if (mod && mod->active) mod->hud_hidden = mask;
}
unsigned Mods_HiddenHud(void)
{
    unsigned mask = 0;
    for (int i = 0; i < mod_count; i++)
        if (mods[i].active) mask |= mods[i].hud_hidden | mods[i].script_hud;
    return mask;
}
static const char *(*notes_source)(int);
static int (*tag_source)(int, const char *, char *, size_t);
void Mods_SetCardNotes(const char *(*notes)(int), int (*tag)(int, const char *, char *, size_t))
{
    notes_source = notes;
    tag_source = tag;
}
static const char *host_card_notes(const MemoriesModHost *host, int id)
{ (void)host; return notes_source ? notes_source(id) : NULL; }
static int host_card_tag(const MemoriesModHost *host, int id, const char *key, char *out, size_t size)
{
    (void)host;
    if (out && size) *out = '\0';
    return tag_source ? tag_source(id, key, out, size) : -1;
}
static int host_subscribe(const MemoriesModHost *host, unsigned event, int priority, MemoriesModCallback callback)
{ return owner(host) ? Mods_Subscribe((int)(owner(host) - mods), event, priority, callback) : 0; }
static void host_unsubscribe(const MemoriesModHost *host, int token)
{ if (owner(host)) Mods_Unsubscribe((int)(owner(host) - mods), token); }
static int host_register_state(const MemoriesModHost *host, void *data, size_t size, unsigned version)
{ return owner(host) ? Mods_RegisterState((int)(owner(host) - mods), data, size, version) : 0; }

static int host_hook(const MemoriesModHost *host, void *function, void *replacement, void **original)
{ return owner(host) ? Hooks_Add((int)(owner(host) - mods), function, replacement, original) : 0; }
static void host_unhook(const MemoriesModHost *host, int token)
{ if (owner(host)) Hooks_Remove((int)(owner(host) - mods), token); }
static void *host_symbol(const MemoriesModHost *host, const char *name)
{ return owner(host) && name ? Mods_Lookup(name) : NULL; }
static int host_provide(const MemoriesModHost *host, const char *name, void *pointer)
{ return owner(host) ? Mods_Provide((int)(owner(host) - mods), name, pointer) : 0; }
static void *host_find(const MemoriesModHost *host, const char *qualified)
{ return owner(host) ? Mods_Find(qualified) : NULL; }

/* --- a model's control modules as a mod's C (API 29) ------------------ */

static int (*module_disc_shape)(int primary, int slot, uint32_t identifier, uint32_t span, const char *sha256);

static int host_model_module(const MemoriesModHost *host, const MemoriesModelModule *row)
{
    Mod *mod = owner(host);
    char why[160];
    int token, index;
    if (!mod) return 0;
    index = (int)(mod - mods);
    token = ModelRows_Add(index, row, why, sizeof(why));
    if (!token) {
        say("%s: model_module refused: %s", mod->id, why);
        warn(mod, 1, "model_module: %s", why);
        return 0;
    }
    /* What it claims, one line a slot: tools/pc/model_oracle.py --mod reads
     * these to know where the mod's C is to run. */
    for (int slot = 0; slot < 2; slot++) {
        int shape;
        const char *kind = row->kind == MEMORIES_MODEL_PRIMARY ? "primary" : "variant";
        char sha256[65];
        if (row->slot != MEMORIES_MODEL_SLOT_BOTH && (int)row->slot != slot) continue;
        for (int i = 0; i < 64; i++) sha256[i] = (char)tolower((unsigned char)row->sha256[i]);
        sha256[64] = '\0';
        say("%s: model_module %s slot %c identifier %u span %u sha256 %s%s token %d", mod->id, kind, slot ? 'B' : 'A',
            (unsigned)row->identifier, (unsigned)row->span, sha256,
            row->flags & MEMORIES_MODEL_OVER_DISC ? " over the disc" : "", token);
        /* The disc's own bytes: its C runs unless the row says otherwise. */
        shape = module_disc_shape ? module_disc_shape(row->kind == MEMORIES_MODEL_PRIMARY, slot, row->identifier,
                                                      row->span, sha256)
                                  : 0;
        if (shape > 0) {
            if (row->flags & MEMORIES_MODEL_OVER_DISC)
                say("%s: model_module %s slot %c identifier %u stands over the disc's C for shape %d", mod->id, kind,
                    slot ? 'B' : 'A', (unsigned)row->identifier, shape);
            else
                say("%s: model_module %s slot %c identifier %u is the disc's code for shape %d, whose own C runs "
                    "first (MEMORIES_MODEL_OVER_DISC puts this one before it)", mod->id, kind, slot ? 'B' : 'A',
                    (unsigned)row->identifier, shape);
        }
    }
    return token;
}
static void host_model_module_remove(const MemoriesModHost *host, int token)
{ if (owner(host)) ModelRows_Remove((int)(owner(host) - mods), token); }
static uint32_t host_model_module_base(const MemoriesModHost *host)
{ return owner(host) ? ModelRows_Running() : 0; }

/* --- drawing over the picture ------------------------------------------ */

/* The overlay's drawing calls, listed as a pass makes them: what each drew
 * and the rectangle of the canvas it could touch. The list of the pass that
 * drew the canvas last, compared with a new pass's, says which rectangles
 * of the canvas differ, so a pass where only a cursor moved is drawn and
 * uploaded there alone (Mods_OverlayChanges, Mods_RedrawOverlayIn). */
enum { CALL_FILL, CALL_TEXT, CALL_IMAGE };
typedef struct {
    unsigned char kind;
    int x, y, w, h;          /* fill: its rectangle; text: x, middle, the scale in w; image: x, y, dw, dh */
    uint32_t rgb;            /* fill, text */
    unsigned alpha;
    const uint32_t *pixels;  /* image: its pixels, their size, and their hash */
    int pw, ph;
    uint32_t hash;           /* text: of its characters */
    size_t text;             /* text: where its characters are in the list's */
    int clip[4];             /* the mod's clip at the call (x0, y0, x1, y1) */
    int box[4];              /* what it may touch, x0, y0, x1, y1 inside the clip; x0 >= x1 for nothing */
} OverlayCall;
typedef struct {
    OverlayCall *calls;
    int count, room;
    char *chars;
    size_t used, chars_room;
    int width, height;       /* the canvas the calls were made on */
    int whole;               /* every call listed (no allocation failed) */
} OverlayList;
/* drawn: the calls that drew the window's canvas as it stands; listed: a
 * pass compared with it (Mods_OverlayChanges); check: that pass made again
 * to draw (Mods_RedrawOverlayIn). */
static OverlayList drawn, listed, check;
static int drawn_valid;
static uint32_t pixels_hash(const uint32_t *pixels, size_t count);

/* Only while Mods_DrawOverlay runs a mod's overlay callback. */
static struct {
    MenuCanvas *canvas;
    int scale;
    void (*text)(MenuCanvas *, int, int, const char *, uint32_t, int);
    int (*width)(const char *, int);
    int x0, y0, x1, y1;   /* what the mods drew, to report as the overlay's bounds */
    /* The drawing calls draw into `canvas`, the view of `whole` at (ox, oy)
     * the call is drawn through (region_enter), and move what they are
     * given by -ox, -oy into it: the mod's clip (host->clip, API 23), and
     * in a pass drawn again in rectangles (Mods_RedrawOverlayIn) each of
     * those inside it in turn. */
    MenuCanvas *whole;
    MenuCanvas view;
    int ox, oy;
    int clip[4];          /* the mod's clip, x0, y0, x1, y1 of the whole canvas */
    const int *regions;   /* the rectangles a pass draws in (x, y, w, h each), or NULL for all of it */
    int region_count;
    int raster;           /* 0: the calls are listed and nothing is drawn */
    OverlayList *list;    /* where the calls are listed, or NULL */
    /* The pass this one makes again (Mods_RedrawOverlayIn): a picture at the
     * same place in it, the same pixels and size, keeps its hash. */
    const OverlayList *hashes;
    const ModsOverlaySink *sink; /* where the calls go as they are made, or NULL */
} overlay;

static void stretch_age(void);
static void stamps_begin(void);
static void sink_text(const int box[4], int x, int middle, const char *text, uint32_t rgb, int scale, unsigned alpha);

/* The clip taken away: the whole canvas again. */
static void overlay_unclip(void)
{
    overlay.canvas = overlay.whole;
    overlay.ox = overlay.oy = 0;
    overlay.clip[0] = overlay.clip[1] = 0;
    overlay.clip[2] = overlay.whole ? overlay.whole->width : 0;
    overlay.clip[3] = overlay.whole ? overlay.whole->height : 0;
}

/* A call's box, x0, y0, x1, y1: (x, y, w, h) inside the mod's clip. */
static void call_box(int box[4], int x, int y, int w, int h)
{
    box[0] = x > overlay.clip[0] ? x : overlay.clip[0];
    box[1] = y > overlay.clip[1] ? y : overlay.clip[1];
    box[2] = x + w < overlay.clip[2] ? x + w : overlay.clip[2];
    box[3] = y + h < overlay.clip[3] ? y + h : overlay.clip[3];
    if (box[0] >= box[2] || box[1] >= box[3]) box[0] = box[2] = box[1] = box[3] = 0;
}

/* What a call drew (its box), added to the overlay's bounds. */
static void overlay_touch(const int box[4])
{
    if (box[0] >= box[2]) return;
    if (overlay.x0 >= overlay.x1) {
        overlay.x0 = box[0]; overlay.y0 = box[1]; overlay.x1 = box[2]; overlay.y1 = box[3];
        return;
    }
    if (box[0] < overlay.x0) overlay.x0 = box[0];
    if (box[1] < overlay.y0) overlay.y0 = box[1];
    if (box[2] > overlay.x1) overlay.x1 = box[2];
    if (box[3] > overlay.y1) overlay.y1 = box[3];
}

/* How many views a call is drawn through: one, the mod's clip, in a pass
 * that draws everything; else one for each rectangle drawn again. */
static int region_total(void)
{
    return overlay.raster ? (overlay.regions ? overlay.region_count : 1) : 0;
}

/* Region `r` as the view the drawing calls draw into, for a call that may
 * touch `box`: 0 when they do not meet. */
static int region_enter(int r, const int box[4])
{
    MenuCanvas *whole = overlay.whole;
    int x0 = overlay.clip[0], y0 = overlay.clip[1], x1 = overlay.clip[2], y1 = overlay.clip[3];
    if (overlay.regions) {
        const int *at = overlay.regions + 4 * r;
        if (at[0] > x0) x0 = at[0];
        if (at[1] > y0) y0 = at[1];
        if (at[0] + at[2] < x1) x1 = at[0] + at[2];
        if (at[1] + at[3] < y1) y1 = at[1] + at[3];
    }
    if (x0 >= x1 || y0 >= y1 || box[0] >= box[2] || box[0] >= x1 || box[2] <= x0 || box[1] >= y1 || box[3] <= y0)
        return 0;
    overlay.view = *whole;
    overlay.view.pixels = whole->pixels + (size_t)y0 * (size_t)whole->stride + (size_t)x0;
    overlay.view.width = x1 - x0;
    overlay.view.height = y1 - y0;
    overlay.canvas = &overlay.view;
    overlay.ox = x0;
    overlay.oy = y0;
    return 1;
}

/* A new call at the end of the list being made, or NULL (no list, or no
 * memory: the list is then not whole, and is never compared). */
static OverlayCall *list_call(int kind, const int box[4])
{
    OverlayList *list = overlay.list;
    OverlayCall *call;
    if (!list || !list->whole) return NULL;
    if (list->count == list->room) {
        int room = list->room ? list->room * 2 : 256;
        OverlayCall *calls = room <= (1 << 20) ? realloc(list->calls, (size_t)room * sizeof(*calls)) : NULL;
        if (!calls) {
            list->whole = 0;
            return NULL;
        }
        list->calls = calls;
        list->room = room;
    }
    call = &list->calls[list->count++];
    memset(call, 0, sizeof(*call));
    call->kind = (unsigned char)kind;
    memcpy(call->clip, overlay.clip, sizeof(call->clip));
    memcpy(call->box, box, sizeof(call->box));
    return call;
}

/* A text call's characters, kept in its list. */
static void list_text(OverlayCall *call, const char *text)
{
    OverlayList *list = overlay.list;
    size_t n = strlen(text) + 1;
    uint32_t hash = 2166136261u;
    if (list->used + n > list->chars_room) {
        size_t room = list->chars_room ? list->chars_room * 2 : 4096;
        char *chars;
        while (room < list->used + n) room *= 2;
        if (!(chars = realloc(list->chars, room))) {
            list->whole = 0;
            return;
        }
        list->chars = chars;
        list->chars_room = room;
    }
    memcpy(list->chars + list->used, text, n);
    call->text = list->used;
    list->used += n;
    for (const char *c = text; *c; c++) hash = (hash ^ (unsigned char)*c) * 16777619u;
    call->hash = hash;
}

static void host_overlay_size(const MemoriesModHost *host, int *width, int *height, int *scale)
{
    int on = owner(host) && overlay.whole;
    if (width) *width = on ? overlay.whole->width : 0;
    if (height) *height = on ? overlay.whole->height : 0;
    if (scale) *scale = on ? overlay.scale : 1;
}

/* host->picture_only_frame (API 23): asked during the frame callbacks,
 * read by the game's drawing until the next frame's (Mods_PictureOnlyFrame). */
static int picture_only_asked;

static void host_picture_only_frame(const MemoriesModHost *host)
{
    if (host_applied(host)) picture_only_asked = 1;
}

int Mods_PictureOnlyFrame(void) { return picture_only_asked; }

/* host->clip (API 23): the overlay's drawing kept inside a rectangle of the
 * canvas until the callback returns, or w or h of 0 or less for none. Each
 * call then draws into a view of the canvas's own pixels (the same stride)
 * no larger than it (region_enter), so it stops at its edges as at the
 * canvas's own. */
static void host_clip(const MemoriesModHost *host, int x, int y, int w, int h)
{
    MenuCanvas *whole = overlay.whole;
    int x1 = x + w, y1 = y + h;
    if (!owner(host) || !whole) return;
    if (w <= 0 || h <= 0) {
        overlay_unclip();
        return;
    }
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > whole->width) x1 = whole->width;
    if (y1 > whole->height) y1 = whole->height;
    if (x1 < x) x1 = x;
    if (y1 < y) y1 = y;
    if (x > whole->width) x = x1 = whole->width;
    if (y > whole->height) y = y1 = whole->height;
    overlay.clip[0] = x;
    overlay.clip[1] = y;
    overlay.clip[2] = x1;
    overlay.clip[3] = y1;
}

static int host_text_width(const MemoriesModHost *host, const char *text, int scale)
{
    return owner(host) && overlay.width && text ? overlay.width(text, scale < 1 ? 1 : scale) : 0;
}

/* The overlay's text sizes travel as one int through the text and width functions the callers hand to
 * Mods_DrawOverlay: a whole-number scale (13 pixels times it), or MENU_TEXT_PX(pixels) (menu.h). Where a size sets the
 * room a text can take (the boxes below), a pixel size counts as the whole-number scale that holds it. */
static int box_scale(int scale)
{
    return scale & MENU_TEXT_PX_FLAG ? ((scale & 0xFFFF) + 12) / 13 : scale;
}

/* x / 255 for x up to 255 * 255 + 127, without the division: the overlay is
 * blended pixel by pixel on the CPU at the window's size, so this is its
 * inner loop. */
static inline unsigned by_255(unsigned x) { return (x + 1 + (x >> 8)) >> 8; }

/* Two straight colors put together by weights (each its alpha times its
 * part, 255 * 255 in all at most): the first's share of MIX_WHOLE, in 16
 * bits; and the mix, whose alpha is the weights'. Each product is kept to
 * 1/256 of a level, which is what a 16-bit multiply of a vector gives. */
#define MIX_WHOLE 65536u
static inline unsigned mix_share(unsigned weight, unsigned total)
{
    const unsigned share = (weight * MIX_WHOLE + total / 2) / total;
    return share < MIX_WHOLE ? share : MIX_WHOLE - 1;
}

static inline unsigned mix_level(unsigned a, unsigned b, unsigned share)
{
    return ((a * share >> 8) + (b * (MIX_WHOLE - share) >> 8) + 128) >> 8;
}

static inline uint32_t mix(uint32_t a, uint32_t b, unsigned share, unsigned out)
{
    return out << 24 | mix_level(a >> 16 & 255, b >> 16 & 255, share) << 16 |
           mix_level(a >> 8 & 255, b >> 8 & 255, share) << 8 | mix_level(a & 255, b & 255, share);
}

static inline uint32_t weighed(uint32_t a, unsigned wa, uint32_t b, unsigned wb)
{
    const unsigned total = wa + wb;
    return total ? mix(a, b, mix_share(wa, total), by_255(total + 127)) : 0;
}

/* Text at `alpha` (255 as draw_text draws it) into the view: drawn as ever,
 * then, below 255, mixed with what was under it, pixel by pixel, over the
 * box it can take. x and middle are the view's. */
static void raster_text(int x, int middle, const char *text, uint32_t rgb, int scale, unsigned alpha)
{
    MenuCanvas *canvas = overlay.canvas;
    int top, w, h, x0, y0, x1, y1, row;
    uint32_t *under;
    if (alpha >= 255) {
        overlay.text(canvas, x, middle, text, rgb & 0xFFFFFFu, scale);
        return;
    }
    top = middle - 10 * box_scale(scale);
    w = overlay.width(text, scale) + 2 * box_scale(scale);
    h = 20 * box_scale(scale);
    x0 = x < 0 ? 0 : x;
    y0 = top < 0 ? 0 : top;
    x1 = x + w > canvas->width ? canvas->width : x + w;
    y1 = top + h > canvas->height ? canvas->height : top + h;
    if (x1 <= x0 || y1 <= y0 || !alpha) return;
    if (!(under = malloc((size_t)(x1 - x0) * (size_t)(y1 - y0) * sizeof(*under)))) return;
    for (row = y0; row < y1; row++)
        memcpy(under + (size_t)(row - y0) * (size_t)(x1 - x0), canvas->pixels + (size_t)row * (size_t)canvas->stride + x0,
               (size_t)(x1 - x0) * sizeof(*under));
    overlay.text(canvas, x, middle, text, rgb & 0xFFFFFFu, scale);
    for (row = y0; row < y1; row++) {
        uint32_t *line = canvas->pixels + (size_t)row * (size_t)canvas->stride + x0;
        const uint32_t *was = under + (size_t)(row - y0) * (size_t)(x1 - x0);
        for (int column = 0; column < x1 - x0; column++) {
            uint32_t now = line[column], old = was[column];
            unsigned r, g, b;
            if (now == old) continue;
            if (canvas->alpha && (now & old) >> 24 != 255) {
                line[column] = weighed(now, (now >> 24) * alpha, old, (old >> 24) * (255 - alpha));
                continue;
            }
            r = ((now >> 16 & 255) * alpha + (old >> 16 & 255) * (255 - alpha)) / 255;
            g = ((now >> 8 & 255) * alpha + (old >> 8 & 255) * (255 - alpha)) / 255;
            b = ((now & 255) * alpha + (old & 255) * (255 - alpha)) / 255;
            line[column] = (now & 0xFF000000u) | r << 16 | g << 8 | b;
        }
    }
    free(under);
}

/* draw_text and draw_text_alpha: listed, then drawn through each view. Its
 * box is the box the alpha path mixes and a margin round it, for a glyph
 * that reaches past its advance or the line (a call's box must hold
 * everything it can change). */
static void overlay_text(int x, int middle, const char *text, uint32_t rgb, int scale, unsigned alpha)
{
    int box[4], width = overlay.width(text, scale);
    const int room = box_scale(scale);
    OverlayCall *call;
    call_box(box, x - 4 * room, middle - 14 * room, width + 12 * room, 28 * room);
    if ((call = list_call(CALL_TEXT, box))) {
        call->x = x;
        call->y = middle;
        call->w = scale;
        call->rgb = rgb & 0xFFFFFFu;
        call->alpha = alpha;
        list_text(call, text);
    }
    if (overlay.sink && alpha && box[0] < box[2]) sink_text(box, x, middle, text, rgb, scale, alpha);
    for (int r = 0; r < region_total(); r++) {
        if (region_enter(r, box)) raster_text(x - overlay.ox, middle - overlay.oy, text, rgb, scale, alpha);
    }
    if (alpha) {
        int touched[4];
        call_box(touched, x, middle - 10 * room, width + (alpha < 255 ? 2 * room : 0), 20 * room);
        overlay_touch(touched);
    }
}

static void host_draw_text(const MemoriesModHost *host, int x, int middle, const char *text, uint32_t rgb, int scale)
{
    if (!owner(host) || !overlay.whole || !text) return;
    overlay_text(x, middle, text, rgb, scale < 1 ? 1 : scale, 255);
}

static void host_draw_text_alpha(const MemoriesModHost *host, int x, int middle, const char *text, uint32_t rgb,
                                 int scale, unsigned alpha)
{
    if (!owner(host) || !overlay.whole || !text) return;
    overlay_text(x, middle, text, rgb, scale < 1 ? 1 : scale, alpha > 255 ? 255 : alpha);
}

/* draw_text_px and text_width_px (API 30): the same, at a size in canvas pixels. */
#define TEXT_PX_MIN 4
#define TEXT_PX_MAX 512

static int text_px(int px)
{
    return MENU_TEXT_PX(px < TEXT_PX_MIN ? TEXT_PX_MIN : px > TEXT_PX_MAX ? TEXT_PX_MAX : px);
}

static void host_draw_text_px(const MemoriesModHost *host, int x, int middle, const char *text, uint32_t rgb, int px,
                              unsigned alpha)
{
    if (!owner(host) || !overlay.whole || !text) return;
    overlay_text(x, middle, text, rgb, text_px(px), alpha > 255 ? 255 : alpha);
}

static int host_text_width_px(const MemoriesModHost *host, const char *text, int px)
{
    return owner(host) && overlay.width && text ? overlay.width(text, text_px(px)) : 0;
}

/* link_open and the rest (API 36): the one link between two copies of the game
 * (link.c). It is the mod's that opened it, until it is closed. */
static Link *the_link;
static int link_mod = -1;

static Link *link_of(const MemoriesModHost *host)
{
    Mod *mod = owner(host);
    return the_link && mod && link_mod == (int)(mod - mods) ? the_link : NULL;
}

static int host_link_open(const MemoriesModHost *host, int as_host, const char *address, unsigned port)
{
    Mod *mod = owner(host);
    /* A replay plays what was recorded: nobody is at the other end. */
    if (!mod || Mods_ReplayHeld()) return -1;
    if (!link_of(host) && the_link && Link_State(the_link) != LINK_CLOSED) return -1;
    if (!the_link && !(the_link = Link_New(NULL))) return -1;
    link_mod = (int)(mod - mods);
    return Link_Open(the_link, as_host, address, port, mod->id, Mods_Metadata(link_mod, "version"));
}

static int host_link_state(const MemoriesModHost *host)
{
    Link *own = link_of(host);
    if (!own) return LINK_CLOSED;
    Link_Poll(own);
    return Link_State(own);
}

static unsigned host_link_port(const MemoriesModHost *host)
{
    return link_of(host) ? Link_Port(the_link) : 0;
}

static int host_link_send(const MemoriesModHost *host, const void *data, size_t size)
{
    Link *own = link_of(host);
    const int taken = own ? Link_Send(own, data, size) : -1;
    if (own) Link_Poll(own); /* it goes now, not with the next frame */
    return taken;
}

static int host_link_recv(const MemoriesModHost *host, void *buffer, size_t size)
{
    Link *own = link_of(host);
    if (!own) return 0;
    Link_Poll(own);
    return Link_Recv(own, buffer, size);
}

static void host_link_close(const MemoriesModHost *host)
{
    if (link_of(host)) Link_Close(the_link);
}

static int host_link_why(const MemoriesModHost *host, char *out, size_t size)
{
    return snprintf(out, out ? size : 0, "%s", link_of(host) ? Link_Why(the_link) : "");
}

int Mods_LinkPoll(void)
{
    if (!the_link || Link_State(the_link) == LINK_CLOSED) return 0;
    if (!mods[link_mod].active) Link_Close(the_link);
    else Link_Poll(the_link);
    return Link_State(the_link) != LINK_CLOSED;
}

/* One pixel of `color` at `alpha` over `under`. The window's canvas is clear
 * where nothing is drawn and its colors are straight (MenuCanvas.alpha: the
 * window weighs them by their alpha as it lays the canvas over the
 * picture), so what is under counts by its own alpha; over a canvas that
 * holds the picture itself it counts whole. */
static inline uint32_t blend_pixel(const MenuCanvas *canvas, uint32_t under, uint32_t color, unsigned alpha)
{
    const unsigned inverse = 255 - alpha, had = under >> 24;
    if (canvas->alpha && had != 255) {
        if (!alpha) return under;
        if (!had) return alpha << 24 | (color & 0xFFFFFFu);
        return weighed(color, alpha * 255, under, had * inverse);
    }
    return (alpha + by_255(had * inverse)) << 24 |
           by_255((color >> 16 & 255) * alpha + (under >> 16 & 255) * inverse) << 16 |
           by_255((color >> 8 & 255) * alpha + (under >> 8 & 255) * inverse) << 8 |
           by_255((color & 255) * alpha + (under & 255) * inverse);
}

/* n pixels of `line` under `from`'s, opaque colors, at `alpha`, over opaque
 * ones: as blend_pixel has each. Four pixels at a time where there is SSE2,
 * the same sums; the plain loops are such that Clang makes NEON of them. */
static void blend_opaque(uint32_t *restrict line, int n, const uint32_t *restrict from, unsigned alpha)
{
    const unsigned inverse = 255 - alpha;
    int i = 0;
#ifdef __SSE2__
    const __m128i zero = _mm_setzero_si128(), one = _mm_set1_epi16(1);
    const __m128i times = _mm_set1_epi16((short)alpha), under_times = _mm_set1_epi16((short)inverse);
    for (; i + 4 <= n; i += 4) {
        __m128i src = _mm_loadu_si128((const __m128i *)(from + i));
        __m128i under = _mm_loadu_si128((const __m128i *)(line + i));
        __m128i low = _mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(src, zero), times),
                                    _mm_mullo_epi16(_mm_unpacklo_epi8(under, zero), under_times));
        __m128i high = _mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(src, zero), times),
                                     _mm_mullo_epi16(_mm_unpackhi_epi8(under, zero), under_times));
        low = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(low, one), _mm_srli_epi16(low, 8)), 8);
        high = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(high, one), _mm_srli_epi16(high, 8)), 8);
        _mm_storeu_si128((__m128i *)(line + i), _mm_packus_epi16(low, high));
    }
#endif
    for (; i < n; i++) {
        uint32_t src = from[i], under = line[i];
        line[i] = (alpha + by_255((under >> 24) * inverse)) << 24 |
                  by_255((src >> 16 & 255) * alpha + (under >> 16 & 255) * inverse) << 16 |
                  by_255((src >> 8 & 255) * alpha + (under >> 8 & 255) * inverse) << 8 |
                  by_255((src & 255) * alpha + (under & 255) * inverse);
    }
}

/* The same over pixels that all have the alpha `had`, neither 0 nor 255. */
static void blend_even(uint32_t *restrict line, int n, const uint32_t *restrict from, unsigned alpha, unsigned had)
{
    const unsigned weight = alpha * 255, total = weight + had * (255 - alpha);
    const unsigned share = mix_share(weight, total), out = by_255(total + 127);
    int i = 0;
#ifdef __SSE2__
    const __m128i zero = _mm_setzero_si128(), half = _mm_set1_epi16(128);
    const __m128i shares = _mm_set1_epi16((short)share), rests = _mm_set1_epi16((short)(MIX_WHOLE - share));
    const __m128i colors = _mm_set1_epi32(0xFFFFFF), alphas = _mm_set1_epi32((int)(out << 24));
    for (; i + 4 <= n; i += 4) {
        const __m128i src = _mm_loadu_si128((const __m128i *)(from + i));
        const __m128i under = _mm_loadu_si128((const __m128i *)(line + i));
        /* each level times 256, so that the products' upper halves are mix_level's */
        const __m128i low = _mm_add_epi16(_mm_mulhi_epu16(_mm_unpacklo_epi8(zero, src), shares),
                                          _mm_mulhi_epu16(_mm_unpacklo_epi8(zero, under), rests));
        const __m128i high = _mm_add_epi16(_mm_mulhi_epu16(_mm_unpackhi_epi8(zero, src), shares),
                                           _mm_mulhi_epu16(_mm_unpackhi_epi8(zero, under), rests));
        const __m128i both = _mm_packus_epi16(_mm_srli_epi16(_mm_add_epi16(low, half), 8), _mm_srli_epi16(_mm_add_epi16(high, half), 8));
        _mm_storeu_si128((__m128i *)(line + i), _mm_or_si128(_mm_and_si128(both, colors), alphas));
    }
#endif
    for (; i < n; i++) line[i] = mix(from[i], line[i], share, out);
}

/* The same over whatever is there, as blend_pixel has each, `color`
 * everywhere when `from` is NULL. What is under a fill or a picture is mostly
 * the same kind for many pixels on end, so it is looked at SPAN_BLOCK at a
 * time, and blocks of one kind are done together, SPAN_MOST at most, with a
 * plain loop for each kind. */
#define SPAN_MOST 512
#define SPAN_BLOCK 32

/* The bits all of n pixels have, and those any has. */
static void span_bits(const uint32_t *line, int n, uint32_t *all, uint32_t *any)
{
    int i = 0;
    *all = 0xFFFFFFFFu;
    *any = 0;
#ifdef __SSE2__
    if (n >= 4) {
        __m128i both = _mm_set1_epi32(-1), either = _mm_setzero_si128();
        for (; i + 4 <= n; i += 4) {
            const __m128i four = _mm_loadu_si128((const __m128i *)(line + i));
            both = _mm_and_si128(both, four);
            either = _mm_or_si128(either, four);
        }
        both = _mm_and_si128(both, _mm_shuffle_epi32(both, 0x4E));
        either = _mm_or_si128(either, _mm_shuffle_epi32(either, 0x4E));
        *all = (uint32_t)_mm_cvtsi128_si32(_mm_and_si128(both, _mm_shuffle_epi32(both, 0xB1)));
        *any = (uint32_t)_mm_cvtsi128_si32(_mm_or_si128(either, _mm_shuffle_epi32(either, 0xB1)));
    }
#endif
    for (; i < n; i++) {
        *all &= line[i];
        *any |= line[i];
    }
}

/* The same over clear ones: nothing to mix. */
static void blend_clear(uint32_t *restrict line, int n, const uint32_t *restrict from, unsigned alpha)
{
    int i = 0;
#ifdef __SSE2__
    const __m128i colors = _mm_set1_epi32(0xFFFFFF), alphas = _mm_set1_epi32((int)(alpha << 24));
    for (; i + 4 <= n; i += 4)
        _mm_storeu_si128((__m128i *)(line + i),
                         _mm_or_si128(_mm_and_si128(_mm_loadu_si128((const __m128i *)(from + i)), colors), alphas));
#endif
    for (; i < n; i++) line[i] = alpha << 24 | (from[i] & 0xFFFFFFu);
}

static void blend_span(const MenuCanvas *canvas, uint32_t *line, int n, const uint32_t *from, uint32_t color, unsigned alpha)
{
    static uint32_t flat[SPAN_MOST]; /* the last fill's color: the next row's most likely */
    uint32_t next_all = 0, next_any = 0;
    int looked = 0; /* next_ are the bits of the block at i */
    if (!alpha && canvas->alpha) return;
    if (!from && (flat[0] != color || flat[SPAN_MOST - 1] != color))
        for (int k = 0; k < SPAN_MOST; k++) flat[k] = color;
    for (int i = 0, end; i < n; i = end) {
        const uint32_t *src = from ? from + i : flat;
        uint32_t *at = line + i, all, any;
        end = i + SPAN_BLOCK < n ? i + SPAN_BLOCK : n;
        if (!canvas->alpha) { /* the picture itself is under it */
            end = i + SPAN_MOST < n ? i + SPAN_MOST : n;
            blend_opaque(at, end - i, src, alpha);
            continue;
        }
        if (looked) {
            all = next_all;
            any = next_any;
        } else {
            span_bits(at, end - i, &all, &any);
        }
        all >>= 24;
        any >>= 24;
        looked = 0;
        while (all == any && end < n && end - i <= SPAN_MOST - SPAN_BLOCK) {
            const int count = n - end < SPAN_BLOCK ? n - end : SPAN_BLOCK;
            span_bits(line + end, count, &next_all, &next_any);
            if (next_all >> 24 != all || next_any >> 24 != any) {
                looked = 1;
                break;
            }
            end += count;
        }
        if (all != any) { /* each its own */
            for (int k = 0; k < end - i; k++) at[k] = blend_pixel(canvas, at[k], src[k], alpha);
        } else if (all == 255) {
            blend_opaque(at, end - i, src, alpha);
        } else if (!all) {
            blend_clear(at, end - i, src, alpha);
        } else {
            blend_even(at, end - i, src, alpha, all);
        }
    }
}

/* A fill into the view, x and y the view's. */
static void raster_fill(int x, int y, int w, int h, uint32_t rgb, unsigned alpha)
{
    MenuCanvas *canvas = overlay.canvas;
    int row0, row1, col0, col1;
    row0 = y < 0 ? 0 : y;
    row1 = y + h > canvas->height ? canvas->height : y + h;
    col0 = x < 0 ? 0 : x;
    col1 = x + w > canvas->width ? canvas->width : x + w;
    if (alpha == 255) { /* covered: the color, opaque */
        const uint32_t pixel = 0xFF000000u | (rgb & 0xFFFFFFu);
        for (int row = row0; row < row1; row++) {
            uint32_t *line = canvas->pixels + (size_t)row * (size_t)canvas->stride;
            for (int column = col0; column < col1; column++) line[column] = pixel;
        }
    } else if (alpha && col1 > col0) { /* none leaves every pixel as it was */
        for (int row = row0; row < row1; row++)
            blend_span(canvas, canvas->pixels + (size_t)row * (size_t)canvas->stride + col0, col1 - col0, NULL,
                       0xFF000000u | (rgb & 0xFFFFFFu), alpha);
    }
}

static void host_fill(const MemoriesModHost *host, int x, int y, int w, int h, uint32_t rgb, unsigned alpha)
{
    int box[4];
    OverlayCall *call;
    if (!owner(host) || !overlay.whole || w <= 0 || h <= 0) return;
    if (alpha > 255) alpha = 255;
    call_box(box, x, y, w, h);
    if ((call = list_call(CALL_FILL, box))) {
        call->x = x;
        call->y = y;
        call->w = w;
        call->h = h;
        call->rgb = rgb & 0xFFFFFFu;
        call->alpha = alpha;
    }
    if (overlay.sink && box[0] < box[2]) overlay.sink->fill(overlay.clip, x, y, w, h, rgb & 0xFFFFFFu, alpha);
    for (int r = 0; r < region_total(); r++) {
        if (region_enter(r, box)) raster_fill(x - overlay.ox, y - overlay.oy, w, h, rgb, alpha);
    }
    overlay_touch(box);
}

/* MEMORIES_TRACE=frames: the time the mods' frame and overlay callbacks
 * take, over 120 frames (untimed while the channel is off). */
enum { CALLBACK_FRAME, CALLBACK_OVERLAY, CALLBACK_LISTED, CALLBACKS };
static struct { uint64_t total[CALLBACKS]; unsigned max[CALLBACKS], count[CALLBACKS]; } callback_time;

static uint64_t callback_start(void)
{
    struct timespec now;
    if (!Log_Enabled(LOG_FRAMES)) return 0;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000u + (uint64_t)now.tv_nsec / 1000u + 1u;
}

/* A frame that the scripts alone made long: which of the two, the game or them, held it. */
static unsigned long long script_clock(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned long long)now.tv_sec * 1000000u + (unsigned long long)now.tv_nsec / 1000u;
}
#define SCRIPT_FRAME_LONG 8000
static void scripts_timed(void)
{
    const unsigned took = MemoriesLua_TakeTime();
    MemoriesLua_Clock = Log_Enabled(LOG_FRAMES) ? script_clock : NULL;
    if (took > SCRIPT_FRAME_LONG) LOG(LOG_FRAMES, "the scripts took %u us of the last frame", took);
}

static void callback_end(int which, uint64_t started)
{
    static const char *const names[CALLBACKS] = {"frame", "overlay", "overlay (listed only)"};
    struct timespec now;
    unsigned us;
    if (!started) return;
    clock_gettime(CLOCK_MONOTONIC, &now);
    us = (unsigned)((uint64_t)now.tv_sec * 1000000u + (uint64_t)now.tv_nsec / 1000u + 1u - started);
    callback_time.total[which] += us;
    if (us > callback_time.max[which]) callback_time.max[which] = us;
    if (++callback_time.count[which] < 120) return;
    LOG(LOG_FRAMES, "mods' %s callbacks: %u us per call (max %u)", names[which],
        (unsigned)(callback_time.total[which] / callback_time.count[which]), callback_time.max[which]);
    callback_time.total[which] = 0;
    callback_time.max[which] = callback_time.count[which] = 0;
}

/* A pass over the canvas: every applied mod's overlay callback, in load
 * order, drawing (raster) through the regions given (all of the canvas
 * when NULL) or only listing its calls, into `list` when there is one. 0
 * when there is nothing to draw on. With a sink (not with raster or a list)
 * the calls are its own as they are made: a mod may paint other pixels into
 * the same buffer, or free it, before its callback is over. */
static int overlay_pass(MenuCanvas *canvas, int scale, void (*text)(MenuCanvas *, int, int, const char *, uint32_t, int),
                        int (*width)(const char *, int), int raster, const int *regions, int count,
                        OverlayList *list, const OverlayList *hashes, const ModsOverlaySink *sink)
{
    const int was = no_frame;
    uint64_t started;
    if (shut_down || !canvas || !canvas->pixels || !text || !width) return 0;
    overlay.whole = canvas;
    overlay.scale = scale < 1 ? 1 : scale;
    overlay.text = text;
    overlay.width = width;
    overlay.x0 = overlay.y0 = overlay.x1 = overlay.y1 = 0;
    overlay.raster = raster;
    overlay.regions = regions;
    overlay.region_count = count;
    overlay.list = list;
    overlay.hashes = hashes;
    overlay.sink = sink;
    if (list) {
        list->count = 0;
        list->used = 0;
        list->whole = 1;
        list->width = canvas->width;
        list->height = canvas->height;
    }
    /* Partial redraws also advance the cache generation. Otherwise all
     * stretches used since the last whole pass remain pinned, eventually
     * forcing a scrolling menu to resample every new size on every frame. */
    if (raster) stretch_age();
    script_pictures_bury();
    if (sink) {
        stamps_begin();
        sink->begin();
    }
    started = callback_start();
    no_frame = 1;
    for (int i = 0; i < mod_count; i++) {
        overlay_unclip(); /* a mod's clip is its own */
        if (mods[i].active && mods[i].initialized && mods[i].hooks.overlay) mods[i].hooks.overlay();
        overlay_unclip();
        lua_call_script(i, "overlay");
    }
    no_frame = was;
    callback_end(raster ? CALLBACK_OVERLAY : CALLBACK_LISTED, started);
    if (sink) sink->end();
    overlay.sink = NULL;
    overlay.canvas = overlay.whole = NULL;
    overlay.list = NULL;
    overlay.hashes = NULL;
    overlay.regions = NULL;
    return 1;
}

static int listing_off; /* Mods_DrawPictureOverlay's canvas is not the window's */

/* --- the overlay drawn elsewhere (Mods_SetOverlaySink) ------------------ */

static const ModsOverlaySink *overlay_sink;

void Mods_SetOverlaySink(const ModsOverlaySink *sink)
{
    overlay_sink = sink;
    drawn_valid = 0;
}

/* Text is drawn once into pictures of its own, for a sink that takes only
 * pictures: the menu's text is the CPU's, a whole string at a time. What is
 * clear round it is cut off, up to sizes that come again (STAMP_STEP), so
 * that the sink can use a texture let go of for the next, and a line wider than STAMP_WIDE, which every
 * OpenGL has textures for, is in pieces, of which only those in the clip are
 * made. Text that is another every frame (a clock) makes new ones all the
 * time: they go after STAMP_PASSES without being drawn, and the least lately
 * drawn when they are past STAMP_BYTES, but never what the last pass drew,
 * which this one most likely draws again, however much that is. */
#define STAMP_BUCKETS 1024u
#define STAMP_WIDE 1024
#define STAMP_STEP(size) (((size) + 31) & ~31)
#define STAMP_PASSES 60u
#define STAMP_BYTES ((size_t)16 << 20)
typedef struct TextStamp {
    struct TextStamp *next;
    char *text;
    uint32_t text_hash, rgb, hash, *pixels;
    int scale, piece;
    int x, y, width, height; /* where its pixels are in the text's box; no width: nothing shows */
    unsigned used;
} TextStamp;
static TextStamp *stamps[STAMP_BUCKETS];
static unsigned stamp_pass;
static size_t stamp_bytes;
static uint32_t stamps_made;
#ifdef MEMORIES_TEST_OVERLAY_CACHE
unsigned Mods_TestStampsMade(void) { return stamps_made; }
#endif
static uint32_t *stamp_paper; /* where a line is drawn before it is cut */
static size_t stamp_paper_room;

static void stamp_drop(TextStamp **at)
{
    TextStamp *stamp = *at;
    *at = stamp->next;
    if (overlay_sink && stamp->pixels) overlay_sink->forget(stamp->pixels);
    stamp_bytes -= (size_t)stamp->width * (size_t)stamp->height * sizeof(*stamp->pixels);
    free(stamp->text);
    free(stamp->pixels);
    free(stamp);
}

static void stamps_begin(void)
{
    TextStamp **oldest;
    stamp_pass++;
    for (unsigned i = 0; i < STAMP_BUCKETS; i++) {
        for (TextStamp **at = &stamps[i]; *at;) {
            if (stamp_pass - (*at)->used > STAMP_PASSES) stamp_drop(at);
            else at = &(*at)->next;
        }
    }
    while (stamp_bytes > STAMP_BYTES) {
        oldest = NULL;
        for (unsigned i = 0; i < STAMP_BUCKETS; i++) {
            for (TextStamp **at = &stamps[i]; *at; at = &(*at)->next) {
                const unsigned age = stamp_pass - (*at)->used;
                if (age > 1 && (!oldest || age > stamp_pass - (*oldest)->used)) oldest = at;
            }
        }
        if (!oldest) break; /* all of it is on the screen */
        stamp_drop(oldest);
    }
}

/* w x h of `paper` (rows `stride` apart) without its clear edges, into the stamp: 0 without memory. */
static int stamp_cut(TextStamp *stamp, const uint32_t *paper, int stride, int w, int h)
{
    int x0 = w, x1 = 0, y0 = h, y1 = 0;
    for (int y = 0; y < h; y++) {
        const uint32_t *row = paper + (size_t)y * (size_t)stride;
        int left = 0, right = w;
        while (left < w && !row[left]) left++;
        if (left == w) continue;
        while (!row[right - 1]) right--;
        if (left < x0) x0 = left;
        if (right > x1) x1 = right;
        if (y < y0) y0 = y;
        y1 = y + 1;
    }
    if (x0 >= x1) return 1;
    if (!(stamp->pixels = calloc((size_t)STAMP_STEP(x1 - x0) * (size_t)STAMP_STEP(y1 - y0), sizeof(*paper)))) return 0;
    stamp->width = STAMP_STEP(x1 - x0);
    stamp->height = STAMP_STEP(y1 - y0);
    stamp->x = x0;
    stamp->y = y0;
    for (int y = y0; y < y1; y++)
        memcpy(stamp->pixels + (size_t)(y - y0) * (size_t)stamp->width, paper + (size_t)y * (size_t)stride + x0,
               (size_t)(x1 - x0) * sizeof(*paper));
    stamp->hash = ++stamps_made; /* another for every picture, where a hash of it would say no more */
    stamp_bytes += (size_t)stamp->width * (size_t)stamp->height * sizeof(*paper);
    return 1;
}

/* What a text's pieces are known by. */
typedef struct {
    const char *text;
    uint32_t hash, rgb;
    int scale;
} StampKey;

static TextStamp *stamp_find(const StampKey *key, int piece)
{
    TextStamp *stamp = stamps[(key->hash + (uint32_t)piece) % STAMP_BUCKETS];
    while (stamp && (stamp->text_hash != key->hash || stamp->rgb != key->rgb || stamp->scale != key->scale ||
                     stamp->piece != piece || strcmp(stamp->text, key->text)))
        stamp = stamp->next;
    return stamp;
}

/* The pieces first to last, those there are not yet: the line is drawn once, as much of it as they are, and they are cut
 * out of that. Its box is `wide` x `high` in all. Without memory some stay unmade, and are not drawn. */
static void stamps_make(const StampKey *key, int first, int last, int wide, int high)
{
    MenuCanvas canvas;
    const int from = first * STAMP_WIDE, to = (last + 1) * STAMP_WIDE < wide ? (last + 1) * STAMP_WIDE : wide;
    const size_t count = (size_t)(to - from) * (size_t)high;
    if (count > stamp_paper_room) {
        uint32_t *more = realloc(stamp_paper, count * sizeof(*more));
        if (!more) return;
        stamp_paper = more;
        stamp_paper_room = count;
    }
    memset(stamp_paper, 0, count * sizeof(*stamp_paper));
    memset(&canvas, 0, sizeof(canvas));
    canvas.pixels = stamp_paper;
    canvas.stride = canvas.width = to - from;
    canvas.height = high;
    canvas.alpha = 1;
    overlay.text(&canvas, 4 * box_scale(key->scale) - from, 14 * box_scale(key->scale), key->text, key->rgb, key->scale);
    for (int piece = first; piece <= last; piece++) {
        const int at = piece * STAMP_WIDE - from;
        TextStamp *stamp, **bucket = &stamps[(key->hash + (uint32_t)piece) % STAMP_BUCKETS];
        if (stamp_find(key, piece) || !(stamp = calloc(1, sizeof(*stamp)))) continue;
        stamp->text = malloc(strlen(key->text) + 1);
        if (!stamp->text || !stamp_cut(stamp, stamp_paper + at, to - from, to - from - at < STAMP_WIDE ? to - from - at : STAMP_WIDE, high)) {
            free(stamp->text);
            free(stamp);
            continue;
        }
        strcpy(stamp->text, key->text);
        stamp->text_hash = key->hash;
        stamp->rgb = key->rgb;
        stamp->scale = key->scale;
        stamp->piece = piece;
        stamp->used = stamp_pass;
        stamp->next = *bucket;
        *bucket = stamp;
    }
}

/* draw_text's call to the sink. The text's box is the one overlay_text gives
 * a call: all a glyph can reach. `box` is what of it is in the clip. */
static void sink_text(const int box[4], int x, int middle, const char *text, uint32_t rgb, int scale, unsigned alpha)
{
    const int room = box_scale(scale), left = x - 4 * room, top = middle - 14 * room;
    const int first = (box[0] - left) / STAMP_WIDE, last = (box[2] - 1 - left) / STAMP_WIDE;
    const StampKey key = {text, hash_bytes(2166136261u, text, strlen(text)), rgb & 0xFFFFFFu, scale};
    int from = last + 1, to = first - 1;
    for (int piece = first; piece <= last; piece++) {
        if (stamp_find(&key, piece)) continue;
        if (from > piece) from = piece;
        to = piece;
    }
    if (from <= to) stamps_make(&key, from, to, overlay.width(text, scale) + 12 * room, 28 * room);
    for (int piece = first; piece <= last; piece++) {
        TextStamp *stamp = stamp_find(&key, piece);
        if (!stamp) continue;
        stamp->used = stamp_pass;
        if (stamp->width)
            overlay.sink->image(overlay.clip, stamp->pixels, stamp->width, stamp->height, stamp->hash,
                                left + piece * STAMP_WIDE + stamp->x, top + stamp->y, stamp->width, stamp->height, alpha);
    }
}

void Mods_DrawOverlay(MenuCanvas *canvas, int scale, void (*text)(MenuCanvas *, int, int, const char *, uint32_t, int),
                      int (*width)(const char *, int), int *x, int *y, int *w, int *h)
{
    *x = *y = *w = *h = 0;
    if (!listing_off) drawn_valid = 0;
    if (overlay_sink && !listing_off) {
        overlay_pass(canvas, scale, text, width, 0, NULL, 0, NULL, NULL, overlay_sink);
        return;
    }
    if (!overlay_pass(canvas, scale, text, width, 1, NULL, 0, listing_off ? NULL : &drawn, NULL, NULL)) return;
    if (!listing_off) drawn_valid = drawn.whole;
    if (overlay.x0 < overlay.x1) {
        *x = overlay.x0; *y = overlay.y0; *w = overlay.x1 - overlay.x0; *h = overlay.y1 - overlay.y0;
    }
}

/* --- what differs between two passes ------------------------------------ */

static int call_same(const OverlayList *la, const OverlayCall *a, const OverlayList *lb, const OverlayCall *b)
{
    if (a->kind != b->kind || a->x != b->x || a->y != b->y || a->w != b->w || a->h != b->h || a->rgb != b->rgb ||
        a->alpha != b->alpha || a->pixels != b->pixels || a->pw != b->pw || a->ph != b->ph || a->hash != b->hash ||
        memcmp(a->clip, b->clip, sizeof(a->clip)) != 0)
        return 0;
    return a->kind != CALL_TEXT || strcmp(la->chars + a->text, lb->chars + b->text) == 0;
}

static int lists_same(const OverlayList *a, const OverlayList *b)
{
    if (a->count != b->count) return 0;
    for (int i = 0; i < a->count; i++)
        if (!call_same(a, &a->calls[i], b, &b->calls[i])) return 0;
    return 1;
}

/* The rectangles that differ, x0, y0, x1, y1: kept apart while they are
 * further apart than DAMAGE_NEAR, else one, and never more than
 * DAMAGE_MAX (the pair whose union grows least goes together). */
#define DAMAGE_MAX 16
#define DAMAGE_NEAR 24
typedef struct { int count, rect[DAMAGE_MAX][4]; } Damage;

static long long rect_area(const int r[4]) { return (long long)(r[2] - r[0]) * (r[3] - r[1]); }

static void rect_union(int into[4], const int r[4])
{
    if (r[0] < into[0]) into[0] = r[0];
    if (r[1] < into[1]) into[1] = r[1];
    if (r[2] > into[2]) into[2] = r[2];
    if (r[3] > into[3]) into[3] = r[3];
}

static void damage_add(Damage *damage, const int box[4])
{
    int add[4];
    if (box[0] >= box[2] || box[1] >= box[3]) return;
    memcpy(add, box, sizeof(add));
    for (;;) {
        int i, best = -1;
        long long best_growth = 0;
        for (i = 0; i < damage->count; i++) {
            const int *r = damage->rect[i];
            if (r[0] - DAMAGE_NEAR < add[2] && add[0] - DAMAGE_NEAR < r[2] && r[1] - DAMAGE_NEAR < add[3] &&
                add[1] - DAMAGE_NEAR < r[3])
                break;
        }
        if (i == damage->count && damage->count < DAMAGE_MAX) {
            memcpy(damage->rect[damage->count++], add, sizeof(add));
            return;
        }
        if (i == damage->count) {
            /* full: into the one it grows least */
            for (i = 0; i < damage->count; i++) {
                int both[4];
                long long growth;
                memcpy(both, damage->rect[i], sizeof(both));
                rect_union(both, add);
                growth = rect_area(both) - rect_area(damage->rect[i]) - rect_area(add);
                if (best < 0 || growth < best_growth) {
                    best = i;
                    best_growth = growth;
                }
            }
            i = best;
        }
        /* taken out and added again with what it met, which may meet others */
        rect_union(add, damage->rect[i]);
        memcpy(damage->rect[i], damage->rect[--damage->count], sizeof(add));
    }
}

/* The calls that differ between a (what drew the canvas) and b (a new
 * pass), by the longest run of calls the two have in common, in order:
 * every call not in it, the old where it was, the new where it is, is
 * drawn again. Two calls in the same order cover a pixel the same way, so
 * the canvas outside the boxes of the others is already b's. */
#define DIFF_CELLS (1u << 20)
static void overlay_diff(const OverlayList *a, const OverlayList *b, Damage *damage)
{
    int start = 0, end_a = a->count, end_b = b->count, na, nb, i, j;
    uint16_t *lengths = NULL;
    damage->count = 0;
    while (start < end_a && start < end_b && call_same(a, &a->calls[start], b, &b->calls[start])) start++;
    while (end_a > start && end_b > start && call_same(a, &a->calls[end_a - 1], b, &b->calls[end_b - 1])) {
        end_a--;
        end_b--;
    }
    na = end_a - start;
    nb = end_b - start;
    if (!na && !nb) return;
    if ((unsigned long long)(na + 1) * (unsigned long long)(nb + 1) <= DIFF_CELLS) /* in 64 bits: 32 overflow */
        lengths = malloc((size_t)(na + 1) * (size_t)(nb + 1) * sizeof(*lengths));
    if (!lengths) {
        /* too long to compare call by call: all between is drawn again */
        for (i = start; i < end_a; i++) damage_add(damage, a->calls[i].box);
        for (j = start; j < end_b; j++) damage_add(damage, b->calls[j].box);
        return;
    }
#define L(i, j) lengths[(size_t)(i) * (size_t)(nb + 1) + (size_t)(j)]
    for (i = na; i >= 0; i--) {
        for (j = nb; j >= 0; j--) {
            if (i == na || j == nb) L(i, j) = 0;
            else if (call_same(a, &a->calls[start + i], b, &b->calls[start + j])) L(i, j) = (uint16_t)(L(i + 1, j + 1) + 1);
            else L(i, j) = L(i + 1, j) > L(i, j + 1) ? L(i + 1, j) : L(i, j + 1);
        }
    }
    i = j = 0;
    while (i < na && j < nb) {
        if (call_same(a, &a->calls[start + i], b, &b->calls[start + j])) {
            i++;
            j++;
        } else if (L(i + 1, j) >= L(i, j + 1)) {
            damage_add(damage, a->calls[start + i++].box);
        } else {
            damage_add(damage, b->calls[start + j++].box);
        }
    }
#undef L
    while (i < na) damage_add(damage, a->calls[start + i++].box);
    while (j < nb) damage_add(damage, b->calls[start + j++].box);
    free(lengths);
}

static int listed_valid; /* `listed` is the pass Mods_OverlayChanges compared */

int Mods_OverlayChanges(MenuCanvas *canvas, int scale, void (*text)(MenuCanvas *, int, int, const char *, uint32_t, int),
                        int (*width)(const char *, int), int *rects, int max)
{
    Damage damage;
    int i;
    listed_valid = 0;
    if (!drawn_valid || !canvas || canvas->width != drawn.width || canvas->height != drawn.height || max < 1)
        return -1;
    /* The extra calls are API 23's (modapi.h): a mod built for an older one
     * may move on in its overlay, so it is drawn once a frame, all of it. */
    for (i = 0; i < mod_count; i++) {
        if (mods[i].active && mods[i].initialized && mods[i].hooks.overlay && mods[i].hooks.api < 23) return -1;
    }
    if (!overlay_pass(canvas, scale, text, width, 0, NULL, 0, &listed, NULL, NULL) || !listed.whole) return -1;
    overlay_diff(&drawn, &listed, &damage);
    while (damage.count > max) { /* the last two together, which may meet others */
        int last[4];
        memcpy(last, damage.rect[--damage.count], sizeof(last));
        rect_union(last, damage.rect[--damage.count]);
        damage_add(&damage, last);
    }
    for (i = 0; i < damage.count; i++) {
        rects[4 * i] = damage.rect[i][0];
        rects[4 * i + 1] = damage.rect[i][1];
        rects[4 * i + 2] = damage.rect[i][2] - damage.rect[i][0];
        rects[4 * i + 3] = damage.rect[i][3] - damage.rect[i][1];
    }
    listed_valid = 1;
    return damage.count;
}

int Mods_RedrawOverlayIn(MenuCanvas *canvas, int scale, void (*text)(MenuCanvas *, int, int, const char *, uint32_t, int),
                         int (*width)(const char *, int), const int *rects, int count)
{
    OverlayList kept;
    if (!listed_valid || !drawn_valid || !canvas || canvas->width != listed.width || canvas->height != listed.height)
        return 0;
    listed_valid = 0;
    drawn_valid = 0; /* until the pass is known to be the one listed */
    if (!overlay_pass(canvas, scale, text, width, 1, rects, count, &check, &listed, NULL)) return 0;
    if (!check.whole || !lists_same(&check, &listed)) return 0;
    /* the canvas is now what `check` draws: it is the list to compare with */
    kept = drawn;
    drawn = check;
    check = kept;
    drawn_valid = 1;
    return 1;
}

unsigned Mods_OverlaySignature(unsigned frame)
{
    unsigned signature = 0;
    if (shut_down) return 0;
    for (int i = 0; i < mod_count; i++) {
        const MemoriesMod *hooks = &mods[i].hooks;
        if (!mods[i].active) continue;
        if (mods[i].lua && MemoriesLua_Defines(mods[i].lua, "overlay"))
            signature = (signature * 31u + (unsigned)i + 1u) * 2654435761u + frame;
        if (!mods[i].initialized || !hooks->overlay) continue;
        signature = signature * 31u + (unsigned)i + 1u;
        signature = signature * 2654435761u + (hooks->overlay_signature ? hooks->overlay_signature() : frame);
    }
    return signature;
}

/* Where the window shows the game's picture (Mods_SetPicture). */
static struct { int x, y, w, h, game_width; } picture = {0, 0, 0, 0, 320};

void Mods_SetPicture(int x, int y, int w, int h, int game_width)
{
    picture.x = x;
    picture.y = y;
    picture.w = w;
    picture.h = h;
    picture.game_width = game_width > 0 ? game_width : 320;
}

/* The applied mods' overlays straight over `pixels` (0xFFRRGGBB, w x h), as
 * a window showing the picture at that size would have them: the frame
 * dumps' MEMORIES_DUMP_OVERLAY, for looking at a mod's screens headless. */
void Mods_DrawPictureOverlay(uint32_t *pixels, int w, int h, int game_width,
                             void (*text)(MenuCanvas *, int, int, const char *, uint32_t, int),
                             int (*width)(const char *, int))
{
    MenuCanvas canvas;
    int x, y, cw, ch;
    int kept_x = picture.x, kept_y = picture.y, kept_w = picture.w, kept_h = picture.h, kept_game = picture.game_width;
    canvas.pixels = pixels;
    canvas.stride = w;
    canvas.width = w;
    canvas.height = h;
    canvas.alpha = 0; /* the picture is there already: drawn straight over it */
    Mods_SetPicture(0, 0, w, h, game_width);
    listing_off = 1; /* the window's canvas keeps its list */
    Mods_DrawOverlay(&canvas, h / 480 < 1 ? 1 : h / 480, text, width, &x, &y, &cw, &ch);
    listing_off = 0;
    Mods_SetPicture(kept_x, kept_y, kept_w, kept_h, kept_game);
}

static void host_overlay_picture(const MemoriesModHost *host, int *x, int *y, int *w, int *h, int *game_width)
{
    int px = picture.x, py = picture.y, pw = picture.w, ph = picture.h;
    (void)host;
    if ((pw <= 0 || ph <= 0) && overlay.whole) {
        px = py = 0;
        pw = overlay.whole->width;
        ph = overlay.whole->height;
    }
    if (x) *x = px;
    if (y) *y = py;
    if (w) *w = pw;
    if (h) *h = ph;
    if (game_width) *game_width = picture.game_width;
}

/* The pictures the host made (load_image, alloc_image): their hash is
 * taken once, at the first draw, and again after image_changed. Anything
 * else draw_image is given may have been rewritten or freed and made again
 * at the same address, so its pixels are hashed each time they are drawn:
 * a menu's dozens of pictures, every pass, is a good part of a frame. */
#define KEPT_BUCKETS 1024u
typedef struct KeptImage {
    struct KeptImage *next;
    const uint32_t *pixels;
    uint32_t hash;
    int w, h; /* the size hashed; 0 for not yet */
} KeptImage;
static KeptImage *kept_images[KEPT_BUCKETS];

static KeptImage **kept_bucket(const uint32_t *pixels)
{
    return &kept_images[((uint32_t)((uintptr_t)pixels >> 4) * 2654435761u) >> 22];
}

static KeptImage **kept_slot(const uint32_t *pixels)
{
    KeptImage **at = kept_bucket(pixels);
    while (*at && (*at)->pixels != pixels) at = &(*at)->next;
    return at;
}

static uint32_t *kept_add(uint32_t *pixels)
{
    KeptImage *kept = pixels ? calloc(1, sizeof(*kept)) : NULL;
    if (kept) {
        KeptImage **at = kept_bucket(pixels);
        kept->pixels = pixels;
        kept->next = *at;
        *at = kept;
    }
    return pixels; /* without its entry, hashed as a mod's own */
}

/* A PNG as 0xAARRGGBB pixels, or NULL; the file closed. */
static uint32_t *read_image(FILE *file, int *width, int *height)
{
    png_image image;
    uint32_t *pixels = NULL;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    if (png_image_begin_read_from_stdio(&image, file)) {
        image.format = PNG_FORMAT_BGRA; /* little-endian 0xAARRGGBB words */
        pixels = malloc(PNG_IMAGE_SIZE(image));
        if (pixels && png_image_finish_read(&image, NULL, pixels, 0, NULL)) {
            *width = (int)image.width;
            *height = (int)image.height;
        } else {
            free(pixels);
            pixels = NULL;
        }
    }
    png_image_free(&image);
    fclose(file);
    return pixels;
}

/* Pictures read ahead (prefetch_image), on a thread of their own: a large
 * PNG takes milliseconds, which a frame of a menu moving from one to the
 * next has not got. load_image takes the finished ones; only it hands them
 * over, so the game runs the same whether a read is done yet or not. The
 * finished ones no one took yet are kept up to AHEAD_BYTES, the oldest let
 * go first (load_image reads such a one itself); a mod turned off loses its
 * own (Mods_DropPrefetched). */
enum { AHEAD_FREE, AHEAD_WAITING, AHEAD_READING, AHEAD_DONE };
#define AHEAD_JOBS 160 /* a screen's whole list of small pictures, and more */
/* Beside the texture packs' own read-ahead (48 MB in a 32-bit game). */
#ifdef MEMORIES_TEST_OVERLAY_CACHE
#define AHEAD_BYTES ((size_t)64 << 10) /* mods_overlay_test.c: four 64 x 64 */
#else
#define AHEAD_BYTES (sizeof(void *) > 4 ? (size_t)192 << 20 : (size_t)32 << 20)
#endif
typedef struct {
    int state;
    int dropped; /* READING for a mod turned off: the thread lets it go */
    const Mod *mod;
    char relative[128];
    FILE *file;
    uint32_t *pixels;
    int w, h;
    unsigned age;
} AheadJob;
static AheadJob ahead[AHEAD_JOBS];
static pthread_mutex_t ahead_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ahead_work = PTHREAD_COND_INITIALIZER, ahead_read = PTHREAD_COND_INITIALIZER;
static int ahead_started;
static unsigned ahead_age;
static size_t ahead_bytes; /* the DONE jobs' pixels */

/* Under ahead_lock: a job's pixels let go and the job freed. */
static void ahead_clear(AheadJob *job)
{
    if (job->state == AHEAD_WAITING) fclose(job->file);
    if (job->state == AHEAD_DONE) {
        ahead_bytes -= (size_t)job->w * (size_t)job->h * 4u;
        free(job->pixels);
    }
    memset(job, 0, sizeof(*job));
}

/* Under ahead_lock: the oldest finished pictures but `keep` let go until
 * those kept fit AHEAD_BYTES. */
static void ahead_trim(const AheadJob *keep)
{
    while (ahead_bytes > AHEAD_BYTES) {
        AheadJob *oldest = NULL;
        for (int i = 0; i < AHEAD_JOBS; i++) {
            AheadJob *at = &ahead[i];
            if (at->state == AHEAD_DONE && at != keep && (!oldest || at->age - oldest->age > 0x80000000u))
                oldest = at;
        }
        if (!oldest) return; /* `keep` alone: load_image is about to want it */
        ahead_clear(oldest);
    }
}

static void *ahead_thread(void *unused)
{
    (void)unused;
#ifndef _WIN32
    { /* the game's clock is not for this thread */
        sigset_t all;
        sigfillset(&all);
        pthread_sigmask(SIG_BLOCK, &all, NULL);
    }
#endif
    pthread_mutex_lock(&ahead_lock);
    for (;;) {
        AheadJob *job = NULL;
        for (int i = 0; i < AHEAD_JOBS; i++) {
            if (ahead[i].state == AHEAD_WAITING && (!job || ahead[i].age - job->age < 0x80000000u)) job = &ahead[i];
        }
        if (!job) {
            pthread_cond_wait(&ahead_work, &ahead_lock);
            continue;
        }
        { /* the latest asked first: where the cursor is now */
            FILE *file = job->file;
            uint32_t *pixels;
            int w = 0, h = 0;
            job->state = AHEAD_READING;
            pthread_mutex_unlock(&ahead_lock);
            pixels = read_image(file, &w, &h);
            pthread_mutex_lock(&ahead_lock);
            if (job->dropped) { /* its mod was turned off while it was read */
                free(pixels);
                memset(job, 0, sizeof(*job));
            } else {
                job->pixels = pixels;
                job->w = pixels ? w : 0;
                job->h = pixels ? h : 0;
                job->state = AHEAD_DONE;
                ahead_bytes += (size_t)job->w * (size_t)job->h * 4u;
                ahead_trim(job);
            }
            pthread_cond_broadcast(&ahead_read);
        }
    }
    return NULL;
}

static AheadJob *ahead_find(const Mod *mod, const char *relative)
{
    for (int i = 0; i < AHEAD_JOBS; i++) {
        if (ahead[i].state != AHEAD_FREE && !ahead[i].dropped && ahead[i].mod == mod &&
            !strcmp(ahead[i].relative, relative))
            return &ahead[i];
    }
    return NULL;
}

static void host_prefetch_image(const MemoriesModHost *host, const char *relative)
{
    const Mod *mod = owner(host);
    AheadJob *job = NULL;
    FILE *file;
    if (!mod || !relative || strlen(relative) >= sizeof(job->relative)) return;
    pthread_mutex_lock(&ahead_lock);
    if ((job = ahead_find(mod, relative))) {
        job->age = ++ahead_age;
        pthread_mutex_unlock(&ahead_lock);
        return;
    }
    /* a free job, or the oldest of those no one took or began on */
    for (int i = 0; i < AHEAD_JOBS; i++) {
        AheadJob *at = &ahead[i];
        if (at->state == AHEAD_FREE) {
            job = at;
            break;
        }
        if (at->state != AHEAD_READING && (!job || at->age - job->age > 0x80000000u)) job = at;
    }
    if (job) ahead_clear(job);
    pthread_mutex_unlock(&ahead_lock);
    if (!job || !(file = host_open_asset(host, relative))) return;
    pthread_mutex_lock(&ahead_lock);
    job->mod = mod;
    snprintf(job->relative, sizeof(job->relative), "%s", relative);
    job->file = file;
    job->age = ++ahead_age;
    job->state = AHEAD_WAITING;
    if (!ahead_started) {
        pthread_t thread;
#ifndef _WIN32
        /* Blocked from its first instruction: the game's clock signal may
         * come to the whole process (platform_common.c's setitimer). */
        sigset_t all, previous;
        sigfillset(&all);
        pthread_sigmask(SIG_BLOCK, &all, &previous);
#endif
        ahead_started = pthread_create(&thread, NULL, ahead_thread, NULL) == 0;
#ifndef _WIN32
        pthread_sigmask(SIG_SETMASK, &previous, NULL);
#endif
        if (ahead_started) pthread_detach(thread);
        else ahead_started = -1;
    }
    if (ahead_started < 0) { /* read when asked for: load_image does */
        job->state = AHEAD_FREE;
        fclose(file);
    }
    pthread_cond_signal(&ahead_work);
    pthread_mutex_unlock(&ahead_lock);
}

/* A picture read ahead, or waited for if it is being read: 1 when there
 * was one, its pixels (NULL if it could not be read) in *pixels. */
static int ahead_take(const Mod *mod, const char *relative, uint32_t **pixels, int *width, int *height)
{
    AheadJob *job;
    int found = 0;
    pthread_mutex_lock(&ahead_lock);
    if ((job = ahead_find(mod, relative))) {
        if (job->state == AHEAD_WAITING) { /* not begun: read as if never asked */
            fclose(job->file);
        } else {
            while (job->state == AHEAD_READING) pthread_cond_wait(&ahead_read, &ahead_lock);
            if (job->state == AHEAD_DONE) { /* not let go to the budget meanwhile */
                *pixels = job->pixels;
                *width = job->w;
                *height = job->h;
                found = 1;
                ahead_bytes -= (size_t)job->w * (size_t)job->h * 4u;
                job->state = AHEAD_FREE;
            }
        }
        if (job->state != AHEAD_FREE || found) memset(job, 0, sizeof(*job));
    }
    pthread_mutex_unlock(&ahead_lock);
    return found;
}

/* A mod turned off: the pictures read ahead for it let go, its files not
 * yet read closed, and one being read let go when done. */
static void ahead_drop(const Mod *mod)
{
    pthread_mutex_lock(&ahead_lock);
    for (int i = 0; i < AHEAD_JOBS; i++) {
        AheadJob *at = &ahead[i];
        if (at->state == AHEAD_FREE || at->mod != mod) continue;
        if (at->state == AHEAD_READING) at->dropped = 1;
        else ahead_clear(at);
    }
    pthread_mutex_unlock(&ahead_lock);
}

size_t Mods_Prefetched(int *jobs, int *unread)
{
    size_t bytes;
    int count = 0, waiting = 0;
    pthread_mutex_lock(&ahead_lock);
    for (int i = 0; i < AHEAD_JOBS; i++) {
        count += ahead[i].state != AHEAD_FREE;
        waiting += ahead[i].state == AHEAD_WAITING || ahead[i].state == AHEAD_READING;
    }
    bytes = ahead_bytes;
    pthread_mutex_unlock(&ahead_lock);
    if (jobs) *jobs = count;
    if (unread) *unread = waiting;
    return bytes;
}

/* A picture of the mod's own (a PNG under its directory) as 0xAARRGGBB
 * pixels, to free(); NULL when it cannot be read. */
static uint32_t *read_picture(const MemoriesModHost *host, const char *relative, int *width, int *height)
{
    uint32_t *pixels = NULL;
    int w = 0, h = 0;
    if (!relative) return NULL;
    if (!ahead_take(owner(host), relative, &pixels, &w, &h)) {
        FILE *file = host_open_asset(host, relative);
        if (file) pixels = read_image(file, &w, &h);
    }
    if (width) *width = pixels ? w : 0;
    if (height) *height = pixels ? h : 0;
    return pixels;
}
/* The same for draw_image, free_image's to free. */
static uint32_t *host_load_image(const MemoriesModHost *host, const char *relative, int *width, int *height)
{
    return kept_add(read_picture(host, relative, width, height));
}

/* --- pictures stretched once, drawn from then on ------------------------ */

/* draw_image's bilinear stretch, at the window's size, is the overlay's
 * dearest work, and a mod draws the same pictures at the same size frame
 * after frame (its overlay is drawn again whenever its signature moves): so
 * each stretch is kept, the color and coverage of every pixel as the
 * stretch makes them, and blended from there. A picture is known by its
 * pixels' address, size and a hash of its pixels (a mod may draw new
 * pixels into the same buffer); free_image lets its stretches go. */
typedef struct {
    const uint32_t *pixels;
    int w, h, dw, dh;
    uint32_t hash;
    unsigned used;          /* the overlay pass it was last drawn in */
    uint32_t *color;        /* dw x dh: 0xFFRRGGBB, or 0 where nothing covers */
    float *coverage;        /* dw x dh, NULL when every pixel is covered whole */
    /* With coverage: each row's runs of pixels covered whole, which blend
     * as a picture covered whole does, four at a time; row r's are the
     * pairs (start, end) from runs[2 * row_runs[r]] to before
     * runs[2 * row_runs[r + 1]]. */
    int *row_runs, *runs;
    size_t bytes;
} Stretch;
#define STRETCHES 128
#define STRETCH_BYTES ((size_t)96 << 20)
static Stretch stretches[STRETCHES];
static size_t stretch_bytes;
static unsigned stretch_pass;
#ifdef MEMORIES_TEST_OVERLAY_CACHE
static unsigned overlay_test_fallbacks;
unsigned Mods_TestOverlayFallbacks(void) { return overlay_test_fallbacks; }
#endif

static void stretch_drop(Stretch *stretch)
{
    free(stretch->color);
    free(stretch->coverage);
    free(stretch->row_runs);
    free(stretch->runs);
    stretch_bytes -= stretch->bytes;
    memset(stretch, 0, sizeof(*stretch));
}

static uint32_t pixels_hash(const uint32_t *pixels, size_t count)
{
    uint32_t a = 2166136261u, b = 0x9E3779B9u, c = 0x85EBCA6Bu, d = 0xC2B2AE35u;
    size_t i = 0;
    for (; i + 4 <= count; i += 4) {
        a = (a ^ pixels[i]) * 16777619u;
        b = (b ^ pixels[i + 1]) * 16777619u;
        c = (c ^ pixels[i + 2]) * 16777619u;
        d = (d ^ pixels[i + 3]) * 16777619u;
    }
    for (; i < count; i++) a = (a ^ pixels[i]) * 16777619u;
    return a ^ (b * 3u) ^ (c * 5u) ^ (d * 7u);
}

/* Covered whole: blended by draw_image's alpha alone (a * alpha / 255
 * rounds to alpha for every alpha). */
static int covered_whole(float a) { return a >= 254.9f && a <= 255.1f; }

/* The runs of pixels covered whole in each row of a stretch with coverage
 * (Stretch.runs), at least RUN_SHORTEST long; 0 when there is no memory,
 * and then every pixel is blended on its own. */
#define RUN_SHORTEST 8
static size_t stretch_runs(Stretch *stretch)
{
    int dw = stretch->dw, dh = stretch->dh, total = 0, room = 0, *runs = NULL;
    int *row_runs = malloc((size_t)(dh + 1) * sizeof(int));
    if (!row_runs) return 0;
    for (int row = 0; row < dh; row++) {
        const float *cover = stretch->coverage + (size_t)row * dw;
        row_runs[row] = total;
        for (int column = 0; column < dw;) {
            int end = column;
            while (end < dw && covered_whole(cover[end])) end++;
            if (end - column >= RUN_SHORTEST) {
                if (total == room) {
                    int *more;
                    room = room ? room * 2 : 64;
                    if (!(more = realloc(runs, (size_t)room * 2 * sizeof(int)))) {
                        free(runs);
                        free(row_runs);
                        return 0;
                    }
                    runs = more;
                }
                runs[2 * total] = column;
                runs[2 * total + 1] = end;
                total++;
            }
            column = end > column ? end : column + 1;
        }
    }
    row_runs[dh] = total;
    stretch->row_runs = row_runs;
    stretch->runs = runs;
    return (size_t)(dh + 1) * sizeof(int) + (size_t)room * 2 * sizeof(int);
}

/* `pixels` stretched over dw x dh, sampled between texels: each pixel's
 * color, the texels' alpha-weighted average, and how much they cover. */
static Stretch *stretch_make(const uint32_t *pixels, int w, int h, int dw, int dh, uint32_t hash)
{
    size_t count = (size_t)dw * (size_t)dh, bytes = count * sizeof(uint32_t);
    Stretch *slot = NULL, made;
    uint32_t *color;
    float *coverage;
    int *x0s, *x1s, whole = 1;
    float *txs;
    if (count > STRETCH_BYTES / (sizeof(uint32_t) + sizeof(float))) return NULL;
    color = malloc(bytes);
    coverage = malloc(count * sizeof(float));
    x0s = malloc((size_t)dw * sizeof(int));
    x1s = malloc((size_t)dw * sizeof(int));
    txs = malloc((size_t)dw * sizeof(float));
    if (!color || !coverage || !x0s || !x1s || !txs) {
        free(color); free(coverage); free(x0s); free(x1s); free(txs);
        return NULL;
    }
    for (int column = 0; column < dw; column++) {
        float fx = (column + 0.5f) * w / dw - 0.5f;
        x0s[column] = fx < 0 ? 0 : (int)fx;
        x1s[column] = x0s[column] + 1 < w ? x0s[column] + 1 : w - 1;
        txs[column] = fx < 0 ? 0 : fx - x0s[column];
    }
    for (int row = 0; row < dh; row++) {
        float fy = (row + 0.5f) * h / dh - 0.5f;
        int y0 = fy < 0 ? 0 : (int)fy, y1 = y0 + 1 < h ? y0 + 1 : h - 1;
        float ty = fy < 0 ? 0 : fy - y0;
        const uint32_t *top = pixels + (size_t)y0 * w, *bottom = pixels + (size_t)y1 * w;
        uint32_t *out = color + (size_t)row * dw;
        float *cover = coverage + (size_t)row * dw;
        for (int column = 0; column < dw; column++) {
            float tx = txs[column];
            const uint32_t q[4] = {top[x0s[column]], top[x1s[column]], bottom[x0s[column]], bottom[x1s[column]]};
            const float k[4] = {(1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty};
            float a = 0;
#ifdef __SSE2__
            __m128 channels = _mm_setzero_ps();
#else
            float c[3] = {0, 0, 0};
#endif
            for (int i = 0; i < 4; i++) {
                float qa = (q[i] >> 24) * k[i];
                a += qa;
#ifdef __SSE2__
                /* The same sums for B, G, R together, in the same order. */
                __m128i bytes = _mm_cvtsi32_si128((int)q[i]), zero = _mm_setzero_si128();
                __m128 values = _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(bytes, zero), zero));
                channels = _mm_add_ps(channels, _mm_mul_ps(values, _mm_set1_ps(qa)));
#else
                c[0] += (q[i] >> 16 & 255) * qa;
                c[1] += (q[i] >> 8 & 255) * qa;
                c[2] += (q[i] & 255) * qa;
#endif
            }
            cover[column] = a;
            if (a < 0.5f) {
                out[column] = 0;
                whole = 0;
                continue;
            }
#ifdef __SSE2__
            __m128i rgb = _mm_cvttps_epi32(_mm_div_ps(channels, _mm_set1_ps(a)));
            out[column] = 0xFF000000u | (unsigned)_mm_cvtsi128_si32(rgb) |
                          (unsigned)_mm_cvtsi128_si32(_mm_srli_si128(rgb, 4)) << 8 |
                          (unsigned)_mm_cvtsi128_si32(_mm_srli_si128(rgb, 8)) << 16;
#else
            out[column] = 0xFF000000u | (unsigned)(c[0] / a) << 16 | (unsigned)(c[1] / a) << 8 | (unsigned)(c[2] / a);
#endif
            if (!covered_whole(a)) whole = 0;
        }
    }
    free(x0s); free(x1s); free(txs);
    memset(&made, 0, sizeof(made));
    if (whole) {
        free(coverage);
        coverage = NULL;
    } else {
        bytes += count * sizeof(float);
        made.coverage = coverage;
        made.dw = dw;
        made.dh = dh;
        bytes += stretch_runs(&made);
    }
    /* room: the least lately drawn go, but never one of this pass's */
    while (1) {
        Stretch *oldest = NULL;
        int i;
        for (i = 0; i < STRETCHES; i++) {
            if (!stretches[i].color) {
                if (!slot) slot = &stretches[i];
            } else if (stretches[i].used != stretch_pass && (!oldest || stretches[i].used - oldest->used > 0x80000000u)) {
                oldest = &stretches[i];
            }
        }
        if (slot && stretch_bytes + bytes <= STRETCH_BYTES) break;
        if (!oldest) {
            free(color); free(coverage); free(made.row_runs); free(made.runs);
            return NULL;
        }
        stretch_drop(oldest);
        slot = NULL;
    }
    slot->pixels = pixels;
    slot->w = w; slot->h = h; slot->dw = dw; slot->dh = dh;
    slot->hash = hash;
    slot->color = color;
    slot->coverage = coverage;
    slot->row_runs = made.row_runs;
    slot->runs = made.runs;
    slot->bytes = bytes;
    stretch_bytes += bytes;
    return slot;
}

/* The kept stretch of `pixels` (their hash `hash`) over dw x dh, made now
 * when there is none: NULL when it cannot be kept. */
static Stretch *stretch_find(const uint32_t *pixels, int w, int h, int dw, int dh, uint32_t hash)
{
    Stretch *found;
    for (int i = 0; i < STRETCHES; i++) {
        Stretch *stretch = &stretches[i];
        if (stretch->color && stretch->pixels == pixels && stretch->w == w && stretch->h == h && stretch->dw == dw &&
            stretch->dh == dh) {
            if (stretch->hash == hash) {
                stretch->used = stretch_pass;
                return stretch;
            }
            stretch_drop(stretch); /* new pixels in the same buffer */
        }
    }
    found = stretch_make(pixels, w, h, dw, dh, hash);
    if (found) found->used = stretch_pass;
    return found;
}

/* A new overlay pass: stretches not drawn in the last 300 go. */
static void stretch_age(void)
{
    stretch_pass++;
    for (int i = 0; i < STRETCHES; i++) {
        if (stretches[i].color && stretch_pass - stretches[i].used > 300) stretch_drop(&stretches[i]);
    }
}

static int script_picture_hash(const uint32_t *pixels, uint32_t *hash);
static uint32_t image_hash(const uint32_t *pixels, int w, int h)
{
    KeptImage *kept;
    uint32_t hash;
    if (script_picture_hash(pixels, &hash)) return hash;
    kept = *kept_slot(pixels);
    if (!kept) return pixels_hash(pixels, (size_t)w * (size_t)h);
    if (kept->w != w || kept->h != h) {
        kept->hash = pixels_hash(pixels, (size_t)w * (size_t)h);
        kept->w = w;
        kept->h = h;
    }
    return kept->hash;
}

static uint32_t *host_alloc_image(const MemoriesModHost *host, int w, int h)
{
    if (!owner(host) || w <= 0 || h <= 0 || (size_t)w > ((size_t)-1 / sizeof(uint32_t)) / (size_t)h) return NULL;
    return kept_add(calloc((size_t)w * (size_t)h, sizeof(uint32_t)));
}

static void host_image_changed(const MemoriesModHost *host, const uint32_t *pixels)
{
    KeptImage *kept = pixels ? *kept_slot(pixels) : NULL;
    (void)host;
    if (kept) kept->w = kept->h = 0;
}

/* The pixels are about to go: nothing drawn keeps them. */
static void image_gone(const uint32_t *pixels)
{
    for (int i = 0; pixels && i < STRETCHES; i++) {
        if (stretches[i].pixels == pixels) stretch_drop(&stretches[i]);
    }
    if (pixels && overlay_sink) overlay_sink->forget(pixels);
}

static void host_free_image(const MemoriesModHost *host, uint32_t *pixels)
{
    (void)host;
    image_gone(pixels);
    if (pixels) {
        KeptImage **at = kept_slot(pixels), *kept = *at;
        if (kept) {
            *at = kept->next;
            free(kept);
        }
    }
    free(pixels);
}

/* Pixels covered whole, blended by `alpha` alone: copied at 255. */
static void whole_span(const MenuCanvas *canvas, uint32_t *line, const uint32_t *from, int n, unsigned alpha)
{
    if (alpha == 255) memcpy(line, from, (size_t)n * sizeof(*line));
    else blend_span(canvas, line, n, from, 0, alpha);
}

/* Pixels of a stretch with coverage, one at a time, each blended by its
 * coverage times `alpha`. */
static void cover_span(const MenuCanvas *canvas, uint32_t *line, const uint32_t *from, const float *cover, int n, unsigned alpha)
{
    for (int column = 0; column < n; column++) {
        float a = cover[column];
        if (a < 0.5f) continue;
        line[column] = blend_pixel(canvas, line[column], from[column], (unsigned)(a * alpha / 255 + 0.5f));
    }
}

/* The stretch (draw_image's arguments, done when not kept) at (x, y), blended
 * by its coverage times `alpha`: a row's runs covered whole as a picture
 * covered whole blends (whole_span gives the same pixels cover_span would),
 * the rest pixel by pixel. */
static void draw_stretch(MenuCanvas *canvas, const Stretch *stretch, int x, int y, unsigned alpha)
{
    int dw = stretch->dw, dh = stretch->dh;
    int row0 = y < 0 ? 0 : y, row1 = y + dh > canvas->height ? canvas->height : y + dh;
    int col0 = x < 0 ? 0 : x, col1 = x + dw > canvas->width ? canvas->width : x + dw;
    if (col1 <= col0) return;
    for (int row = row0; row < row1; row++) {
        uint32_t *line = canvas->pixels + (size_t)row * (size_t)canvas->stride + x;
        const uint32_t *from = stretch->color + (size_t)(row - y) * dw;
        const float *cover = stretch->coverage ? stretch->coverage + (size_t)(row - y) * dw : NULL;
        int at = col0 - x, stop = col1 - x;
        const int *run, *end;
        if (!cover) { /* covered whole: blended by alpha alone */
            whole_span(canvas, line + at, from + at, stop - at, alpha);
            continue;
        }
        if (!stretch->runs) {
            cover_span(canvas, line + at, from + at, cover + at, stop - at, alpha);
            continue;
        }
        run = stretch->runs + 2 * stretch->row_runs[row - y];
        end = stretch->runs + 2 * stretch->row_runs[row - y + 1];
        while (at < stop) {
            int next;
            while (run < end && run[1] <= at) run += 2;
            next = run < end && run[0] < stop ? run[0] : stop;
            if (at < next) { /* up to the next run */
                cover_span(canvas, line + at, from + at, cover + at, next - at, alpha);
                at = next;
            } else { /* inside a run */
                next = run[1] < stop ? run[1] : stop;
                whole_span(canvas, line + at, from + at, next - at, alpha);
                at = next;
            }
        }
    }
}

/* `pixels` (w x h, 0xAARRGGBB) stretched over dw x dh at (x, y) of the view,
 * sampled between texels, blended by its own alpha times `alpha`, where no
 * stretch of it can be kept. */
static void raster_image(const uint32_t *pixels, int w, int h, int x, int y, int dw, int dh, unsigned alpha)
{
    MenuCanvas *canvas = overlay.canvas;
    int row0 = y < 0 ? 0 : y, row1 = y + dh > canvas->height ? canvas->height : y + dh;
    int col0 = x < 0 ? 0 : x, col1 = x + dw > canvas->width ? canvas->width : x + dw;
    for (int row = row0; row < row1; row++) {
        float fy = ((row - y) + 0.5f) * h / dh - 0.5f;
        int y0 = fy < 0 ? 0 : (int)fy, y1 = y0 + 1 < h ? y0 + 1 : h - 1;
        float ty = fy < 0 ? 0 : fy - y0;
        uint32_t *line = canvas->pixels + (size_t)row * (size_t)canvas->stride;
        for (int column = col0; column < col1; column++) {
            float fx = ((column - x) + 0.5f) * w / dw - 0.5f;
            int x0 = fx < 0 ? 0 : (int)fx, x1 = x0 + 1 < w ? x0 + 1 : w - 1;
            float tx = fx < 0 ? 0 : fx - x0;
            const uint32_t q[4] = {pixels[(size_t)y0 * w + x0], pixels[(size_t)y0 * w + x1],
                                   pixels[(size_t)y1 * w + x0], pixels[(size_t)y1 * w + x1]};
            const float k[4] = {(1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty};
            float a = 0, c[3] = {0, 0, 0};
            for (int i = 0; i < 4; i++) {
                float qa = (q[i] >> 24) * k[i];
                a += qa;
                c[0] += (q[i] >> 16 & 255) * qa;
                c[1] += (q[i] >> 8 & 255) * qa;
                c[2] += (q[i] & 255) * qa;
            }
            if (a < 0.5f) continue;
            line[column] = blend_pixel(canvas, line[column],
                                       (unsigned)(c[0] / a) << 16 | (unsigned)(c[1] / a) << 8 | (unsigned)(c[2] / a),
                                       (unsigned)(a * alpha / 255 + 0.5f));
        }
    }
}

/* Already at the requested size: no resampling or duplicate scaled buffer.
 * Pixel-art tablets and text commonly take this path at whole UI scales. */
static void draw_unscaled(MenuCanvas *canvas, const uint32_t *pixels, int w, int h, int x, int y, unsigned alpha)
{
    int row0 = y < 0 ? 0 : y, row1 = y + h > canvas->height ? canvas->height : y + h;
    int col0 = x < 0 ? 0 : x, col1 = x + w > canvas->width ? canvas->width : x + w;
    for (int row = row0; row < row1; row++) {
        uint32_t *line = canvas->pixels + (size_t)row * canvas->stride;
        const uint32_t *from = pixels + (size_t)(row - y) * w;
        int column = col0;
        while (column < col1) {
            unsigned a = from[column - x] >> 24;
            if (a == 255) {
                int start = column++;
                while (column < col1 && from[column - x] >> 24 == 255) column++;
                whole_span(canvas, line + start, from + start - x, column - start, alpha);
            } else {
                if (a) line[column] = blend_pixel(canvas, line[column], from[column - x], (a * alpha + 127) / 255);
                column++;
            }
        }
    }
}

/* `pixels` (w x h, 0xAARRGGBB) stretched over dw x dh at (x, y), sampled
 * between texels, blended by its own alpha times `alpha`: listed, with the
 * hash of its pixels, then drawn through each view. */
static void host_draw_image(const MemoriesModHost *host, const uint32_t *pixels, int w, int h, int x, int y, int dw,
                            int dh, unsigned alpha)
{
    const Stretch *stretch = NULL;
    OverlayCall *call;
    uint32_t hash = 0;
    int box[4], hashed = 0, prepared = 0;
    if (!owner(host) || !overlay.whole || !pixels || w <= 0 || h <= 0 || dw <= 0 || dh <= 0 || !alpha) return;
    if (alpha > 255) alpha = 255;
    call_box(box, x, y, dw, dh);
    if (box[0] >= box[2]) return;
    if (overlay.hashes && overlay.list && overlay.list->count < overlay.hashes->count) {
        /* the pass this one makes again had this picture here: its hash */
        const OverlayCall *was = &overlay.hashes->calls[overlay.list->count];
        if (was->kind == CALL_IMAGE && was->pixels == pixels && was->pw == w && was->ph == h) {
            hash = was->hash;
            hashed = 1;
        }
    }
    if (!hashed) hash = image_hash(pixels, w, h);
    if ((call = list_call(CALL_IMAGE, box))) {
        call->x = x;
        call->y = y;
        call->w = dw;
        call->h = dh;
        call->alpha = alpha;
        call->pixels = pixels;
        call->pw = w;
        call->ph = h;
        call->hash = hash;
    }
    if (overlay.sink) overlay.sink->image(overlay.clip, pixels, w, h, hash, x, y, dw, dh, alpha);
    overlay_touch(box);
    if (!region_total()) return;
    /* A cached stretch is needed only if a damaged rectangle meets it.
     * Unchanged off-region pictures must not consume or churn the cache. */
    for (int r = 0; r < region_total(); r++) {
        if (!region_enter(r, box)) continue;
        if (w == dw && h == dh) {
            draw_unscaled(overlay.canvas, pixels, w, h, x - overlay.ox, y - overlay.oy, alpha);
            continue;
        }
        if (!prepared) {
            stretch = stretch_find(pixels, w, h, dw, dh, hash);
#ifdef MEMORIES_TEST_OVERLAY_CACHE
            if (!stretch) overlay_test_fallbacks++;
#endif
            prepared = 1;
        }
        if (stretch) draw_stretch(overlay.canvas, stretch, x - overlay.ox, y - overlay.oy, alpha);
        else raster_image(pixels, w, h, x - overlay.ox, y - overlay.oy, dw, dh, alpha);
    }
}

static void fill_host(Mod *mod)
{
    mod->host.hook = host_hook;
    mod->host.unhook = host_unhook;
    mod->host.symbol = host_symbol;
    mod->host.provide = host_provide;
    mod->host.find = host_find;
    mod->host.overlay_size = host_overlay_size;
    mod->host.draw_text = host_draw_text;
    mod->host.text_width = host_text_width;
    mod->host.fill = host_fill;
    mod->host.subscribe = host_subscribe;
    mod->host.unsubscribe = host_unsubscribe;
    mod->host.register_state = host_register_state;
    mod->host.card_id = host_card_id;
    mod->host.duelist_id = host_duelist_id;
    mod->host.card_notes = host_card_notes;
    mod->host.card_tag = host_card_tag;
    mod->host.limit = host_limit;
    mod->host.menu_item = host_menu_item;
    mod->host.sound_add = host_sound_add;
    mod->host.sound_play = host_sound_play;
    mod->host.sound_free = host_sound_free;
    mod->host.packet_area = host_packet_area;
    mod->host.mouse = host_mouse;
    mod->host.capture_mouse = host_capture_mouse;
    mod->host.overlay_picture = host_overlay_picture;
    mod->host.draw_text_alpha = host_draw_text_alpha;
    mod->host.hide_hud = host_hide_hud;
    mod->host.load_image = host_load_image;
    mod->host.free_image = host_free_image;
    mod->host.draw_image = host_draw_image;
    mod->host.alloc_image = host_alloc_image;
    mod->host.image_changed = host_image_changed;
    mod->host.prefetch_image = host_prefetch_image;
    mod->host.clip = host_clip;
    mod->host.picture_only_frame = host_picture_only_frame;
    mod->host.pointer = host_pointer;
    mod->host.wheel = host_wheel;
    mod->host.take_wheel = host_take_wheel;
    mod->host.text_capture = host_text_capture;
    mod->host.text_key = host_text_key;
    mod->host.draw_text_px = host_draw_text_px;
    mod->host.text_width_px = host_text_width_px;
    mod->host.link_open = host_link_open;
    mod->host.link_state = host_link_state;
    mod->host.link_port = host_link_port;
    mod->host.link_send = host_link_send;
    mod->host.link_recv = host_link_recv;
    mod->host.link_close = host_link_close;
    mod->host.link_why = host_link_why;
    mod->host.api = MEMORIES_MOD_API;
    mod->host.id = mod->id;
    mod->host.directory = mod->directory;
    mod->host.reserved = mod;
    mod->host.applied = host_applied;
    mod->host.log = host_log;
    mod->host.log_enabled = host_log_enabled;
    mod->host.open_asset = host_open_asset;
    mod->host.open_data = host_open_data;
    mod->host.setting = host_setting;
    mod->host.set_setting = host_set_setting;
    mod->host.disc_file_start = host_disc_file_start;
    mod->host.disc_read = host_disc_read;
    mod->host.pad = host_pad;
    mod->host.now_us = host_now_us;
    mod->host.map_fixed = host_map_fixed;
    mod->host.model_module = host_model_module;
    mod->host.model_module_remove = host_model_module_remove;
    mod->host.model_module_base = host_model_module_base;
}

/* --- data overrides -------------------------------------------------- */

static int disc_file(int lba, unsigned size)
{
    int i;
    for (i = 0; i < disc_file_count; i++)
        if (disc_files[i].retail_lba == lba) return i;
    if (i == REGIONS_MAX || !size || size > (unsigned)INT_MAX - SECTOR) return -1;
    disc_files[i] = (DiscFile){lba, (int)((size + SECTOR - 1) / SECTOR), lba,
                             (int)((size + SECTOR - 1) / SECTOR), 0, size, size};
    disc_file_count++;
    return i;
}

/* Prepare all data before any mod initializer may cache a position. After
 * publication, even a failed code mod must not move another mod's file. */
static int layout_disc_files(void)
{
    int order[REGIONS_MAX], next = -1;
    for (int i = 0; i < disc_file_count; i++) {
        DiscFile *file = &disc_files[i];
        int maximum = file->retail_sectors, sectors;
        unsigned size = file->retail_size; /* readers never see a partial value */
        for (int j = 0; j < region_count; j++) if (regions[j].file == i) {
            sectors = (int)((regions[j].image_size + SECTOR - 1) / SECTOR);
            if (sectors > maximum) maximum = sectors;
            size = (unsigned)regions[j].image_size;
        }
        sectors = (int)(((size_t)size + SECTOR - 1) / SECTOR);
        file->size = size;
        file->sectors = sectors < file->retail_sectors ? file->retail_sectors : sectors;
        if (!disc_layout_frozen) {
            file->lba = file->retail_lba;
            file->reserved = maximum > file->retail_sectors ? maximum : 0;
        }
        order[i] = i;
        for (int j = i; j > 0 && disc_files[order[j]].retail_lba < disc_files[order[j - 1]].retail_lba; j--) {
            int swap = order[j]; order[j] = order[j - 1]; order[j - 1] = swap;
        }
    }
    if (disc_layout_frozen) return 1;
    for (int i = 0; i < disc_file_count; i++) {
        DiscFile *file = &disc_files[order[i]];
        if (!file->reserved) continue;
        if (next < 0) next = Memories_DiscSectorCount();
        /* One guard sector, and room for the drive's one-past-end position. */
        if (next < 0 || next >= MEMORIES_DISC_MAX_LBA ||
            file->reserved > MEMORIES_DISC_MAX_LBA - next - 1) return 0;
        file->lba = next;
        next += file->reserved + 1;
    }
    /* The battle slots' model windows follow the relocated files. */
    window_lba = -1;
    if (model_count) {
        if (next < 0) next = Memories_DiscSectorCount();
        if (next < 0 || next >= MEMORIES_DISC_MAX_LBA ||
            MODEL_WINDOWS * MODEL_RECORD_SECTORS > MEMORIES_DISC_MAX_LBA - next - 1) return 0;
        window_lba = next;
    }
    return 1;
}

static int read_file(int model, unsigned char *out);
static void *map_file(int file, size_t size);
static void unmap_file(void *image, size_t size);

static ModModel *model_at(int i)
{
    if (i >= MODS_MODEL_FILE_FIRST) return i - MODS_MODEL_FILE_FIRST < MODS_MODEL_FILES ? &model_files[i - MODS_MODEL_FILE_FIRST] : NULL;
    return i >= 0 && i < model_count ? &models[i] : NULL;
}

/* Model `model`'s whole record, as read_file reads it, into `out` (a
 * record's bytes); a file shorter than the record reads as zeros past its
 * end. 0 for a model bigger than a record, which has no record of its own. */
static int read_record(int model, unsigned char *out)
{
    const ModModel *one = model_at(model);
    if (!one || one->geometry || !read_file(model, out)) return 0;
    memset(out + one->size, 0, (size_t)MODEL_RECORD_SECTORS * SECTOR - one->size);
    return 1;
}

/* Model `model`'s file, whole (models[model].size bytes), into `out`: 0 when
 * it cannot be read or is no longer what it was at startup, its size or its
 * bytes (a mod updated in place is used from the next launch, as its other
 * files are), so a parser is never handed a model that changed under it. */
static int read_file(int model, unsigned char *out)
{
    ModModel *const one = model_at(model);
    size_t size, got = 0;
    struct stat info;
    int file;
    if (!one || !one->path || one->stale) return 0;
#ifdef _WIN32
    file = open(one->path, O_RDONLY | O_BINARY);
#else
    file = open(one->path, O_RDONLY);
#endif
    /* Gone, another size or other bytes: stale. Not opened or not read
     * whole (a scanner holding the file): tried again next time. */
    if (file < 0) {
        if (errno == ENOENT) one->stale = 1;
        return 0;
    }
    if (fstat(file, &info) || (uint64_t)info.st_size != one->size) {
        if (!fstat(file, &info) && (uint64_t)info.st_size != one->size) one->stale = 1;
        close(file);
        return 0;
    }
    size = one->size;
    while (got < size) {
#ifdef _WIN32
        int chunk = _read(file, out + got, (unsigned)(size - got));
#else
        ssize_t chunk = read(file, out + got, size - got);
#endif
        if (chunk <= 0) break;
        got += (size_t)chunk;
    }
    close(file);
    if (got < size) return 0;
    if (hash_bytes(2166136261u, out, size) != one->hash) {
        one->stale = 1;
        return 0;
    }
    return 1;
}

/* Sectors first to first + count of model `model`'s record, as read_record
 * reads it; 0 when it cannot. */
static int read_model(int model, int first, int count, unsigned char *out)
{
    unsigned char *record;
    int ok;
    if (first < 0 || count <= 0 || count > MODEL_RECORD_SECTORS - first) return 0;
    if (first == 0 && count == MODEL_RECORD_SECTORS) return read_record(model, out) ? count : 0;
    if (!(record = malloc((size_t)MODEL_RECORD_SECTORS * SECTOR))) return 0;
    ok = read_record(model, record);
    if (ok) memcpy(out, record + (size_t)first * SECTOR, (size_t)count * SECTOR);
    free(record);
    return ok ? count : 0;
}

static int (*model_check)(const unsigned char *data, size_t bytes, size_t room, int pages, char *why, size_t why_size);
void Mods_SetModelCheck(int (*check)(const unsigned char *, size_t, size_t, int, char *, size_t)) { model_check = check; }

/* Where the game parses a record: its slot's model data and what follows it, up to the modules (model_service.c, ARENA_*). */
#define MODEL_ROOM 0x35000u
/* Whether model `i` may be given to the game, looked at once; what is wrong with it in `why`. */
static int look_over(int i, char *why, size_t why_size)
{
    ModModel *one = model_at(i);
    unsigned char *file;
    const size_t front = one ? (size_t)(one->geometry ? one->geometry : MODEL_STAGE0_SECTORS) * SECTOR : 0;
    why[0] = '\0';
    if (!one || !one->path || one->skin) return 0;
    if (one->sound || !model_check) {
        if (one->sound < 0) snprintf(why, why_size, "its model data is broken");
        return one->sound >= 0;
    }
    file = malloc(one->geometry ? one->size : (size_t)MODEL_RECORD_SECTORS * SECTOR);
    if (!file || !(one->geometry ? read_file(i, file) : read_record(i, file))) { /* not now: asked again next time */
        snprintf(why, why_size, "it cannot be read");
        free(file);
        return 0;
    }
    one->sound = model_check(file, front, one->geometry ? MODEL_ARENA_SIZE : MODEL_ROOM, one->pages, why, why_size) ? 1 : -1;
    free(file);
    if (one->sound > 0 && why[0]) say("model %s: %s", one->name ? one->name : one->path, why); /* odd, and no more */
    return one->sound > 0;
}
static int model_sound(int i)
{
    const ModModel *one = model_at(i);
    const int before = one ? one->sound : 0;
    char why[200] = "";
    if (look_over(i, why, sizeof(why))) return 1;
    if (one && one->sound < 0 && !before && one->name)
        warn(&mods[one->mod], 0, "model %s is broken and is left out, its base stands in: %s", one->name, why);
    return 0;
}

int Mods_ModelCount(void) { return model_count; }
int Mods_ModelBaseCard(int i, int *card)
{
    if (i < 0 || i >= model_count || !models[i].base_set) return 0;
    *card = models[i].base_card;
    return 1;
}
void Mods_ModelsSettle(int (*card)(const struct JsonValue *))
{
    for (int i = 0; i < model_count; i++) {
        if (!models[i].base_set) models[i].base_card = card(models[i].base);
        models[i].base_set = 1;
        models[i].base = NULL;
    }
    models_settled = 1;
}
int Mods_Model(int i, const char **name, const JsonValue **base, int *mod)
{
    if (i < 0 || i >= model_count || !models[i].path) return -1;
    if (name) *name = models[i].name;
    if (base) *base = models[i].base;
    if (mod) *mod = models[i].mod;
    return 0;
}

int Mods_ModelSector(int i)
{
    const ModModel *one = model_at(i);
    return one && one->path && !one->stale && !one->geometry && model_sound(i) ? MODEL_SECTORS + i * MODEL_RECORD_SECTORS : -1;
}

unsigned char *Mods_ModelData(int i, size_t *bytes)
{
    const ModModel *one = model_at(i);
    unsigned char *file;
    if (!one || one->skin || !model_sound(i)) return NULL;
    file = malloc(one->geometry ? one->size : (size_t)MODEL_RECORD_SECTORS * SECTOR);
    if (file && !(one->geometry ? read_file(i, file) : read_record(i, file))) {
        free(file);
        file = NULL;
    }
    *bytes = (size_t)(one->geometry ? one->geometry : MODEL_STAGE0_SECTORS) * SECTOR;
    return file;
}

int Mods_ModelFile(int mod, const char *file, char *why, size_t why_size)
{
    char path[PATH_MAX_];
    int handle, place = -1;
    struct stat info;
    unsigned char *image;
    unsigned hash;
    if (mod < 0 || mod >= mod_count || !Paths_Contained(file) || snprintf(path, sizeof(path), "%s/%s", mods[mod].directory, file) >= (int)sizeof(path)) {
        snprintf(why, why_size, "%s is outside the mod", file);
        return MODS_MODEL_NONE;
    }
#ifdef _WIN32
    handle = open(path, O_RDONLY | O_BINARY);
#else
    handle = open(path, O_RDONLY);
#endif
    if (handle < 0 || fstat(handle, &info) || info.st_size <= 0) {
        if (handle >= 0) close(handle);
        snprintf(why, why_size, "the mod has no file %s", file);
        return MODS_MODEL_NONE;
    }
    if ((uint64_t)info.st_size > (uint64_t)MODEL_RECORD_SECTORS * SECTOR || !(image = map_file(handle, (size_t)info.st_size))) {
        close(handle);
        snprintf(why, why_size, "%s is larger than a model's record (%d bytes), or cannot be read", file, MODEL_RECORD_SECTORS * SECTOR);
        return MODS_MODEL_REFUSED;
    }
    close(handle);
    hash = hash_bytes(2166136261u, image, (size_t)info.st_size);
    unmap_file(image, (size_t)info.st_size);
    for (int i = 0; i < MODS_MODEL_FILES; i++) {
        ModModel *one = &model_files[i];
        if (!one->path) place = place < 0 ? i : place;
        else if (one->mod == mod && !one->stale && one->hash == hash && one->size == (unsigned)info.st_size && !strcmp(one->path, path)) {
            one->uses++;
            return MODS_MODEL_FILE_FIRST + i;
        }
    }
    if (place < 0) {
        snprintf(why, why_size, "the scripts have %d files of models already", MODS_MODEL_FILES);
        return MODS_MODEL_REFUSED;
    }
    memcpy(model_file_paths[place], path, strlen(path) + 1);
    model_files[place] = (ModModel){.mod = mod, .base_set = 1, .path = model_file_paths[place], .size = (unsigned)info.st_size, .hash = hash, .uses = 1};
    if (!look_over(MODS_MODEL_FILE_FIRST + place, why, why_size)) {
        memset(&model_files[place], 0, sizeof(model_files[place]));
        return MODS_MODEL_REFUSED;
    }
    say("%s: the script has the model of %s (%08x)", mods[mod].id, file, hash);
    return MODS_MODEL_FILE_FIRST + place;
}
void Mods_ModelFileDone(int place)
{
    ModModel *one = place >= MODS_MODEL_FILE_FIRST ? model_at(place) : NULL;
    if (one && one->path && --one->uses <= 0) memset(one, 0, sizeof(*one));
}

int Mods_ModelNamed(int mod, const char *name, int any, char *why, size_t why_size)
{
    const char *colon = any ? strchr(name, ':') : NULL;
    int found = MODS_MODEL_NONE;
    if (any) mod = -1;
    if (colon) {
        for (int i = 0; i < mod_count; i++)
            if (strlen(mods[i].id) == (size_t)(colon - name) && !strncmp(mods[i].id, name, (size_t)(colon - name))) mod = i;
        if (mod < 0) return MODS_MODEL_NONE;
        name = colon + 1;
    }
    for (int i = 0; i < model_count; i++)
        if (models[i].path && models[i].name && (mod < 0 || models[i].mod == mod) && !strcmp(models[i].name, name)) found = i;
    if (found < 0) return found;
    if (Skins_Has(found)) return found; /* its base's body, if it has none that can be had: on every machine, whether this one can show its .glb or not */
    if (models[found].stale) snprintf(why, why_size, "the file of %s is not what it was as the game started", name);
    else if (models[found].geometry) snprintf(why, why_size, "%s is bigger than a record: only a 3D battle draws it", name);
    else if (!model_sound(found)) {
        models[found].sound = 0; /* to hear why */
        if (look_over(found, why, why_size)) return found;
    } else return found;
    return MODS_MODEL_REFUSED;
}
static void model_files_drop(int mod)
{
    for (int i = 0; i < MODS_MODEL_FILES; i++) {
        if (model_files[i].mod == mod) memset(&model_files[i], 0, sizeof(model_files[i]));
    }
}

/* Fills battle slot `slot`'s window with model i's record, and for a bigger
 * model its arena with the model data (`data`: not when a save state is
 * loaded, which brings the arena as the game left it). */
static int fill_window(int slot, int i, int data)
{
    unsigned char *file = NULL;
    int ok;
    window_model[slot] = -1;
    pending[slot] = 0;
    window_page_count[slot] = 0;
    if (!model_sound(i)) { /* also for what a state brings: the file may be another by now */
        ok = 0;
    } else if (i >= 0 && i < model_count && models[i].geometry) {
        size_t front = (size_t)models[i].geometry * SECTOR, stage0 = (size_t)MODEL_STAGE0_SECTORS * SECTOR;
        ok = arenas[slot] && (file = malloc(models[i].size)) != NULL && read_file(i, file);
        if (ok) {
            /* The record's first stage is consumed without being copied
             * (Mods_ModelPending): the window holds the rest. */
            memset(window_data[slot], 0, stage0);
            memcpy(window_data[slot] + stage0, file + front, (size_t)MODEL_TAIL_SECTORS * SECTOR);
            if (models[i].pages) {
                size_t bytes = (size_t)models[i].pages * MODEL_PAGE_SECTORS * SECTOR;
                if (!window_pages[slot]) window_pages[slot] = malloc((size_t)MODEL_PAGES_MAX * MODEL_PAGE_SECTORS * SECTOR);
                ok = window_pages[slot] != NULL;
                if (ok) memcpy(window_pages[slot], file + front + (size_t)MODEL_TAIL_SECTORS * SECTOR, bytes);
                if (ok) window_page_count[slot] = models[i].pages;
            }
            if (ok && data) {
                memcpy(arenas[slot], file, front);
                memset(arenas[slot] + front, 0, MODEL_ARENA_SIZE - front);
                pending[slot] = 1;
            }
        }
        free(file);
    } else {
        ok = read_record(i, window_data[slot]);
    }
    /* The record as it was at startup, or nothing: the caller then loads
     * another, and a transfer a save state resumes reads zeros. */
    if (!ok) {
        memset(window_data[slot], 0, (size_t)MODEL_RECORD_SECTORS * SECTOR);
        if (i < 0 || i >= model_count || !models[i].skin) say("model %d: %s cannot be read as it was at startup", i,
            i >= 0 && i < model_count && models[i].path ? models[i].path : "(none)");
        return -1;
    }
    window_model[slot] = i;
    return window_lba + slot * MODEL_RECORD_SECTORS;
}

int Mods_ModelWindow(int slot, int i)
{
    if (slot < 0 || slot >= MODEL_WINDOWS || window_lba < 0 || !window_data[slot]) return -1;
    return fill_window(slot, i, 1);
}

void Mods_ModelForget(int slot)
{
    if (slot < 0 || slot >= MODEL_WINDOWS || !window_data[slot]) return;
    window_model[slot] = -1;
    pending[slot] = 0;
    window_page_count[slot] = 0;
    memset(window_data[slot], 0, (size_t)MODEL_RECORD_SECTORS * SECTOR);
}

int Mods_ModelPending(int slot) { return slot >= 0 && slot < MODEL_WINDOWS && pending[slot]; }
const unsigned char *Mods_ModelPages(int slot, int *count)
{
    int pages = slot >= 0 && slot < MODEL_WINDOWS ? window_page_count[slot] : 0;
    if (count) *count = pages;
    return pages ? window_pages[slot] : NULL;
}
int *Mods_ModelPendings(unsigned *size)
{
    *size = sizeof(pending);
    return pending;
}
void Mods_ModelParsed(int slot) { if (slot >= 0 && slot < MODEL_WINDOWS) pending[slot] = 0; }

unsigned char *Mods_ModelArena(int arena, unsigned *size)
{
    if (size) *size = MODEL_ARENA_SIZE;
    return arena >= 0 && arena < MODEL_ARENAS ? arenas[arena] : NULL;
}

int Mods_ModelGeometry(int i)
{
    return i >= 0 && i < model_count && models[i].path ? models[i].geometry * SECTOR : 0;
}

int *Mods_ModelWindows(unsigned *size)
{
    *size = sizeof(window_model);
    return window_model;
}

void Mods_ModelRebind(void)
{
    for (int slot = 0; slot < MODEL_WINDOWS; slot++) {
        pending[slot] = 0;
        if (window_model[slot] >= 0) fill_window(slot, window_model[slot], 0);
    }
}

static int model_window(int lba)
{
    if (window_lba < 0 || lba < window_lba || lba - window_lba >= MODEL_WINDOWS * MODEL_RECORD_SECTORS) return -1;
    return (lba - window_lba) / MODEL_RECORD_SECTORS;
}

int Mods_DiscFileInfo(int retail_lba, int *lba, unsigned *size)
{
    if (!overrides_live) return 0;
    for (int i = 0; i < disc_file_count; i++) if (disc_files[i].retail_lba == retail_lba) {
        if (lba) *lba = disc_files[i].lba;
        if (size) *size = disc_files[i].size;
        return 1;
    }
    return 0;
}

static int virtual_file(int lba)
{
    if (!overrides_live) return -1;
    for (int i = 0; i < disc_file_count; i++) {
        const DiscFile *file = &disc_files[i];
        if (file->reserved && lba >= file->lba && lba - file->lba < file->sectors) return i;
    }
    return -1;
}

int Mods_DiscSource(int lba, int *source)
{
    int i = virtual_file(lba);
    if (overrides_live && model_window(lba) >= 0) {
        *source = -1;
        return 1;
    }
    if (i < 0) return 0;
    *source = lba - disc_files[i].lba < disc_files[i].retail_sectors
        ? disc_files[i].retail_lba + lba - disc_files[i].lba : -1;
    return 1;
}

int Mods_DiscOrigin(int lba)
{
    if (!overrides_live) return lba;
    for (int i = 0; i < disc_file_count; i++) {
        const DiscFile *file = &disc_files[i];
        if (file->reserved && lba >= file->retail_lba && lba - file->retail_lba < file->retail_sectors)
            return file->lba + lba - file->retail_lba;
    }
    return lba;
}

unsigned Mods_DiscSignature(void)
{
    unsigned hash = 2166136261u;
    int relocated = 0;
    for (int i = 0; i < disc_file_count; i++) relocated |= disc_files[i].reserved != 0;
    if (!region_count && !patch_count && !relocated && !model_count) return 0;
    if (model_count) {   /* without models the signature is the one it always was */
        for (int i = 0; i < model_count; i++) {
            hash = hash_bytes(hash, &models[i].hash, sizeof(models[i].hash));
            hash = hash_bytes(hash, &models[i].size, sizeof(models[i].size));
            /* the pages move where the model data ends: a model with none hashes as before */
            if (models[i].pages) hash = hash_bytes(hash, &models[i].pages, sizeof(models[i].pages));
        }
        hash = hash_bytes(hash, &window_lba, sizeof(window_lba));
    }
    for (int i = 0; i < disc_file_count; i++) {
        const DiscFile *file = &disc_files[i];
        hash = hash_bytes(hash, &file->retail_lba, sizeof(file->retail_lba));
        hash = hash_bytes(hash, &file->lba, sizeof(file->lba));
        hash = hash_bytes(hash, &file->size, sizeof(file->size));
    }
    for (int i = 0; i < region_count; i++) {
        hash = hash_bytes(hash, &regions[i].hash, sizeof(regions[i].hash));
        hash = hash_bytes(hash, &regions[i].lba, sizeof(regions[i].lba));
        hash = hash_bytes(hash, &regions[i].sectors, sizeof(regions[i].sectors));
    }
    for (int i = 0; i < patch_count; i++) {
        hash = hash_bytes(hash, &patches[i].lba, sizeof(patches[i].lba));
        hash = hash_bytes(hash, &patches[i].offset, sizeof(patches[i].offset));
        hash = hash_bytes(hash, patches[i].bytes, (size_t)patches[i].length);
    }
    return hash;
}

static void publish_overrides(void)
{
    int i, low = 0x7fffffff, high = -1;
    layout_disc_files(); /* capacity is checked before adding a region */
    for (i = 0; i < region_count; i++) {
        if (regions[i].lba < low) low = regions[i].lba;
        if (regions[i].lba + regions[i].sectors - 1 > high) high = regions[i].lba + regions[i].sectors - 1;
    }
    for (i = 0; i < patch_count; i++) {
        if (patches[i].file >= 0) {
            const DiscFile *file = &disc_files[patches[i].file];
            if (file->retail_lba < low) low = file->retail_lba;
            if (file->retail_lba + file->retail_sectors - 1 > high)
                high = file->retail_lba + file->retail_sectors - 1;
            continue;
        }
        if (patches[i].lba < low) low = patches[i].lba;
        if (patches[i].lba > high) high = patches[i].lba;
    }
    for (i = 0; i < disc_file_count; i++) if (disc_files[i].reserved) {
        if (disc_files[i].lba < low) low = disc_files[i].lba;
        if (disc_files[i].lba + disc_files[i].sectors - 1 > high)
            high = disc_files[i].lba + disc_files[i].sectors - 1;
    }
    if (window_lba >= 0) {
        if (window_lba < low) low = window_lba;
        if (window_lba + MODEL_WINDOWS * MODEL_RECORD_SECTORS - 1 > high)
            high = window_lba + MODEL_WINDOWS * MODEL_RECORD_SECTORS - 1;
    }
    published_regions = region_count;
    published_patches = patch_count;
    override_low = low;
    override_high = high;
    /* The tables are written before the interrupt is told to read them. */
    __asm__ volatile("" ::: "memory");
    overrides_live = high >= low;
}

/* A replacement file, read-only, for as long as the mod is applied. Linux
 * maps it; Windows has no mmap of a file the port could declare by hand
 * without <windows.h>, so it is read into memory. */
static void *map_file(int file, size_t size)
{
#ifdef _WIN32
    unsigned char *image = malloc(size);
    size_t got = 0;
    if (!image) return NULL;
    while (got < size) {
        int chunk = _read(file, image + got, (unsigned)(size - got > 0x10000000u ? 0x10000000u : size - got));
        if (chunk <= 0) { free(image); return NULL; }
        got += (size_t)chunk;
    }
    return image;
#else
    void *image = mmap(NULL, size, PROT_READ, MAP_PRIVATE, file, 0);
    return image == MAP_FAILED ? NULL : image;
#endif
}

static void unmap_file(void *image, size_t size)
{
#ifdef _WIN32
    (void)size;
    free(image);
#else
    munmap(image, size);
#endif
}

static void drop_overrides(int mod)
{
    int i, kept = 0, owned = 0;
    mods[mod].data_prepared = 0;
    /* Many failure paths call this for mods with no data. Unpublishing for
     * them would briefly hide every relocated file from the drive. */
    for (i = 0; i < region_count; i++) owned |= regions[i].mod == mod;
    for (i = 0; i < patch_count; i++) owned |= patches[i].mod == mod;
    for (i = 0; i < model_count; i++) owned |= models[i].mod == mod;
    if (!owned) return;
    overrides_live = 0;   /* the drive model stops looking before anything goes */
    __asm__ volatile("" ::: "memory");
    for (i = 0; i < region_count; i++) {
        if (regions[i].mod != mod) { regions[kept++] = regions[i]; continue; }
        if (regions[i].image) unmap_file(regions[i].image, regions[i].mapped);
    }
    region_count = kept;
    for (i = 0, kept = 0; i < patch_count; i++) {
        if (patches[i].mod != mod) { patches[kept++] = patches[i]; continue; }
        free(patches[i].bytes);
    }
    patch_count = kept;
    /* Once the disc's layout is frozen the cards have taken the models'
     * places (Cards_ModelId): a dropped mod's models stay in the list, with
     * no file, so that no other mod's moves; they load as their bases. */
    for (i = 0, kept = 0; i < model_count; i++) {
        if (models[i].mod != mod) { Skins_Move(i, kept); models[kept++] = models[i]; continue; }
        Skins_Move(i, -1);
        for (int slot = 0; slot < MODEL_WINDOWS; slot++) if (window_model[slot] == i) window_model[slot] = -1;
        free(models[i].path);
        models[i].path = NULL;
        models[i].base = NULL; /* base_card stays: it loads as that */
        if (disc_layout_frozen) kept++;
        else free(models[i].name);
    }
    model_count = kept;
    publish_overrides();
}

/* "26 25" or "2625": the bytes a tutorial writes out. Returns how many were
 * read, or -1 if the text is not pairs of hexadecimal digits. */
static int read_bytes(const char *text, unsigned char **out)
{
    size_t digits = 0, i;
    unsigned char *bytes;
    int value = 0, half = 0;
    for (i = 0; text[i]; i++) {
        if (isxdigit((unsigned char)text[i])) digits++;
        else if (!isspace((unsigned char)text[i]) && text[i] != ',') return -1;
    }
    if (!digits || digits % 2) return -1;
    bytes = malloc(digits / 2);
    if (!bytes) return -1;
    for (i = 0, digits = 0; text[i]; i++) {
        int digit;
        if (!isxdigit((unsigned char)text[i])) continue;
        digit = isdigit((unsigned char)text[i]) ? text[i] - '0' : tolower((unsigned char)text[i]) - 'a' + 10;
        value = value * 16 + digit;
        if (half) { bytes[digits++] = (unsigned char)value; value = 0; }
        half = !half;
    }
    *out = bytes;
    return (int)digits;
}

/* The disc's streamed files: XA audio and the STR movie. Their sectors are
 * MODE2 Form 2, 2304 bytes each (an XA sector's sound, a movie's
 * interleaved sound), where an override writes the 2048 of a data sector:
 * a replacement or patch would leave the rest of each sector's old sound
 * after the new bytes. Their sounds are replaced from files instead, with
 * the "audio" key (src/pc/audio/replace.h). The name of the streamed file
 * the sectors [lba, lba + sectors) reach into, or NULL. */
static const char *streamed_file(const char *file, int lba, int sectors)
{
    static const char *const streamed[] = {"\\DATA\\MASTER.XA;1", "\\DATA\\MOVIE.STR;1"};
    size_t i;
    if (file) {
        const char *dot = strrchr(file, '.');
        size_t length = dot ? strcspn(dot, ";") : 0;
        if (dot && ((length == 3 && !strncmp(dot, ".XA", 3)) || (length == 4 && !strncmp(dot, ".STR", 4)))) return file;
        return NULL;
    }
    for (i = 0; i < sizeof(streamed) / sizeof(streamed[0]); i++) {
        int start;
        unsigned size;
        if (Memories_DiscOriginalFileInfo(streamed[i], &start, &size) || start < 0) continue;
        if (lba < start + (int)((size + SECTOR - 1) / SECTOR) && start < lba + sectors) return streamed[i];
    }
    return NULL;
}

/* One patch, split at the sector boundaries it crosses. Bytes another mod
 * patches too are the later mod's: the Mods window says so. */
static int add_patch(Mod *mod, int index, int file, int lba, int offset, const unsigned char *bytes, int length)
{
    int warned = 0;
    while (length > 0) {
        int here = SECTOR - offset, i;
        if (here > length) here = length;
        if (patch_count >= PATCHES_MAX) {
            note(mod, "more than %d patched byte runs", PATCHES_MAX);
            return 0;
        }
        for (i = 0; i < patch_count && !warned; i++) {
            const Patch *other = &patches[i];
            if (other->mod != index && other->file == file && other->lba == lba &&
                other->offset < offset + here && offset < other->offset + other->length) {
                warn(mod, 0, "patches the same bytes as %s; later patch wins", mods[other->mod].id);
                warned = 1;
            }
        }
        patches[patch_count].bytes = malloc((size_t)here);
        if (!patches[patch_count].bytes) return 0;
        memcpy(patches[patch_count].bytes, bytes, (size_t)here);
        patches[patch_count].mod = index;
        patches[patch_count].file = file;
        patches[patch_count].lba = lba;
        patches[patch_count].offset = offset;
        patches[patch_count].length = here;
        patch_count++;
        bytes += here;
        length -= here;
        offset = 0;
        lba++;
    }
    return 1;
}

static int add_region(Mod *mod, int index, int named, int lba, int sectors, const char *replacement)
{
    char path[PATH_MAX_];
    struct stat info;
    int file;
    void *image;
    if (region_count >= REGIONS_MAX) {
        note(mod, "more than %d replaced files", REGIONS_MAX);
        return 0;
    }
    if (!Paths_Contained(replacement)) {
        note(mod, "\"replace\": %s is outside the mod", replacement);
        return 0;
    }
    if (snprintf(path, sizeof(path), "%s/%s", mod->directory, replacement) >= (int)sizeof(path)) return 0;
#ifdef _WIN32
    file = open(path, O_RDONLY | O_BINARY);
#else
    file = open(path, O_RDONLY);
#endif
    if (file < 0 || fstat(file, &info) || info.st_size <= 0) {
        if (file >= 0) close(file);
        note(mod, "cannot read %s", replacement);
        return 0;
    }
    if ((uint64_t)info.st_size > (uint64_t)MEMORIES_DISC_MAX_LBA * SECTOR ||
        (named < 0 && (uint64_t)info.st_size > (uint64_t)sectors * SECTOR)) {
        close(file);
        note(mod, "%s exceeds %s capacity; replacement rejected", replacement,
             named < 0 ? "the raw sector region" : "the virtual disc address");
        return 0;
    }
    image = map_file(file, (size_t)info.st_size);
    close(file);
    if (!image) {
        note(mod, "cannot map %s", replacement);
        return 0;
    }
    regions[region_count].mod = index;
    regions[region_count].file = named;
    regions[region_count].lba = lba;
    regions[region_count].sectors = sectors;
    regions[region_count].image = image;
    regions[region_count].image_size = (size_t)info.st_size;
    regions[region_count].mapped = (size_t)info.st_size;
    regions[region_count].hash = hash_bytes(2166136261u, image, (size_t)info.st_size);
    for (int i = 0; i < region_count; i++) {
        const Region *other = &regions[i];
        if (named >= 0 ? other->file == named
                       : other->file < 0 && other->mod != index && other->lba < lba + sectors &&
                             lba < other->lba + other->sectors) {
            warn(mod, 0, "%s replaces the same %s as %s; later replacement wins", replacement,
                 named >= 0 ? "disc file" : "sectors", mods[other->mod].id);
            break;
        }
    }
    region_count++;
    if (!layout_disc_files()) {
        note(mod, "virtual disc address space exhausted by %s; replacement rejected", replacement);
        return 0; /* apply_overrides rolls back every contribution of this mod */
    }
    return 1;
}

/* One of a mod's "models": a MODEL.MRG record of its own, read from the
 * mod's file whenever the game or a native extra wants it. */
/* The arenas of the bigger models, mapped once, with the first one; and what the two slots draw into, set aside. */
static int map_arenas(void)
{
    for (int i = 0; i < MODEL_ARENAS; i++) {
        void *got;
        if (arenas[i]) continue;
        got = Memories_MapFixed((void *)(uintptr_t)(MODEL_ARENA_BASE + (unsigned)i * MODEL_ARENA_SIZE),
                                MODEL_ARENA_SIZE, PROT_READ | PROT_WRITE,
                                MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (got == MAP_FAILED) return 0;
        arenas[i] = got;
    }
    return Memories_ModPacketsAside() || Memories_SetAsideModPackets(2 * MODEL_PACKETS_ROOM);
}

/* --- a mod's own MIPS in a model's control modules ------------------- */

static int (*modules_mips)(const unsigned char *stages, char *detail, size_t size, int *mod_native,
                           const char **mod_owner);
static int (*read_sectors)(int lba, int sectors, void *out);

void Mods_SetModuleCheck(int (*mips)(const unsigned char *stages, char *detail, size_t size, int *mod_native,
                                     const char **mod_owner),
                         int (*read)(int lba, int sectors, void *out),
                         int (*disc_shape)(int primary, int slot, uint32_t identifier, uint32_t span,
                                           const char *sha256))
{
    modules_mips = mips;
    read_sectors = read;
    module_disc_shape = disc_shape;
}

/* A record's module stages (notes/modding.md, "The record"). */
#define MODEL_MODULES_SECTOR 180
#define MODEL_MODULES_SECTORS 44
#define MODEL_MRG "\\DATA\\MODEL.MRG;1"
#define MIPS_DETAIL 400   /* a module's line in the log, which say() keeps to 512 characters with its prefix */

/* The card whose model a disc record is: the inverse of the record number
 * notes/modding.md gives (cards 301-350, 651-700 and 721 have none). */
static int record_card(int record)
{
    return record < 300 ? record + 1 : record < 600 ? record + 51 : record < 620 ? record + 101 : record + 102;
}

/* `count` modules at `where`, for the mod's one warning (mips_warning). */
static void mips_found(Mod *mod, const char *where, int count)
{
    size_t length = strlen(mod->mips_where), more = strlen(where) + (length ? 2 : 0);
    mod->mips_modules += count;
    if (length + more < sizeof(mod->mips_where))
        snprintf(mod->mips_where + length, sizeof(mod->mips_where) - length, "%s%s", length ? ", " : "", where);
    else mod->mips_more = 1;
}

/* `count` modules a code mod's C runs, `owner`'s, for the mod's note. */
static void native_found(Mod *mod, const char *owner, int count)
{
    if (!count) return;
    if (!mod->native_modules) copy_text(mod->native_owner, sizeof(mod->native_owner), owner ? owner : "?");
    else if (owner && strcmp(owner, mod->native_owner)) mod->native_more = 1;
    mod->native_modules += count;
}

/* The mod's module note (Mods_ModuleNote) from what the check found: one
 * line for all its modules; the log has each module. The MIPS part is also
 * said on stderr as a warning, once each time it changes. */
static void module_note(Mod *mod)
{
    char mips[STATUS_MAX] = "", text[STATUS_MAX] = "";
    if (mod->mips_modules)
        snprintf(mips, sizeof(mips),
                 "%d attack module%s in %s%s %s MIPS code, which runs on an interpreter that a later version removes "
                 "(notes/modding.md, \"Attack code: C, not MIPS\")",
                 mod->mips_modules, mod->mips_modules == 1 ? "" : "s", mod->mips_where,
                 mod->mips_more ? " and more" : "", mod->mips_modules == 1 ? "is" : "are");
    if (mod->native_modules) {
        /* Both parts may not fit: the note is then cut, as the window trims it anyway. */
        if (snprintf(text, sizeof(text), "%s%s%d attack module%s run%s native C from mod %s%s", mips,
                     mips[0] ? "; " : "", mod->native_modules, mod->native_modules == 1 ? "" : "s",
                     mod->native_modules == 1 ? "s" : "", mod->native_owner,
                     mod->native_more ? " and others" : "") >= (int)sizeof(text))
            text[sizeof(text) - 1] = '\0';
    } else
        snprintf(text, sizeof(text), "%s", mips);
    Menu_TextTrim(text);
    if (mips[0] && strcmp(mips, mod->mips_said))
        fprintf(stderr, "memories-pc: mod %s: warning: %s\n", mod->id, mips);
    copy_text(mod->mips_said, sizeof(mod->mips_said), mips);
    copy_text(mod->modules, sizeof(mod->modules), text);
}

/* A "models" entry's file (its model data `geometry` sectors for a bigger
 * model, 0 for a record), read again from where add_model found it: its
 * module stages only. A file gone since is not checked. */
static void check_model_modules(Mod *mod, const ModModel *model)
{
    size_t at = (size_t)((model->geometry ? model->geometry : MODEL_STAGE0_SECTORS) + MODEL_MODULES_SECTOR -
                         MODEL_STAGE0_SECTORS) * SECTOR,
           bytes = (size_t)MODEL_MODULES_SECTORS * SECTOR;
    unsigned char *stages;
    char detail[MIPS_DETAIL], where[NAME_MAX_ + 8];
    const char *owner = NULL;
    int count, native = 0;
    FILE *file;
    if (!modules_mips || model->stale || model->skin || !(file = fopen(model->path, "rb"))) return;
    if (!(stages = calloc(1, bytes))) {
        fclose(file);
        return;
    }
    if (fseek(file, (long)at, SEEK_SET) == 0) {
        size_t got = fread(stages, 1, bytes, file);
        (void)got; /* a shorter file reads as zeros */
    }
    fclose(file);
    count = modules_mips(stages, detail, sizeof(detail), &native, &owner);
    free(stages);
    if (!count && !native) return;
    say("%s: model %s: %s", mod->id, model->name, detail);
    native_found(mod, owner, native);
    if (!count) return;
    snprintf(where, sizeof(where), "model %s", model->name);
    mips_found(mod, where, count);
}

/* The records of MODEL.MRG whose module stages this mod's `data` replaced or
 * patched, as the game reads them with every applied mod's changes. A named
 * replacement covers its whole file; a raw sector counts only inside the
 * disc's MODEL.MRG. */
static void check_disc_models(Mod *mod, int index)
{
    int retail_lba, lba, records, retail_sectors, count = 0, listed = 0, mine = 0;
    unsigned retail_size, size;
    unsigned char *stages = NULL, *touched = NULL;
    char detail[MIPS_DETAIL], where[96];
    size_t length;
    if (!modules_mips || !read_sectors) return;
    for (int i = 0; i < region_count && !mine; i++) mine = regions[i].mod == index;
    for (int i = 0; i < patch_count && !mine; i++) mine = patches[i].mod == index;
    if (!mine || Memories_DiscOriginalFileInfo(MODEL_MRG, &retail_lba, &retail_size) ||
        Memories_DiscFileInfo(MODEL_MRG, &lba, &size))
        return;
    records = (int)(size / ((unsigned)MODEL_RECORD_SECTORS * SECTOR));
    retail_sectors = (int)((retail_size + SECTOR - 1) / SECTOR);
    if (records <= 0 || !(touched = calloc((size_t)records, 1))) return;
    for (int i = 0; i < region_count; i++) {
        const Region *region = &regions[i];
        long first, last;
        if (region->mod != index) continue;
        if (region->file >= 0) {
            if (disc_files[region->file].retail_lba != retail_lba) continue;
            first = 0;
            last = (long)((region->image_size + SECTOR - 1) / SECTOR) - 1;
        } else {
            first = (long)region->lba - retail_lba;
            last = first + region->sectors - 1;
            if (first < 0) first = 0;
            if (last >= retail_sectors) last = retail_sectors - 1;
        }
        for (int r = 0; r < records; r++) {
            long low = (long)r * MODEL_RECORD_SECTORS + MODEL_MODULES_SECTOR, high = low + MODEL_MODULES_SECTORS - 1;
            if (first <= high && last >= low) touched[r] = 1;
        }
    }
    for (int i = 0; i < patch_count; i++) {
        const Patch *patch = &patches[i];
        long at;
        if (patch->mod != index) continue;
        if (patch->file >= 0) {
            if (disc_files[patch->file].retail_lba != retail_lba) continue;
            at = patch->lba;
        } else if ((at = (long)patch->lba - retail_lba) >= retail_sectors) continue;
        if (at >= 0 && at / MODEL_RECORD_SECTORS < records && at % MODEL_RECORD_SECTORS >= MODEL_MODULES_SECTOR &&
            at % MODEL_RECORD_SECTORS < MODEL_MODULES_SECTOR + MODEL_MODULES_SECTORS)
            touched[at / MODEL_RECORD_SECTORS] = 1;
    }
    length = (size_t)snprintf(where, sizeof(where), "MODEL.MRG card");
    for (int r = 0; r < records; r++) {
        int found, native = 0;
        const char *owner = NULL;
        if (!touched[r]) continue;
        if (!stages && !(stages = malloc((size_t)MODEL_MODULES_SECTORS * SECTOR))) break;
        if (read_sectors(lba + r * MODEL_RECORD_SECTORS + MODEL_MODULES_SECTOR, MODEL_MODULES_SECTORS, stages) !=
            MODEL_MODULES_SECTORS)
            continue;
        found = modules_mips(stages, detail, sizeof(detail), &native, &owner);
        if (!found && !native) continue;
        say("%s: MODEL.MRG record %d (card %d): %s", mod->id, r, record_card(r), detail);
        native_found(mod, owner, native);
        if (!found) continue;
        count += found;
        if (listed < 4 && length < sizeof(where))
            length += (size_t)snprintf(where + length, sizeof(where) - length, "%s %d", listed ? "," : "", record_card(r));
        else if (listed == 4 && length < sizeof(where))
            length += (size_t)snprintf(where + length, sizeof(where) - length, " and more");
        listed++;
    }
    free(stages);
    free(touched);
    if (count) mips_found(mod, where, count);
}

/* The module notes of every mod (Mods_ModuleNote), worked out again when
 * what is applied or the mods' rows changed since the last time: a mod's
 * models are told with the C any applied mod gives for them, whichever
 * started first (a model pack and the code mod with its C). Runs once the
 * mods have started (Mods_Load), and after a live change (activate) or a set
 * of them (Mods_Apply, Mods_HoldModuleNotes) that could change a note: one
 * with mods' rows registered, or of a mod with models, data or a note. */
static int notes_held;          /* Mods_Load or Mods_Apply runs: once, at its end */
static int notes_done, notes_dirty;
static unsigned notes_rows;

static void refresh_module_notes(void)
{
    if (notes_held || (notes_done && !notes_dirty && notes_rows == ModelRows_Generation())) return;
    notes_done = 1;
    notes_dirty = 0;
    notes_rows = ModelRows_Generation();
    for (int i = 0; i < mod_count; i++) {
        Mod *mod = &mods[i];
        mod->mips_modules = mod->mips_more = mod->native_modules = mod->native_more = 0;
        mod->mips_where[0] = mod->native_owner[0] = '\0';
        if (mod->active && modules_mips) {
            for (int m = 0; m < model_count; m++)
                if (models[m].mod == i) check_model_modules(mod, &models[m]);
            check_disc_models(mod, i);
        }
        module_note(mod);
    }
}

void Mods_HoldModuleNotes(int hold)
{
    if (hold) {
        notes_held++;
    } else if (notes_held > 0 && !--notes_held) {
        refresh_module_notes();
    }
}

const char *Mods_ModuleNote(int index)
{
    refresh_module_notes();
    return index >= 0 && index < mod_count ? mods[index].modules : "";
}

int Mods_ModuleMips(int index)
{
    refresh_module_notes();
    return index >= 0 && index < mod_count ? mods[index].mips_modules : 0;
}

/* A "models" entry's "glb" and what goes with it, for the model at `place`: 0 and the mod's note when it cannot be. */
static int add_skin(Mod *mod, int index, const JsonValue *entry, int at, int place)
{
    static const char *const rows[10] = {NULL, "rest", "appear", "attack1", "attack2", "hit", "defeat", "win", "guard", "row9"};
    const char *file = Json_String(Json_Member(entry, "glb"), NULL), *attack;
    const JsonValue *size = Json_Member(entry, "size"), *turn = Json_Member(entry, "turn"), *clips = Json_Member(entry, "clips");
    SkinWish wish = {(int32_t)Json_Number(size, 100), (int32_t)Json_Number(turn, 0), Json_Bool(Json_Member(entry, "follow"), 1), !Json_Bool(Json_Member(entry, "light"), 1)};
    char path[PATH_MAX_], names[10 * NAME_MAX_] = "", why[200] = "";
    size_t length = 0;
    if (!Json_Member(entry, "glb")) return 1;
    if (!file || !Paths_Contained(file) || snprintf(path, sizeof(path), "%s/%s", mod->directory, file) >= (int)sizeof(path)) {
        note(mod, "models[%d]: \"glb\" is a file of the mod's", at);
        return 0;
    }
    if (wish.size < 1 || wish.size > 10000 || wish.turn < -360 || wish.turn > 360 || (clips && Json_TypeOf(clips) != JSON_OBJECT)) {
        note(mod, "models[%d]: \"size\" is a percentage from 1 to 10000, \"turn\" degrees from -360 to 360 and \"clips\" an object", at);
        return 0;
    }
    for (const JsonValue *clip = clips ? Json_At(clips, 0) : NULL; clip; clip = Json_Next(clip)) {
        const char *key = Json_Name(clip);
        int known = key && !strcmp(key, "attack");
        for (int row = 1; row < 10; row++) known |= key && !strcmp(key, rows[row]);
        if (!known) warn(mod, 0, "models[%d]: \"clips\" has no \"%s\" (appear, rest, attack1, attack2, attack, hit, guard, defeat, win)", at, key ? key : "?");
    }
    attack = Json_String(Json_Member(clips, "attack"), "");
    for (int row = 1; row < 10; row++) {
        const char *name = Json_String(Json_Member(clips, rows[row]), row == 3 || row == 4 ? attack : "");
        length += (size_t)snprintf(names + length, sizeof(names) - length, "%.*s\n", NAME_MAX_ - 2, name);
        if (length >= sizeof(names)) return 0; /* each has its share */
    }
    if (!Skins_Declare(place, index, path, &wish, names, why, sizeof(why))) {
        /* The model stays, as its body. */
        warn(mod, 0, "%s is not shown, its body stands in: %s", file, why);
    }
    return 1;
}

static int add_model(Mod *mod, int index, const JsonValue *entry, int at)
{
    const char *name = Json_String(Json_Member(entry, "name"), NULL);
    const char *file = Json_String(Json_Member(entry, "file"), NULL);
    char path[PATH_MAX_];
    struct stat info;
    unsigned char *image;
    const JsonValue *pages_value = Json_Member(entry, "texture_pages");
    long pages = Json_Number(pages_value, 0);
    int handle, geometry = 0;
    const char *skin = file ? NULL : Json_String(Json_Member(entry, "glb"), NULL);
    if (!file) file = skin;
    if (!name || !*name || !file) {
        note(mod, "models[%d] needs a \"name\" and a \"file\" or a \"glb\"", at);
        return 0;
    }
    if (model_count >= MODELS_MAX) {
        note(mod, "more than %d models", MODELS_MAX);
        return 0;
    }
    if (pages_value && (pages < 0 || pages > MODEL_PAGES_MAX || Json_TypeOf(pages_value) != JSON_NUMBER)) {
        note(mod, "models[%d]: \"texture_pages\" is a count from 0 to %d", at, MODEL_PAGES_MAX);
        return 0;
    }
    if (!Paths_Contained(file)) {
        note(mod, "models[%d]: %s is outside the mod", at, file);
        return 0;
    }
    if (snprintf(path, sizeof(path), "%s/%s", mod->directory, file) >= (int)sizeof(path)) return 0;
#ifdef _WIN32
    handle = open(path, O_RDONLY | O_BINARY);
#else
    handle = open(path, O_RDONLY);
#endif
    if (handle < 0 || fstat(handle, &info) || info.st_size <= 0) {
        if (handle >= 0) close(handle);
        note(mod, "cannot read %s", file);
        return 0;
    }
    if (skin) info.st_size = 0; /* only its picture's: what the game loads is the base's */
    if (pages && (uint64_t)info.st_size <= (uint64_t)MODEL_RECORD_SECTORS * SECTOR) {
        close(handle);
        note(mod, "%s: its %ld texture pages would follow the record's other stages, and it is no larger than a "
                  "record; model rejected", file, pages);
        return 0;
    }
    if ((uint64_t)info.st_size > (uint64_t)MODEL_RECORD_SECTORS * SECTOR) {
        /* A bigger model: whole sectors, model data, the record's other
         * stages, then its texture pages (notes/modding.md, "Bigger models"). */
        uint64_t sectors = (uint64_t)info.st_size / SECTOR, after = MODEL_TAIL_SECTORS + (uint64_t)pages * MODEL_PAGE_SECTORS;
        if (info.st_size % SECTOR || sectors <= after || sectors - after > MODEL_GEOMETRY_MAX ||
            (pages && sectors - after < MODEL_STAGE0_SECTORS)) {
            close(handle);
            note(mod, "%s is larger than a model record (%d sectors) and is not a bigger model (whole sectors, "
                      "%d of model data at most, %d at least with pages, then the record's other %d, then %ld "
                      "texture pages of %d); "
                      "model rejected",
                 file, MODEL_RECORD_SECTORS, MODEL_GEOMETRY_MAX, MODEL_STAGE0_SECTORS, MODEL_TAIL_SECTORS, pages,
                 MODEL_PAGE_SECTORS);
            return 0;
        }
        if (!map_arenas()) {
            close(handle);
            if (arenas[MODEL_ARENAS - 1]) note(mod, "%s: no room for a bigger model's polygons (%d KiB); model rejected", file, 2 * MODEL_PACKETS_ROOM / 1024);
            else note(mod, "%s: no room for a bigger model's data at 0x%X; model rejected", file, MODEL_ARENA_BASE);
            return 0;
        }
        geometry = (int)(sectors - after);
    }
    /* Read once, for its hash (the mod set's signature, which save states check). */
    image = skin ? NULL : map_file(handle, (size_t)info.st_size);
    close(handle);
    if (!image && !skin) {
        note(mod, "cannot read %s", file);
        return 0;
    }
    if (model_count == model_capacity) {
        int capacity = model_capacity ? model_capacity * 2 : 16;
        ModModel *grown = realloc(models, (size_t)capacity * sizeof(*models));
        if (!grown) { if (image) unmap_file(image, (size_t)info.st_size); return 0; }
        models = grown;
        model_capacity = capacity;
    }
    for (int slot = 0; slot < MODEL_WINDOWS; slot++)
        if (!window_data[slot] && !(window_data[slot] = calloc(MODEL_RECORD_SECTORS, SECTOR))) {
            if (image) unmap_file(image, (size_t)info.st_size);
            return 0;
        }
    for (int i = 0; i < model_count; i++)
        if (!strcmp(models[i].name, name)) {
            if (models[i].mod == index) warn(mod, 0, "two models are named %s; the later one wins", name);
            else warn(mod, 0, "model %s is also %s's; the later one wins", name, mods[models[i].mod].id);
            break;
        }
    models[model_count].mod = index;
    /* After the cards no card can be given this model, so its base asks nothing. */
    models[model_count].base = models_settled ? NULL : Json_Member(entry, "base");
    models[model_count].base_card = 0;
    models[model_count].base_set = models_settled;
    models[model_count].size = (unsigned)info.st_size;
    models[model_count].hash = hash_bytes(2166136261u, image, (size_t)info.st_size);
    models[model_count].stale = models[model_count].sound = 0;
    models[model_count].geometry = geometry;
    models[model_count].pages = (int)pages;
    models[model_count].skin = skin != NULL;
    models[model_count].uses = 0;
    if (image) unmap_file(image, (size_t)info.st_size);
    if (!(models[model_count].name = saved_text(name)) || !(models[model_count].path = saved_text(path))) {
        free(models[model_count].name);
        return 0;
    }
    if (!add_skin(mod, index, entry, at, model_count)) return 0;
    model_count++;
    if (!layout_disc_files()) {
        note(mod, "virtual disc address space exhausted by the model windows");
        return 0;   /* apply_overrides rolls back every contribution of this mod */
    }
    return 1;
}

/* The "data" array of a manifest, once the mod is applied. */
static int apply_overrides(Mod *mod, int index)
{
    int i, count = Json_Count(mod->data);
    const char *stream = NULL;
    for (i = 0; i < count; i++) {
        const JsonValue *entry = Json_At(mod->data, i);
        const char *file = Json_String(Json_Member(entry, "file"), NULL);
        const JsonValue *replace = Json_Member(entry, "replace");
        const JsonValue *patch = Json_Member(entry, "patch");
        long lba_number = Json_Number(Json_Member(entry, "lba"), -1);
        int lba = lba_number >= 0 && lba_number <= INT_MAX ? (int)lba_number : -1;
        unsigned size = 0;
        int named = -1;
        if ((replace && Json_TypeOf(replace) != JSON_STRING) ||
            (patch && Json_TypeOf(patch) != JSON_ARRAY) || (!replace && !patch)) {
            note(mod, "a data entry needs a string \"replace\" or an array \"patch\"");
            goto failed;
        }
        if (file) {
            if (Memories_DiscOriginalFileInfo(file, &lba, &size) || lba < 0) {
                note(mod, "%s is not on the disc", file);
                goto failed;
            }
            if ((stream = streamed_file(file, lba, 0)) != NULL) goto streamed;
            named = disc_file(lba, size);
            if (named < 0) { note(mod, "cannot register disc file %s", file); goto failed; }
        } else if (lba < 0) {
            note(mod, "a data entry names neither \"file\" nor \"lba\"");
            goto failed;
        }
        if (Json_String(replace, NULL)) {
            long sector_number = size ? (long)(((uint64_t)size + SECTOR - 1) / SECTOR)
                : Json_Number(Json_Member(entry, "sectors"), 0);
            int sectors = sector_number > 0 && sector_number <= INT_MAX ? (int)sector_number : 0;
            if (sectors <= 0 || lba > INT_MAX - sectors) {
                note(mod, "\"replace\" at sector %d needs a \"sectors\" count", lba);
                goto failed;
            } else if (!file && (stream = streamed_file(NULL, lba, sectors)) != NULL) {
                goto streamed;
            } else if (!add_region(mod, index, named, lba, sectors, Json_String(replace, NULL))) {
                goto failed;
            }
        }
        if (patch) {
            int p, runs = Json_Count(patch);
            for (p = 0; p < runs; p++) {
                const JsonValue *run = Json_At(patch, p);
                long at = Json_Number(Json_Member(run, "at"), -1);
                const char *text = Json_String(Json_Member(run, "bytes"), NULL);
                unsigned char *bytes;
                int length;
                if (at < 0 || !text) {
                    note(mod, "a patch needs \"at\" and \"bytes\"");
                    goto failed;
                }
                length = read_bytes(text, &bytes);
                if (length < 0) {
                    note(mod, "\"bytes\": %s is not hexadecimal", text);
                    goto failed;
                }
                if (named >= 0) {
                    size = disc_files[named].size;
                    if (size < disc_files[named].retail_size) size = disc_files[named].retail_size;
                }
                if (!preparing_data && file && size && ((unsigned long)at > size || (unsigned long)length > size - (unsigned long)at)) {
                    note(mod, "a patch at 0x%lX reaches past %s", at, file);
                    free(bytes);
                    goto failed;
                }
                if (!file && at <= INT_MAX - length &&
                    (stream = streamed_file(NULL, lba + (int)(at / SECTOR),
                                            (int)((at % SECTOR + length + SECTOR - 1) / SECTOR))) != NULL) {
                    free(bytes);
                    goto streamed;
                }
                if (at > INT_MAX - length || at / SECTOR > INT_MAX - lba - (length + SECTOR - 1) / SECTOR ||
                    !add_patch(mod, index, named, (named < 0 ? lba : 0) + (int)(at / SECTOR), (int)(at % SECTOR), bytes, length)) {
                    free(bytes);
                    goto failed;
                }
                free(bytes);
            }
        }
    }
    for (i = 0; i < Json_Count(mod->models); i++)
        if (!add_model(mod, index, Json_At(mod->models, i), i)) goto failed;
    publish_overrides();
    /* Its models' control modules are checked once every mod has started
     * (refresh_module_notes): a code mod may give C for them. */
    if (region_count || patch_count) {
        say("%s: %d replaced regions, %d patched runs, sectors %d to %d",
            mod->id, region_count, patch_count, override_low, override_high);
    }
    if (Json_Count(mod->models)) {
        say("%s: %d models (%d in all), the battle's windows at sector %d",
            mod->id, Json_Count(mod->models), model_count, window_lba);
    }
    return 1;
streamed:
    note(mod, "%s is streamed XA/STR audio or video, which \"data\" cannot replace or patch; "
         "use \"audio\" for its sounds", stream);
failed:
    drop_overrides(index);
    if (!mod->status[0]) note(mod, "could not prepare data overrides");
    return 0;
}

static int validate_disc_patches(void)
{
    for (int i = 0; i < patch_count; i++) if (patches[i].file >= 0) {
        const Patch *patch = &patches[i];
        const DiscFile *file = &disc_files[patch->file];
        uint64_t end = (uint64_t)patch->lba * SECTOR + patch->offset + patch->length;
        unsigned size = file->size > file->retail_size ? file->size : file->retail_size;
        if (end > size) {
            int mod = patch->mod;
            note(&mods[mod], "a patch reaches past the final replacement (size %u)", size);
            mods[mod].failed = 1;
            mods[mod].data_prepared = 0;
            if (mods[mod].active) activate(mod, 0);
            else drop_overrides(mod);
            return 0;
        }
    }
    return 1;
}

int Mods_DiscSector(int lba, void *user_data)
{
    unsigned char *out = user_data;
    int changed = 0, i, named, relative = -1, physical = lba;
    if (!overrides_live) return 0;
    __asm__ volatile("" ::: "memory");
    if (lba < override_low || lba > override_high) return 0;
    if ((i = model_window(lba)) >= 0) {   /* a battle slot's model (Mods_ModelWindow) */
        memcpy(out, window_data[i] + (size_t)((lba - window_lba) % MODEL_RECORD_SECTORS) * SECTOR, SECTOR);
        return 1;
    }
    named = virtual_file(lba);
    if (named >= 0) {
        relative = lba - disc_files[named].lba;
        physical = relative < disc_files[named].retail_sectors ? disc_files[named].retail_lba + relative : -1;
    }
    for (i = 0; i < published_regions; i++) {
        const Region *region = &regions[i];
        size_t at, have;
        if (named >= 0 && region->file == named) at = (size_t)relative * SECTOR;
        else {
            if (physical < region->lba || physical - region->lba >= region->sectors) continue;
            at = (size_t)(physical - region->lba) * SECTOR;
        }
        have = at < region->image_size ? region->image_size - at : 0;
        if (have > SECTOR) have = SECTOR;
        if (have) memcpy(out, region->image + at, have);
        if (have < SECTOR) memset(out + have, 0, SECTOR - have);
        changed = 1;
    }
    for (i = 0; i < published_patches; i++) {
        const Patch *patch = &patches[i];
        if (patch->file >= 0) {
            const DiscFile *file = &disc_files[patch->file];
            if (named == patch->file) {
                if (patch->lba != relative) continue;
            } else if (physical < file->retail_lba || physical - file->retail_lba >= file->retail_sectors ||
                       patch->lba != physical - file->retail_lba) continue;
        } else if (patch->lba != physical) continue;
        memcpy(out + patches[i].offset, patches[i].bytes, (size_t)patches[i].length);
        changed = 1;
    }
    return changed;
}

/* --- the names a code mod binds to ----------------------------------- */

static int by_name(const void *key, const void *entry)
{
    return strcmp(key, ((const MemoriesModExport *)entry)->name);
}

/* Code that has bound SoftGpu_Vram or SoftGpu_StateData, at load
 * (`resolve`) or later (host->symbol): it may keep VRAM's pointer and use it
 * whenever, or call SoftGpu_Gp0 itself, which the software GPU's deferred
 * raster cannot see, so it keeps nothing back while there is any. It is told
 * as the binding is made (Mods_VramUsersChanged, which libgpu.c sets to
 * SoftGpu_SetModVramUsers; NULL in the tests that link no software GPU), so
 * nothing held is left for the pointer to see. A loaded object stays
 * linked, so this never goes down. */
static int vram_binders;
void (*Mods_VramUsersChanged)(int users);

int Mods_VramUsers(void) { return vram_binders; }

static void vram_bound(void)
{
    vram_binders++;
    if (Mods_VramUsersChanged) Mods_VramUsersChanged(vram_binders);
}

void *Mods_Lookup(const char *name)
{
    const MemoriesModExport *found;
    union { void (*function)(void); void *pointer; } libc;
    if (!name) return NULL;
    if (!strcmp(name, "SoftGpu_Vram") || !strcmp(name, "SoftGpu_StateData")) vram_bound();
    libc.function = Mods_LibcLookup(name);
    if (libc.function) return libc.pointer;
    found = bsearch(name, Memories_ModExports, Memories_ModExportCount, sizeof(*Memories_ModExports), by_name);
    return found ? found->address : NULL;
}

int Mods_PrintExports(void)
{
    unsigned i;
    for (i = 0; i < Memories_ModExportCount; i++) {
        printf("%08lx %s\n", (unsigned long)(size_t)Memories_ModExports[i].address, Memories_ModExports[i].name);
    }
    return fflush(stdout) ? 1 : 0;
}

/* --- loading --------------------------------------------------------- */

/* A data name of a model control module's range (D_8013Axxx to D_8013Fxxx,
 * D_8017Axxx to D_8017Fxxx): the record's own data where the disc loaded it,
 * which a mod's C for the module reads as the port's own does (mod API 29).
 * Its address, or 0. Never a func_ name: that is MIPS. */
static uint32_t module_data_address(const char *name)
{
    uint32_t address = 0;
    if (strncmp(name, "D_801", 5) || (name[5] != '3' && name[5] != '7') || strlen(name) != 10) return 0;
    for (int i = 2; i < 10; i++) {
        char c = name[i];
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return 0;
        address = address << 4 | (uint32_t)(c <= '9' ? c - '0' : c - 'A' + 10);
    }
    if ((address >= 0x8013A000u && address < 0x80140000u) || (address >= 0x8017A000u && address < 0x80180000u))
        return address;
    return 0;
}

static void *resolve(const char *name, void *context)
{
    void *found;
    (void)context;
    found = Mods_Lookup(name);
#ifndef MEMORIES_TRANSLATED
    /* Guest memory is at its retail addresses in these games (fixed memory). */
    if (!found && name) {
        uint32_t address = module_data_address(name);
        if (address) found = (void *)(uintptr_t)address;
    }
#endif
    return found;
}

/* The mod's functions, for crash and hang reports: "3d-monsters:draw_frame". */
static void register_symbols(Mod *mod)
{
    SymbolsEntry *entries = calloc(mod->object.symbol_count ? mod->object.symbol_count : 1, sizeof(*entries));
    char (*names)[72] = calloc(mod->object.symbol_count ? mod->object.symbol_count : 1, sizeof(*names));
    size_t i, count = 0;
    if (entries && names) {
        for (i = 0; i < mod->object.symbol_count; i++) {
            const struct ObjectSymbol *symbol = &mod->object.symbols[i];
            if (!symbol->function) continue;
            snprintf(names[count], sizeof(names[count]), "%s:%s", mod->id, symbol->name);
            entries[count].address = symbol->address;
            entries[count].size = symbol->size;
            entries[count].name = names[count];
            count++;
        }
        Symbols_Add(entries, count);
    }
    free(entries);
    free(names);
}

/* The mod's object file, read whole and handed to the loader. */
static void *load_object(Mod *mod, const char *path)
{
#if defined(__APPLE__) && defined(__aarch64__) && defined(MEMORIES_TRANSLATED)
    char error[STATUS_MAX];
    if (ObjectLoader_LoadPath(path, &mod->object, error, sizeof(error))) {
        note(mod, "%s %s", mod->library, error);
        return NULL;
    }
    vram_bound(); /* the system's own loader binds it: what it binds is not seen (Mods_VramUsers) */
    mod->code_hash = mod->object.hash;
    return ObjectLoader_Symbol(&mod->object, "MemoriesModInit");
#else
    FILE *file = fopen(path, "rb");
    unsigned char *data = NULL;
    long size;
    char error[STATUS_MAX];
    void *entry;
    if (!file) {
        note(mod, "cannot read %s", mod->library);
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) || (size = ftell(file)) < 0 || (unsigned long)size > OBJECT_MAX ||
        fseek(file, 0, SEEK_SET) || !(data = malloc(size ? (size_t)size : 1)) ||
        fread(data, 1, (size_t)size, file) != (size_t)size) {
        fclose(file);
        free(data);
        note(mod, "cannot read %s", mod->library);
        return NULL;
    }
    fclose(file);
    if (ObjectLoader_Load(data, (size_t)size, resolve, mod, &mod->object, error, sizeof(error))) {
        free(data);
        note(mod, "%s %s", mod->library, error);
        return NULL;
    }
    mod->code_hash = mod->object.hash;
    free(data);
    entry = ObjectLoader_Symbol(&mod->object, "MemoriesModInit");
    if (!entry) {
        note(mod, "%s has no MemoriesModInit", mod->library);
        return NULL;
    }
    register_symbols(mod);
    return entry;
#endif
}

#if !defined(MEMORIES_NO_CODE_MODS) && !(defined(__APPLE__) && defined(__aarch64__) && defined(MEMORIES_TRANSLATED))
/* Whether the mod's object for this game is there to load. */
static int library_present(const Mod *mod)
{
    char path[PATH_MAX_];
    FILE *file;
    if (snprintf(path, sizeof(path), "%s/%s", mod->directory, mod->library) >= (int)sizeof(path)) return 0;
    file = fopen(path, "rb");
    if (!file) return 0;
    fclose(file);
    return 1;
}

#if defined(__ANDROID__) && defined(MEMORIES_TRANSLATED)
/* Whether the mod has the object the fixed-memory Android game loaded
 * (<library>.aarch64.o where this game's is <library>.aarch64-translated.o). */
static int old_android_object(const Mod *mod)
{
    static const char ours[] = "." OBJECT_LOADER_TARGET ".o";
    char path[PATH_MAX_];
    size_t length = strlen(mod->library);
    FILE *file;
    if (length <= sizeof(ours) - 1 || strcmp(mod->library + length - (sizeof(ours) - 1), ours)) return 0;
    if (snprintf(path, sizeof(path), "%s/%.*s.aarch64.o", mod->directory, (int)(length - (sizeof(ours) - 1)),
                 mod->library) >= (int)sizeof(path)) {
        return 0;
    }
    file = fopen(path, "rb");
    if (!file) return 0;
    fclose(file);
    return 1;
}
#endif
#endif

static void (*replay_data_hook)(const char *id, int opt_out);

/* The mods whose code objects this process loaded, in the order it loaded
 * them: each registered its globals then (GuestRuntime_ModGlobals), and no
 * object is unloaded. Mods_CodeAsAtStart compares it with a start's. */
static char code_loaded[MODS_MAX][ID_MAX];
static int code_loaded_count;
/* While Mods_CodeAsAtStart asks Mods_Order: equal load orders go by when each mod went in place, as on a play of a
 * recording made now (its `F mod-set:` lists the mods in that order, and Mods_ReplayPosition breaks ties by it). */
static int order_as_played;

int Mods_CodeAsAtStart(char *which, size_t size)
{
    int enabled[MODS_MAX], order[MODS_MAX + 1], count, i, at = 0;
    char error[STATUS_MAX];
    if (which && size) which[0] = 0;
    /* Its object loaded (its variables registered), then it failed to start, and it is still on: every start does
     * the same, and the recording would leave it out. Turned off since, it is an in-place change like any other. */
    for (at = 0; at < code_loaded_count; at++)
        for (i = 0; i < mod_count; i++)
            if (mods[i].broken && mods[i].enabled && !strcmp(mods[i].id, code_loaded[at])) {
                if (which && size) snprintf(which, size, "%s", mods[i].id);
                return -1;
            }
    at = 0;
    for (i = 0; i < mod_count; i++) enabled[i] = mods[i].active;
    order_as_played = 1;
    count = Mods_Order(enabled, order, error, sizeof(error));
    order_as_played = 0;
    if (count < 0) for (count = 0; order[count] >= 0; count++) {}
    for (i = 0; i < count; i++) {
        const Mod *mod = &mods[order[i]];
        if (!mod->library[0]) continue;   /* data only: no code to place */
        if (at >= code_loaded_count || strcmp(code_loaded[at], mod->id)) {
            if (which && size) snprintf(which, size, "%s", mod->id);
            return 0;
        }
        at++;
    }
    if (at < code_loaded_count) {   /* loaded, and off since */
        if (which && size) snprintf(which, size, "%s", code_loaded[at]);
        return 0;
    }
    return 1;
}

/* The recorder's turn, before the first code of the mod's runs, its library's or its script's: a recording from boot keeps
 * the mod's folder as it is, a play puts the replay's there. Once: a script that starts again goes on with what it wrote. */
static void code_starts(Mod *mod)
{
    if (!replay_data_hook || mod->data_told) return;
    mod->data_told = 1;
    replay_data_hook(mod->id, !mod->replay_data);
}

static int load_library(Mod *mod)
{
    char path[PATH_MAX_];
    MemoriesModEntry entry;
    union { void *pointer; int (*function)(const MemoriesModHost *, MemoriesMod *); } symbol;
    if (!mod->library[0]) return 1;   /* data only: nothing to load */
    if (mod->object.image || mod->object.native_handle) return 1;
    if (snprintf(path, sizeof(path), "%s/%s", mod->directory, mod->library) >= (int)sizeof(path)) return 0;
    symbol.pointer = load_object(mod, path);
    if (!symbol.pointer) return 0;
    if (code_loaded_count < MODS_MAX) copy_text(code_loaded[code_loaded_count++], ID_MAX, mod->id);
    entry = symbol.function;
    fill_host(mod);
    memset(&mod->hooks, 0, sizeof(mod->hooks));
    code_starts(mod);
    if (!entry(&mod->host, &mod->hooks)) {
        memset(&mod->hooks, 0, sizeof(mod->hooks));
        Mods_ClearHooks((int)(mod - mods));
        ModelRows_Clear((int)(mod - mods));
        note(mod, "refused to start");
        return 0;
    }
    if (!mod->hooks.api || mod->hooks.api > MEMORIES_MOD_API) {
        /* 0 is a mod that never said which table it filled in. */
        if (!mod->hooks.api) note(mod, "MemoriesModInit did not set mod->api");
        else note(mod, "was built for mod API %u; this game has %u", mod->hooks.api, MEMORIES_MOD_API);
        memset(&mod->hooks, 0, sizeof(mod->hooks));
        Mods_ClearHooks((int)(mod - mods));
        ModelRows_Clear((int)(mod - mods));
        return 0;
    }
    if (mod->hooks.name && *mod->hooks.name && !mod->name[0]) {
        copy_text(mod->name, sizeof(mod->name), mod->hooks.name);
    }
    mod->initialized = 1;
    say("%s: loaded %s", mod->id, mod->library);
    /* Always said (stderr, which an Android app sends to logcat): which code
     * ran is the first thing to know about a report. */
    fprintf(stderr, "memories-pc: mods: %s loaded its code (%s)\n", mod->id, mod->library);
    return 1;
}

/* Every key a manifest's top level may have (here, in manager.c and in
 * notes/modding.md and mod-api-3.md). Anything else is most likely a typo
 * that would leave the mod doing nothing, so it is a warning, not an error. */
static const char *const manifest_keys[] = {
    "id", "name", "version", "author", "description", "library", "libraries", "enabled", "restart", "legacy_setting",
    "replay_data", "data", "textures", "assets", "cards", "audio", "min_api", "game", "requires", "after", "conflicts", "priority",
    "settings", "fusions", "equips", "rituals", "drops", "decks", "duelists", "text", "font",
    "chest_overflow", "terrain_bonus", "trap_thresholds", "equip_bonus_default", "passwords", "starter",
    "starter_pools", "title", "menu", "limits", "guardian_stars", "attributes", "packs", "pack_shop",
    "card_text_colors", "card_layout", "palette_ramps", "ui", "tower", "card_types", "fields", "models", "script", "script_game",
    "ai_levels", "on_for",
};

/* How many letters to add, remove or change to turn one word into the
 * other, for "did you mean": 99 for words too long to bother with. */
static int distance(const char *a, const char *b)
{
    int row[33], i, j, length_a = (int)strlen(a), length_b = (int)strlen(b);
    if (length_a > 32 || length_b > 32) return 99;
    for (j = 0; j <= length_b; j++) row[j] = j;
    for (i = 1; i <= length_a; i++) {
        int diagonal = row[0];
        row[0] = i;
        for (j = 1; j <= length_b; j++) {
            int above = row[j], best = diagonal + (tolower((unsigned char)a[i - 1]) != tolower((unsigned char)b[j - 1]));
            if (above + 1 < best) best = above + 1;
            if (row[j - 1] + 1 < best) best = row[j - 1] + 1;
            diagonal = above;
            row[j] = best;
        }
    }
    return row[length_b];
}

static void check_keys(Mod *mod, const JsonValue *root)
{
    static const char *const booleans[] = {"enabled", "restart", "replay_data"};
    const JsonValue *member;
    unsigned i;
    for (member = Json_At(root, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member), *closest = NULL;
        int best = 3;   /* at most two letters off, to be a likely typo */
        for (i = 0; i < sizeof(manifest_keys) / sizeof(manifest_keys[0]); i++) {
            int apart;
            if (!strcmp(name, manifest_keys[i])) break;
            apart = distance(name, manifest_keys[i]);   /* letter case counts as no distance: "Name" */
            if (apart < best) { best = apart; closest = manifest_keys[i]; }
        }
        if (i < sizeof(manifest_keys) / sizeof(manifest_keys[0])) {
            /* Only the first of a key is read: two "fusions" lists lose the second. */
            if (Json_Member(root, name) != member) warn(mod, 1, "key '%s' appears twice; only the first is read", name);
            continue;
        }
        if (closest) warn(mod, 1, "unknown key '%s' (did you mean '%s'?)", name, closest);
        else warn(mod, 1, "unknown key '%s'", name);
    }
    for (i = 0; i < sizeof(booleans) / sizeof(booleans[0]); i++) {
        const JsonValue *value = Json_Member(root, booleans[i]);
        if (value && Json_TypeOf(value) != JSON_BOOL) warn(mod, 1, "\"%s\" should be true or false", booleans[i]);
    }
}

/* mod.json, read into the record. Returns 0 when it is not a mod at all. */
static int read_manifest(Mod *mod, const char *directory, const char *origin)
{
    char path[PATH_MAX_], error[128];
    const JsonValue *root;
    const char *text;
    if (snprintf(path, sizeof(path), "%s/mod.json", directory) >= (int)sizeof(path)) return 0;
    if (access(path, R_OK)) return 0;
    memset(mod, 0, sizeof(*mod));
    copy_text(mod->directory, sizeof(mod->directory), directory);
    mod->origin = origin;
    {   /* A manifest of megabytes is one blocking parse: the screen has to
         * be up, with its label, before it starts (loading.h). */
        struct stat info;
        if (!stat(path, &info) && info.st_size > 1024 * 1024) {
            const char *slash = strrchr(directory, '/');
            char label[160];
            snprintf(label, sizeof(label), "Reading mod %s", slash ? slash + 1 : directory);
            Loading_Show(label, 0, 0);
        }
    }
    {
        struct stat info;
        if (!stat(path, &info)) {
            mod->file_size = (long long)info.st_size;
            mod->file_time = (long long)info.st_mtime;
        }
    }
    {
        static const char *const lists[] = {"fusions", "cards"};
        JsonDeferred deferred[2];
        mod->manifest = Json_ParseFileDeferring(path, lists, 2, deferred, error, sizeof(error));
        mod->fusions = deferred[0];
        mod->cards = deferred[1];
    }
    root = Json_Root(mod->manifest);
    if (!root || Json_TypeOf(root) != JSON_OBJECT) {
        const char *slash = strrchr(directory, '/');
        copy_text(mod->id, sizeof(mod->id), slash ? slash + 1 : directory);
        copy_text(mod->name, sizeof(mod->name), mod->id);
        mod->broken = 1;
        note(mod, "mod.json %s", root ? "is not an object" : error);
        return 1;
    }
    text = Json_String(Json_Member(root, "id"), NULL);
    if (!text || !*text) {
        const char *slash = strrchr(directory, '/');
        text = slash ? slash + 1 : directory;
    }
    if (strlen(text) >= sizeof(mod->id) || !*text || strspn(text, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(text)) {
        copy_text(mod->id, sizeof(mod->id), strrchr(directory, '/') + 1);
        mod->broken = 1;
        note(mod, "id must be 1-63 letters, digits, hyphens or underscores");
    } else copy_text(mod->id, sizeof(mod->id), text);
    copy_text(mod->name, sizeof(mod->name), Json_String(Json_Member(root, "name"), mod->id));
    /* The object for this game's target (object_loader.h): "libraries"
     * names it outright, else it comes from "library", as it is written (or
     * with ".o") for the 32-bit games, whose one object serves Linux and
     * Windows, and as <library>.<target>.o for the others (its ".o" taken
     * off first). A mod with "libraries" and no "library" is a code mod
     * too: without this target's entry it looks for <id>.<target>.o. */
    {
        const JsonValue *libraries = Json_Member(root, "libraries");
        const char *named = Json_String(Json_Member(libraries, OBJECT_LOADER_TARGET), NULL);
        text = Json_String(Json_Member(root, "library"), NULL);
        if (named && *named) text = named;
        else if ((!text || !*text) && Manifest_HasObject(root)) text = mod->id;
        if (text && *text) {
            if (!Paths_Contained(text)) {
                mod->broken = 1;
                note(mod, "\"library\": %s is outside the mod", text);
            } else if (named && *named) {
                copy_text(mod->library, sizeof(mod->library), text);
#if defined(__APPLE__) && defined(__aarch64__) && defined(MEMORIES_TRANSLATED)
            } else if (strchr(text, '.')) {
                /* The macOS game links a dylib (build_mod.py --target macos):
                 * "x.o" means x.dylib; a name with another extension is kept. */
                size_t length = strlen(text);
                if (length >= 2 && !strcmp(text + length - 2, ".o"))
                    snprintf(mod->library, sizeof(mod->library), "%.*s.dylib", (int)(length - 2), text);
                else
                    copy_text(mod->library, sizeof(mod->library), text);
            } else {
                snprintf(mod->library, sizeof(mod->library), "%s.dylib", text);
#else
            } else if (strcmp(OBJECT_LOADER_TARGET, "i386")) {
                size_t stem = strlen(text);
                if (stem > 2 && !strcmp(text + stem - 2, ".o")) stem -= 2;
                snprintf(mod->library, sizeof(mod->library), "%.*s.%s.o", (int)stem, text, OBJECT_LOADER_TARGET);
            } else if (strchr(text, '.')) {
                copy_text(mod->library, sizeof(mod->library), text);
            } else {
                snprintf(mod->library, sizeof(mod->library), "%s.o", text);   /* one object for both 32-bit systems */
#endif
            }
        }
    }
    mod->restart = Json_Bool(Json_Member(root, "restart"), 0);
    mod->replay_data = Json_Bool(Json_Member(root, "replay_data"), 1);
    mod->default_enabled = Json_Bool(Json_Member(root, "enabled"), 0);
    text = Json_String(Json_Member(root, "textures"), NULL);
    if (text && *text) {
        if (!Paths_Contained(text)) {
            mod->broken = 1;
            note(mod, "\"textures\": %s is outside the mod", text);
        } else if (snprintf(mod->textures, sizeof(mod->textures), "%s/%s", directory, text) >= (int)sizeof(mod->textures)) {
            mod->broken = 1;
            note(mod, "\"textures\": %s is too long", text);
        }
    }
    mod->assets = Json_Member(root, "assets");
    if (mod->assets && Json_TypeOf(mod->assets) == JSON_STRING) {
        /* "assets": "<directory>" ships the pictures instead of listing
         * them; each PNG's path under it is the name it replaces. */
        text = Json_String(mod->assets, "");
        mod->assets = NULL;
        if (!*text) {
            mod->broken = 1;
            note(mod, "\"assets\" names no directory");
        } else if (!Paths_Contained(text)) {
            mod->broken = 1;
            note(mod, "\"assets\": %s is outside the mod", text);
        } else if (snprintf(mod->asset_dir, sizeof(mod->asset_dir), "%s/%s", directory, text) >=
                   (int)sizeof(mod->asset_dir)) {
            mod->broken = 1;
            note(mod, "\"assets\": %s is too long", text);
        }
    } else if (mod->assets && Json_TypeOf(mod->assets) != JSON_OBJECT) {
        mod->broken = 1;
        note(mod, "\"assets\" is not an object or the name of a directory");
    }
    mod->data = Json_Member(root, "data");
    if (mod->data && Json_TypeOf(mod->data) != JSON_ARRAY) {
        mod->broken = 1;
        note(mod, "\"data\" is not an array");
    }
    mod->audio = Json_Member(root, "audio");
    if (mod->audio && Json_TypeOf(mod->audio) != JSON_OBJECT) {
        mod->broken = 1;
        note(mod, "\"audio\" is not an object");
    }
    /* A Lua script is a file of the mod's: a string, contained in it, as the
     * other file keys are ("textures", "assets", "library"). A mod may have
     * one and no library at all. */
    {
        const JsonValue *script = Json_Member(root, "script");
        if (script && Json_TypeOf(script) != JSON_STRING) {
            mod->broken = 1;
            note(mod, "\"script\" is not a file name");
        } else if (Json_String(script, "")[0]) {
            const char *name = Json_String(script, "");
            if (!Paths_Contained(name)) {
                mod->broken = 1;
                note(mod, "\"script\": %s is outside the mod", name);
            } else {
                copy_text(mod->script, sizeof(mod->script), name);
                mod->script_game = Json_Bool(Json_Member(root, "script_game"), 0);
                mod->script_hash = read_script_hash(mod);
            }
        }
    }
    if (Json_Member(root, "cards") && Json_TypeOf(Json_Member(root, "cards")) != JSON_ARRAY) {
        mod->broken = 1;
        note(mod, "\"cards\" is not an array");
    } else if (mod->cards.found) {
        /* Refused here, as a mistake anywhere else in the file is. */
        JsonDocument *cards = Json_ParseDeferred(path, &mod->cards, error, sizeof(error), NULL);
        if (!cards) {
            mod->broken = 1;
            note(mod, "mod.json %s", error);
        }
        Json_Free(cards);
    }
    mod->models = Json_Member(root, "models");
    if (mod->models && Json_TypeOf(mod->models) != JSON_ARRAY) {
        mod->broken = 1;
        note(mod, "\"models\" is not an array");
    }
    /* Data overrides change what the game loaded on its way up, so they are
     * only whole while the game starts with them in place; the cards a mod
     * adds are counted once, when the game starts. */
    if (Json_Count(mod->data)) mod->restart = Json_Bool(Json_Member(root, "restart"), 1);
    for (int i = 0; i < Json_Count(mod->data); i++) {
        const JsonValue *entry = Json_At(mod->data, i);
        if (Json_Member(entry, "file") && Json_Member(entry, "replace")) mod->restart = 1;
    }
    if (mod->cards.filled || Json_Count(mod->models)) mod->restart = 1;
    {   /* So are the rule tables (src/pc/cards/tables.c), the starter decks
         * (src/pc/cards/starter.c) and a translation (src/pc/text): all are
         * read once, at startup. */
        static const char *const tables[] = {"fusions", "equips", "rituals", "drops", "decks", "duelists",
                                             "text", "font", "terrain_bonus", "trap_thresholds",
                                             "chest_overflow", "passwords", "starter", "starter_pools",
                                             "limits", "guardian_stars", "attributes", "packs", "pack_shop",
                                             "palette_ramps", "tower", "fields", "ai_levels"};
        for (size_t t = 0; t < sizeof(tables) / sizeof(tables[0]); t++) {
            const JsonValue *value = Json_Member(root, tables[t]);
            /* "text": "text.txt" is one file named as a string. */
            if (Json_Count(value) || *Json_String(value, "")) mod->restart = 1;
        }
        if (mod->fusions.filled) mod->restart = 1;   /* not in the document (json.h) */
        if (Json_Member(root, "equip_bonus_default")) mod->restart = 1;   /* a number */
    }
    {   /* A roster need not be in the manifest at all: four folders beside it,
         * a file to a duelist (pc/free_duel/duelists.h). They are read once at
         * startup like the keys above, so a mod that carries only folders needs
         * a restart just the same -- and, having no key, would otherwise look
         * like a mod that changes nothing. */
        static const char *const folders[] = {"duelists", "decks", "drops", "portraits"};
        for (size_t f = 0; f < sizeof(folders) / sizeof(folders[0]); f++) {
            char folder[PATH_MAX_];
            if (snprintf(folder, sizeof(folder), "%s/%s", mod->directory, folders[f]) >= (int)sizeof(folder))
                continue;
            if (!access(folder, R_OK)) mod->restart = 1;
        }
    }
    {   /* The key this mod's choice was stored under before it was a mod. */
        const char *legacy = Json_String(Json_Member(root, "legacy_setting"), NULL);
        char key[256];
        int fallback = mod->default_enabled;
        if (legacy && *legacy) fallback = Settings_GetNamed(legacy, fallback);
        if (setting_key(key, sizeof(key), mod->id, NULL)) fallback = Settings_GetNamed(key, fallback);
        mod->enabled = environment_choice(mod->id, fallback) != 0;
    }
    check_keys(mod, root);
    return 1;
}

static int by_id(const char *id)
{
    int i;
    for (i = 0; i < mod_count; i++) {
        if (!strcmp(mods[i].id, id)) return i;
    }
    return -1;
}

static int scan(const char *root, const char *origin)
{
    char path[PATH_MAX_];
    char **names = NULL;
    int count = 0, room = 0, i;
    unsigned char here[MODS_MAX] = {0};   /* the mods this directory has given so far */
    DIR *directory = opendir(root);
    struct dirent *entry;
    if (!directory) return -1;   /* errno is opendir's */
    /* Read the names first and sort them: readdir's order is the file
     * system's, and the window should not shuffle between launches. */
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;
        if (count == room) {
            char **grown = realloc(names, (size_t)(room = room ? room * 2 : 16) * sizeof(*names));
            if (!grown) break;
            names = grown;
        }
        names[count] = strdup(entry->d_name);
        if (!names[count]) break;
        count++;
    }
    closedir(directory);
    for (i = 1; i < count; i++) {   /* an insertion sort: a handful of names */
        char *name = names[i];
        int at = i;
        while (at > 0 && strcmp(names[at - 1], name) > 0) { names[at] = names[at - 1]; at--; }
        names[at] = name;
    }
    for (i = 0; i < count; i++) {
        Mod candidate;
        int existing;
        if (snprintf(path, sizeof(path), "%s/%s", root, names[i]) >= (int)sizeof(path)) continue;
        /* A mod.json of megabytes has no loop inside to step from: the
         * loading screen is pumped before it and after (loading.h). */
        Loading_Step("Reading mods", (unsigned)i, (unsigned)count);
        if (!read_manifest(&candidate, path, origin)) continue;
        Loading_Step("Reading mods", (unsigned)i + 1, (unsigned)count);
        existing = by_id(candidate.id);
        if (existing >= 0 && here[existing]) {
            /* Two folders of one directory with one id: the first, in the
             * sorted order, is kept, whatever order the disk lists them. */
            warn(&mods[existing], 1, "%s was left out: same id as %s", path, mods[existing].directory);
            Json_Free(candidate.manifest);
        } else if (existing >= 0) {
            /* A later root wins: the player's mods folder over the release's
             * own mods, the user directory's over both. */
            say("%s in %s replaces the one in %s", candidate.id, path, mods[existing].directory);
            Json_Free(mods[existing].manifest);
            Json_Free(mods[existing].live_manifest);
            candidate.enabled = mods[existing].enabled;
            mods[existing] = candidate;
            here[existing] = 1;
        } else if (mod_count < MODS_MAX) {
            here[mod_count] = 1;
            mods[mod_count++] = candidate;
        } else {
            Json_Free(candidate.manifest);
            fprintf(stderr, "memories-pc: more than %d mods; %s was skipped\n", MODS_MAX, candidate.id);
        }
    }
    for (i = 0; i < count; i++) free(names[i]);
    free(names);
    return 0;
}

/* --- The player's own mods folder ---------------------------------------
 * One more folder the game reads, between the release's mods/ and the user
 * directory's: named in mods-folder.txt (user directory), or by
 * MEMORIES_MODS_FOLDER, which wins over the file. The game only reads it:
 * imports, the HD pack, Remove and a mod's data stay in the user directory. */

#define FOLDER_FILE "mods-folder.txt"
static char folder_problem[PATH_MAX_ + 200];

#if defined(_WIN32) || defined(__APPLE__)   /* the file system does not tell case */
#define SAME_CHAR(a, b) (tolower((unsigned char)(a)) == tolower((unsigned char)(b)))
#else
#define SAME_CHAR(a, b) ((a) == (b))
#endif

/* A folder as the file or the environment writes it: no byte order mark, no
 * spaces or line end around it, no double quotes around it (Explorer's "Copy
 * as path" adds them), '/' for '\' on Windows, no trailing separator (but a
 * root's). */
static void tidy_folder(char *text)
{
    size_t length, start = 0;
    if (!strncmp(text, "\xEF\xBB\xBF", 3)) start = 3;
    while (text[start] == ' ' || text[start] == '\t') start++;
    length = strlen(text + start);
    memmove(text, text + start, length + 1);
    while (length && strchr(" \t\r\n", text[length - 1])) text[--length] = '\0';
    if (length >= 2 && text[0] == '"' && text[length - 1] == '"') {
        memmove(text, text + 1, length - 2);
        text[length -= 2] = '\0';
        while (length && strchr(" \t\r\n", text[length - 1])) text[--length] = '\0';
    }
#ifdef _WIN32
    for (start = 0; start < length; start++) if (text[start] == '\\') text[start] = '/';
#endif
    while (length > 1 && text[length - 1] == '/' && !(length == 3 && text[1] == ':')) text[--length] = '\0';
}

/* Whether `path` is `root` or lies under it (both canon_folder's). */
static int folder_inside(const char *path, const char *root)
{
    size_t length = strlen(root), i;
    if (!length) return 0;
    for (i = 0; i < length; i++) if (!SAME_CHAR(path[i], root[i])) return 0;
    return !path[length] || path[length] == '/' || root[length - 1] == '/';
}

/* "." and ".." parts and doubled separators taken out of a tidy, absolute path. */
static void flatten_folder(char *path)
{
    char out[PATH_MAX_];
    size_t used = 0, root = 0;
    const char *at;
#ifdef _WIN32
    if (isalpha((unsigned char)path[0]) && path[1] == ':') root = 2;
#endif
    memcpy(out, path, root);
    used = root;
    at = path + root;
    if (*at == '/') out[used++] = '/';
    root = used;
    for (;;) {
        size_t length;
        while (*at == '/') at++;
        length = strcspn(at, "/");
        if (!length) break;
        if (length == 1 && at[0] == '.') {
            /* this folder */
        } else if (length == 2 && at[0] == '.' && at[1] == '.') {
            while (used > root && out[used - 1] == '/') used--;
            while (used > root && out[used - 1] != '/') used--;
        } else {
            if (used > root && out[used - 1] != '/') out[used++] = '/';
            memcpy(out + used, at, length);
            used += length;
        }
        at += length;
    }
    while (used > root + 1 && out[used - 1] == '/') used--;
    out[used] = '\0';
    memcpy(path, out, used + 1);
}

#ifdef _WIN32
__declspec(dllimport) unsigned long __stdcall GetFullPathNameW(const wchar_t *, unsigned long, wchar_t *, wchar_t **);
__declspec(dllimport) unsigned long __stdcall GetLongPathNameW(const wchar_t *, wchar_t *, unsigned long);
#endif

/* The folder `path` names, spelled one way: absolute, without "." and ".."
 * (from the current directory if it is not absolute), and, where it exists,
 * with its links followed (realpath). On Windows: without the prefix of a
 * "\\?\" or "\\.\" path, with "\\?\UNC\" as "\\", and with the long names
 * of its longest part that exists (GetLongPathNameW, for an 8.3 short one); a
 * junction or a link is not followed there, nor is a difference in the case
 * of a non-ASCII letter. For comparing two folders. -1 if it does not fit or is not a name. */
static int canon_folder(const char *path, char *out, size_t size)
{
    char work[PATH_MAX_];
#ifdef _WIN32
    wchar_t *wide, full[PATH_MAX_], head[PATH_MAX_], longer[PATH_MAX_];
    char plain[PATH_MAX_], *narrow;
    unsigned long length;
    size_t cut;
    if (snprintf(plain, sizeof(plain), "%s", path) >= (int)sizeof(plain)) return -1;
    tidy_folder(plain);   /* '/' for '\' */
    if (!strncmp(plain, "//?/UNC/", 8)) memmove(plain + 2, plain + 8, strlen(plain + 8) + 1);
    else if (!strncmp(plain, "//?/", 4) || !strncmp(plain, "//./", 4)) memmove(plain, plain + 4, strlen(plain + 4) + 1);
    if (!(wide = Memories_Utf8ToWide(plain))) return -1;
    length = GetFullPathNameW(wide, PATH_MAX_, full, NULL);
    free(wide);
    if (!length || length >= PATH_MAX_) return -1;
    /* A folder not made yet under a short name still compares by the long one. */
    for (cut = wcslen(full); cut > 3;) {
        memcpy(head, full, cut * sizeof(wchar_t));
        head[cut] = 0;
        length = GetLongPathNameW(head, longer, PATH_MAX_);
        if (length && length < PATH_MAX_ && length + wcslen(full + cut) < PATH_MAX_) {
            memcpy(longer + length, full + cut, (wcslen(full + cut) + 1) * sizeof(wchar_t));
            memcpy(full, longer, (wcslen(longer) + 1) * sizeof(wchar_t));
            break;
        }
        while (cut > 3 && full[cut - 1] != L'\\') cut--;
        if (cut > 3) cut--;
    }
    if (!(narrow = Memories_WideToUtf8(full))) return -1;
    length = (unsigned long)snprintf(work, sizeof(work), "%s", narrow);
    free(narrow);
    if (length >= sizeof(work)) return -1;
#else
    char whole[PATH_MAX_];
    size_t cut;
    if (path[0] == '/') {
        if (snprintf(whole, sizeof(whole), "%s", path) >= (int)sizeof(whole)) return -1;
    } else {
        char here[PATH_MAX_];
        if (!getcwd(here, sizeof(here)) || snprintf(whole, sizeof(whole), "%s/%s", here, path) >= (int)sizeof(whole)) return -1;
    }
    /* The longest part that exists, with its links followed, and the rest as it is. */
    for (cut = strlen(whole);; ) {
        char head[PATH_MAX_], *real;
        memcpy(head, whole, cut);
        head[cut] = '\0';
        real = realpath(cut ? head : "/", NULL);
        if (real) {
            int fits = snprintf(work, sizeof(work), "%s/%s", real, whole + cut) < (int)sizeof(work);
            free(real);
            if (!fits) return -1;
            break;
        }
        while (cut > 0 && whole[cut - 1] != '/') cut--;
        while (cut > 0 && whole[cut - 1] == '/') cut--;
    }
#endif
    tidy_folder(work);
    flatten_folder(work);
    return (size_t)snprintf(out, size, "%s", work) >= size ? -1 : 0;
}

/* 1 when the game reads or writes `path` already, as one of its own folders (0
 * when not, -1 when it cannot be told: the name does not fit or is not text):
 * the release's mods/, MEMORIES_MODS_DIR, the user directory (its mods/, the
 * downloads and everything else the game keeps there) or a folder in one.
 * `path` is as the game would open it (absolute_folder's). Links are followed
 * where the folder exists. */
static int folder_is_own(const char *path)
{
    char own[PATH_MAX_], root[PATH_MAX_], canon[PATH_MAX_];
    const char *named = getenv("MEMORIES_MODS_DIR");
    if (canon_folder(path, canon, sizeof(canon))) return -1;
    if (!Paths_Program(own, sizeof(own), "mods") && !canon_folder(own, root, sizeof(root)) && folder_inside(canon, root))
        return 1;
    if (named && *named && snprintf(own, sizeof(own), "%s", named) < (int)sizeof(own)) {
        tidy_folder(own);
        if (!canon_folder(own, root, sizeof(root)) && folder_inside(canon, root)) return 1;
    }
    if (!canon_folder(Paths_UserDir(), root, sizeof(root)) && folder_inside(canon, root)) return 1;
    return 0;
}

/* A tidy folder as an absolute one: a path that is not absolute is from the
 * program directory (a portable pack says "mods-extra"). -1 if it does not fit. */
static int absolute_folder(const char *line, char *path, size_t size)
{
    int absolute = line[0] == '/';
#ifdef _WIN32
    if (isalpha((unsigned char)line[0]) && line[1] == ':') absolute = 1;
#endif
    if (snprintf(path, size, absolute ? "%s%s" : "%s/%s", absolute ? "" : Paths_ProgramDir(), line) >= (int)size)
        return -1;
    tidy_folder(path);
    return 0;
}

int Mods_Folder(char *out, size_t size)
{
    char line[PATH_MAX_], path[PATH_MAX_];
    const char *named = getenv("MEMORIES_MODS_FOLDER");
    line[0] = '\0';
    if (named) {   /* set, even to nothing: the file is not read */
        if (snprintf(line, sizeof(line), "%s", named) >= (int)sizeof(line)) return -1;
        tidy_folder(line);
    } else {
        FILE *file;
        if (Paths_User(path, sizeof(path), FOLDER_FILE) || !(file = fopen(path, "rb"))) return -1;
        /* The first line that says anything; one too long for `line` is no folder. */
        while (!line[0] && fgets(line, sizeof(line), file)) {
            if (!strchr(line, '\n') && strlen(line) == sizeof(line) - 1) { line[0] = '\0'; break; }
            tidy_folder(line);
        }
        fclose(file);
    }
    if (!line[0] || absolute_folder(line, path, sizeof(path))) return -1;
    if ((size_t)snprintf(out, size, "%s", path) >= size) return -1;
    return 0;
}

/* A choice saved (or cleared) is not what this run does while MEMORIES_MODS_FOLDER
 * or MEMORIES_MODS_DIR is set: `why` says so, and the call still succeeds (0). */
static int overridden(char *why, size_t why_size, int cleared)
{
    const char *dir = getenv("MEMORIES_MODS_DIR");
    const char *did = cleared ? "Cleared" : "Saved";
    if (dir && *dir)
        snprintf(why, why_size, "%s, but MEMORIES_MODS_DIR is set, so no other mods folder is read until it is unset.", did);
    else if (getenv("MEMORIES_MODS_FOLDER"))
        snprintf(why, why_size, "%s, but MEMORIES_MODS_FOLDER is set, so it is used %s until it is unset.", did,
                 cleared ? "all the same" : "instead");
    return 0;
}

int Mods_SetFolder(const char *path, char *why, size_t why_size)
{
    char saved[PATH_MAX_], temporary[PATH_MAX_], text[PATH_MAX_], resolved[PATH_MAX_], reason[1200];
    FILE *file;
    size_t length;
    int written, own;
    if (why_size) why[0] = '\0';
    if (snprintf(text, sizeof(text), "%s", path ? path : "") >= (int)sizeof(text)) {
        snprintf(why, why_size, "That folder's name is too long.");
        return -1;
    }
    tidy_folder(text);
    if (strpbrk(text, "\r\n")) {
        snprintf(why, why_size, "A folder's name cannot hold a line break.");
        return -1;
    }
    if (isalpha((unsigned char)text[0]) && text[1] == ':' && text[2] != '/' && text[2] != '\\') {
        snprintf(why, why_size, "Give the folder's full path, such as C:\\Mods.");   /* "C:" and "C:foo" are the drive's current folder */
        return -1;
    }
    if (text[0] && absolute_folder(text, resolved, sizeof(resolved))) {
        snprintf(why, why_size, "That folder's name is too long.");
        return -1;
    }
    if (text[0] && (own = folder_is_own(resolved))) {
        if (own < 0)
            snprintf(why, why_size, "That folder's name cannot be used as a path (it is too long, or not valid text).");
        else
            snprintf(why, why_size, "That is one of the game's own folders (the release's mods, or your user folder "
                     "with the mods, saves and downloads in it), which the game reads or writes already. Choose another.");
        return -1;
    }
    Paths_WriteBegin();
    if (Paths_User(saved, sizeof(saved), FOLDER_FILE) || Paths_User(temporary, sizeof(temporary), FOLDER_FILE ".tmp")) {
        snprintf(saved, sizeof(saved), "%s/" FOLDER_FILE, Paths_UserDir());
        snprintf(why, why_size, "Could not save your mods folder to %s", Paths_WriteError(reason, sizeof(reason), saved));
        return -1;
    }
    if (!text[0]) {   /* no folder of the player's: the file goes */
        if (remove(saved) && errno != ENOENT) {
            snprintf(why, why_size, "Could not stop using the mods folder: %s",
                     Paths_WriteError(reason, sizeof(reason), saved));
            return -1;
        }
        return overridden(why, why_size, 1);
    }
    length = strlen(text);
    if (!(file = fopen(temporary, "wb"))) {
        snprintf(why, why_size, "Could not save your mods folder to %s", Paths_WriteError(reason, sizeof(reason), saved));
        return -1;
    }
    written = fwrite(text, 1, length, file) == length && fputc('\n', file) != EOF;
    if (fclose(file)) written = 0;
    if (!written || rename(temporary, saved)) {
        Paths_WriteError(reason, sizeof(reason), saved); /* before remove() changes the reason */
        remove(temporary);
        snprintf(why, why_size, "Could not save your mods folder to %s", reason);
        return -1;
    }
    return overridden(why, why_size, 0);
}

const char *Mods_FolderProblem(void) { return folder_problem; }

/* The scan of the player's folder, between the release's mods and the user
 * directory's. One that cannot be read is left out, and only
 * Mods_FolderProblem and the log say so. */
static void scan_folder(int ignored)
{
    char path[PATH_MAX_];
    folder_problem[0] = '\0';
    if (Mods_Folder(path, sizeof(path))) return;
    if (ignored) {
        snprintf(folder_problem, sizeof(folder_problem), "MEMORIES_MODS_DIR is set, so the mods folder %s is not read.",
                 path);
    } else if (folder_is_own(path)) {
        snprintf(folder_problem, sizeof(folder_problem),
                 folder_is_own(path) < 0 ? "%s cannot be used as a path (it is too long, or not valid text)."
                                         : "%s is one of the game's own folders, which it reads or writes already.",
                 path);
    } else if (scan(path, "folder")) {
        int error = errno;
        if (error == ENOENT) snprintf(folder_problem, sizeof(folder_problem), "%s does not exist.", path);
        else if (error == ENOTDIR) snprintf(folder_problem, sizeof(folder_problem), "%s is not a folder.", path);
        else snprintf(folder_problem, sizeof(folder_problem), "%s could not be read: %s.", path, strerror(error));
    }
    if (folder_problem[0] && !ignored) fprintf(stderr, "memories-pc: mods folder: %s\n", folder_problem);
}

/* Turn a mod on or off for real: its library, its overrides, its hook. */
static int (*texture_pack_load)(const char *directory, unsigned rank, int (*part)(const char *, void *),
                                void *context, char *problems, size_t size);
static int (*assets_load)(const char *, const JsonValue *, unsigned,
                          int (*)(const char *, void *), void *, char *, size_t);
static int (*asset_folder_load)(const char *, unsigned, int (*)(const char *, void *), void *, char *, size_t);

void Mods_SetAssets(int (*load)(const char *, const JsonValue *, unsigned,
                                int (*)(const char *, void *), void *, char *, size_t),
                    int (*folder)(const char *, unsigned, int (*)(const char *, void *), void *, char *, size_t))
{
    assets_load = load;
    asset_folder_load = folder;
}

static void (*texture_pack_unload)(void);
static unsigned texture_rank;   /* the highest rank a loaded pack has */
static int (*audio_load)(int, const char *, const char *, const JsonValue *, char *, size_t);
static void (*audio_unload)(int);

void Mods_SetAudio(int (*load)(int mod, const char *id, const char *directory, const struct JsonValue *audio,
                               char *error, size_t size),
                   void (*unload)(int mod))
{
    audio_load = load;
    audio_unload = unload;
}

static int (*clip_decode)(const unsigned char *, size_t, struct AudioClip *, char *, size_t);
void Mods_SetAudioDecoder(int (*decode)(const unsigned char *, size_t, struct AudioClip *, char *, size_t)) { clip_decode = decode; }

void Mods_SetAudioClips(int (*add)(int mod, const char *id, const int16_t *samples, size_t frames, int channels,
                                   unsigned rate),
                        int (*play)(int mod, int handle, int volume, int pan), void (*release)(int mod, int handle))
{
    clip_add = add;
    clip_play = play;
    clip_free = release;
}

void Mods_SetTexturePack(int (*load)(const char *directory, unsigned rank,
                                     int (*part)(const char *setting, void *context), void *context,
                                     char *problems, size_t size),
                         void (*unload)(void))
{
    texture_pack_load = load;
    texture_pack_unload = unload;
}

/* An entry's "setting" (a pack's image, a "text" or "font" file): the value
 * of that declared setting of the mod, as the mod was applied with it
 * (Mods_RuntimeOption), in `value`; 0 when the mod declares none of that key. */
static int setting_value(int index, const char *setting, int *value)
{
    int i;
    for (i = 0; i < Mods_OptionCount(index); i++) {
        if (!strcmp(setting, Json_String(Json_Member(Mods_Option(index, i), "key"), ""))) {
            *value = Mods_RuntimeOption(index, i);
            return 1;
        }
    }
    return 0;
}

/* Whether the pack's part is on, -1 when the mod declares no such setting. */
static int texture_part(const char *setting, void *context)
{
    int value;
    return setting_value((int)((Mod *)context - mods), setting, &value) ? value != 0 : -1;
}

/* An entry's "setting", with "value" for one choice of a "choice" setting:
 * 0 when that declared setting leaves it out. A setting the mod lacks, or a
 * "value" that is not a number, is warned of and the entry used. `key` and
 * `name` say where the entry is. */
static int entry_used(int index, const JsonValue *entry, const char *key, const char *name)
{
    const JsonValue *setting = Json_TypeOf(entry) == JSON_OBJECT ? Json_Member(entry, "setting") : NULL;
    const JsonValue *only = setting ? Json_Member(entry, "value") : NULL;
    const char *wanted = Json_String(setting, "");
    int current = 0;
    if (!setting) return 1;
    if (!*wanted || !setting_value(index, wanted, &current)) {
        warn(&mods[index], 0, "\"%s\": %s names a setting the mod does not declare (%s); used", key, name,
             *wanted ? wanted : "not a key");
    } else if (only && Json_TypeOf(only) != JSON_NUMBER) {
        warn(&mods[index], 0, "\"%s\": %s's \"value\" is not a number; used", key, name);
    } else if (only ? current != (int)Json_Number(only, 0) : !current) {
        say("%s: \"%s\": %s left out, setting %s is %d", Mods_Id(index), key, name, wanted, current);
        return 0;
    }
    return 1;
}

int Mods_EntryUsed(const char *id, const JsonValue *entry, const char *where)
{
    int index = by_id(id);
    return index < 0 || entry_used(index, entry, where, "the entry");
}

int Mods_File(int index, const char *key, int entry_index, char *path, size_t size, const char **name)
{
    const JsonValue *value = Json_Member(Mods_Manifest(index), key);
    const JsonValue *entry = Json_TypeOf(value) == JSON_ARRAY ? Json_At(value, entry_index) : entry_index ? NULL : value;
    int object = Json_TypeOf(entry) == JSON_OBJECT;
    const char *file = Json_String(object ? Json_Member(entry, "file") : entry, NULL);
    if (!entry) return 0;
    path[0] = '\0';
    *name = file ? file : "";
    if (!entry_used(index, entry, key, *name)) return 1;
    if (!file || !*file || !Paths_Contained(file) ||
        snprintf(path, size, "%s/%s", Mods_Directory(index), file) >= (int)size) {
        Mods_Note(Mods_Id(index), "\"%s\": %s is not a file in the mod", key, *name);
        path[0] = '\0';
    }
    return 1;
}

/* The texture packs of the active mods, with `with` about to be one and
 * without `without`, in the mods' load order (Mods_Order): a pack's rank
 * follows its place there, so where two packs read the same words the same
 * way the later one wins, whichever the player applied first. A pack that
 * comes last, as each does while the game starts, goes on top of those
 * loaded; otherwise they are all loaded again. Returns what loading `with`
 * returned (-1 it could not load), its problems in `problems`. */
static int has_images(const Mod *mod) { return mod->textures[0] || mod->assets || mod->asset_dir[0]; }

static int load_mod_images(Mod *mod, char *problems, size_t size)
{
    int loaded = 0, got;
    char error[STATUS_MAX] = "";
    if (problems && size) problems[0] = '\0';
    if (mod->textures[0]) {
        if (!texture_pack_load) return -1;
        loaded = texture_pack_load(mod->textures, ++texture_rank, texture_part, mod, problems, size);
        if (loaded < 0) return loaded;
    }
    if (mod->assets || mod->asset_dir[0]) {
        if (!assets_load || !asset_folder_load) {
            if (problems && size) snprintf(problems, size, "this build has no named asset replacements");
            return -1;
        }
        /* Direct images override the same mod's pack; the next mod still wins. */
        got = mod->asset_dir[0]
            ? asset_folder_load(mod->asset_dir, ++texture_rank, texture_part, mod, error, sizeof(error))
            : assets_load(mod->directory, mod->assets, ++texture_rank, texture_part, mod, error, sizeof(error));
        if (problems && size && error[0]) {
            size_t used = strlen(problems);
            if (used < size) snprintf(problems + used, size - used, "%s%s", used ? "; " : "", error);
        }
        if (got < 0) return got;
        loaded += got;
    }
    return loaded;
}

static int load_texture_packs(int with, int without, char *problems, size_t size)
{
    int wanted[MODS_MAX], order[MODS_MAX], i, n, loaded = with < 0 ? 0 : -1;
    char ignored[STATUS_MAX];
    for (i = 0; i < mod_count; i++)
        wanted[i] = i != without && has_images(&mods[i]) && (mods[i].active || i == with);
    n = Mods_Order(wanted, order, ignored, sizeof(ignored));
    if (n < 0) for (n = 0; order[n] >= 0; n++) continue;   /* a cycle: the packs that could be placed */
    if (with >= 0 && n > 0 && order[n - 1] == with) {
        return load_mod_images(&mods[with], problems, size);
    }
    texture_pack_unload();
    texture_rank = 0;
    for (i = 0; i < n; i++) {
        int got = load_mod_images(&mods[order[i]], order[i] == with ? problems : NULL, size);
        if (order[i] == with) loaded = got;
    }
    return loaded;
}

static void activate_once(int index, int on);

/* Function hooks follow what is applied, however activation ended. */
static void activate(int index, int on)
{
    const Mod *mod = &mods[index];
    unsigned before = change_count;
    activate_once(index, on);
    Hooks_Relink();
    /* The notes change only with the mods' rows, a model, data that may
     * patch MODEL.MRG, or a note to take away. Held while Mods_Load and
     * Mods_Apply run. */
    if (change_count != before &&
        (ModelRows_Count() || Json_Count(mod->models) || Json_Count(mod->data) || mod->modules[0]))
        notes_dirty = 1;
    refresh_module_notes();
}

static void activate_once(int index, int on)
{
    Mod *mod = &mods[index];
    if (on == mod->active) return;
    change_count++;   /* before it can fail: a rollback is a change too */
    if (on) {
        int option_count = Mods_OptionCount(index);
        if (option_count && !mod->runtime_options) {
            if (option_count > RUNTIME_OPTIONS_MAX - runtime_options_used) {
                mod->failed = 1; note(mod, "out of memory for settings"); drop_overrides(index); return;
            }
            mod->runtime_options = runtime_option_pool + runtime_options_used;
            runtime_options_used += option_count;
        }
#ifdef MEMORIES_NO_CODE_MODS
        /* A game built without code mods (none is now: the arm64 game links
         * them since Mod SDK M2). The mod stays off with the reason beside it,
         * and its choice and the other mods' Apply are left alone: it is not
         * a broken mod. */
        if (!mod->broken && mod->library[0]) {
            note(mod, "is a code mod, which this game does not load yet");
            drop_overrides(index);
            return;
        }
#else
        /* A 64-bit game loads the mod's object for its own target
         * (<library>.x86_64-windows.o). A mod made before there was one has
         * only the 32-bit object: it stays off with the reason beside it, as
         * above, and is not a broken mod. The macOS game, which has no 32-bit
         * one to send the player to, reports a missing dylib as broken. On a
         * phone there is no other game to point to either: the note says
         * which object is missing. Both say how one is made (notes/modding.md,
         * "Building one"). */
#if !(defined(__APPLE__) && defined(__aarch64__) && defined(MEMORIES_TRANSLATED))
        if (strcmp(OBJECT_LOADER_TARGET, "i386") && !mod->broken && mod->library[0] && !mod->object.image &&
            !mod->object.native_handle && !library_present(mod)) {
#if defined(__ANDROID__) && defined(MEMORIES_TRANSLATED)
            /* A mod made for the fixed-memory game has <library>.aarch64.o:
             * the same code mod, which needs building again for this one. */
            note(mod, old_android_object(mod) ? "was built for the fixed-memory Android game: ask the mod's author to "
                                                "rebuild it (build_mod.py --target aarch64-translated); it has no %s"
                                              : "needs an Android build of this mod: it has no %s (ask the mod's "
                                                "author to rebuild it with build_mod.py --target aarch64-translated)",
                 mod->library);
#elif defined(__ANDROID__)
            note(mod, "needs an Android build of this mod: it has no %s (rebuild it with build_mod.py using clang)",
                 mod->library);
#else
            note(mod, "needs a 64-bit build of this mod (%s): the one it has is for the 32-bit game, which is the one "
                      "to play it with, or rebuild it with build_mod.py using clang", mod->library);
#endif
            drop_overrides(index);
            return;
        }
#endif
#endif
        /* A mod that cannot load keeps the player's choice and its reason:
         * the window shows both, and removing it still works. */
        if (mod->broken || !load_library(mod)) {
            mod->broken = 1;
            drop_overrides(index);
            return;
        }
        if (!mod->data_prepared) copy_text(mod->status, sizeof(mod->status), mod->warnings);
        if (!mod->data_prepared && !apply_overrides(mod, index)) { mod->failed = 1; return; }
        mod->data_prepared = 1;
        if (has_images(mod)) {
            char problems[STATUS_MAX] = "";
            if (!texture_pack_unload || load_texture_packs(index, -1, problems, sizeof(problems)) < 0) {
                mod->failed = 1;
                note(mod, "texture pack could not load%s%s", problems[0] ? ": " : "", problems);
                drop_overrides(index);
                if (texture_pack_unload) load_texture_packs(-1, index, NULL, 0);
                return;
            }
            if (problems[0]) warn(mod, 0, "texture pack: %s", problems);
        }
        if (mod->audio) {
            /* Replacement sounds are decoded now; one that will not decode
             * is skipped with its reason beside the mod, and the rest play. */
            char error[STATUS_MAX];
            int added = audio_load ? audio_load(index, mod->id, mod->directory, mod->audio, error, sizeof(error)) : 0;
            if (!audio_load) warn(mod, 0, "this build has no audio replacement");
            else if (error[0]) warn(mod, 0, "%s", error);
            if (added > 0) say("%s: %d sounds replaced", mod->id, added);
        }
        for (int option = 0; option < option_count; option++) mod->runtime_options[option] = Mods_OptionValue(index, option);
        mod->sequence = ++activation_sequence;
        mod->failed = 0;
        mod->active = 1;
        if (mod->hooks.applied) mod->hooks.applied(1);
        lua_start_script(index); /* last: it sees the mod applied */
    } else {
        lua_stop_script(index); /* first: it still has all that the mod brings */
        drop_overrides(index);
        /* The manifest's sounds, and those its code added (host->sound_add). */
        if ((mod->audio || mod->sounds) && audio_unload) audio_unload(index);
        mod->sounds = 0;
        if (has_images(mod) && texture_pack_unload) {
            /* The packs add up: the others' come back without this one's. */
            load_texture_packs(-1, index, NULL, 0);
        }
        mod->active = 0;
        mod->hud_hidden = 0;
        mod->packets_refused = 0;
        release_mouse(index);
        release_wheel(index);
        release_text(index);
        ahead_drop(mod);
        if (mod->hooks.applied) mod->hooks.applied(0);
        lua_release_script(index);
    }
}

/* SHA-256 (FIPS 180-4), for a modpack's list of files. */
typedef struct {
    uint32_t h[8];
    unsigned char block[64];
    uint64_t length;
    size_t used;
} Sha256;
static const uint32_t sha_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98,
    0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
    0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
    0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
    0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha_block(Sha256 *s, const unsigned char *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] +
               (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10));
    a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + sha_k[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    s->h[0] += a, s->h[1] += b, s->h[2] += c, s->h[3] += d, s->h[4] += e, s->h[5] += f, s->h[6] += g, s->h[7] += h;
}
/* *done grows by the bytes read (atomically, for another thread's progress
 * bar); a nonzero *cancel stops the reading (0). Both may be NULL. */
static int sha256_file(const char *path, char hex[65], long long *done, const int *cancel)
{
    static const uint32_t start[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    Sha256 s;
    unsigned char buffer[16384];
    size_t got;
    FILE *file = fopen(path, "rb");
    if (!file)
        return 0;
    memcpy(s.h, start, sizeof(start));
    s.length = 0;
    s.used = 0;
    while ((got = fread(buffer, 1, sizeof(buffer), file)) > 0) {
        if (cancel && __atomic_load_n(cancel, __ATOMIC_RELAXED)) { fclose(file); return 0; }
        for (size_t i = 0; i < got; i++) {
            s.block[s.used++] = buffer[i];
            if (s.used == 64) { sha_block(&s, s.block); s.used = 0; }
            s.length += 8;
        }
        if (done) __atomic_add_fetch(done, (long long)got, __ATOMIC_RELAXED);
    }
    if (ferror(file)) { fclose(file); return 0; }
    fclose(file);
    {
        uint64_t bits = s.length;
        s.block[s.used++] = 0x80;
        if (s.used > 56) {
            while (s.used < 64) s.block[s.used++] = 0;
            sha_block(&s, s.block);
            s.used = 0;
        }
        while (s.used < 56) s.block[s.used++] = 0;
        for (int i = 7; i >= 0; i--) s.block[s.used++] = (unsigned char)(bits >> (i * 8));
        sha_block(&s, s.block);
    }
    for (int i = 0; i < 8; i++)
        snprintf(hex + i * 8, 9, "%08x", (unsigned)s.h[i]);
    return 1;
}
int Mods_Sha256File(const char *path, char hex[65]) { return sha256_file(path, hex, NULL, NULL); }
int Mods_Sha256FileProgress(const char *path, char hex[65], long long *done, const int *cancel)
{
    return sha256_file(path, hex, done, cancel);
}

/* --- Modpacks (mods.h) ----------------------------------------------- */
static char modpack_launched[128]; /* the modpack this launch read, "" none */
static char modpack_problem[1024];  /* why the chosen one was not read */
static int modpack_locked;         /* its author locked its settings */
static JsonDocument *modpack_info; /* its modpack.json, NULL without */
int Mods_ModpackDirectory(char *out, size_t size)
{
    /* Not made here: a start that reads it (no pack chosen) leaves the user
     * directory as it was; whoever writes in it makes it (Paths_MakeDirs). */
    return Paths_User(out, size, "modpacks") ? -1 : 0;
}
static int modpack_file(char *out, size_t size)
{
    char dir[PATH_MAX_];
    if (Mods_ModpackDirectory(dir, sizeof(dir))) return -1;
    return (size_t)snprintf(out, size, "%s/selected.txt", dir) >= size ? -1 : 0;
}
int Mods_ModpackNameValid(const char *name)
{
    size_t n = name ? strlen(name) : 0;
    if (!n || n >= sizeof(modpack_launched) || name[0] == '.' || name[0] == ' ' || name[n - 1] == ' ' ||
        name[n - 1] == '.')
        return 0;
    for (; *name; name++)
        if ((unsigned char)*name < 32 || strchr("/\\:*?\"<>|", *name)) return 0;
    return 1;
}
int Mods_ModpackSelected(char *name, size_t size)
{
    char path[PATH_MAX_], line[256];
    FILE *file;
    size_t n;
    if (size) name[0] = '\0';
    if (modpack_file(path, sizeof(path)) || !(file = fopen(path, "rb"))) return 0;
    if (!fgets(line, sizeof(line), file)) line[0] = '\0';
    fclose(file);
    n = strcspn(line, "\r\n");
    line[n] = '\0';
    if (!Mods_ModpackNameValid(line)) return 0;
    snprintf(name, size, "%s", line);
    return 1;
}
int Mods_ModpackSelect(const char *name)
{
    char path[PATH_MAX_], dir[PATH_MAX_];
    FILE *file;
    if (modpack_file(path, sizeof(path))) return -1;
    if (!name || !*name) return remove(path) && errno != ENOENT ? -1 : 0;
    if (!Mods_ModpackNameValid(name) || Mods_ModpackDirectory(dir, sizeof(dir)) || Paths_MakeDirs(dir) ||
        !(file = fopen(path, "wb")))
        return -1;
    fprintf(file, "%s\n", name);
    return fclose(file) ? -1 : 0;
}
const char *Mods_ModpackLaunched(void) { return modpack_launched; }
const char *Mods_ModpackProblem(void) { return modpack_problem; }
int Mods_ModpackLocked(void) { return modpack_locked; }
/* modpacks/<name>/.verified: one line a file that passed the check, in the
 * order of modpack.json's "files": its size, its modified time, its SHA-256
 * and its name. A file whose size, time and listed hash are still those is
 * not read again at the start (Activate modpack read them all once). */
typedef struct { long long size, time; char hex[65]; char *name; } Verified;
static Verified *verified_read(const char *folder, int *count)
{
    char path[PATH_MAX_], line[PATH_MAX_ + 128];
    Verified *list = NULL;
    int n = 0, cap = 0;
    FILE *file;
    *count = 0;
    if ((size_t)snprintf(path, sizeof(path), "%s/.verified", folder) >= sizeof(path) || !(file = fopen(path, "rb")))
        return NULL;
    while (fgets(line, sizeof(line), file)) {
        Verified v;
        int at = 0;
        line[strcspn(line, "\r\n")] = 0;
        if (sscanf(line, "%lld %lld %64s %n", &v.size, &v.time, v.hex, &at) != 3 || !at || !line[at]) continue;
        if (n == cap) {
            Verified *grown = realloc(list, (size_t)(cap = cap ? cap * 2 : 256) * sizeof(*list));
            if (!grown) break;
            list = grown;
        }
        if (!(v.name = strdup(line + at))) break;
        list[n++] = v;
    }
    fclose(file);
    *count = n;
    return list;
}
static void verified_free(Verified *list, int count)
{
    for (int i = 0; i < count; i++) free(list[i].name);
    free(list);
}
/* The record of `name` (the i-th listed file): looked for at i first. */
static const Verified *verified_find(const Verified *list, int count, int i, const char *name)
{
    if (i < count && !strcmp(list[i].name, name)) return &list[i];
    for (int j = 0; j < count; j++)
        if (!strcmp(list[j].name, name)) return &list[j];
    return NULL;
}
/* Files in a pack's folder its list need not name: what the game writes there
 * (.verified, .settings-applied) and what came beside the mods (modpack.json,
 * poster.png), at its top only; what the system's file managers leave in any
 * folder (desktop.ini, Thumbs.db, .DS_Store). */
static int same_letters(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return *a == *b;
}
static int unlisted_allowed(const char *relative, const char *name)
{
    if (relative == name &&
        (!strcmp(name, "modpack.json") || !strcmp(name, "poster.png") || !strcmp(name, ".verified") ||
         !strcmp(name, ".settings-applied")))
        return 1;
    return same_letters(name, "desktop.ini") || same_letters(name, "Thumbs.db") || !strcmp(name, ".DS_Store");
}
static int name_order(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
/* A symbolic link, or on Windows any reparse point (a junction too), as
 * Mods_ImportIsLink tells them (import.c, which this file does not link). */
static int path_is_link(const char *path)
{
#ifdef _WIN32
    return Memories_IsLink(path);
#else
    struct stat info;
    return !lstat(path, &info) && S_ISLNK(info.st_mode);
#endif
}
/* How many files under `folder` (`relative` from the pack's top, "" there)
 * the sorted `listed` does not name; the first in `first`. A link is never
 * followed: an export leaves links out, so one is a file the list does not
 * name, and entering it could walk anywhere, or loop. */
static int unlisted_files(const char *folder, const char *relative, const char **listed, int count, char *first,
                          size_t first_size)
{
    DIR *d = opendir(folder);
    struct dirent *e;
    int found = 0;
    if (!d) return 0;
    while ((e = readdir(d))) {
        char path[PATH_MAX_], name[PATH_MAX_];
        const char *key = name;
        struct stat info;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if ((size_t)snprintf(path, sizeof(path), "%s/%s", folder, e->d_name) >= sizeof(path) ||
            (size_t)snprintf(name, sizeof(name), "%s%s%s", relative, *relative ? "/" : "", e->d_name) >= sizeof(name) ||
            stat(path, &info)) {
            if (!found++) snprintf(first, first_size, "%s", e->d_name);
            continue;
        }
        if (path_is_link(path)) {   /* counted, never entered */
            if (!found++ && first_size) snprintf(first, first_size, "%s", name);
            continue;
        }
        if (S_ISDIR(info.st_mode)) {
            found += unlisted_files(path, name, listed, count, first, found ? 0 : first_size);
            continue;
        }
        if (unlisted_allowed(name, name + strlen(name) - strlen(e->d_name)) ||
            bsearch(&key, listed, (size_t)count, sizeof(*listed), name_order))
            continue;
        if (!found++ && first_size) snprintf(first, first_size, "%s", name);
    }
    closedir(d);
    return found;
}
/* Every file the export listed must be as it was, and no other file may be
 * there: a pack changed after it was made (a file changed, missing or
 * added) is not read (the normal mods are). 1 when it is whole. `all` reads
 * every file (Activate modpack), else one the record vouches for is skipped;
 * *done, *total and *cancel as in sha256_file (may be NULL). A whole pack's
 * record is written again when a file had to be read. */
static int modpack_check(const char *folder, const JsonValue *files, int all, long long *done, long long *total,
                         const int *cancel, char *why, size_t why_size)
{
    char path[PATH_MAX_], hex[65];
    int bad = 0, n = 0, read = 0, known = 0;
    const char *first = NULL;
    Verified *record;
    FILE *out = NULL;
    struct stat info;
    if (Json_TypeOf(files) != JSON_OBJECT) {
        snprintf(why, why_size, "Its modpack.json has no list of files, so it was not loaded.");
        return 0;
    }
    {   /* a file the list does not name: refused before any is read */
        int count = Json_Count(files), extra;
        const char **listed = calloc((size_t)count + 1, sizeof(*listed));
        char name[PATH_MAX_] = "";
        if (!listed) {
            snprintf(why, why_size, "Out of memory.");
            return 0;
        }
        count = 0;
        for (const JsonValue *f = Json_At(files, 0); f; f = Json_Next(f))
            if (Json_Name(f)) listed[count++] = Json_Name(f);
        qsort(listed, (size_t)count, sizeof(*listed), name_order);
        extra = unlisted_files(folder, "", listed, count, name, sizeof(name));
        free(listed);
        if (extra) {
            snprintf(why, why_size, "%d file(s) in it are not in its list (%s), so it was not loaded.", extra, name);
            return 0;
        }
    }
    record = verified_read(folder, &known);
    if (total) {
        long long sum = 0;
        for (const JsonValue *f = Json_At(files, 0); f; f = Json_Next(f)) {
            const char *name = Json_Name(f);
            if (name && Paths_Contained(name) && (size_t)snprintf(path, sizeof(path), "%s/%s", folder, name) < sizeof(path) &&
                !stat(path, &info))
                sum += (long long)info.st_size;
        }
        __atomic_store_n(total, sum, __ATOMIC_RELAXED);
    }
    for (const JsonValue *f = Json_At(files, 0); f; f = Json_Next(f), n++) {
        const char *name = Json_Name(f), *want = Json_String(f, "");
        const Verified *v;
        int ok = name && Paths_Contained(name) && (size_t)snprintf(path, sizeof(path), "%s/%s", folder, name) < sizeof(path) &&
                 !stat(path, &info);
        if (ok && !all && (v = verified_find(record, known, n, name)) && v->size == (long long)info.st_size &&
            v->time == (long long)info.st_mtime && !strcmp(v->hex, want)) {
            if (done) __atomic_add_fetch(done, (long long)info.st_size, __ATOMIC_RELAXED);
            continue;
        }
        read++;
        if (ok && !sha256_file(path, hex, done, cancel)) {
            if (cancel && __atomic_load_n(cancel, __ATOMIC_RELAXED)) {
                snprintf(why, why_size, "Cancelled.");
                verified_free(record, known);
                return 0;
            }
            ok = 0;
        }
        if (!ok || strcmp(hex, want))
            if (!bad++) first = name;
    }
    verified_free(record, known);
    if (bad) {
        snprintf(why, why_size, "%d of its %d files were changed or are missing (%s), so it was not loaded.", bad, n,
                 first ? first : "?");
        snprintf(path, sizeof(path), "%s/.verified", folder);
        remove(path);
        return 0;
    }
    if (read && (size_t)snprintf(path, sizeof(path), "%s/.verified", folder) < sizeof(path) && (out = fopen(path, "wb"))) {
        n = 0;
        for (const JsonValue *f = Json_At(files, 0); f; f = Json_Next(f), n++) {
            char file[PATH_MAX_];
            if ((size_t)snprintf(file, sizeof(file), "%s/%s", folder, Json_Name(f)) < sizeof(file) && !stat(file, &info))
                fprintf(out, "%lld %lld %s %s\n", (long long)info.st_size, (long long)info.st_mtime, Json_String(f, ""),
                        Json_Name(f));
        }
        if (fclose(out)) remove(path);
    }
    return 1;
}
int Mods_ModpackPrepare(const char *name, long long *done, long long *total, const int *cancel, char *why,
                        size_t why_size)
{
    char dir[PATH_MAX_], folder[PATH_MAX_], path[PATH_MAX_], error[200];
    JsonDocument *info;
    struct stat st;
    int ok;
    if (!Mods_ModpackNameValid(name) || Mods_ModpackDirectory(dir, sizeof(dir)) ||
        (size_t)snprintf(folder, sizeof(folder), "%s/%s", dir, name) >= sizeof(folder) || stat(folder, &st) ||
        !S_ISDIR(st.st_mode)) {
        snprintf(why, why_size, "The modpack %s is gone.", name ? name : "?");
        return 0;
    }
    if ((size_t)snprintf(path, sizeof(path), "%s/modpack.json", folder) >= sizeof(path)) {
        snprintf(why, why_size, "Its folder's path is too long.");
        return 0;
    }
    if (access(path, 0)) return 1; /* a folder made by hand: nothing listed to check */
    if (!(info = Json_ParseFile(path, error, sizeof(error)))) {
        snprintf(why, why_size, "Its modpack.json is damaged (%s).", error);
        return 0;
    }
    ok = modpack_check(folder, Json_Member(Json_Root(info), "files"), 1, done, total, cancel, why, why_size);
    Json_Free(info);
    return ok;
}
/* --- A modpack's settings, apart from the player's own ----------------- *
 * A pack's mods read and write the same `mod.<id>` and `mod.<id>.<key>`
 * settings as the normal mods. So before a pack's launch writes any, every
 * `mod.` setting is saved in modpacks/.normal-settings (first line
 * "modpack=<name>", then key=value lines), unless that pack's session already
 * saved them. A launch without that pack (no modpack, or another) puts them
 * back: each saved value again, every `mod.` key the file lacks gone (its
 * default again) but for a `mod.<id>=0` (key_collect), saved; then the
 * packs' .settings-applied markers go, so
 * the next launch of a pack is its first again, and the file goes. */
#define NORMAL_SETTINGS ".normal-settings"
static int normal_settings_path(char *out, size_t size)
{
    char dir[PATH_MAX_];
    if (Mods_ModpackDirectory(dir, sizeof(dir))) return -1;
    return (size_t)snprintf(out, size, "%s/" NORMAL_SETTINGS, dir) >= size ? -1 : 0;
}
static void normal_settings_line(const char *key, int value, void *file)
{
    if (!strncmp(key, "mod.", 4)) fprintf(file, "%s=%d\n", key, value);
}
/* Saves the player's own `mod.` settings before the pack `pack` writes its
 * own: 0, or -1 when they could not be (the pack is then not read). A saved
 * file already there is kept, never replaced: it is there only when putting
 * it back failed (normal_settings_restore), so the settings now are another
 * pack's, and the file is still the one place the player's own are. */
static int normal_settings_save(const char *pack)
{
    char dir[PATH_MAX_], path[PATH_MAX_], temporary[PATH_MAX_ + 8];
    FILE *file;
    int failed;
    if (Mods_ModpackDirectory(dir, sizeof(dir)) || Paths_MakeDirs(dir) ||
        normal_settings_path(path, sizeof(path)))
        return -1;
    if (!access(path, 0)) return 0;
    if ((size_t)snprintf(temporary, sizeof(temporary), "%s.tmp", path) >= sizeof(temporary) ||
        !(file = fopen(temporary, "wb")))
        return -1;
    fprintf(file, "modpack=%s\n", pack);
    Settings_VisitStoredNamed(normal_settings_line, file);
    failed = ferror(file);
    if (fclose(file)) failed = 1;
    if (failed || rename(temporary, path)) {
        remove(temporary);
        return -1;
    }
    return 0;
}
typedef struct { char **keys; int count, room, failed; } KeyList;
/* The `mod.` keys the restore removes before it puts the saved ones back. An
 * enable flag `mod.<id>` that is 0 stays: off is the safe choice, and it is
 * how a mod imported during the pack's session (Mods_Discover) stays off
 * until the player turns it on, instead of following its manifest. */
static void key_collect(const char *key, int value, void *context)
{
    KeyList *list = context;
    if (strncmp(key, "mod.", 4) || list->failed) return;
    if (!value && !strchr(key + 4, '.')) return;
    if (list->count == list->room) {
        int room = list->room ? list->room * 2 : 256;
        char **grown = realloc(list->keys, (size_t)room * sizeof(*grown));
        if (!grown) { list->failed = 1; return; }
        list->keys = grown;
        list->room = room;
    }
    if (!(list->keys[list->count] = strdup(key))) list->failed = 1;
    else list->count++;
}
/* The packs' .settings-applied markers removed: each one's next launch is its first. */
static void modpack_markers_remove(void)
{
    char dir[PATH_MAX_], path[PATH_MAX_];
    DIR *d;
    struct dirent *e;
    if (Mods_ModpackDirectory(dir, sizeof(dir)) || !(d = opendir(dir))) return;
    while ((e = readdir(d)))
        if (Mods_ModpackNameValid(e->d_name) &&
            (size_t)snprintf(path, sizeof(path), "%s/%s/.settings-applied", dir, e->d_name) < sizeof(path))
            remove(path);
    closedir(d);
}
/* At the start, before the mods' settings are read: when a pack's session
 * saved the player's own settings and this launch does not read that pack
 * (`pack`, NULL for none), they are put back. 1 when the session of `pack`
 * goes on (its saved settings stay saved), else 0. */
static int normal_settings_restore(const char *pack)
{
    char path[PATH_MAX_], line[512], *equals;
    KeyList current = {0};
    FILE *file;
    int value;
    if (normal_settings_path(path, sizeof(path)) || !(file = fopen(path, "rb"))) return 0;
    if (!fgets(line, sizeof(line), file) || strncmp(line, "modpack=", 8)) line[0] = '\0';
    line[strcspn(line, "\r\n")] = '\0';
    if (pack && line[0] && !strcmp(line + 8, pack)) {
        fclose(file);
        return 1;
    }
    Settings_VisitStoredNamed(key_collect, &current);
    if (current.failed) {   /* out of memory: try again at the next launch */
        fclose(file);
        for (int i = 0; i < current.count; i++) free(current.keys[i]);
        free(current.keys);
        return 0;
    }
    for (int i = 0; i < current.count; i++) {
        Settings_RemoveStoredNamed(current.keys[i]);
        free(current.keys[i]);
    }
    free(current.keys);
    while (fgets(line, sizeof(line), file)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!strncmp(line, "mod.", 4) && (equals = strchr(line, '=')) && sscanf(equals + 1, "%d", &value) == 1) {
            *equals = '\0';
            Settings_SetStoredNamed(line, value);
        }
    }
    fclose(file);
    if (!Settings_Save()) {
        fprintf(stderr, "memories-pc: %s\n", Settings_LastError());
        return 0;   /* the file stays: the next launch puts them back again */
    }
    modpack_markers_remove();
    remove(path);
    say("the mod settings a modpack's launch had saved aside are back");
    return 0;
}
/* Its mods' settings and load order, as exported: at every launch when it
 * is locked, else at its first (no .settings-applied yet: Mods_Load turns
 * all its mods on then, saves, and writes the marker). */
static int modpack_first;            /* this launch is the unlocked pack's first */
static char modpack_marker[PATH_MAX_];
static void modpack_settings(const char *folder)
{
    char key[256];
    const JsonValue *list = Json_Member(Json_Root(modpack_info), "mods");
    snprintf(modpack_marker, sizeof(modpack_marker), "%s/.settings-applied", folder);
    modpack_first = !modpack_locked && access(modpack_marker, 0) != 0;
    if (!modpack_locked && !modpack_first) return;
    for (int i = 0; i < Json_Count(list); i++) {
        const JsonValue *mod = Json_At(list, i), *settings = Json_Member(mod, "settings");
        const char *id = Json_String(Json_Member(mod, "id"), "");
        if (!*id) continue;
        if (Json_TypeOf(Json_Member(mod, "order")) == JSON_NUMBER && setting_key(key, sizeof(key), id, "order"))
            Settings_SetStoredNamed(key, (int)Json_Number(Json_Member(mod, "order"), 0));
        for (const JsonValue *v = Json_At(settings, 0); v; v = Json_Next(v))
            if (Json_Name(v) && setting_key(key, sizeof(key), id, Json_Name(v)))
                Settings_SetStoredNamed(key, (int)Json_Number(v, 0));
    }
}
/* The selected modpack's folder, when there is one that exists: the scan
 * then reads it alone (the normal mods folders wait for a launch without). */
static int modpack_folder(char *out, size_t size)
{
    char name[128], dir[PATH_MAX_];
    struct stat info;
    if (!Mods_ModpackSelected(name, sizeof(name)) || Mods_ModpackDirectory(dir, sizeof(dir))) return 0;
    if ((size_t)snprintf(out, size, "%s/%s", dir, name) >= size) return 0;
    if (stat(out, &info) || !S_ISDIR(info.st_mode)) {
        snprintf(modpack_problem, sizeof(modpack_problem), "The modpack %s is gone, so the normal mods were loaded.",
                 name);
        fprintf(stderr, "memories-pc: %s\n", modpack_problem);
        return 0;
    }
    {
        char path[PATH_MAX_], error[200], why[300];
        snprintf(path, sizeof(path), "%s/modpack.json", out);
        if (!access(path, 0)) {
            if (!(modpack_info = Json_ParseFile(path, error, sizeof(error)))) {
                snprintf(modpack_problem, sizeof(modpack_problem), "The modpack %s: modpack.json is damaged (%s), so the normal mods were loaded.", name, error);
                fprintf(stderr, "memories-pc: %s\n", modpack_problem);
                return 0;
            }
            if (!modpack_check(out, Json_Member(Json_Root(modpack_info), "files"), 0, NULL, NULL, NULL, why, sizeof(why))) {
                snprintf(modpack_problem, sizeof(modpack_problem), "The modpack %s was modified: %s The normal mods were loaded.", name, why);
                fprintf(stderr, "memories-pc: %s\n", modpack_problem);
                Json_Free(modpack_info);
                modpack_info = NULL;
                return 0;
            }
            modpack_locked = Json_Bool(Json_Member(Json_Root(modpack_info), "locked"), 0);
        }
    }
    /* The player's own mod settings aside before the pack writes any. */
    if (!normal_settings_restore(name) && normal_settings_save(name)) {
        snprintf(modpack_problem, sizeof(modpack_problem),
                 "The modpack %s: your own mod settings could not be saved aside, so the normal mods were loaded.",
                 name);
        fprintf(stderr, "memories-pc: %s\n", modpack_problem);
        Json_Free(modpack_info);
        modpack_info = NULL;
        modpack_locked = 0;
        return 0;
    }
    modpack_settings(out);
    snprintf(modpack_launched, sizeof(modpack_launched), "%s", name);
    return 1;
}

int Mods_InstallDirectory(char *out, size_t size)
{
    const char *named = getenv("MEMORIES_MODS_DIR");
    if (named && *named) {
        if ((size_t)snprintf(out, size, "%s", named) >= size) return -1;
    } else if (Paths_User(out, size, "mods")) {
        return -1;
    }
    return Paths_MakeDirs(out);
}

/* A mod folder that came while the game runs (Import mod..., import.h).
 * Never put in place before: borrowed strings live until exit, so an old
 * manifest it replaces stays allocated. */
static Mod *at(int index);
static int untouched(const Mod *mod)
{
    return !mod->active && !mod->initialized && !mod->data_prepared && !mod->runtime_options && !mod->sequence &&
           !mod->object.image && !mod->object.native_handle && !mod->lua;
}
int Mods_InUse(int index) { return at(index) && !untouched(&mods[index]); }
int Mods_Discover(const char *directory, int *later)
{
    Mod candidate;
    char error[160], key[256];
    int index;
    *later = 0;
    if (!read_manifest(&candidate, directory, "installed")) return -1;
    index = by_id(candidate.id);
    if (index < 0) {
        if (mod_count >= MODS_MAX) {
            Json_Free(candidate.manifest);
            fprintf(stderr, "memories-pc: more than %d mods; %s was skipped\n", MODS_MAX, candidate.id);
            return -1;
        }
        /* New: off until the player turns it on, at this launch and the next. */
        candidate.enabled = 0;
        if (setting_key(key, sizeof(key), candidate.id, NULL)) Settings_SetNamed(key, 0);
        index = mod_count++;
        mods[index] = candidate;
    } else if (untouched(&mods[index])) {
        /* The player's choice is the setting, which read_manifest read. */
        mods[index] = candidate;
    } else {
        /* In place (or once was): its object, data and pictures are the old
         * files' until the game starts again, so a change to it waits for
         * that launch too. */
        Json_Free(candidate.manifest);
        mods[index].restart = 1;
        note(&mods[index], "its files were replaced: the new ones are used from the next launch");
        *later = 1;
        Mods_OverlapsForget();
        return index;
    }
    if (!Mods_CheckManifest(index, error, sizeof(error))) { mods[index].broken = 1; note(&mods[index], "%s", error); }
    Mods_OverlapsForget();
    say("%s: found in %s", mods[index].id, directory);
    return index;
}

int Mods_Forget(int index)
{
    char key[256];
    if (!at(index) || !untouched(&mods[index])) return -1;
    /* Off, in the settings too: a mod with this id imported later starts
     * off, as any new one does. Its order and option values stay, so an
     * updated version comes back with the player's choices. The slot stays
     * (events and state are keyed by index); the list leaves it out. */
    if (setting_key(key, sizeof(key), mods[index].id, NULL)) Settings_SetNamed(key, 0);
    mods[index].enabled = 0;
    mods[index].failed = 0;
    mods[index].broken = 1;
    mods[index].removed = 1;
    mods[index].status[0] = '\0';
    mods[index].warnings[0] = '\0';
    Mods_OverlapsForget();
    say("%s: removed", mods[index].id);
    return 0;
}
int Mods_Removed(int index) { return at(index) && mods[index].removed; }

/* --- a replay's mod set (recorder.c; notes/replays.md, Mods) ----------------
 *
 * A replay plays with the mods it was made with. What it says is registered before the mods are read
 * (Recorder_Prepare: the ids, their hashes and kinds, the options), and what an installed mod does about it is
 * decided here, when Mods_Load reads its manifest: a rule, replay_choice, and not a list, because whether a mod
 * is look-only (Mods_LookOnly) is known only once it is parsed, and the mods that are installed are not known
 * before. The mods the replay names are on; the others are off, except a look-only mod, which a replay from
 * boot leaves as the player has it. Never undone: the process that played a replay keeps its mods until it
 * ends (a settings reload runs Mods_Load again, and the rule says the same). */
typedef struct {
    char id[ID_MAX];
    unsigned hash;
    int has_hash;       /* an older file names the mods, with no hash */
    int look;           /* recorded as look-only: listed, not compared on a play from boot */
    int pictures;       /* recorded as a texture pack or named images (`F mod-pictures:`): they move the frames' hashes */
    char version[64];
    char target[24];    /* the target its code fingerprint is of, "" for a mod with no code or an older file */
    unsigned code;
} ReplayMod;
typedef struct {
    char key[256];   /* the settings' own limit (settings.c, MAX_KEY) */
    int value;
} ReplayOption;
#define REPLAY_OPTIONS_MAX 4096
static ReplayMod replay_mods[MODS_MAX];
static ReplayOption replay_options[REPLAY_OPTIONS_MAX];
static int replay_count, replay_held, replay_from_here, replay_changed, replay_option_count, replay_over,
    replay_dropped;   /* entries of the file the bounds left out */

void Mods_ReplayBegin(int from_here)
{
    replay_held = 1;
    replay_over = 0;
    replay_from_here = from_here != 0;
    replay_count = replay_dropped = 0;
}

void Mods_ReplayOver(void) { replay_over = replay_held; }
void Mods_ReplayPlaysAgain(void) { replay_over = 0; }

const char *Mods_ReplayLockMessage(void)
{
    return replay_over ? "Mods cannot change after a replay: restart the game first (File > Stop replay)"
                       : "Mods cannot change while a replay plays: File > Stop replay first";
}

int Mods_ReplayAdd(const char *id, unsigned hash, int has_hash, int look, const char *version, const char *code_target,
                   unsigned code_hash)
{
    ReplayMod *entry;
    int i;
    if (!replay_held) return -1;
    if (replay_count >= MODS_MAX || !id || !*id || strlen(id) >= ID_MAX ||
        strspn(id, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(id)) {
        replay_dropped++;   /* a mod's id is letters, digits, - and _: nothing a file makes up goes into a line or a key */
        return -1;
    }
    for (i = 0; i < replay_count; i++) {
        if (!strcmp(replay_mods[i].id, id)) return -1;   /* a file that repeats an id: the first says it */
    }
    entry = &replay_mods[replay_count++];
    memset(entry, 0, sizeof(*entry));
    copy_text(entry->id, sizeof(entry->id), id);
    entry->hash = hash;
    entry->has_hash = has_hash;
    entry->look = look != 0;
    copy_text(entry->version, sizeof(entry->version), version ? version : "");
    if (code_target && *code_target && strlen(code_target) < sizeof(entry->target) &&
        strspn(code_target, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == strlen(code_target)) {
        copy_text(entry->target, sizeof(entry->target), code_target);
        entry->code = code_hash;
    }
    /* The player's options of a mod the replay holds are not seen (a key the replay lacks reads as not set), and
     * the mod's own writes during the play stay in the replay's copy (settings.h). A look-only mod of a play
     * from boot stays the player's own. */
    if (!entry->look || replay_from_here) {
        char prefix[ID_MAX + 8], key[ID_MAX + 8];
        snprintf(prefix, sizeof(prefix), "mod.%s.", id);
        Settings_OverrideNamedPrefix(prefix);
        snprintf(key, sizeof(key), "mod.%s", id);
        Settings_OverrideNamed(key, 1);
    }
    return 0;
}

/* One of the replay's mod options (`mod.<id>.<key>` or `mod.<id>.order`), when its mod is one the replay holds. */
int Mods_ReplaySetting(const char *key, int value)
{
    int i;
    if (!key || strncmp(key, "mod.", 4)) return 0;
    if (strlen(key) >= sizeof(replay_options[0].key) || replay_option_count >= REPLAY_OPTIONS_MAX) {
        replay_dropped++;
        return 0;
    }
    for (i = 0; i < replay_count; i++) {
        size_t length = strlen(replay_mods[i].id);
        int j;
        if (strncmp(key + 4, replay_mods[i].id, length) || key[4 + length] != '.') continue;
        if (replay_mods[i].look && !replay_from_here) return 0;
        for (j = 0; j < replay_option_count; j++)
            if (!strcmp(replay_options[j].key, key)) return 0;   /* the first of a repeated key stands */
        if (!Settings_OverrideNamed(key, value)) {
            replay_dropped++;   /* the settings' overlay is full */
            return 0;
        }
        snprintf(replay_options[replay_option_count].key, sizeof(replay_options[0].key), "%s", key);
        replay_options[replay_option_count++].value = value;
        return 1;
    }
    return 0;
}

/* The recording said (`F mod-pictures:`) that this mod it names is a texture pack or has named images. */
void Mods_ReplayPictures(const char *id)
{
    int i;
    for (i = 0; replay_held && id && i < replay_count; i++)
        if (!strcmp(replay_mods[i].id, id)) replay_mods[i].pictures = 1;
}

/* The file's options of an installed mod, once its manifest is read: one its declaration does not allow (the range,
 * the choices) is played as the recording had it and said on stderr: the game that was recorded ran with it
 * (Mods_Setting does not check a stored value either: a hand-edited settings.txt can hold anything, and a code mod
 * copes with it), so any other value would be another game. An int that declares no range is not checked. */
static void replay_check_options(int index)
{
    char prefix[ID_MAX + 8];
    int i;
    snprintf(prefix, sizeof(prefix), "mod.%s.", mods[index].id);
    for (i = 0; i < replay_option_count; i++) {
        const char *suffix;
        int j, count = Mods_OptionCount(index);
        if (strncmp(replay_options[i].key, prefix, strlen(prefix))) continue;
        suffix = replay_options[i].key + strlen(prefix);
        for (j = 0; j < count; j++) {
            const JsonValue *spec = Mods_Option(index, j);
            if (strcmp(suffix, Json_String(Json_Member(spec, "key"), ""))) continue;
            {
                const char *type = Json_String(Json_Member(spec, "type"), "int");
                int declared = strcmp(type, "int") || Json_Member(spec, "min") || Json_Member(spec, "max");
                if (declared && !Mods_OptionValid(index, j, replay_options[i].value))
                    fprintf(stderr, "memories-pc: replay: mod %s: the option %s was %d, which its manifest does not allow; "
                                    "played as recorded\n", mods[index].id, suffix, replay_options[i].value);
            }
            break;
        }
    }
}

/* --- mods that do not fit (mod_budget.h) ---------------------------------- *
 *
 * A refused mod is off for the run and says why, but it is not a failed one: its
 * setting stays on for the day the refusal lapses, it stops no other change from being
 * applied, and turning it on again in the window is asking to try again. */

static int (*restart_game)(void);
static unsigned running_build;
static int refused_in_place;   /* Mods_RefuseApplying went on without the mod, no restart */

void Mods_SetRestart(int (*restart)(void), unsigned build)
{
    restart_game = restart;
    running_build = build;
}

static int refused_file(char *path, size_t size)
{
    return !Paths_User(path, size, "refused-mods.txt");
}

static void refuse(Mod *mod, const char *why)
{
    mod->refused = 1;
    mod->restart = 1;   /* whatever turns it on again goes through a start */
    copy_text(mod->refusal, sizeof(mod->refusal), why);
    note(mod, "%s", why);
}

/* What an earlier start could not apply. */
static void refuse_listed(void)
{
    char path[PATH_MAX_], why[512];
    if (!refused_file(path, sizeof(path))) return;
    for (int i = 0; i < mod_count; i++)
        if (ModBudget_Refused(path, mods[i].id, mods[i].file_size, mods[i].file_time, running_build, why, sizeof(why)))
            refuse(&mods[i], why);
}

/* In load order, so that what loads first gets in. */
static void keep_to_budget(int *enabled, const int *order, int count)
{
    long long left = ModBudget_Bytes();
    char error[160], why[160];
    for (int i = 0; i < count; i++) {
        Mod *mod = &mods[order[i]];
        long long need = ModBudget_Need(mod->file_size);
        if (!enabled[order[i]] || mod->broken) continue;
        /* It may need one just refused: nothing is set aside for what will not load. */
        if (!Mods_Compatible(order[i], enabled, error, sizeof(error))) continue;
        if (need > left) {
            enabled[order[i]] = 0;
            mod->enabled = 0;
            snprintf(why, sizeof(why), "too big for this device's memory: it needs about %lld MB and %lld MB are left for mods",
                     need >> 20, left >> 20);
            refuse(mod, why);
            continue;
        }
        left -= need;
    }
}

/* A mod that needs a refused one is off with it for the run, its setting left alone:
 * ticked, it would stop every other change from being applied. Only for that reason:
 * a mod that lacks anything else stays as it was. */
static void off_with_refused(void)
{
    int wanted[MODS_MAX], with_refused[MODS_MAX], changed = 1;
    char error[160];
    while (changed) {
        changed = 0;
        for (int i = 0; i < mod_count; i++) {
            wanted[i] = mods[i].enabled;
            with_refused[i] = mods[i].enabled || mods[i].refused;
        }
        for (int i = 0; i < mod_count; i++) {
            if (!wanted[i] || Mods_Compatible(i, wanted, error, sizeof(error)) ||
                !Mods_Compatible(i, with_refused, error, sizeof(error)))
                continue;
            Mods_Compatible(i, wanted, error, sizeof(error));
            if (mods[i].active) activate(i, 0);
            mods[i].enabled = 0;
            mods[i].refused = 1;
            copy_text(mods[i].refusal, sizeof(mods[i].refusal), error);
            note(&mods[i], "%s", error);
            changed = 1;
        }
    }
}

int Mods_ReplayPosition(int index)
{
    int i;
    if (order_as_played && index >= 0 && index < mod_count)
        return mods[index].sequence > INT_MAX ? INT_MAX : (int)mods[index].sequence;
    if (replay_held && index >= 0 && index < mod_count)
        for (i = 0; i < replay_count; i++)
            if (!strcmp(replay_mods[i].id, mods[index].id)) return i;
    return INT_MAX;
}

const char *Mods_CodeTarget(void) { return OBJECT_LOADER_TARGET; }

int Mods_ReplayHeld(void) { return replay_held; }
int Mods_ReplayChanged(void) { return replay_changed; }

/* What a replay says about an installed mod: -1 nothing (the player's own choice stands), else on or off. */
static int replay_choice(int index)
{
    int i, look;
    if (!replay_held) return -1;
    look = Mods_LookOnly(index);
    for (i = 0; i < replay_count; i++) {
        if (strcmp(replay_mods[i].id, mods[index].id)) continue;
        return replay_mods[i].look && look && !replay_from_here ? -1 : 1;
    }
    return look && !replay_from_here ? -1 : 0;
}

/* The player's own choice of a mod, as Mods_Load would read it without a replay (an environment variable
 * aside). */
static int replay_viewers_choice(int index)
{
    char key[256];
    if (modpack_launched[0]) {
        if (modpack_locked) return 1;
        return setting_key(key, sizeof(key), mods[index].id, NULL) ? Settings_GetStoredNamed(key, 1) : 1;
    }
    return setting_key(key, sizeof(key), mods[index].id, NULL)
        ? Settings_GetStoredNamed(key, mods[index].default_enabled) : mods[index].default_enabled;
}

/* How this game differs from what the replay was made with, a line a difference, one per mod, '\n' between:
 * a mod it names that is not installed, did not start, or is another version; a mod that is on and the replay
 * does not name. A look-only mod is not compared on a play from boot. Returns how many; a line that does not
 * fit in `size` is left out whole. Called once the mods are loaded. */
int Mods_ReplayDifferences(char *out, size_t size)
{
    int i, count = 0, previous;
    size_t used = 0;
    if (out && size) out[0] = '\0';
    if (replay_held && replay_dropped) {
        char line[160];
        snprintf(line, sizeof(line), "%d entries of the file were left out (too many, too long, or not a mod's id)",
                 replay_dropped);
        count++;
        if (out && size && strlen(line) + 2 <= size) {
            snprintf(out, size, "%s", line);
            used = strlen(line);
        }
    }
    for (i = 0; replay_held && i < replay_count + mod_count; i++) {
        char line[400];
        int mod, named = i < replay_count;
        const ReplayMod *entry = named ? &replay_mods[i] : NULL;
        line[0] = '\0';
        if (named) {
            mod = by_id(entry->id);
            if (mod < 0) {
                if (entry->look && !replay_from_here) continue;   /* not compared from boot */
                snprintf(line, sizeof(line), "mod %s %s: recorded, not installed here", entry->id, entry->version);
            } else if (entry->look && !replay_from_here && (Mods_LookOnly(mod) || mods[mod].broken)) {
                continue;   /* a look-only mod is not compared from boot, and one that does not load is not here */
            } else if (!mods[mod].active && mods[mod].refused) {
                /* Too big for this device, or it needs one that is (mod_budget.h): not a mod that waits. */
                snprintf(line, sizeof(line), "mod %s %s: recorded, here it is refused: %s", entry->id, entry->version,
                         mods[mod].refusal[0] ? mods[mod].refusal : "not enough memory");
            } else if (!mods[mod].active) {
                snprintf(line, sizeof(line), "mod %s %s: recorded, here it is %s", entry->id, entry->version,
                         mods[mod].broken || mods[mod].failed ? "not working"
                         : mods[mod].restart ? "waiting for a restart" : "off");
            } else if (entry->has_hash && Mods_ReplayHash(mod) != entry->hash) {
                snprintf(line, sizeof(line), "mod %s: recorded %08x %s, here %08x %s", entry->id, entry->hash,
                         entry->version, Mods_ReplayHash(mod), Mods_Metadata(mod, "version"));
            } else if (entry->target[0] && !strcmp(entry->target, Mods_CodeTarget()) && Mods_CodeHash(mod) != entry->code) {
                snprintf(line, sizeof(line), "mod %s %s: its code is not the recorded one (%08x, here %08x)", entry->id,
                         entry->version, entry->code, Mods_CodeHash(mod));
            }
        } else {
            int j;
            mod = i - replay_count;
            if (!mods[mod].active || (Mods_LookOnly(mod) && !replay_from_here)) continue;
            for (j = 0; j < replay_count && strcmp(replay_mods[j].id, mods[mod].id); j++) {}
            if (j == replay_count) snprintf(line, sizeof(line), "mod %s: on here, not in the recording", mods[mod].id);
        }
        if (!line[0]) continue;
        count++;
        if (out && size) {
            size_t length = strlen(line);
            if (used + length + 2 <= size) {
                snprintf(out + used, size - used, "%s%s", used ? "\n" : "", line);
                used += length + (used ? 1 : 0);
            }
        }
    }
    /* The order the mods were put in place: the replay's, whatever the folders' order here. */
    for (i = 0, previous = -1; replay_held && i < replay_count; i++) {
        int mod = by_id(replay_mods[i].id);
        char line[200];
        if (mod < 0 || !mods[mod].active || replay_mods[i].look) continue;
        if (previous >= 0 && mods[mod].sequence < mods[previous].sequence) {
            snprintf(line, sizeof(line), "mods loaded in another order: %s before %s, recorded the other way round",
                     mods[mod].id, mods[previous].id);
            count++;
            if (out && size && used + strlen(line) + 2 <= size) {
                snprintf(out + used, size - used, "%s%s", used ? "\n" : "", line);
                used += strlen(line) + (used ? 1 : 0);
            }
        }
        previous = mod;
    }
    return count;
}

/* Whether the mod paints over the game's pictures: its manifest names `textures` or `assets` (a texture pack, named
 * images). What they change is in the frames' hashes for the whole play, whatever the game computes. */
int Mods_HasPictures(int index)
{
    const JsonValue *root;
    const Mod *mod = at(index);
    if (!mod || !mod->manifest) return 0;
    root = Json_Root(mod->manifest);
    return root && Json_TypeOf(root) == JSON_OBJECT && (Json_Member(root, "textures") || Json_Member(root, "assets"));
}

/* Once the mods are loaded: whether this game's texture packs and named images are not the recording's, which
 * moves the hash of every frame it paints over (the out-of-step check compares none then: recorder.c). 1 with the
 * ids of the mods, a space apart, in `out` (cut whole when it does not fit); else 0. A mod the recording names as
 * one (`F mod-pictures:`) that is not here, or not on, or another hash; a mod of this kind that is on here and not in the
 * recording. A mod that is not here and a file that does not say (from before the line): not known, so not this. */
int Mods_ReplayPicturesDiffer(char *out, size_t size)
{
    int i, count = 0;
    size_t used = 0;
    if (out && size) out[0] = '\0';
    for (i = 0; replay_held && i < replay_count + mod_count; i++) {
        int mod, differs = 0;
        if (i < replay_count) {
            const ReplayMod *entry = &replay_mods[i];
            mod = by_id(entry->id);
            if (mod < 0 || mods[mod].broken) differs = entry->pictures;
            else if (!entry->pictures && !Mods_HasPictures(mod)) continue;
            else if (!mods[mod].active) differs = 1;
            else if (entry->has_hash && Mods_ReplayHash(mod) != entry->hash) differs = 1;
        } else {
            int j;
            mod = i - replay_count;
            if (!mods[mod].active || !Mods_HasPictures(mod)) continue;
            for (j = 0; j < replay_count && strcmp(replay_mods[j].id, mods[mod].id); j++) {}
            differs = j == replay_count;
        }
        if (differs) {
            const char *id = i < replay_count ? replay_mods[i].id : mods[mod].id;
            size_t length = strlen(id);
            count++;
            if (out && size && used + length + 2 <= size) {
                snprintf(out + used, size - used, "%s%s", used ? " " : "", id);
                used += length + (used ? 1 : 0);
            }
        }
    }
    return count != 0;
}

/* Whether this mod changes nothing a replay's frames show, so that a replay made without it plays the same: no
 * code, no data, no roster, nothing but metadata and `audio` (the replaced sound is mixed over the game's own,
 * which keeps running underneath: replace.h). Not `textures` and not `assets`, which `allowed` leaves out: they
 * count by their frames. A texture pack's colours are what the software GPU draws into VRAM (soft_gpu.c samples
 * the pack's shadow for a replaced texel), and VRAM is hashed whole: the repo's x64-gate-textures duel replay,
 * played with and without the pack, has 3114 of 4580 frame hashes apart. A StoreImage of a drawn area would carry
 * those colours on into guest RAM; that replay shows none, its RAM the same with and without the pack at every
 * checkpoint (player_replay_test.py, textures_do_not_reach_guest_ram; the 15 bytes once found apart at
 * 0x801E006C are attributed to host stack bytes in the sound driver's request words, sound.h SD_COMMAND_CLEAR).
 * Whether a pack should then be look-only is open. `assets` go through the same code (TexturePack_LoadAssets).
 * An unknown key counts too: a needless "different mods" costs less than a silent divergence. */
int Mods_LookOnly(int index)
{
    static const char *const allowed[] = {"id", "name", "version", "author", "description", "api", "min_api", "restart",
                                          "enabled", "legacy_setting", "replay_data", "settings", "audio"};
    static const char *const folders[] = {"duelists", "decks", "drops", "portraits"};
    const JsonValue *root, *member;
    const Mod *mod = at(index);
    size_t i, k;
    if (!mod || !mod->manifest || Mods_HasCode(index) || mod->fusions.found || mod->fusions.filled ||
        mod->cards.found || mod->cards.filled)
        return 0;
    root = Json_Root(mod->manifest);
    if (!root || Json_TypeOf(root) != JSON_OBJECT) return 0;
    for (member = Json_At(root, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member);
        for (k = 0; k < sizeof(allowed) / sizeof(allowed[0]); k++) if (name && !strcmp(name, allowed[k])) break;
        if (k == sizeof(allowed) / sizeof(allowed[0])) return 0;
    }
    /* A roster is four folders beside the manifest, with no key at all (read_manifest). */
    for (i = 0; i < sizeof(folders) / sizeof(folders[0]); i++) {
        char folder[PATH_MAX_];
        if (snprintf(folder, sizeof(folder), "%s/%s", mod->directory, folders[i]) < (int)sizeof(folder) &&
            !access(folder, R_OK))
            return 0;
    }
    return 1;
}

/* A hash of what this mod puts on the disc, from what its own files hold (the disc regions' and the models'
 * content, the patches' bytes): nothing that depends on the other mods, such as where a region lands. Made when
 * the files were mapped; nothing is read here. */
unsigned Mods_DataHash(int index)
{
    unsigned hash = 2166136261u;
    int i;
    for (i = 0; i < region_count; i++) {
        if (regions[i].mod != index) continue;
        hash = hash_bytes(hash, &regions[i].hash, sizeof(regions[i].hash));
        hash = hash_bytes(hash, &regions[i].sectors, sizeof(regions[i].sectors));
    }
    for (i = 0; i < patch_count; i++) {
        if (patches[i].mod != index) continue;
        hash = hash_bytes(hash, &patches[i].offset, sizeof(patches[i].offset));
        hash = hash_bytes(hash, patches[i].bytes, (size_t)patches[i].length);
    }
    for (i = 0; i < model_count; i++) {
        if (models[i].mod != index) continue;
        hash = hash_bytes(hash, &models[i].hash, sizeof(models[i].hash));
        hash = hash_bytes(hash, &models[i].size, sizeof(models[i].size));
        hash = hash_bytes(hash, &models[i].geometry, sizeof(models[i].geometry));
        hash = hash_bytes(hash, &models[i].pages, sizeof(models[i].pages));
    }
    return hash;
}
void Mods_RefuseApplying(const char *id, const char *why)
{
    int index = by_id(id);
    char path[PATH_MAX_], text[512];
    if (index < 0) return;
    say("%s: refused: %s", id, why);
    snprintf(text, sizeof(text), "%s: turn it on to try again", why);
    /* Never while a replay is held: Recorder_Prepare has taken the request to play it, so a
     * restart would come up without the play. It goes on without the mod, and the replay's
     * differences say so (Mods_ReplayDifferences). Nor is the refusal written down then: the
     * replay's mods are not the player's, and refused-mods.txt would leave the mod out of the
     * player's own starts until it is turned on again. A recording from boot runs the player's
     * own mods, so it writes the line (the restart that records again leaves the mod out). */
    if (!replay_held && refused_file(path, sizeof(path)) &&
        ModBudget_Refuse(path, id, mods[index].file_size, mods[index].file_time, running_build, text) &&
        restart_game && !ModBudget_Restarted(path) && ModBudget_SetRestarted(path, 1) && ModBudget_Restarted(path))
        restart_game();
    /* No restart: no room to say so, this is the start after one, a replay plays, or the restart
     * did not happen. On without it; main.c asks Mods_RefusedInPlace once the cards are built. */
    refused_in_place++;
    activate(index, 0);
    mods[index].enabled = 0;
    refuse(&mods[index], text);
    off_with_refused();
}

void Mods_Applied(void)
{
    char path[PATH_MAX_];
    if (refused_file(path, sizeof(path))) ModBudget_SetRestarted(path, 0);
}

int Mods_Refused(int index) { return at(index) && mods[index].refused; }
int Mods_RefusedInPlace(void) { return refused_in_place; }

/* The player's own word on a mod: a stored choice (0 included), or a variable for this run. */
static int choice_made(int index)
{
    char key[256];
    if (environment_choice(mods[index].id, 0) == environment_choice(mods[index].id, 1)) return 1;
    return setting_key(key, sizeof(key), mods[index].id, NULL) &&
           (Settings_GetNamed(key, INT_MIN) != INT_MIN || Settings_GetNamed(key, INT_MAX) != INT_MAX);
}

/* The key that the mod reads in the others' manifests, "" none. */
static const char *on_for(int index) { return Json_String(Json_Member(Json_Root(mods[index].manifest), "on_for"), ""); }

/* A mod whose manifest says `"on_for": "<key>"` is there to read that key of the other mods' manifests: it is on where one of
 * them has it, unless the player chose. That is no choice of the player's, so it is not stored, and its `on_for_others` setting
 * says so for this run, as one of the replay's (Settings_OverrideNamed): a recording holds it, and a play has it from there.
 * A modpack has all its mods on, which is no choice of the player's either: one with a mod that has the key says what it is for. */
static void turn_on_for_others(int *enabled)
{
    int i, j;
    const int pack = modpack_launched[0] != '\0';
    if (replay_held) return;
    for (i = 0; i < mod_count; i++) {
        const char *wanted = on_for(i);
        char mark[256];
        int others = 0, was;
        if (!*wanted || !setting_key(mark, sizeof(mark), mods[i].id, MODS_ON_FOR_OTHERS)) continue;
        /* In the file only where tools/pc/replay.py wrote one for a play, with the mod on: as the recording had it. */
        if (Settings_GetStoredNamed(mark, 0)) continue;
        was = Settings_GetNamed(mark, 0);
        for (j = 0; j < mod_count && !others; j++) {
            const JsonValue *value = j != i && (enabled[j] || pack) && !mods[j].broken ? Json_Member(Mods_LiveManifest(j), wanted) : NULL;
            others = value && Json_Count(value) > 0;
        }
        if ((pack ? !enabled[i] : enabled[i] && !was) || mods[i].refused || mods[i].broken || choice_made(i)) others = -1;   /* not ours to say */
        if (others > 0) {
            if (!Settings_OverrideNamed(mark, 1)) continue;   /* it could not be told from the player's choice */
            enabled[i] = mods[i].enabled = 1;
            say("%s is on for the mods with \"%s\"", mods[i].id, wanted);
        } else if (was) {
            Settings_RemoveNamed(mark);
            if (!others && !pack) enabled[i] = mods[i].enabled = 0;
        }
    }
}

void Mods_OnForRefresh(void)
{
    int enabled[MODS_MAX], i;
    char error[256];
    if (shut_down || replay_held) return;
    for (i = 0; i < mod_count; i++) enabled[i] = mods[i].active;
    turn_on_for_others(enabled);
    for (i = 0; i < mod_count; i++) {
        if (enabled[i] == mods[i].active || mods[i].restart) continue;
        if (enabled[i] && !Mods_Compatible(i, enabled, error, sizeof(error))) {
            note(&mods[i], "%s", error);
            continue;
        }
        activate(i, enabled[i]);
    }
}

void Mods_Load(void)
{
    const char *all = getenv("MEMORIES_MODS");
    char path[PATH_MAX_];
    int i, enabled[MODS_MAX], order[MODS_MAX], count, first = !scanned, forced;
    char error[160];
    replay_changed = 0;
    Mods_HoldModuleNotes(1);   /* the module notes once every mod has started (refresh_module_notes) */
    if (!scanned) {
        const char *named = getenv("MEMORIES_MODS_DIR");
        scanned = 1;
        if (named && *named) {
            normal_settings_restore(NULL);
            scan(named, "installed");
            scan_folder(1);
        } else if (modpack_folder(path, sizeof(path))) {
            /* A modpack: its mods alone (the Modpack tab; which are on: below). */
            scan(path, "installed");
            say("modpack %s: %s", modpack_launched, path);
        } else {
            normal_settings_restore(NULL);   /* before a mod's setting is read */
            if (!Paths_Program(path, sizeof(path), "mods")) scan(path, "shipped");
            scan_folder(0);
            if (!Paths_User(path, sizeof(path), "mods")) scan(path, "installed");
        }
        for (i = 0; i < mod_count; i++) {
            Loading_Step("Checking mods", (unsigned)i, (unsigned)mod_count);
            if (!Mods_CheckManifest(i, error, sizeof(error))) { mods[i].broken = 1; note(&mods[i], "%s", error); }
        }
        refuse_listed();
        say("%d mods found", mod_count);
    }
    for (i = 0; i < mod_count; i++) {
        /* The settings are the choice, here and after a settings reload.
         * A mod that wants a restart is still put in place at startup: it
         * is only a live change it cannot take. */
        char key[256];
        int want;
        want = mods[i].enabled;
        if (modpack_launched[0]) {
            /* A locked pack's mods are all on, at every launch; an unlocked
             * one's at its first launch, written down (a mod.<id> 0 from the
             * normal settings would else turn it off at the second), and
             * after that as the player left them, on by default. One with
             * "on_for" has nothing written down: that would be the player's
             * own word, and it is the pack's (turn_on_for_others). */
            if (modpack_locked || (first && modpack_first)) {
                want = 1;
                if (setting_key(key, sizeof(key), mods[i].id, NULL)) {
                    if (*on_for(i)) Settings_RemoveNamed(key);
                    else Settings_SetStoredNamed(key, 1);
                }
            } else if (setting_key(key, sizeof(key), mods[i].id, NULL))
                want = Settings_GetNamed(key, 1);
        } else if (setting_key(key, sizeof(key), mods[i].id, NULL)) want = Settings_GetNamed(key, want);
        /* A replay playing (Mods_ReplayBegin) says which mods are on, the mods it names and those it does not:
         * decided here, per mod, once its manifest is read, because whether a mod is look-only is known only
         * then. A modpack's own choice and the saved setting are what it is compared with. */
        if ((forced = replay_choice(i)) >= 0) {
            if (forced != (environment_choice(mods[i].id, replay_viewers_choice(i)) != 0)) replay_changed++;
            want = forced;
            if (setting_key(key, sizeof(key), mods[i].id, NULL)) Settings_OverrideNamed(key, forced);
            if ((environment_choice(mods[i].id, want) != 0) != want)
                fprintf(stderr, "memories-pc: replay: the variable MEMORIES_MOD_%s beats the replay's choice for it\n",
                        mods[i].id);
        }
        want = environment_choice(mods[i].id, want) != 0;
        if (all && (!strcmp(all, "0") || !strcmp(all, "off"))) want = 0;
        if (mods[i].refused) want = 0;
        if (replay_held && want && !Mods_LookOnly(i)) {
            /* Whatever turned it on (the replay's list, a file that called it look-only, a variable): while a replay
             * is held its options are the replay's and what it writes stays there, never the player's stored ones.
             * A look-only mod has no code to write, and keeps the player's options. */
            char prefix[ID_MAX + 8];
            snprintf(prefix, sizeof(prefix), "mod.%s.", mods[i].id);
            Settings_OverrideNamedPrefix(prefix);
            replay_check_options(i);
        }
        mods[i].enabled = want;
        enabled[i] = want;
    }
    if (first && modpack_first) {
        /* What the pack's first launch wrote is kept before the marker says
         * it was: a launch that never saves would else lose it. */
        FILE *marker;
        if (Settings_Save() && (marker = fopen(modpack_marker, "wb"))) fclose(marker);
    }
    turn_on_for_others(enabled);
    for (i = 0; i < mod_count; i++) if (enabled[i] && !Mods_Compatible(i, enabled, error, sizeof(error))) {
        note(&mods[i], "%s", error); enabled[i] = 0;
    }
    count = Mods_Order(enabled, order, error, sizeof(error));
    if (count < 0) {
        /* Only the mods in the cycle, or waiting on it, stay off. */
        int placed[MODS_MAX] = {0};
        for (count = 0; order[count] >= 0; count++) placed[order[count]] = 1;
        for (i = 0; i < mod_count; i++) if (enabled[i] && !placed[i]) { note(&mods[i], "%s", error); enabled[i] = 0; }
    }
    if (first) {
        keep_to_budget(enabled, order, count);
        off_with_refused();
        for (i = 0; i < mod_count; i++) if (mods[i].refused) enabled[i] = 0;
    }
    if (first) {
        preparing_data = 1;
        for (i = 0; i < count; i++) {
            int current = order[i];
            if (!enabled[current] || mods[current].broken) continue;
            Loading_Step("Preparing mods", (unsigned)i, (unsigned)count);
            if (!apply_overrides(&mods[current], current)) mods[current].failed = 1;
            else mods[current].data_prepared = 1;
            Loading_Step("Preparing mods", (unsigned)i + 1, (unsigned)count);
        }
        preparing_data = 0;
        for (;;) {
            int changed = 0;
            while (!validate_disc_patches()) changed = 1;
            /* Failed preparations and their dependents cannot contribute data. */
            for (i = 0; i < count; i++) {
                int current = order[i];
                if (!enabled[current]) continue;
                if (mods[current].failed || mods[current].broken) enabled[current] = 0;
                if (enabled[current] && !Mods_Compatible(current, enabled, error, sizeof(error))) {
                    note(&mods[current], "%s", error);
                    mods[current].failed = 1;
                    enabled[current] = 0;
                }
                if (!enabled[current]) { drop_overrides(current); changed = 1; }
            }
            if (!changed) break;
        }
        disc_layout_frozen = 1;
    }
    /* After the first load (a settings reload) a mod that wants a restart is
     * only recorded, as Mods_SetEnabled does, and a live one that requires
     * it waits for the same restart. */
    {   /* Applied last, removed first (as Mods_Apply does). */
        int newest[MODS_MAX], j;
        for (i = 0; i < mod_count; i++) {
            for (j = i; j > 0 && mods[newest[j - 1]].sequence < mods[i].sequence; j--) newest[j] = newest[j - 1];
            newest[j] = i;
        }
        for (j = 0; j < mod_count; j++) {
            i = newest[j];
            if (!enabled[i] && (first || !mods[i].restart)) activate(i, 0);
        }
    }
    for (i = 0; i < count; i++) {
        int current = order[i], j, active[MODS_MAX];
        if (!enabled[current] || (first && mods[current].failed)) continue;
        if (!first && mods[current].restart) continue;
        if (!first && !mods[current].active && (j = Mods_WaitsForRestart(current, enabled)) >= 0) {
            note(&mods[current], "waits for a restart: %s, which it requires, is applied at the next launch", mods[j].name);
            continue;
        }
        Loading_Step("Starting mods", (unsigned)i, (unsigned)count);
        for (j = 0; j < mod_count; j++) active[j] = mods[j].active;
        active[current] = 1;
        if (!Mods_Compatible(current, active, error, sizeof(error))) {
            note(&mods[current], "%s", error); drop_overrides(current); continue;
        }
        activate(current, 1);
    }
    /* A code/texture initializer can still fail after data preparation.
     * Recheck tail patches and dependencies against the surviving files. */
    for (;;) {
        int changed = 0, active[MODS_MAX];
        while (!validate_disc_patches()) changed = 1;
        for (i = 0; i < mod_count; i++) active[i] = mods[i].active;
        for (i = 0; i < count; i++) {
            int current = order[i];
            if (active[current] && !Mods_Compatible(current, active, error, sizeof(error))) {
                note(&mods[current], "%s", error);
                activate(current, 0);
                mods[current].failed = 1;
                active[current] = 0;
                changed = 1;
            }
        }
        if (!changed) break;
    }
    /* What the startup-only readers (rule tables, translation) see: the mods
     * active once the game has started, in load order. A settings reload
     * leaves it alone, as those readers do not run again. */
    if (first) {
        loaded_count = 0;
        for (i = 0; i < count; i++) if (mods[order[i]].active) loaded[loaded_count++] = order[i];
    }
    Mods_HoldModuleNotes(0);
}

int Mods_LoadedCount(void) { return loaded_count; }
int Mods_Loaded(int index) { return index >= 0 && index < loaded_count ? loaded[index] : -1; }

void Mods_Shutdown(void)
{
    static unsigned shutdowns;
    const unsigned before = shutdowns;
    int i;
    /* Every mod's event callbacks go before any shutdown hook runs, and the
     * frame and reset hooks stop: the process is on its way out, and a hook
     * may free what the callbacks use. The caller stops the clock first. */
    for (i = 0; i < mod_count; i++) lua_stop_script(i); /* before that: with the game's own exit a script is turned off too */
    if (shutdowns != before) return; /* a stop() ran the game to where it quits (LibEtc_ExitIfQuit): all this is done */
    shutdowns++;
    shut_down = 1;
    Link_Free(the_link);
    the_link = NULL;
    for (i = 0; i < mod_count; i++) {
        Mods_ClearHooks(i);
        ModelRows_Clear(i);
    }
    for (i = 0; i < mod_count; i++) {
        if (mods[i].initialized && mods[i].hooks.shutdown) mods[i].hooks.shutdown();
        lua_release_script(i);
    }
}

int Mods_Count(void) { return mod_count; }

static Mod *at(int index)
{
    return index >= 0 && index < mod_count ? &mods[index] : NULL;
}

const char *Mods_Id(int mod) { return at(mod) ? mods[mod].id : ""; }
const char *Mods_Name(int mod) { return at(mod) ? mods[mod].name : ""; }
const char *Mods_Status(int mod) { return at(mod) ? mods[mod].status : ""; }
int Mods_Enabled(int mod) { return at(mod) ? mods[mod].enabled : 0; }

size_t Mods_EnabledLine(char *out, size_t size)
{
    size_t needed = 0;
    int mod;
    if (out && size) out[0] = '\0';
    for (mod = 0; mod < mod_count; mod++) {
        int room = out && size > needed;
        if (!mods[mod].enabled) continue;
        needed += (size_t)snprintf(room ? out + needed : NULL, room ? size - needed : 0, "%s%s", needed ? " " : "", mods[mod].id);
    }
    return needed;
}
int Mods_RequiresRestart(int mod) { return at(mod) ? mods[mod].restart : 0; }

void Mods_SetEnabled(int mod, int enabled)
{
    char key[256];
    if (!at(mod) || replay_held) return;   /* a replay's mods stay on until the game restarts */
    enabled = enabled != 0;
    /* Unchanged, nothing is written: the choice stored stays, even when an
     * environment variable overrides it for this run. */
    if (mods[mod].enabled == enabled) return;
    if (enabled && mods[mod].refused) {
        /* The player's way out: the next start tries it. */
        char path[PATH_MAX_];
        if (refused_file(path, sizeof(path))) ModBudget_Forget(path, mods[mod].id);
        mods[mod].refused = 0;
    }
    if (setting_key(key, sizeof(key), mods[mod].id, NULL)) Settings_SetNamed(key, enabled);
    if (setting_key(key, sizeof(key), mods[mod].id, MODS_ON_FOR_OTHERS)) Settings_RemoveNamed(key);   /* the player's choice now */
    mods[mod].enabled = enabled;
    /* A mod that could not go in place (a replacement file missing, say) is
     * tried again when the player next applies it; one that cannot load at
     * all stays broken. */
    if (!enabled) mods[mod].failed = 0;
    /* A mod that asks for a restart is only recorded here; the next launch
     * is what puts it in place (the mods window offers the restart). So is
     * a live one that requires a mod still waiting for that launch. */
    if (mods[mod].restart) return;
    if (enabled) {
        int i, dep, wanted[MODS_MAX];
        for (i = 0; i < mod_count; i++) wanted[i] = mods[i].enabled;
        if ((dep = Mods_WaitsForRestart(mod, wanted)) >= 0) {
            note(&mods[mod], "waits for a restart: %s, which it requires, is applied at the next launch", mods[dep].name);
            return;
        }
    } else if (!mods[mod].active && !Mods_Failed(mod)) {
        /* whatever it was waiting for, it no longer is */
        copy_text(mods[mod].status, sizeof(mods[mod].status), mods[mod].warnings);
    }
    activate(mod, enabled);
}

void Mods_VisitCards(void (*visit)(const char *id, const char *directory, const struct JsonValue *cards, void *context),
                     void *context)
{
    int i, no_memory = 0;
    /* In load order, as every other table reads the mods (Mods_Loaded):
     * where two replace one card the later one wins, and the copies take
     * their ids in that order. Cards_Build runs once, after the first load. */
    for (i = 0; i < loaded_count; i++) {
        Mod *mod = &mods[loaded[i]];
        if (!mod->active || !mod->cards.filled) continue;
        mod->cards_read = Mods_CardsDocument(loaded[i], &no_memory);
        if (mod->cards_read) {
            visit(mod->id, mod->directory, Json_Root(mod->cards_read), context);
            continue;
        }
        if (no_memory) {
            Mods_RefuseApplying(mod->id, "not enough memory for its cards");
            continue;
        }
        /* The file changed or went since the scan. Never active without its cards:
         * the tables that name them are read after this. */
        activate(loaded[i], 0);
        mod->enabled = 0;
        refuse(mod, "cards: cannot read them from its mod.json");
        off_with_refused();
    }
}

int Mods_VisitCardsChecked(void (*visit)(const char *id, const char *directory, const struct JsonValue *cards, void *context),
                           void *context, char *why, size_t why_size)
{
    int i, no_memory = 0;
    for (i = 0; i < loaded_count; i++) {
        Mod *mod = &mods[loaded[i]];
        if (!mod->active || !mod->cards.filled) continue;
        Json_Free(mod->cards_read);
        mod->cards_read = Mods_CardsDocument(loaded[i], &no_memory);
        if (!mod->cards_read) {
            if (why && why_size) {
                if (no_memory) {
                    snprintf(why, why_size, "not enough memory for %s's cards", mod->id);
                } else {
                    snprintf(why, why_size, "%s's cards changed on disk: restart the game to read them", mod->id);
                }
            }
            Mods_CardsRelease();
            return 0;
        }
    }
    for (i = 0; i < loaded_count; i++) {
        Mod *mod = &mods[loaded[i]];
        if (!mod->active || !mod->cards.filled) continue;
        visit(mod->id, mod->directory, Json_Root(mod->cards_read), context);
    }
    return 1;
}
void Mods_CardsRelease(void)
{
    for (int i = 0; i < mod_count; i++) {
        Json_Free(mods[i].cards_read);
        mods[i].cards_read = NULL;
    }
}
JsonDocument *Mods_CardsDocument(int index, int *no_memory)
{
    char path[PATH_MAX_], error[128];
    if (no_memory) *no_memory = 0;
    if (!at(index) || !mods[index].cards.found ||
        snprintf(path, sizeof(path), "%s/mod.json", mods[index].directory) >= (int)sizeof(path))
        return NULL;
    return Json_ParseDeferred(path, &mods[index].cards, error, sizeof(error), no_memory);
}

void Mods_VisitManifests(void (*visit)(const char *id, const char *directory,
                                       const struct JsonValue *manifest, void *context), void *context)
{
    int i;
    for (i = 0; i < loaded_count; i++) {
        const Mod *mod = &mods[loaded[i]];
        if (mod->active) visit(mod->id, mod->directory, Json_Root(mod->manifest), context);
    }
}

/* The "default" the mod's own "settings" declare for `key`: `fallback` when
 * the mod declares the key without one (or not at all). This is what the
 * Mods window shows until the player changes the setting, so it is what the
 * game must read too. A key declared twice refuses the whole mod
 * (Mods_CheckManifest); were one to get here, the first entry that gives a
 * "default" answers for both, as Mods_OptionValue does through here. One
 * linear walk of the list: Json_At from the start for each entry would be
 * quadratic, and this runs for every element of a card drawn. */
static int declared_default(int mod, const char *key, int fallback)
{
    const JsonValue *spec;
    for (spec = Json_At(Json_Member(Mods_Manifest(mod), "settings"), 0); spec; spec = Json_Next(spec)) {
        const JsonValue *value = Json_Member(spec, "default");
        if (value && !strcmp(key, Json_String(Json_Member(spec, "key"), ""))) return (int)Json_Number(value, 0);
    }
    return fallback;
}

int Mods_Setting(const char *id, const char *key, int fallback)
{
    char name[256];
    const char *text;
    int mod = by_id(id), stored;
    if (mod < 0 || !key || !*key) return fallback;
    text = environment_name(name, sizeof(name), id, key) ? getenv(name) : NULL;
    if (text && *text) return (int)strtol(text, NULL, 0);
    /* What the player stored, 0 included. The settings keep no "is it there"
     * question, so ask twice with fallbacks no stored value equals: both come
     * back as asked only when nothing is stored. */
    if (setting_key(name, sizeof(name), id, key)) {
        stored = Settings_GetNamed(name, INT_MIN);
        if (stored != INT_MIN || Settings_GetNamed(name, INT_MAX) != INT_MAX) return stored;
    }
    /* Nothing stored, nothing in the environment: the "default" the mod
     * declares for the key, and the caller's fallback for a key it declares
     * none for (an undeclared knob of a code mod, or a declared one with no
     * "default" -- a card entry's count_setting then keeps its "count"). */
    return declared_default(mod, key, fallback);
}

void Mods_Note(const char *id, const char *format, ...)
{
    char message[STATUS_MAX];
    va_list arguments;
    size_t length;
    int i = by_id(id);
    if (i < 0) return;
    va_start(arguments, format);
    vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    fprintf(stderr, "memories-pc: mod %s: %s\n", mods[i].id, message);
    /* After the notes before it, as warn() adds a warning, unless it is one
     * of them already (a reader run again). */
    if (strstr(mods[i].status, message)) return;
    length = strlen(mods[i].status);
    snprintf(mods[i].status + length, sizeof(mods[i].status) - length, "%s%s", length ? "; " : "", message);
    Menu_TextTrim(mods[i].status);
}

/* --- a script (lua_runtime.h) ----------------------------------------
 *
 * A mod's "script" is a Lua file beside its manifest. It runs when the mod is
 * applied, where a C mod's MemoriesModInit runs, and its init, frame, overlay
 * and reset functions are called where a C mod's callbacks are, and stop as
 * the mod is turned off or the game quits. The Lua state
 * is on the host heap: a save state holds the game, not it, and a load tells
 * the script through reset().
 *
 * An error ends the script and nothing else: its state is closed, the reason
 * is in the mod's status (the Mods window), and what else the mod brings (its
 * data, its C code) stays applied. Applying the mod again starts it anew. */

/* The host functions a script reaches are the C mod API's own (fill_host). */
#define HOST(context) ((const MemoriesModHost *)(context))
static void script_log(void *context, const char *text) { host_log(HOST(context), "%s", text); }
static int script_log_enabled(void *context) { return host_log_enabled(HOST(context)); }
/* Not host->setting, which passes over the manifest's "default" (notes/modding.md): what the Mods window shows. */
static int script_setting(void *context, const char *key, int fallback) { return Mods_Setting(HOST(context)->id, key, fallback); }
static void script_set_setting(void *context, const char *key, int value) { host_set_setting(HOST(context), key, value); }
static void *script_open_data(void *context, const char *relative, const char *mode)
{
    return host_open_data(HOST(context), relative, mode);
}
static void *script_open_asset(void *context, const char *relative) { return host_open_asset(HOST(context), relative); }
static int script_disc_file(void *context, const char *path, unsigned *size)
{
    int sector = -1;
    (void)context;
    return Memories_DiscFileInfo(path, &sector, size) ? -1 : sector;
}
static int script_disc_read(void *context, int sector, int sectors, void *out) { return host_disc_read(HOST(context), sector, sectors, out); }
static int script_close_data(void *context, void *file) { (void)context; return fclose(file); }
static size_t script_read_data(void *context, void *file, void *out, size_t size)
{
    (void)context;
    return fread(out, 1, size, file);
}
static size_t script_write_data(void *context, void *file, const void *data, size_t size)
{
    (void)context;
    return fwrite(data, 1, size, file);
}
static unsigned short script_pad(void *context, int port) { return host_pad(HOST(context), port); }
static int script_rand(void *context) { (void)context; return Mods_ModRand(); }
static void script_overlay_size(void *context, int *width, int *height, int *scale)
{
    host_overlay_size(HOST(context), width, height, scale);
}
static void script_draw_text(void *context, int x, int middle, const char *text, unsigned long rgb, int scale)
{
    host_draw_text(HOST(context), x, middle, text, (uint32_t)rgb, scale);
}
static void script_area(void *context, int *x, int *y, int *w, int *h, int *game_width)
{
    host_overlay_picture(HOST(context), x, y, w, h, game_width);
}
static void script_draw_text_px(void *context, int x, int middle, const char *text, unsigned long rgb, int px, unsigned alpha)
{
    host_draw_text_px(HOST(context), x, middle, text, (uint32_t)rgb, px, alpha);
}
static int script_text_width_px(void *context, const char *text, int px) { return host_text_width_px(HOST(context), text, px); }
static int script_text_width(void *context, const char *text, int scale)
{
    return host_text_width(HOST(context), text, scale);
}
static void script_fill(void *context, int x, int y, int w, int h, unsigned long rgb, unsigned alpha)
{
    host_fill(HOST(context), x, y, w, h, (uint32_t)rgb, alpha);
}

/* The scripts' pictures and sounds: a script holds a number, never the memory, and what is here goes with it. */
#define SCRIPT_PICTURES 256
#define SCRIPT_SOUNDS 256
#define SCRIPT_FILE_MAX (64L << 20)
/* Their pixels are in memory that no save state has (MemoriesLua_NewBuffer), those of a file too: a load would put the ones it
 * had back over what the script drew since. */
static struct { int mod; uint32_t *pixels; int w, h, hashed; uint32_t hash; } script_pictures[SCRIPT_PICTURES];
static struct { int mod, handle; size_t bytes; } script_sounds[SCRIPT_SOUNDS];
/* What all of them take together, a sound as the mixer has it: a phone has a few hundred megabytes for the whole game. */
#define SCRIPT_MEDIA_BYTES ((size_t)128 << 20)
static size_t script_media_bytes;
static int script_media_room(size_t bytes, char *why, size_t why_size)
{
    if (bytes <= SCRIPT_MEDIA_BYTES - script_media_bytes) return 1;
    snprintf(why, why_size, "the scripts' pictures and sounds have %u MiB together, and there is no room for this one",
             (unsigned)(SCRIPT_MEDIA_BYTES >> 20));
    return 0;
}

static int script_picture_hash(const uint32_t *pixels, uint32_t *hash)
{
    int i = 0;
    while (i < SCRIPT_PICTURES && (script_pictures[i].pixels != pixels || !pixels)) i++;
    if (i == SCRIPT_PICTURES) return 0;
    if (!script_pictures[i].hashed) {
        script_pictures[i].hash = pixels_hash(pixels, (size_t)script_pictures[i].w * (size_t)script_pictures[i].h);
        script_pictures[i].hashed = 1;
    }
    *hash = script_pictures[i].hash;
    return 1;
}

/* A free place with room for w x h pixels, or -1 and why. */
static int script_picture_place(void *context, int w, int h, char *why, size_t why_size)
{
    int i = 0;
    while (i < SCRIPT_PICTURES && script_pictures[i].pixels) i++;
    if (i == SCRIPT_PICTURES) {
        snprintf(why, why_size, "the scripts have %d pictures already", SCRIPT_PICTURES);
        return -1;
    }
    if (!script_media_room((size_t)w * (size_t)h * sizeof(uint32_t), why, why_size)) return -1;
    script_pictures[i].pixels = (uint32_t *)MemoriesLua_NewBuffer((size_t)w * (size_t)h * sizeof(uint32_t));
    if (!script_pictures[i].pixels) {
        snprintf(why, why_size, "no memory left for a picture of %d by %d", w, h);
        return -1;
    }
    script_pictures[i].mod = (int)(owner(HOST(context)) - mods);
    script_pictures[i].w = w, script_pictures[i].h = h, script_pictures[i].hashed = 0;
    script_media_bytes += (size_t)w * (size_t)h * sizeof(uint32_t);
    return i;
}

static int script_picture_load(void *context, const char *file, int *w, int *h, char *why, size_t why_size)
{
    uint32_t *read = read_picture(HOST(context), file, w, h);
    int i;
    if (!read) {
        snprintf(why, why_size, "%s is no PNG picture in the mod's folder", file);
        return 0;
    }
    i = script_picture_place(context, *w, *h, why, why_size);
    if (i >= 0) memcpy(script_pictures[i].pixels, read, (size_t)*w * (size_t)*h * sizeof(*read));
    free(read);
    return i + 1;
}
static int script_picture(const void *context, int picture)
{
    return picture >= 1 && picture <= SCRIPT_PICTURES && script_pictures[picture - 1].pixels &&
           script_pictures[picture - 1].mod == (int)(owner(HOST(context)) - mods);
}
static void script_picture_draw(void *context, int picture, int x, int y, int w, int h, unsigned alpha)
{
    if (!script_picture(context, picture)) return;
    host_draw_image(HOST(context), script_pictures[picture - 1].pixels, script_pictures[picture - 1].w,
                    script_pictures[picture - 1].h, x, y, w ? w : script_pictures[picture - 1].w,
                    h ? h : script_pictures[picture - 1].h, alpha);
}
static int script_picture_new(void *context, int w, int h, const unsigned char *rgba, int picture, char *why, size_t why_size)
{
    int i = picture - 1;
    if (picture && !script_picture(context, picture)) {
        snprintf(why, why_size, "this script has no picture %d", picture);
        return 0;
    }
    if (picture && (script_pictures[i].w != w || script_pictures[i].h != h)) {
        snprintf(why, why_size, "that picture is %d by %d, and stays so", script_pictures[i].w, script_pictures[i].h);
        return 0;
    }
    /* The overlays may run twice for one frame. */
    if (picture && overlay.whole) {
        snprintf(why, why_size, "a picture gets its new pixels in frame() or an event, not in overlay()");
        return 0;
    }
    if (!picture && (i = script_picture_place(context, w, h, why, why_size)) < 0) return 0;
    for (size_t at = 0; at < (size_t)w * (size_t)h; at++, rgba += 4)
        script_pictures[i].pixels[at] = (uint32_t)rgba[3] << 24 | (uint32_t)rgba[0] << 16 | (uint32_t)rgba[1] << 8 | rgba[2];
    script_pictures[i].hashed = 0;
    return i + 1;
}
/* Let go of in the overlay callback, a picture may be on the list that the next pass is compared with: it is freed as
 * that one begins. */
typedef struct BuriedPicture {
    struct BuriedPicture *next;
    uint32_t *pixels;
} BuriedPicture;
static BuriedPicture *buried_pictures;
static void script_pictures_bury(void)
{
    while (buried_pictures) {
        BuriedPicture *one = buried_pictures;
        buried_pictures = one->next;
        image_gone(one->pixels);
        MemoriesLua_FreeBuffer((unsigned char *)one->pixels);
        MemoriesLua_FreeBuffer((unsigned char *)one);
    }
}
static void script_picture_free(void *context, int picture)
{
    BuriedPicture *one;
    if (!script_picture(context, picture)) return;
    script_media_bytes -= (size_t)script_pictures[picture - 1].w * (size_t)script_pictures[picture - 1].h * sizeof(uint32_t);
    if (!overlay.whole) {
        image_gone(script_pictures[picture - 1].pixels);
        MemoriesLua_FreeBuffer((unsigned char *)script_pictures[picture - 1].pixels);
    } else if ((one = (BuriedPicture *)MemoriesLua_NewBuffer(sizeof(*one)))) {
        one->pixels = script_pictures[picture - 1].pixels;
        one->next = buried_pictures;
        buried_pictures = one;
    } /* no memory for the note: the pixels stay, rather than go while they may still be drawn */
    script_pictures[picture - 1].pixels = NULL;
}
static const char *script_menu_item(void *context, int item) { return host_menu_item(HOST(context), item); }
static const char *script_option(void *context, int mod, int option)
{
    return mod == (int)(owner(HOST(context)) - mods) ? Json_String(Json_Member(Mods_Option(mod, option), "key"), NULL) : NULL;
}
static int script_pointer(void *context, int *x, int *y, unsigned *buttons) { return host_pointer(HOST(context), x, y, buttons); }
static void script_mouse(void *context, int *dx, int *dy, unsigned *buttons) { host_mouse(HOST(context), dx, dy, buttons); }
static void script_mouse_capture(void *context, int mode) { host_capture_mouse(HOST(context), mode); }
static int script_wheel(void *context) { return host_wheel(HOST(context)); }
static void script_wheel_take(void *context, int on) { host_take_wheel(HOST(context), on); }
static void script_typing(void *context, int on) { host_text_capture(HOST(context), on); }
static int script_key(void *context) { return host_text_key(HOST(context)); }
static void script_clip(void *context, int x, int y, int w, int h) { host_clip(HOST(context), x, y, w, h); }

static int script_sound_load(void *context, const char *file, char *why, size_t why_size)
{
    struct AudioClip clip = {NULL, 0};
    unsigned char *data = NULL;
    FILE *in = host_open_asset(HOST(context), file);
    long size = -1;
    int i = 0;
    while (i < SCRIPT_SOUNDS && script_sounds[i].handle) i++;
    if (i == SCRIPT_SOUNDS) snprintf(why, why_size, "the scripts have %d sounds already", SCRIPT_SOUNDS);
    else if (!clip_decode) snprintf(why, why_size, "there is no sound here");
    else if (!in) snprintf(why, why_size, "%s is no file in the mod's folder", file);
    else if (fseek(in, 0, SEEK_END) || (size = ftell(in)) <= 0 || size > SCRIPT_FILE_MAX || fseek(in, 0, SEEK_SET))
        snprintf(why, why_size, "%s is empty or over %ld MiB", file, SCRIPT_FILE_MAX >> 20);
    else if (!(data = malloc((size_t)size)) || fread(data, 1, (size_t)size, in) != (size_t)size)
        snprintf(why, why_size, "%s cannot be read", file);
    else if (!clip_decode(data, (size_t)size, &clip, why, why_size) &&
             script_media_room(clip.count * 2 * sizeof(*clip.frames), why, why_size)) {
        script_sounds[i].mod = (int)(owner(HOST(context)) - mods);
        script_sounds[i].handle = host_sound_add(HOST(context), clip.frames, clip.count, 2, AUDIO_RATE);
        if (script_sounds[i].handle <= 0) {
            script_sounds[i].handle = 0;
            snprintf(why, why_size, "%s: no room for the sound", file);
        } else {
            script_media_bytes += script_sounds[i].bytes = clip.count * 2 * sizeof(*clip.frames);
        }
    }
    if (in) fclose(in);
    free(data);
    free(clip.frames);
    return i < SCRIPT_SOUNDS && script_sounds[i].handle ? i + 1 : 0;
}
static int script_sound_new(void *context, const short *samples, size_t frames, int channels, unsigned rate, char *why, size_t why_size)
{
    const size_t bytes = (size_t)((uint64_t)frames * AUDIO_RATE / rate + 1) * 2 * sizeof(*samples);
    int i = 0, handle;
    while (i < SCRIPT_SOUNDS && script_sounds[i].handle) i++;
    if (i == SCRIPT_SOUNDS) {
        snprintf(why, why_size, "the scripts have %d sounds already", SCRIPT_SOUNDS);
        return 0;
    }
    if (!clip_add) {
        snprintf(why, why_size, "there is no sound here");
        return 0;
    }
    if (!script_media_room(bytes, why, why_size)) return 0;
    handle = host_sound_add(HOST(context), samples, frames, channels, rate);
    if (handle <= 0) {
        snprintf(why, why_size, "no room for the sound, or it is too long");
        return 0;
    }
    script_sounds[i].mod = (int)(owner(HOST(context)) - mods);
    script_sounds[i].handle = handle;
    script_media_bytes += script_sounds[i].bytes = bytes;
    return i + 1;
}
static int script_sound(const void *context, int sound)
{
    return sound >= 1 && sound <= SCRIPT_SOUNDS && script_sounds[sound - 1].handle &&
           script_sounds[sound - 1].mod == (int)(owner(HOST(context)) - mods);
}
static int script_sound_play(void *context, int sound, int volume, int pan)
{
    return script_sound(context, sound) && host_sound_play(HOST(context), script_sounds[sound - 1].handle, volume, pan);
}
static void script_sound_free(void *context, int sound)
{
    if (!script_sound(context, sound)) return;
    host_sound_free(HOST(context), script_sounds[sound - 1].handle);
    script_sounds[sound - 1].handle = 0;
    script_media_bytes -= script_sounds[sound - 1].bytes;
}
static void script_media_free(int mod)
{
    int i;
    for (i = 1; i <= SCRIPT_PICTURES; i++) script_picture_free(&mods[mod].host, i);
    for (i = 1; i <= SCRIPT_SOUNDS; i++) script_sound_free(&mods[mod].host, i);
}

/* The buttons the scripts keep from the game, of both pads: worked out here, as run_vblank (libetc.c), which may be an
 * interrupt, only reads them. */
static volatile unsigned pads_taken[2];
unsigned Mods_TakenPads(int port) { return pads_taken[port & 1]; }
static void take_pads(int mod, int port, unsigned buttons)
{
    unsigned all = 0;
    mods[mod].script_pads[port] = buttons;
    for (int i = 0; i < mod_count; i++) all |= mods[i].script_pads[port];
    pads_taken[port] = all;
}
unsigned Mods_TakenPadsSave(uint32_t (*out)[2], unsigned room)
{
    unsigned count = 0;
    for (int i = 0; i < mod_count && count < room; i++) {
        const uint32_t bits = mods[i].script_pads[0] | (uint32_t)mods[i].script_pads[1] << 16;
        if (!bits) continue;
        out[count][0] = hash_bytes(2166136261u, mods[i].id, strlen(mods[i].id));
        out[count++][1] = bits;
    }
    return count;
}
void Mods_TakenPadsLoad(uint32_t (*from)[2], unsigned count)
{
    for (int i = 0; i < mod_count; i++) {
        const uint32_t id = hash_bytes(2166136261u, mods[i].id, strlen(mods[i].id));
        uint32_t bits = 0;
        for (unsigned k = 0; k < count && mods[i].lua; k++) if (from[k][0] == id) bits = from[k][1];
        take_pads(i, 0, bits & 0xFFFF);
        take_pads(i, 1, bits >> 16);
    }
}
static void script_pad_take(void *context, int port, unsigned buttons) { take_pads((int)(owner(HOST(context)) - mods), port, buttons); }
static unsigned (*menu_up_source)(void);
static int (*menu_height_source)(void);
void Mods_SetMenu(unsigned (*up)(void), int (*height)(void)) { menu_up_source = up, menu_height_source = height; }
static const char *script_menu_open(void *context, int *down)
{
    static const char *const words[] = {"window", "notice", "window", "bar", "save", "decks", "bar", "window"}; /* MODS_MENU_*, in order */
    const unsigned up = menu_up_source ? menu_up_source() : 0;
    (void)context;
    for (int i = 0; i < 8; i++) {
        if (!(up >> i & 1)) continue;
        *down = 1u << i != MODS_MENU_BAR;
        return words[i];
    }
    return NULL;
}
/* A picture's dump (Mods_DrawPictureOverlay) has no bar on it. */
static int script_menu_height(void *context) { (void)context; return menu_height_source && !listing_off ? menu_height_source() : 0; }
static void script_hide_hud(void *context, unsigned mask) { owner(HOST(context))->script_hud = mask; }
static const char *script_card_notes(void *context, int id) { return host_card_notes(HOST(context), id); }
static int script_card_tag(void *context, int id, const char *key, char *out, size_t size)
{
    return host_card_tag(HOST(context), id, key, out, size);
}
static int script_model_file(void *context, const char *file, char *why, size_t why_size)
{
    return Mods_ModelFile((int)(owner(HOST(context)) - mods), file, why, why_size);
}
static int script_model_named(void *context, const char *name, int any, char *why, size_t why_size)
{
    return Mods_ModelNamed((int)(owner(HOST(context)) - mods), name, any, why, why_size);
}
static void script_model_done(void *context, int place) { (void)context, Mods_ModelFileDone(place); }
/* yfm.manifests: a mod that is not applied has none, as for every reader of the tables (Mods_VisitManifests). */
static void script_manifests(void *context, const char *key, void (*each)(const char *id, const JsonValue *value, void *to), void *to)
{
    int i;
    (void)context;
    for (i = 0; i < loaded_count; i++) {
        const Mod *mod = &mods[loaded[i]];
        const JsonValue *value = mod->active ? Json_Member(Mods_LiveManifest(loaded[i]), key) : NULL;
        if (value) each(mod->id, value, to);
    }
}
static void script_note(void *context, const char *id, const char *text) { Mods_Note(id ? id : HOST(context)->id, "%s", text); }
static long script_limit_of(void *context, const char *name) { return limit_source ? host_limit(HOST(context), name) : -2; }

static const MemoriesLuaView *lua_view;
static int starting_script;
void MemoriesLuaView_Set(const MemoriesLuaView *view) { lua_view = view; }
/* The model service's owners are numbers from 0 up: the mods' own code has the first, its script the ones after. */
#define SCRIPT_MODELS_OWNER(i) (MODS_MAX + (i))
static const MemoriesLuaModels *lua_models;
void MemoriesLuaModels_Set(const MemoriesLuaModels *models) { lua_models = models; }

/* What a script may take: the limit of one script, or less where the mods'
 * budget (a phone's) has less left beside the other scripts. */
static size_t script_limit(void)
{
    long long left = ModBudget_Bytes();
    size_t want = MemoriesLua_DefaultLimit();
    for (int i = 0; i < mod_count; i++)
        if (mods[i].lua) left -= (long long)MemoriesLua_Limit(mods[i].lua);
    return left <= 0 ? 0 : left < (long long)want ? (size_t)left : want;
}

/* The handlers of the scripts' events (yfm.on, yfm.after): the context of each one's subscription. A free one has no token. */
#define SCRIPT_HANDLERS 1024
static struct ScriptHandler {
    int mod, token, phase, handler;
} script_handlers[SCRIPT_HANDLERS];
static void lua_ended(int i);

static void script_event(void *context, MemoriesModEvent *event)
{
    const struct ScriptHandler *one = context;
    const int i = one->mod; /* the handler may take itself away, and its place be another's */
    MemoriesLua *const lua = mods[i].lua;
    if (!lua || (int)event->phase != one->phase) return;
    if (event->type == MEMORIES_EVENT_EFFECT) {
        /* The start of a card's effect, of which the second call is a part (Mods_LeaveEffectOut): that one is asked about only
         * where the answer to the first is not known. Not each frame of it (c). */
        if (event->c || event->a <= 0) return;
        if (event->phase == MEMORIES_AFTER ? event->b || event->handled : event->b && Mods_EffectLeftOut() >= 0) return;
    }
    if (!MemoriesLuaYfm_Event(lua, one->handler, event)) {
        if (mods[i].lua == lua) lua_ended(i);
        return;
    }
    if (event->type == MEMORIES_EVENT_EFFECT && event->phase == MEMORIES_BEFORE && event->handled && !event->b)
        Mods_LeaveEffectOut(1);
}

static int script_subscribe(void *context, unsigned event, int phase, int priority, int handler)
{
    int k = 0;
    while (k < SCRIPT_HANDLERS && script_handlers[k].token) k++;
    if (k == SCRIPT_HANDLERS) return 0;
    script_handlers[k] = (struct ScriptHandler){(int)(owner(HOST(context)) - mods), 0, phase, handler};
    script_handlers[k].token = Mods_SubscribeWith(script_handlers[k].mod, event, priority, script_event, &script_handlers[k]);
    return script_handlers[k].token;
}
static void script_unsubscribe(void *context, int token)
{
    const int i = (int)(owner(HOST(context)) - mods);
    for (int k = 0; token && k < SCRIPT_HANDLERS; k++) {
        if (script_handlers[k].token != token || script_handlers[k].mod != i) continue;
        Mods_Unsubscribe(i, token);
        script_handlers[k].token = 0;
    }
}

/* yfm.state: the table goes into the script's buffer, one of the registered states, as a save state is made. */
static void script_save(void *context, MemoriesModEvent *event)
{
    const int i = (int)((Mod *)context - mods);
    if (event->phase != MEMORIES_BEFORE || !mods[i].lua) return;
    if (!MemoriesLuaYfm_PackState(mods[i].lua, mods[i].script_state, MEMORIES_LUA_STATE_SIZE)) lua_ended(i);
}

/* After its top level: a script that declared a yfm.state has a state from now on. 0 when it cannot. */
static int script_keeps_state(int i)
{
    if (!MemoriesLuaYfm_HasState(mods[i].lua)) return 1;
    if (Mods_HasState(i)) {
        note(&mods[i], "script error: the mod's library registers a state, so its script has no yfm.state");
        return 0;
    }
    mods[i].script_state = MemoriesLua_NewBuffer(2 * MEMORIES_LUA_STATE_SIZE);
    if (!mods[i].script_state || !Mods_RegisterState(i, mods[i].script_state, MEMORIES_LUA_STATE_SIZE, 1) ||
        !Mods_SubscribeWith(i, MEMORIES_EVENT_SAVE, 0, script_save, &mods[i])) {
        note(&mods[i], "no memory left for its script's yfm.state");
        return 0;
    }
    if (MemoriesLuaYfm_PackState(mods[i].lua, mods[i].script_state + MEMORIES_LUA_STATE_SIZE, MEMORIES_LUA_STATE_SIZE)) return 1;
    note(&mods[i], "script error: %s", MemoriesLua_Status(mods[i].lua)->why);
    return 0;
}

static int script_mod(const MemoriesLua *lua)
{
    int i = 0;
    while (i < mod_count && mods[i].lua != lua) i++;
    return i < mod_count ? i : starting_script;
}
static int game_hook(MemoriesLua *lua, void *function, void *replacement, void **original)
{ return Hooks_Add(script_mod(lua), function, replacement, original); }
static void game_unhook(MemoriesLua *lua, int token) { Hooks_Remove(script_mod(lua), token); }

static void lua_ended(int i);
static int game_allowed(MemoriesLua *lua) { return mods[script_mod(lua)].script_game; }
static int game_no_frame(void) { return no_frame; }
static void game_failed(MemoriesLua *lua) { lua_ended(script_mod(lua)); }

static void lua_close_script(int i)
{
    LuaGame_Close(mods[i].lua);
    MemoriesLuaModel_Close(mods[i].lua);
    model_files_drop(i);
    script_media_free(i);
    take_pads(i, 0, 0); /* what it had taken of the player's goes back */
    take_pads(i, 1, 0);
    mods[i].script_hud = 0;
    release_mouse(i);
    release_wheel(i);
    release_text(i);
    Mods_UnsubscribeWith(i, script_save);
    for (int k = 0; k < SCRIPT_HANDLERS; k++) {
        if (!script_handlers[k].token || script_handlers[k].mod != i) continue;
        Mods_Unsubscribe(i, script_handlers[k].token);
        script_handlers[k].token = 0;
    }
    MemoriesLua_Free(mods[i].lua);
    mods[i].lua = NULL;
}

static void lua_release_script(int i)
{
    lua_close_script(i);
    Mods_DropState(i, mods[i].script_state);
    MemoriesLua_FreeBuffer(mods[i].script_state);
    mods[i].script_state = NULL;
}

/* The script failed: the reason is beside the mod, and it runs no more. Its yfm.state stays registered, with no table in
 * it: a save state made from now on has to load once the script runs again. */
static void lua_ended(int i)
{
    if (!mods[i].lua) return; /* it ended in a call inside this one */
    mods[i].failed = 1;
    note(&mods[i], "script error: %s", MemoriesLua_Status(mods[i].lua)->why);
    lua_close_script(i);
    if (mods[i].script_state) memset(mods[i].script_state, 0, MEMORIES_LUA_STATE_SIZE);
}

static void lua_call_script(int i, const char *name)
{
    MemoriesLua *const lua = mods[i].lua;
    int ran;
    if (!mods[i].active || !lua) return;
    Mods_CallBegins(i);
    ran = MemoriesLua_Call(lua, name, MEMORIES_LUA_CALLBACK_BUDGET);
    Mods_CallEnds(i);
    if (!ran && mods[i].lua == lua) lua_ended(i); /* else it ended in a call inside this one, and another may run by now */
}
/* Its stop(), as its mod is turned off or the game quits, while it still runs and the mod is still applied. */
static void lua_stop_script(int i)
{
    if (mods[i].stopping) return;
    mods[i].stopping = 1;
    lua_call_script(i, "stop");
}

/* The script's bytes: a changed script is another mod to a save state and to a
 * replay (manager.c). 0 when there is none, or none that can be read. */
static unsigned read_script_hash(const Mod *mod)
{
    size_t size = 0;
    char why[256], *text = mod->script[0] ? MemoriesLua_ReadScript(mod->directory, mod->script, &size, why, sizeof(why)) : NULL;
    unsigned hash = text ? hash_bytes(2166136261u, text, size) : 0;
    free(text);
    return hash;
}

/* Run the mod's script, if it has one, as the mod is applied. */
static void lua_start_script(int i)
{
    Mod *mod = &mods[i];
    MemoriesLuaHost host = {
        .context = &mod->host, .mod_id = mod->id, .mod_directory = mod->directory, .log = script_log,
        .log_enabled = script_log_enabled, .setting = script_setting, .set_setting = script_set_setting,
        .open_data = script_open_data, .close_data = script_close_data, .read_data = script_read_data,
        .open_asset = script_open_asset, .disc_file = script_disc_file, .disc_read = script_disc_read,
        .write_data = script_write_data, .pad = script_pad, .rand = script_rand,
        .overlay_size = script_overlay_size, .draw_text = script_draw_text, .text_width = script_text_width,
        .area = script_area, .draw_text_px = script_draw_text_px, .text_width_px = script_text_width_px,
        .fill = script_fill, .subscribe = script_subscribe, .unsubscribe = script_unsubscribe, .view = &lua_view,
        .model_named = script_model_named, .model_file = script_model_file, .model_done = script_model_done, .models = &lua_models, .owner = SCRIPT_MODELS_OWNER(i),
        .picture_new = script_picture_new, .sound_new = script_sound_new, .pad_take = script_pad_take,
        .menu_open = script_menu_open, .menu_height = script_menu_height, .hide_hud = script_hide_hud, .card_notes = script_card_notes,
        .card_tag = script_card_tag, .limit = script_limit_of, .manifests = script_manifests, .note = script_note,
        .picture_load = script_picture_load, .picture_draw = script_picture_draw, .picture_free = script_picture_free,
        .menu_item = script_menu_item, .option = script_option,
        .pointer = script_pointer, .mouse = script_mouse, .mouse_capture = script_mouse_capture, .wheel = script_wheel,
        .wheel_take = script_wheel_take, .typing = script_typing, .key = script_key,
        .clip = script_clip, .sound_load = script_sound_load, .sound_play = script_sound_play, .sound_free = script_sound_free,
    };
    size_t limit;
    if (!mod->script[0] || mod->lua) return;
    mod->stopping = 0;
    mod->script_hash = read_script_hash(mod); /* it may have been edited since the last time */
    say("%s runs %s", mod->id, mod->script);
    if (!mod->initialized) fill_host(mod);
    code_starts(mod);
    limit = script_limit();
    if (!limit || !(mod->lua = MemoriesLua_New(&host, limit))) {
        mod->failed = 1;
        note(mod, "no memory left for its script");
        return;
    }
    {
        static const LuaGameHost game = {Mods_Lookup, game_hook, game_unhook, game_allowed, game_failed, game_no_frame};
        LuaGame_SetHost(&game);
        starting_script = i;
    }
    if (!MemoriesLua_Load(mod->lua, mod->script, MEMORIES_LUA_LOAD_BUDGET)) {
        mod->failed = 1;
        note(mod, "script error: %s", MemoriesLua_Status(mod->lua)->why);
        lua_release_script(i);
        return;
    }
    if (!script_keeps_state(i)) {
        mod->failed = 1;
        lua_release_script(i);
        return;
    }
    lua_call_script(i, "init");
}

int Mods_WorksUnderWay(void)
{
    int i, works = 0;
    for (i = 0; i < mod_count; i++) if (mods[i].active && mods[i].lua) works += MemoriesLua_Works(mods[i].lua);
    return works;
}

/* The scripts' long works (yfm.work), a part of each: a frame is not longer for there being more of them. */
static void run_works(void)
{
    int i;
    const int works = Mods_WorksUnderWay();
    for (i = 0; works && i < mod_count; i++) {
        MemoriesLua *const lua = mods[i].lua;
        if (!mods[i].active || !lua || MemoriesLua_Work(lua, MEMORIES_LUA_WORK_SHARE / works)) continue;
        if (mods[i].lua == lua) lua_ended(i); /* as in lua_call_script */
    }
}

static void finish_works(void)
{
    for (long left = MEMORIES_LUA_FINISH_BUDGET; left > 0 && Mods_WorksUnderWay(); left -= MEMORIES_LUA_WORK_SHARE) run_works();
}

void Mods_StateLoaded(int finish)
{
    MemoriesModEvent event = {MEMORIES_EVENT_LOAD, MEMORIES_AFTER, 0, 0, 0, 0, 0};
    no_frame = 1; /* the game is not back yet */
    Mods_Dispatch(&event);
    if (finish) finish_works();
    no_frame = 0;
}

void Mods_DrawFrame(void)
{
    const int was = no_frame;
    int i;
    uint64_t started;
    picture_only_asked = 0;
    if (shut_down) return;
    no_frame = 1;
    scripts_timed();
    started = callback_start();
    if (Mods_ModelsReturned) Mods_ModelsReturned(-1); /* one left open in a game function's hook */
    for (i = 0; i < mod_count; i++) {
        if (mods[i].active && mods[i].initialized && mods[i].hooks.frame) {
            Mods_CallBegins(i);
            mods[i].hooks.frame();
            Mods_CallEnds(i);
        }
        if (mods[i].lua) { /* it draws its models inside this */
            MemoriesLua *const outer = MemoriesLuaModel_Enter(mods[i].lua);
            lua_call_script(i, "frame");
            MemoriesLuaModel_Leave(outer);
        }
    }
    if (Mods_ModelsFrame) Mods_ModelsFrame();
    run_works();
    no_frame = was;
    callback_end(CALLBACK_FRAME, started);
}

/* A state was loaded: every mod's models are the last game's, and the service lets go of all of them before any comes back, as
 * it hands out few places. The scripts' are back, by the numbers they had, before a script hears of the load: those of the state
 * where the script has a yfm.state in it, else those it has now. */
static void models_reset(void)
{
    int i;
    for (i = 0; i < mod_count; i++) if (mods[i].lua) MemoriesLuaModel_Keep(mods[i].lua);
    if (Mods_ModelsForget) Mods_ModelsForget();
    for (i = 0; i < mod_count; i++) {
        size_t size = 0;
        const unsigned char *from = NULL;
        if (!mods[i].lua) continue;
        if (mods[i].script_state) from = MemoriesLuaYfm_StateModels(mods[i].script_state, MEMORIES_LUA_STATE_SIZE, &size);
        MemoriesLuaModel_Restore(mods[i].lua, from, size);
    }
    for (i = 0; i < mod_count; i++) if (mods[i].lua) MemoriesLuaModel_RestoreRest(mods[i].lua);
}

void Mods_Reset(void)
{
    int i;
    if (shut_down) return;
    /* Another game: the next pass draws the window's canvas whole. A guard, for one whole pass a load: the list of what
     * drew the canvas stays true, as no load puts the blocks here back (SESSION_HEAP_UNITS, tools/pc/build_arm64.py). */
    drawn_valid = 0;
    no_frame = 1; /* whatever it was: a load does not come back to where it was asked for */
    Mods_CallsForgotten();
    for (i = 0; i < mod_count; i++) if (mods[i].lua) MemoriesLua_EndWorks(mods[i].lua); /* reset() begins them again */
    models_reset();
    for (i = 0; i < mod_count; i++) {
        if (mods[i].active && mods[i].initialized && mods[i].hooks.reset) mods[i].hooks.reset();
        /* The table of the state just loaded, before the script hears of it; as declared when the state has none. */
        if (mods[i].script_state) {
            unsigned char *kept = mods[i].script_state;
            if (!mods[i].lua) memset(kept, 0, MEMORIES_LUA_STATE_SIZE);
            else if (!MemoriesLuaYfm_UnpackState(mods[i].lua, MemoriesLuaYfm_IsPacked(kept) ? kept : kept + MEMORIES_LUA_STATE_SIZE,
                                                 MEMORIES_LUA_STATE_SIZE))
                lua_ended(i);
        }
        lua_call_script(i, "reset");
    }
    no_frame = 0;
}

long Mods_EachFusion(const char *id, int (*each)(const JsonValue *, long, void *), void *context, char *error,
                     size_t error_size)
{
    int index = by_id(id);
    char path[PATH_MAX_];
    if (index < 0 || !mods[index].fusions.found ||
        snprintf(path, sizeof(path), "%s/mod.json", mods[index].directory) >= (int)sizeof(path))
        return 0;
    return Json_EachElement(path, &mods[index].fusions, each, context, error, error_size);
}
unsigned Mods_FusionsHash(int index) { return at(index) && mods[index].fusions.filled ? mods[index].fusions.hash : 0; }
unsigned Mods_CardsHash(int index) { return at(index) && mods[index].cards.filled ? mods[index].cards.hash : 0; }
long Mods_FusionsSize(int index) { return at(index) && mods[index].fusions.found ? mods[index].fusions.end - mods[index].fusions.start : 0; }
/* True for a "data" entry that is a "patch" (no "replace") of \DATA\WA_MRG.MRG;1 whose every byte
 * lies inside one of the two campaign map location tables (sectors 8153 and 8311, offset 0x11A8, 1056 bytes). */
static int map_patch(const JsonValue *entry)
{
    static const long table_off = 0x11A8;
    static const long table_len = 16 * 66;
    const char *file = Json_String(Json_Member(entry, "file"), NULL);
    const JsonValue *patch = Json_Member(entry, "patch");
    int p, runs;
    long start1, start2;

    if (Json_Member(entry, "replace") || !patch || Json_TypeOf(patch) != JSON_ARRAY) return 0;
    if (!file || strcmp(file, "\\DATA\\WA_MRG.MRG;1") != 0) return 0;
    start1 = 8153L * SECTOR + table_off;
    start2 = 8311L * SECTOR + table_off;
    runs = Json_Count(patch);
    for (p = 0; p < runs; p++) {
        const JsonValue *run = Json_At(patch, p);
        long at = Json_Number(Json_Member(run, "at"), -1);
        const char *text = Json_String(Json_Member(run, "bytes"), NULL);
        unsigned char *bytes = NULL;
        int length;
        if (at < 0 || !text) return 0;
        length = read_bytes(text, &bytes);
        free(bytes);
        if (length < 0 || length > table_len) return 0;
        if (!((at >= start1 && at + length <= start1 + table_len) ||
              (at >= start2 && at + length <= start2 + table_len))) return 0;
    }
    return 1;
}

/* FNV over a manifest root's members in order, leaving out the live keys ("drops", "decks", "ui", "packs",
 * "pack_shop", "passwords", "tower", "ai_levels") and map-table patches in "data": Mods_RereadCards lets those change, because a Save rewrites them.
 * cards.c entry_shape_hash hashes member by member the same way. */
static unsigned hash_without_live(const JsonValue *root)
{
    unsigned h = 2166136261u;
    const JsonValue *member;

    for (member = Json_At(root, 0); member; member = Json_Next(member)) {
        const char *name = Json_Name(member);
        unsigned mh;
        if (!strcmp(name, "drops") || !strcmp(name, "decks") || !strcmp(name, "ui") ||
            !strcmp(name, "packs") || !strcmp(name, "pack_shop") || !strcmp(name, "passwords") ||
            !strcmp(name, "tower") || !strcmp(name, "guardian_stars") || !strcmp(name, "ai_levels")) continue;
        if (!strcmp(name, "duelists") && Json_TypeOf(member) == JSON_ARRAY) {
            /* A face may change, and an entry that is only one come and go (Duelists_PortraitsRefresh); the
             * others keep their place in the list, by which one without an id is known. */
            const JsonValue *entry, *value;
            unsigned place = 0;
            for (entry = Json_At(member, 0); entry; entry = Json_Next(entry), place++) {
                if (Duelists_FaceEntry(entry)) continue;
                h = (h ^ (place + 1)) * 16777619u;
                if (Json_TypeOf(entry) != JSON_OBJECT) {
                    h = (h ^ Json_Hash(2166136261u, entry)) * 16777619u;
                    continue;
                }
                for (value = Json_At(entry, 0); value; value = Json_Next(value)) {
                    if (!strcmp(Json_Name(value), "portrait")) continue;
                    for (name = Json_Name(value); *name; name++) h = (h ^ (unsigned char)*name) * 16777619u;
                    h = (h ^ 0xFFu) * 16777619u;
                    h = (h ^ Json_Hash(2166136261u, value)) * 16777619u;
                }
            }
            continue;
        }
        if (!strcmp(name, "data") && Json_TypeOf(member) == JSON_ARRAY) {
            int i, count = Json_Count(member), any = 0;
            unsigned dh = 2166136261u;
            for (i = 0; i < count; i++) {
                const JsonValue *entry = Json_At(member, i);
                if (map_patch(entry)) continue;
                any = 1;
                dh = (dh ^ Json_Hash(2166136261u, entry)) * 16777619u;
            }
            if (!any) continue;
            for (; *name; name++) h = (h ^ (unsigned char)*name) * 16777619u;
            h = (h ^ 0xFFu) * 16777619u;
            h = (h ^ dh) * 16777619u;
            continue;
        }
        for (; *name; name++) h = (h ^ (unsigned char)*name) * 16777619u;
        h = (h ^ 0xFFu) * 16777619u;
        mh = Json_Hash(2166136261u, member);
        h = (h ^ mh) * 16777619u;
    }
    return h;
}

/* Previous spans, manifest and file metadata kept per mod by Mods_RereadCards for Mods_RereadUndo. */
static int reread_undo_has[MODS_MAX];
static struct {
    JsonDeferred cards, fusions;
    JsonDocument *live_manifest;
    long long file_size, file_time;
} reread_undo_mod[MODS_MAX];

/* Re-read mod `index`'s mod.json exactly as the scan reads it, and accept it only when nothing
 * but its cards list and its pools changed: the newly parsed manifest (the scan's document, which
 * leaves the deferred lists out) must hash like the held one with "drops" and "decks" left out
 * (hash_without_pools), and the held fusions span hash must match the new one. On accept replace
 * the held cards span (found/filled/start/end/hash) with the new one and keep the new manifest as
 * the pools' document, since its strings are held elsewhere; return 1. On refusal change nothing,
 * write why into `why` (example: "more than cards, drops, decks, packs and the duel's screen changed") and return 0. Refused
 * when the mod is not active, broken or replay-held. */
int Mods_RereadCards(int index, char *why, size_t why_size)
{
    Mod temp;
    const JsonValue *root, *new_root;
    unsigned hash, new_hash;

    if (!at(index)) {
        snprintf(why, why_size, "no such mod");
        return 0;
    }
    if (!mods[index].active) {
        snprintf(why, why_size, "mod not active");
        return 0;
    }
    if (mods[index].broken) {
        snprintf(why, why_size, "mod broken");
        return 0;
    }
    if (Mods_ReplayHeld()) {
        snprintf(why, why_size, "replay held");
        return 0;
    }

    /* Re-read mod.json with the same code path the scan uses: read_manifest parses it with
     * Json_ParseFileDeferring over the deferred "fusions" and "cards" lists, leaving both
     * out of the document it keeps. */
    if (!read_manifest(&temp, mods[index].directory, "installed")) {
        snprintf(why, why_size, "mod.json cannot be read");
        return 0;
    }
    if (temp.broken || !temp.manifest) {
        snprintf(why, why_size, "mod.json is broken");
        if (temp.manifest) Json_Free(temp.manifest);
        return 0;
    }

    root = Json_Root(mods[index].manifest);
    new_root = Json_Root(temp.manifest);
    if (!root || !new_root || Json_TypeOf(root) != JSON_OBJECT || Json_TypeOf(new_root) != JSON_OBJECT) {
        snprintf(why, why_size, "manifest root is not an object");
        Json_Free(temp.manifest);
        return 0;
    }

    hash = hash_without_live(root);
    new_hash = hash_without_live(new_root);
    if (hash != new_hash) {
        snprintf(why, why_size, "more than cards, passwords, drops, decks, faces, stars, packs, the AI's levels, the tower, the map and the duel's screen changed");
        Json_Free(temp.manifest);
        return 0;
    }

    /* The fusions span must be unchanged too. */
    if (mods[index].fusions.hash != temp.fusions.hash) {
        snprintf(why, why_size, "fusions changed");
        Json_Free(temp.manifest);
        return 0;
    }

    /* Validate that the new cards span parses before accepting it, so
     * Mods_VisitCards will not deactivate the mod mid-game. */
    if (temp.cards.found) {
        char path[PATH_MAX_], error[128];
        JsonDocument *cards;
        if (snprintf(path, sizeof(path), "%s/mod.json", mods[index].directory) >= (int)sizeof(path) ||
            !(cards = Json_ParseDeferred(path, &temp.cards, error, sizeof(error), NULL))) {
            snprintf(why, why_size, "its cards cannot be read");
            Json_Free(temp.manifest);
            return 0;
        }
        Json_Free(cards);
    }

    /* Accept: keep the previous spans, pools document and file metadata for Mods_RereadUndo,
     * replace the held cards span with the new one and keep the new manifest as the pools'
     * document: its strings are held in many places, so it is never freed or replaced here.
     * The one the undo record held before is used by nobody now. The fusions deferred is
     * replaced too (its hash matched). */
    reread_undo_has[index] = 1;
    reread_undo_mod[index].cards = mods[index].cards;
    reread_undo_mod[index].fusions = mods[index].fusions;
    reread_undo_mod[index].file_size = mods[index].file_size;
    reread_undo_mod[index].file_time = mods[index].file_time;
    if (reread_undo_mod[index].live_manifest) Json_Free(reread_undo_mod[index].live_manifest);
    reread_undo_mod[index].live_manifest = mods[index].live_manifest;
    mods[index].cards = temp.cards;
    mods[index].fusions = temp.fusions;
    mods[index].live_manifest = temp.manifest;
    mods[index].file_size = temp.file_size;
    mods[index].file_time = temp.file_time;
    return 1;
}

void Mods_RereadUndo(int index)
{
    if (!at(index) || !reread_undo_has[index]) return;
    mods[index].cards = reread_undo_mod[index].cards;
    mods[index].fusions = reread_undo_mod[index].fusions;
    mods[index].file_size = reread_undo_mod[index].file_size;
    mods[index].file_time = reread_undo_mod[index].file_time;
    /* Put the previous pools document back and free the refused one: nothing reads it now. */
    if (mods[index].live_manifest && mods[index].live_manifest != reread_undo_mod[index].live_manifest)
        Json_Free(mods[index].live_manifest);
    mods[index].live_manifest = reread_undo_mod[index].live_manifest;
    reread_undo_mod[index].live_manifest = NULL;
    reread_undo_has[index] = 0;
}
const JsonValue *Mods_Manifest(int index) { return at(index) ? Json_Root(mods[index].manifest) : NULL; }
/* The root "drops" and "decks" are read from: the document the last accepted Save left, else the manifest's. */
const JsonValue *Mods_LiveManifest(int index)
{
    if (!at(index)) return NULL;
    if (mods[index].live_manifest) return Json_Root(mods[index].live_manifest);
    return Mods_Manifest(index);
}

/* One byte run of mod `mod` onto a list, split at the sector boundaries it crosses, as add_patch splits it. */
static int append_run(Patch **list, int *count, int *capacity, int mod, int file, int lba, int offset,
                      const unsigned char *bytes, int length)
{
    while (length > 0) {
        int here = SECTOR - offset;
        Patch *piece;
        if (here > length) here = length;
        if (*count >= *capacity) {
            int wanted = *capacity ? *capacity * 2 : 16;
            Patch *next = realloc(*list, (size_t)wanted * sizeof(*next));
            if (!next) return 0;
            *list = next;
            *capacity = wanted;
        }
        piece = &(*list)[*count];
        if (!(piece->bytes = malloc((size_t)here))) return 0;
        memcpy(piece->bytes, bytes, (size_t)here);
        piece->mod = mod;
        piece->file = file;
        piece->lba = lba;
        piece->offset = offset;
        piece->length = here;
        (*count)++;
        bytes += here;
        length -= here;
        offset = 0;
        lba++;
    }
    return 1;
}

/* disc_files[] in the order a start leaves it, which Mods_DiscSignature hashes: as the active mods' "data" names them,
 * in load order; then what else is still in use. A file nothing names any more goes. */
static void order_disc_files(void)
{
    DiscFile sorted[REGIONS_MAX];
    int number[REGIONS_MAX], placed = 0, i, e, previous = -1;
    for (i = 0; i < disc_file_count; i++) number[i] = -1;
    for (;;) {
        const JsonValue *data;
        int mod = -1;
        for (i = 0; i < mod_count; i++) {
            if (!mods[i].active || mods[i].broken) continue;
            if (previous >= 0 && Mods_Sequence(i) <= Mods_Sequence(previous)) continue;
            if (mod < 0 || Mods_Sequence(i) < Mods_Sequence(mod)) mod = i;
        }
        if (mod < 0) break;
        previous = mod;
        data = Json_Member(Mods_LiveManifest(mod), "data");
        for (e = 0; e < Json_Count(data); e++) {
            const char *file = Json_String(Json_Member(Json_At(data, e), "file"), NULL);
            int lba = -1;
            unsigned size = 0;
            if (!file || Memories_DiscOriginalFileInfo(file, &lba, &size)) continue;
            for (i = 0; i < disc_file_count; i++)
                if (disc_files[i].retail_lba == lba && number[i] < 0) number[i] = placed++;
        }
    }
    for (i = 0; i < disc_file_count; i++) {
        int used = disc_files[i].reserved != 0;
        for (e = 0; e < region_count; e++) used |= regions[e].file == i;
        for (e = 0; e < patch_count; e++) used |= patches[e].file == i;
        if (number[i] < 0 && used) number[i] = placed++;
    }
    for (i = 0; i < disc_file_count; i++) if (number[i] >= 0) sorted[number[i]] = disc_files[i];
    for (i = 0; i < region_count; i++) if (regions[i].file >= 0) regions[i].file = number[regions[i].file];
    for (i = 0; i < patch_count; i++) if (patches[i].file >= 0) patches[i].file = number[patches[i].file];
    memcpy(disc_files, sorted, (size_t)placed * sizeof(disc_files[0]));
    disc_file_count = placed;
}

int Mods_ReapplyMapPatches(int index)
{
    const JsonValue *data;
    Patch *added = NULL;
    int i, p, kept = 0, insert_at, files = disc_file_count;
    int old_count = 0, new_count = 0, capacity = 0;

    if (!at(index) || !mods[index].active || mods[index].broken) return 1;

    /* All of the mod's runs again, in its order, not the map's alone: they may stand between others. */
    data = Json_Member(Mods_LiveManifest(index), "data");
    for (i = 0; i < Json_Count(data); i++) {
        const JsonValue *entry = Json_At(data, i), *patch = Json_Member(entry, "patch");
        const char *file = Json_String(Json_Member(entry, "file"), NULL);
        int named = -1, lba = (int)Json_Number(Json_Member(entry, "lba"), 0);
        unsigned size = 0;
        if (!patch) continue;
        if (file) {
            if (Memories_DiscOriginalFileInfo(file, &lba, &size) || lba < 0) goto fail;
            if ((named = disc_file(lba, size)) < 0) goto fail;
            lba = 0;
        }
        for (p = 0; p < Json_Count(patch); p++) {
            const JsonValue *run = Json_At(patch, p);
            const long start = Json_Number(Json_Member(run, "at"), -1);
            const char *text = Json_String(Json_Member(run, "bytes"), NULL);
            unsigned char *bytes = NULL;
            const int length = start >= 0 && text ? read_bytes(text, &bytes) : -1;
            const int ok = length >= 0 && append_run(&added, &new_count, &capacity, index, named,
                                                     lba + (int)(start / SECTOR), (int)(start % SECTOR), bytes, length);
            free(bytes);
            if (!ok) goto fail;
        }
    }
    for (i = 0; i < patch_count; i++) old_count += patches[i].mod == index;
    if (patch_count - old_count + new_count > PATCHES_MAX) {
        say("%s: more than %d patched byte runs", mods[index].id, PATCHES_MAX);
        goto fail;
    }

    overrides_live = 0;
    __asm__ volatile("" ::: "memory");
    for (i = 0; i < patch_count; i++) {
        if (patches[i].mod == index) {
            free(patches[i].bytes);
            continue;
        }
        patches[kept++] = patches[i];
    }
    patch_count = kept;
    /* Before those of the mods loaded after it: a later patch wins. */
    for (insert_at = 0; insert_at < patch_count; insert_at++)
        if (Mods_Sequence(patches[insert_at].mod) > Mods_Sequence(index)) break;
    if (new_count > 0) {
        memmove(&patches[insert_at + new_count], &patches[insert_at],
                (size_t)(patch_count - insert_at) * sizeof(patches[0]));
        memcpy(&patches[insert_at], added, (size_t)new_count * sizeof(added[0]));
        patch_count += new_count;
    }
    free(added);
    order_disc_files();
    publish_overrides();
    return 1;

fail:
    for (i = 0; i < new_count; i++) free(added[i].bytes);
    free(added);
    disc_file_count = files; /* one registered just now is the last, and of nobody */
    return 0;
}

const char *Mods_Metadata(int index, const char *key) { return Json_String(Json_Member(Mods_Manifest(index), key), ""); }
const char *Mods_Directory(int index) { return at(index) ? mods[index].directory : ""; }
const char *Mods_Origin(int index) { return at(index) ? mods[index].origin : ""; }
int Mods_Active(int index) { return at(index) && mods[index].active; }
int Mods_Failed(int index) { return at(index) && (mods[index].broken || mods[index].failed); }
/* What a replay needs of a code mod's own data (mods.h): metadata and a clock, never a thing the mod does. */
int Mods_ReplayDataOptOut(int index) { return at(index) && !mods[index].replay_data; }

unsigned Mods_ReplayDataReadCount(int index) { return at(index) ? mods[index].data_read_count : 0; }

const ModsDataRead *Mods_ReplayDataReadAt(int index, unsigned which)
{
    return at(index) && which < mods[index].data_read_count ? &mods[index].data_reads[which] : NULL;
}

int Mods_ReplayDataReadOverflow(int index) { return at(index) && mods[index].data_read_overflow; }

/* The same for a test, which has no code mod to open a file: what host_open_data tells note_data_open. */
void Mods_ReplayDataNoteOpen(int index, const char *relative, const char *path, const char *mode, int opened)
{
    if (at(index) && relative && path && mode) note_data_open(&mods[index], relative, path, mode, opened);
}

void Mods_ReplayDataHook(void (*hook)(const char *id, int opt_out)) { replay_data_hook = hook; }

int Mods_ScriptGame(int index) { return at(index) && mods[index].script[0] && mods[index].script_game; }
int Mods_HasCode(int index) { return at(index) && Manifest_HasCode(Mods_Manifest(index)); }
unsigned Mods_ScriptHash(int index) { return at(index) ? mods[index].script_hash : 0; }

unsigned Mods_CodeHash(int index) { return at(index) ? mods[index].code_hash : 0; }

unsigned Mods_Sequence(int index) { return at(index) ? mods[index].sequence : 0; }

unsigned Mods_Changes(void) { return change_count; }

void Mods_OptionChanged(int index, int option)
{
    const JsonValue *spec = Mods_Option(index, option);
    if (!at(index) || !mods[index].active || !has_images(&mods[index]) || !texture_pack_unload) return;
    /* A setting that waits for a restart keeps the value it was applied with (Mods_RuntimeOption). */
    if (mods[index].restart || Json_Bool(Json_Member(spec, "restart"), 0)) return;
    load_texture_packs(-1, -1, NULL, 0);
}

int Mods_RuntimeOption(int index, int option) {
    const JsonValue *spec = Mods_Option(index, option);
    if (at(index) && mods[index].active && mods[index].runtime_options &&
        (mods[index].restart || Json_Bool(Json_Member(spec, "restart"), 0))) return mods[index].runtime_options[option];
    return Mods_OptionValue(index, option);
}
