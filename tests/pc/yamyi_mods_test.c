/* Yamyi Mods as it ships (mods/yamyi-mods/main.lua) over stand-ins of the game: what its file of colours makes of the drop
 * tables, other mods' edits and added cards among them; the Library's table; the question before the title; and what a save state
 * gives back of all three. A state is the script's yfm.state, the video memory where the text's colours are, and the text box.
 *
 * For i386, whose structures are the console's (CMakeLists.txt). */
#include "types.h"
#include "psyq/libgte.h"
#include "psyq/libgpu.h"
#include "psyq/libgs.h"
#include "game/duel_effect_states.h"
#include "game/duel_effect_text.h"
#include "game/input.h"
#include "game/library_graphics.h"
#include "game/ordering_tables.h"
#include "overlays/main_menu/frontend.h"
#include "pc/mods/lua_view.h"
#include "shipped_script.h"

static int failures;
#define EXPECT(condition)                                                     \
    do {                                                                      \
        if (!(condition)) {                                                   \
            fprintf(stderr, "yamyi_mods_test:%d: %s\n", __LINE__, #condition); \
            failures++;                                                       \
        }                                                                     \
    } while (0)

/* --- the game --------------------------------------------------------------- */

#define RAMP(slot) (vram + (232 + (slot)) * 1024 + 640)
static u16 vram[1024 * 512];
int LoadImage(RECT *r, u32 *pixels)
{
    int row;
    for (row = 0; row < r->h; row++)
        memcpy(vram + (r->y + row) * 1024 + r->x, (u16 *)pixels + row * r->w, (size_t)r->w * 2);
    return 0;
}
int DrawSync(int mode) { (void)mode; return 0; }

s16 gDuel_wSelectedCardID = 1;
u8 gMain_bActiveModeState;
LibraryState gLibrary_State;
static int cursor, seen = 0x80;
s32 Library_GetGridCursorCardId(u8 *state) { EXPECT(state == (u8 *)&gLibrary_State); return cursor; }
unsigned int Library_GetCardFlags(unsigned char *base, int index) { (void)base; EXPECT(index == cursor); return (unsigned)seen; }
static int moves_to; /* the cursor, in the Library's own frame */
void Library_UpdateScreen(void) { if (moves_to) cursor = moves_to; }

DuelEffectChannel gText_aChannels[DUEL_EFFECT_CHANNEL_COUNT];
static DuelEffectChannel *const box = &gText_aChannels[2];
void Text_ExpandSelectedCardInfo(DuelEffectChannel *one) { (void)one; }
DuelEffectChannel *DuelEffect_InitEntry(s32 index, s32 value, s32 flags) { (void)value; (void)flags; return &gText_aChannels[index]; }
void TextBox_Destroy(DuelEffectChannel *one) { (void)one; }

u8 gMain_bMenuID = 5, gMainMenu_bBackRequested;
volatile u16 gInput_awPadPressed[INPUT_PAD_COUNT], gInput_awPadHeld[INPUT_PAD_COUNT], gInput_awPadRepeat[INPUT_PAD_COUNT];
u32 gInput_dwDeferredPressed, gInput_dwDeferredRepeat;
static GsOT wheels_table;
GsOT *G32 gGraphics_apOrderingTables[4];
static int sorted, framed, left, wheel_saw;
void GsSortPoly(void *primitive, GsOT *table, unsigned short depth)
{
    (void)depth;
    EXPECT(table == &wheels_table);
    sorted++;
    framed += ((const u8 *)primitive)[7] == 0x2C && ((const u16 *)primitive)[11] == 13; /* a piece of the frame's page */
}
void SD_SEPlay(s32 id, s32 volume, s32 pan) { (void)id; (void)volume; (void)pan; }
static u16 buttons;
void Input_UpdatePads(void) { gInput_awPadPressed[0] = gInput_awPadHeld[0] = gInput_awPadRepeat[0] = buttons; }
s32 MainMenu_UpdateFrontendMenu(void) { wheel_saw |= gInput_awPadPressed[0]; return 0; }
void MainMenu_StartFrontendEntryTransition(s32 mode) { left += mode == 1 && gMainMenu_bBackRequested; }

static const ScriptName names_of_the_game[] = {
    FUNCTION_NAME(LoadImage), FUNCTION_NAME(DrawSync), VARIABLE_NAME(gDuel_wSelectedCardID), VARIABLE_NAME(gMain_bActiveModeState),
    VARIABLE_NAME(gLibrary_State), FUNCTION_NAME(Library_GetGridCursorCardId), FUNCTION_NAME(Library_GetCardFlags),
    FUNCTION_NAME(Library_UpdateScreen), VARIABLE_NAME(gText_aChannels), FUNCTION_NAME(Text_ExpandSelectedCardInfo),
    FUNCTION_NAME(DuelEffect_InitEntry), FUNCTION_NAME(TextBox_Destroy), VARIABLE_NAME(gMain_bMenuID), VARIABLE_NAME(gMainMenu_bBackRequested),
    VARIABLE_NAME(gInput_awPadPressed), VARIABLE_NAME(gInput_awPadHeld), VARIABLE_NAME(gInput_awPadRepeat),
    VARIABLE_NAME(gInput_dwDeferredPressed), VARIABLE_NAME(gInput_dwDeferredRepeat), VARIABLE_NAME(gGraphics_apOrderingTables),
    FUNCTION_NAME(GsSortPoly), FUNCTION_NAME(SD_SEPlay), FUNCTION_NAME(Input_UpdatePads), FUNCTION_NAME(MainMenu_UpdateFrontendMenu),
    FUNCTION_NAME(MainMenu_StartFrontendEntryTransition), {NULL, NULL}};
static int packets_begin(MemoriesScriptPackets *kept, int last) { (void)kept; (void)last; return 1; }
static void packets_end(const MemoriesScriptPackets *kept) { (void)kept; }

/* --- the cards and duelists -------------------------------------------------- */

#define CARDS 723 /* the last one a mod's */
static int card_count(void) { return CARDS; }
static int card(int id, MemoriesLuaCard *out)
{
    if (id < 1 || id > CARDS) return 0;
    snprintf(out->name, sizeof(out->name), id == 1 ? "Blue-Eyes" : id == 2 ? "R\xC3\xA9sum\xC3\xA9" : "Card %d", id);
    return 1;
}
static int card_find(const char *name) { return !strcmp(name, "Blue-Eyes") ? 1 : -1; }
static int duelist_count(void) { return 3; }
/* The second has a name of a mod's; the third is a mod's own, and has no table on the disc. */
static int duelist(int id, MemoriesLuaDuelist *out)
{
    static const char *const named[] = {"", "Opponent", "Renamed", "Added"};
    if (id < 1 || id > 3) return 0;
    snprintf(out->name, sizeof(out->name), "%s", named[id]);
    out->base = id == 3 ? 1 : id;
    return 1;
}
static int duelist_find(const char *name) { return !strcmp(name, "Name on the disc") ? 2 : -1; }
static const unsigned short *pool(int id, int which, int *count)
{
    static unsigned short row[CARDS];
    memset(row, 0, sizeof(row));
    if (id == 1) row[0] = 2048;
    if (id == 1 && which == 2) row[0] = 2028, row[CARDS - 1] = 20; /* a pool that a mod edited */
    if (id == 2) row[3] = 40, row[4] = 2008;
    *count = CARDS;
    return row;
}
static const MemoriesLuaView view = {.card_count = card_count, .card = card, .card_find = card_find, .duelist_count = duelist_count,
                                     .duelist = duelist, .duelist_find = duelist_find, .pool = pool};
static const MemoriesLuaView *view_now = &view;

/* --- the host --------------------------------------------------------------- */

typedef struct { const char *key; int normal, now; } Setting;
static Setting settings[] = {{"confirm_exit", 1, 0}, {"rarity_name_colors", 0, 0}, {"drops", 1, 0}, {"show_score", 1, 0}, {"drop_rows", 3, 0},
    {"drop_sort", 0, 0}, {"drop_x", 8, 0}, {"drop_y", 8, 0}, {"default_answer", 1, 0}, {"tint_title", 1, 0}, {"tint_chosen", 1, 0},
    {"tint_dimmed", 0, 0}, {"tint_ok", 0, 0}, {"tint_cancel", 0, 0}, {NULL, 0, 0}};
static void set(const char *key, int value)
{
    for (Setting *one = settings; one->key; one++) if (!strcmp(one->key, key)) one->now = value;
}
static int host_setting(void *context, const char *key, int fallback)
{
    (void)context;
    for (const Setting *one = settings; one->key; one++) if (!strcmp(one->key, key)) return one->now;
    EXPECT(!"a setting of the manifest's");
    return fallback;
}
static int host_disc_file(void *context, const char *path, unsigned *size)
{
    (void)context;
    EXPECT(!strcmp(path, "\\DATA\\WA_MRG.MRG;1"));
    *size = 0x2000000;
    return 0;
}
/* The ramps' sector: white, a grey in the others, and an empty last one. */
static int host_disc_read(void *context, int sector, int sectors, void *out)
{
    u16 *words = out;
    int i;
    (void)context;
    memset(out, 0, (size_t)sectors * 2048);
    if (sector == 5826) for (i = 0; i < 7 * 16; i++) words[i] = (u16)(i % 16 * 2 * 0x421);
    return sectors;
}
/* The player's file, NULL for none; and one written. */
static const char *ini;
static char written[64 * 1024];
static struct { int writing; size_t at; } file;
static void *host_open_data(void *context, const char *path, const char *mode)
{
    (void)context;
    EXPECT(!strcmp(path, "card_name_color.ini"));
    file.writing = *mode == 'w', file.at = 0;
    return file.writing || ini ? &file : NULL;
}
static int host_close_data(void *context, void *one) { (void)context; (void)one; return 0; }
static size_t host_read_data(void *context, void *one, void *out, size_t size)
{
    const size_t rest = strlen(ini) - file.at, count = size < rest ? size : rest;
    (void)context; (void)one;
    memcpy(out, ini + file.at, count);
    file.at += count;
    return count;
}
static size_t host_write_data(void *context, void *one, const void *data, size_t size)
{
    (void)context; (void)one;
    if (file.at + size >= sizeof(written)) return 0;
    memcpy(written + file.at, data, size);
    written[file.at += size] = 0;
    return size;
}
static const char *menu;
static int menu_down = 1;
static const char *host_menu_open(void *context, int *down) { (void)context; *down = menu_down; return menu; }
static int host_menu_height(void *context) { (void)context; return 26; }
/* What the overlay writes, a line each. */
static char panel[4096];
static int canvas = 1280;
static void host_overlay_size(void *context, int *w, int *h, int *scale) { (void)context; *w = canvas, *h = canvas * 3 / 4, *scale = 2; }
static int host_text_width(void *context, const char *text, int scale) { (void)context; return (int)strlen(text) * 6 * scale; }
static void host_draw_text(void *context, int x, int middle, const char *text, unsigned long rgb, int scale)
{
    (void)context; (void)x; (void)middle; (void)rgb; (void)scale;
    strcat(strcat(panel, text), "\n");
}
static void host_fill(void *context, int x, int y, int w, int h, unsigned long rgb, unsigned alpha)
{
    (void)context; (void)rgb; (void)alpha;
    EXPECT(x >= 0 && y >= 26 && x + w <= canvas && y + h <= canvas * 3 / 4);
}

static MemoriesLua *lua;
static void calls(const char *name)
{
    if (!MemoriesLua_Call(lua, name, MEMORIES_LUA_CALLBACK_BUDGET)) script_failed(lua);
}
/* The mod in a game that has just started, with this file. */
static void start(const char *text)
{
    static const MemoriesLuaHost host = {
        .mod_id = "yamyi-mods", .mod_directory = "mods/yamyi-mods", .setting = host_setting, .disc_file = host_disc_file,
        .disc_read = host_disc_read, .open_data = host_open_data, .close_data = host_close_data, .read_data = host_read_data,
        .write_data = host_write_data, .menu_open = host_menu_open, .menu_height = host_menu_height, .overlay_size = host_overlay_size,
        .text_width = host_text_width, .draw_text = host_draw_text, .fill = host_fill, .view = &view_now};
    if (lua) LuaGame_Close(lua), MemoriesLua_Free(lua);
    script_hook_count = 0;
    script_names = names_of_the_game;
    LuaGame_SetPackets(packets_begin, packets_end);
    gGraphics_apOrderingTables[1] = &wheels_table;
    for (Setting *one = settings; one->key; one++) one->now = one->normal;
    for (int slot = 0; slot < 8; slot++) for (int i = 0; i < 16; i++) RAMP(slot)[i] = slot < 7 ? (u16)(i * 2 * 0x421) : 0;
    ini = text, written[0] = 0, menu = NULL, menu_down = 1;
    memset(gText_aChannels, 0, sizeof(gText_aChannels));
    gMain_bActiveModeState = 0, cursor = 1, moves_to = 0;
    lua = script_start(&host);
}
/* The file is read over some frames. */
static void read_in(void)
{
    int frames;
    for (frames = 0; frames < 200; frames++) calls("frame");
    script_run(lua, "assert(#yfm.state.cards == 723, 'the file is read')");
}

/* --- the file ---------------------------------------------------------------- */

static void colours(void)
{
    /* In any order, with names loosely written; 723 is in one pool alone, 4 and 5 the renamed duelist's, 6 nobody's. */
    start("[tiers]\nrare_threshold = 20\nRare Color = blue\nundroppable_color = red\ndefault_color = white\nrarest_threshold = 10\nrarest_color=green\n"
          "[cards]\nBlue-Eyes = 6\n7 = Good Pink\n8 = nothing\n9 = 8\nnobody = blue\n"
          "[Colours]\r\nwhite=0\r\nblue = 2\nred = 6\ngreen = 3\ngood pink = 7 (0, 20 ,30)\nbad = 5 (-1,20,30)\nworse = 4 (1,2)\n"
          "[duelist_tiers]\nName on the disc = quarter\n[duelist tier multipliers]\nquarter = .25\n[else]\nblue = 1\n");
    set("rarity_name_colors", 1);
    read_in();
    script_run(lua, "local c, r = yfm.state.cards, yfm.state.ramps\n"
                    "assert(c:byte(723) == 2, 'an added card, in a pool that a mod edited')\n"
                    "assert(c:byte(4) == 3, 'the disc\\'s name of a duelist that a mod renamed')\n"
                    "assert(c:byte(5) == 0 and c:byte(6) == 6 and c:byte(722) == 6)\n"
                    "assert(c:byte(1) == 6 and c:byte(7) == 7 and c:byte(8) == 6 and c:byte(9) == 6, 'pinned')\n"
                    "assert(r == '\\7\\0\\20\\30', 'the one colour that is well built')");
    EXPECT(!written[0]);
    /* A card that scores nothing can still be won. */
    start("[tiers]\nlow_threshold = 1\nlow_color = 2\nundroppable_color = 6\n[duelist_tier_multipliers]\nnone = 0\n[duelist_tiers]\nopponent = none\n");
    set("rarity_name_colors", 1);
    read_in();
    script_run(lua, "assert(yfm.state.cards:byte(723) == 2 and yfm.state.cards:byte(6) == 6 and yfm.state.cards:byte(5) == 255)");
}

/* With no file one is written, of this run's cards and duelists, and read. */
static void first_file(void)
{
    start(NULL);
    set("rarity_name_colors", 1);
    read_in();
    EXPECT(strstr(written, "\nOpponent = tutorial\nRenamed = tutorial\n\n[rank_multipliers]\n") && !strstr(written, "Added"));
    EXPECT(strstr(written, "\n#Blue-Eyes = white\n#R\xC3\xA9sum\xC3\xA9 = white\n#Card 3 = white\n") && strstr(written, "\n#Card 723 = white\n"));
    /* 20 by 2 for the duelist: past every tier. 40 of three pools, the best by 1: too. */
    script_run(lua, "assert(yfm.state.cards:byte(723) == 0 and yfm.state.cards:byte(4) == 0 and yfm.state.cards:byte(6) == 7)\n"
                    "assert(yfm.state.ramps == '\\7\\255\\0\\255')");
}

/* --- the Library's table ----------------------------------------------------- */

static int shows(const char *lines)
{
    panel[0] = 0;
    calls("overlay");
    if (!strcmp(panel, lines)) return 1;
    fprintf(stderr, "the panel is\n%sand not\n%s", panel, lines);
    return 0;
}
#define HEADS "DUELIST\nRANK\nWEIGHT\nSCORE\n"
static void library(void)
{
    static const struct { const char *text; int score; } multipliers[] = {
        {"1.25", 25}, {"0", 0}, {".5", 10}, {"-.5", 20}, {"junk", 20}, {"2oops", 20}, {"99999999999999999999999999999999999", 200}, {"+3.", 60}};
    size_t i;
    start("[rank_multipliers]\nb_c_d = 2\nS/A-TEC = 0.5\n");
    gMain_bActiveModeState = 0x44, ((u8 *)&gLibrary_State)[0] = 1;
    read_in(); /* with the names' colours off: the panel wants the file */
    EXPECT(shows("Blue-Eyes\n#1\n" HEADS "Opponent\nS/A POW\n2048/2048\n2048\n"));
    set("drop_sort", 1); /* the lower weight wins by its score */
    calls("frame");
    EXPECT(shows("Blue-Eyes\n#1\n" HEADS "Opponent\nB/C/D\n2028/2048\n4056\n"));
    set("show_score", 0);
    EXPECT(shows("Blue-Eyes\n#1\nDUELIST\nRANK\nWEIGHT\nOpponent\nB/C/D\n2028/2048\n"));
    set("show_score", 1), set("drop_sort", 99); /* a file edited by hand */
    moves_to = 723;
    CALL(Library_UpdateScreen)(); /* there in the frame that the cursor moves in */
    EXPECT(shows("Card 723\n#723\n" HEADS "Opponent\nB/C/D\n20/2048\n40\n"));
    moves_to = 2;
    CALL(Library_UpdateScreen)();
    EXPECT(shows("R?sum?\n#2\nNo duelist drops this card\n"));
    seen = 0; /* a cell that the Library does not show yet */
    EXPECT(shows(""));
    seen = 0x80, set("drops", 0);
    EXPECT(shows(""));
    set("drops", 1), canvas = 200;
    EXPECT(shows(""));
    canvas = 1280, ((u8 *)&gLibrary_State)[0] = 2; /* the card's own screen */
    EXPECT(shows(""));
    for (i = 0; i < sizeof(multipliers) / sizeof(multipliers[0]); i++) {
        char text[256], lines[256];
        snprintf(text, sizeof(text), "[duelist_tiers]\nopponent = it\n[duelist_tier_multipliers]\nit = %s\n", multipliers[i].text);
        snprintf(lines, sizeof(lines), "Card 723\n#723\n" HEADS "Opponent\nB/C/D\n20/2048\n%d\n", multipliers[i].score);
        start(text);
        gMain_bActiveModeState = 0x44, ((u8 *)&gLibrary_State)[0] = 1, cursor = 723;
        read_in();
        EXPECT(shows(lines));
    }
}

/* --- a state ---------------------------------------------------------------- */

static unsigned char state_table[MEMORIES_LUA_STATE_SIZE];
static u16 state_ramps[8][16];
static DuelEffectChannel state_box;
static void save(void)
{
    int i;
    if (!MemoriesLuaYfm_PackState(lua, state_table, sizeof(state_table))) script_failed(lua);
    for (i = 0; i < 8; i++) memcpy(state_ramps[i], RAMP(i), sizeof(state_ramps[i]));
    state_box = *box;
}
static void load(void)
{
    int i;
    if (!MemoriesLuaYfm_UnpackState(lua, state_table, sizeof(state_table))) script_failed(lua);
    for (i = 0; i < 8; i++) memcpy(RAMP(i), state_ramps[i], sizeof(state_ramps[i]));
    *box = state_box;
    calls("reset");
}

static void text_command(u8 command)
{
    static u8 stream[2];
    stream[0] = command;
    box->streams[0] = stream;
    box->stream_index = 0;
    CALL(Text_ExpandSelectedCardInfo)(box);
}
static int empty(const u16 *ramp)
{
    int i;
    for (i = 0; i < 16; i++) if (ramp[i]) return 0;
    return 1;
}

static const u8 NAME = 0x20, DESCRIPTION = 0x40;
static const char MAGENTA[] = "[Colors]\nmagenta = 7 (255,0,255)\n[cards]\n1 = magenta\n";
static void starts_coloured(const char *text)
{
    start(text);
    set("rarity_name_colors", 1);
    gDuel_wSelectedCardID = 1;
    read_in();
}

static void names(void)
{
    u16 drawn[16];

    starts_coloured(MAGENTA);
    box->color_index = 2;
    EXPECT(empty(RAMP(7)));
    text_command(NAME);
    EXPECT(box->color_index == 7 && RAMP(7)[15] == 0x781E && RAMP(7)[0] == 0);
    memcpy(drawn, RAMP(7), sizeof(drawn));
    calls("frame");
    save();

    /* The name is on the screen in that ramp, and stays in it. */
    text_command(DESCRIPTION);
    EXPECT(box->color_index == 2);
    load();
    EXPECT(!memcmp(RAMP(7), drawn, sizeof(drawn)) && box->color_index == 7);
    calls("frame");
    EXPECT(!memcmp(RAMP(7), drawn, sizeof(drawn)) && box->color_index == 7);
    text_command(DESCRIPTION); /* and the text after it has the game's colour */
    EXPECT(box->color_index == 2);

    /* So also where the colours were off since. */
    set("rarity_name_colors", 0);
    calls("frame");
    EXPECT(empty(RAMP(7)));
    set("rarity_name_colors", 1);
    load();
    EXPECT(!memcmp(RAMP(7), drawn, sizeof(drawn)) && box->color_index == 7);

    /* Off as it is loaded: the game's own again, with nothing of the mod's left. */
    set("rarity_name_colors", 0);
    load();
    EXPECT(empty(RAMP(7)) && box->color_index == 2);
    set("rarity_name_colors", 1);

    /* A state from before any name was coloured has no ramp of ours, and the next name brings it. */
    save();
    text_command(NAME);
    EXPECT(!empty(RAMP(7)));
    load();
    EXPECT(empty(RAMP(7)) && box->color_index == 2);
    text_command(NAME);
    EXPECT(!memcmp(RAMP(7), drawn, sizeof(drawn)));

    /* A box used again, or gone, without its description, and one that has another card's text. */
    EXPECT(CALL(DuelEffect_InitEntry)(2, 0, 0) == box);
    box->color_index = 7; /* the game's own choice now */
    text_command(DESCRIPTION);
    EXPECT(box->color_index == 7);
    box->color_index = 1;
    text_command(NAME);
    CALL(TextBox_Destroy)(box);
    EXPECT(box->color_index == 1);
    text_command(0x30);
    EXPECT(box->color_index == 1);
    gDuel_wSelectedCardID = 3; /* no colour of the file's */
    text_command(NAME);
    EXPECT(box->color_index == 1);

    /* The mod turned off with a name on the screen. */
    gDuel_wSelectedCardID = 1;
    text_command(NAME);
    EXPECT(box->color_index == 7);
    calls("stop");
    EXPECT(box->color_index == 1 && empty(RAMP(7)));
}

/* A state of a game that had another file. */
static void another_file(void)
{
    int i;
    starts_coloured("[Colors]\nmagenta = 7 (255,0,255)\nmine = 5 (0,0,255)\n[cards]\n1 = mine\n");
    box->color_index = 2;
    text_command(NAME);
    EXPECT(box->color_index == 5 && RAMP(5)[15] == 30 << 10);
    save();

    /* Its sixth ramp is the disc's again, but not while a name is in it; the slot of both files has the colour of ours. */
    starts_coloured(MAGENTA);
    memset(state_ramps[7], 0x11, sizeof(state_ramps[7]));
    load();
    calls("frame");
    EXPECT(box->color_index == 5 && RAMP(5)[15] == 30 << 10 && RAMP(7)[15] == 0x781E);
    text_command(DESCRIPTION);
    calls("frame");
    EXPECT(box->color_index == 2 && RAMP(5)[15] == 30 * 0x421);

    /* One whose file has nothing for the name's colour, which is empty on the disc: the name is there still, also once its box
     * is on the description, until the colours are off. */
    text_command(NAME);
    save();
    starts_coloured("[Colors]\ngreen = 3 (0,255,0)\n[cards]\n1 = green\n");
    load();
    for (i = 0; i < 3; i++) {
        calls("frame");
        EXPECT(box->color_index == (i < 2 ? 7 : 2) && RAMP(7)[15] == 0x781E);
        if (i == 1) text_command(DESCRIPTION);
    }
    text_command(NAME);
    EXPECT(box->color_index == 3 && RAMP(3)[15] == 30 << 5);
    set("rarity_name_colors", 0);
    calls("frame");
    EXPECT(empty(RAMP(7)) && RAMP(3)[15] == 30 * 0x421);

    /* In a game that has just started, before the file is read. */
    starts_coloured(MAGENTA);
    text_command(NAME);
    save();
    start(MAGENTA);
    set("rarity_name_colors", 1);
    load();
    calls("frame");
    EXPECT(box->color_index == 7 && RAMP(7)[15] == 0x781E);
    read_in();
    EXPECT(box->color_index == 7 && RAMP(7)[15] == 0x781E);
}

/* --- the question ------------------------------------------------------------ */

/* One frame of the menu wheel, as the game goes through it: the question is up when something was drawn over the wheel. */
static int up;
static int wheel(u16 pressed)
{
    buttons = pressed;
    sorted = framed = 0;
    CALL(Input_UpdatePads)();
    if (up) EXPECT(!gInput_awPadPressed[0] && !gInput_awPadRepeat[0]); /* its own before anything else reads them */
    CALL(MainMenu_UpdateFrontendMenu)();
    calls("frame");
    up = sorted != 0;
    return sorted;
}
static void circle(void)
{
    gMainMenu_bBackRequested = 1;
    CALL(MainMenu_StartFrontendEntryTransition)(1);
    up = 1; /* if it asks */
}
static void loads(void) { load(), up = 0; }

static void question(void)
{
    int drawn;
    start(NULL);
    left = up = 0;
    EXPECT(!wheel(0));
    gInput_dwDeferredPressed = gInput_dwDeferredRepeat = PAD_BUTTON_CANCEL | PAD_BUTTON_CROSS;
    circle();
    EXPECT(!left && !gMainMenu_bBackRequested);
    EXPECT(gInput_dwDeferredPressed == PAD_BUTTON_CROSS && gInput_dwDeferredRepeat == PAD_BUTTON_CROSS);
    drawn = wheel(PAD_BUTTON_CANCEL);
    EXPECT(drawn && framed);
    EXPECT(wheel(PAD_BUTTON_CANCEL) == drawn); /* the press that opened it is no answer */
    EXPECT(wheel(0) == drawn);
    save();
    wheel(PAD_BUTTON_CANCEL);
    EXPECT(!wheel(0) && !left);

    /* It is up still, waits for its answer, and the wheel under it sees no buttons. */
    loads();
    wheel_saw = 0;
    EXPECT(wheel(0) == drawn && framed);
    EXPECT(wheel(PAD_DIRECTION_LEFT) == drawn);
    save(); /* with the other answer chosen */
    wheel(PAD_BUTTON_CANCEL);
    loads();
    up = 1;
    EXPECT(!left);
    wheel(PAD_BUTTON_CROSS);
    EXPECT(left == 1 && gMainMenu_bBackRequested && !wheel_saw && !wheel(0));
    gMainMenu_bBackRequested = 0;

    /* In a game that has just started: its art is in the state's video memory. */
    start(NULL);
    loads();
    EXPECT(wheel(0) == drawn && framed);

    /* A state without it closes it. */
    wheel(PAD_BUTTON_CANCEL);
    EXPECT(!wheel(0));
    save();
    circle();
    EXPECT(wheel(0));
    loads();
    EXPECT(!wheel(0));

    /* Switched off, the leave is the game's; as a state with it is loaded, it is not asked. */
    circle();
    EXPECT(wheel(0));
    save();
    set("confirm_exit", 0);
    loads();
    EXPECT(!wheel(0));
    left = 0;
    circle();
    EXPECT(left == 1);
    up = gMainMenu_bBackRequested = 0, set("confirm_exit", 1);

    /* The Circle that closes one of the port's screens leaves nothing, and asks nothing; one that opens takes the question away. */
    menu = "save";
    wheel(0);
    menu = NULL;
    circle();
    EXPECT(left == 1 && !gMainMenu_bBackRequested && !(up = 0) && !wheel(0));
    wheel(0), wheel(0);
    circle();
    EXPECT(wheel(0));
    menu = "decks";
    EXPECT(!wheel(0));
    menu = NULL;
    wheel(0), wheel(0), wheel(0);

    /* A menu of the bar has the buttons, and the question waits behind it, also for the press that closes it to end. */
    circle();
    EXPECT(wheel(0) == drawn);
    menu = "bar";
    EXPECT(wheel(PAD_BUTTON_CROSS) == drawn);
    menu = NULL;
    EXPECT(wheel(PAD_BUTTON_CANCEL) == drawn && wheel(0) == drawn);
    /* The bar alone, over a phone's picture, has none: it can be asked under it, and answered. */
    menu = "bar", menu_down = 0;
    wheel(PAD_BUTTON_CANCEL);
    EXPECT(!wheel(0));
    circle();
    EXPECT(wheel(0) == drawn && left == 1);
    wheel(PAD_DIRECTION_LEFT);
    wheel(PAD_BUTTON_CROSS);
    EXPECT(left == 2 && !wheel(0));
    gMainMenu_bBackRequested = 0;

    /* The wheel gone, or the mod off, it is gone. */
    menu = NULL;
    circle();
    EXPECT(wheel(0));
    calls("frame");
    EXPECT(!(up = 0) && !wheel(0));
    circle();
    EXPECT(wheel(0));
    calls("stop");
    EXPECT(!(up = 0) && !wheel(0));
}

int main(void)
{
    colours();
    first_file();
    library();
    names();
    another_file();
    question();
    if (failures) return 1;
    puts("Yamyi Mods: the file, other mods' and added cards' drops, the Library's table, the colours, the question and states passed");
    return 0;
}
