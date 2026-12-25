/* yfm.ui (editor_ui.c) on a canvas of its own: the menu, the disc and the card
 * art are stubbed, so every expected pixel is written by hand. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pc/cards/art.h"
#include "pc/cards/card_picture.h"
#include "pc/cards/disc_card.h"
#include "pc/mods/lua_runtime.h"
#include "pc/platform/editor_ui.h"
#include "pc/platform/menu.h"
#include "pc/platform/paths.h"
#include "pc/third_party/lua/lauxlib.h"
#include "pc/third_party/lua/lua.h"
#include "pc/third_party/lua/lualib.h"

enum { CANVAS_WIDTH = 240, CANVAS_HEIGHT = 220, CANVAS_STRIDE = 256 };
#define CANVAS_FILL 0xFF112233u

/* The record's colours: BGR555, 0 see-through (card_picture.c widens them). */
#define ART_00 0x001Fu   /* red */
#define ART_10 0x03E0u   /* green */
#define ART_01 0x7C00u   /* blue */
#define ART_LAST 0x7FFFu /* white */
#define REST 0x294Au     /* grey, in both pictures */
#define THUMB_00 0x0010u
#define THUMB_10 0x03E0u
#define THUMB_01 0x7C00u
#define THUMB_LAST 0x7FFFu

/* BGR555 as card_picture.c makes it: each channel widened, the top byte opaque. */
#define RGBA(c)                                                                                                       \
    (0xFF000000u | ((((c) & 0x1Fu) * 8u + (((c) & 0x1Fu) >> 2)) << 16) |                                                \
     (((((c) >> 5) & 0x1Fu) * 8u + ((((c) >> 5) & 0x1Fu) >> 2)) << 8) |                                                 \
     ((((c) >> 10) & 0x1Fu) * 8u + ((((c) >> 10) & 0x1Fu) >> 2)))

static EditorUi ui;
static MenuCanvas canvas;
static uint32_t canvas_pixels[CANVAS_HEIGHT * CANVAS_STRIDE];
static lua_State *L;

static int disc_calls, art_calls, art_see_calls;
static int last_card;
static char last_path[1200];

/* --- stubs -------------------------------------------------------------- */

int Menu_Scale(void) { return 1; }
int Menu_TouchTarget(void) { return 0; }

void Menu_DrawTextScaled(MenuCanvas *target, int x, int y, const char *text, uint32_t color, int scale)
{
    (void)target;
    (void)x;
    (void)y;
    (void)text;
    (void)color;
    (void)scale;
}

int Menu_TextWidthScaled(const char *text, int scale) { return (int)strlen(text) * 7 * scale; }

char *MemoriesLua_ReadScript(const char *directory, const char *file, size_t *size, char *why, size_t why_size)
{
    (void)directory;
    (void)file;
    (void)size;
    snprintf(why, why_size, "no script");
    return NULL;
}

/* A record filled by hand: the first row's two pixels, the second row's first,
 * the last one, each with a palette entry of its own; the first row's third is
 * index 0, whose colour is 0, see-through; every other is REST, so that a pixel
 * drawn where none should be leaves a mark. */
static void put_index(unsigned char *record, int offset, int at, unsigned char entry) { record[offset + at] = entry; }

static void put_colour(unsigned char *record, int offset, int entry, unsigned value)
{
    record[offset + entry * 2] = (unsigned char)(value & 0xFF);
    record[offset + entry * 2 + 1] = (unsigned char)(value >> 8);
}

static void fill_record(unsigned char *record)
{
    memset(record, 0, CARD_ART_RECORD);
    memset(record + CARD_ART_PIXELS, 5, CARD_ART_WIDTH * CARD_ART_HEIGHT);
    memset(record + CARD_THUMB_PIXELS, 5, CARD_THUMB_WIDTH * CARD_THUMB_HEIGHT);
    put_colour(record, CARD_ART_CLUT, 5, REST);
    put_colour(record, CARD_THUMB_CLUT, 5, REST);
    put_index(record, CARD_ART_PIXELS, 2, 0);
    put_index(record, CARD_THUMB_PIXELS, 2, 0);
    put_index(record, CARD_ART_PIXELS, 0, 1);
    put_colour(record, CARD_ART_CLUT, 1, ART_00);
    put_index(record, CARD_ART_PIXELS, 1, 2);
    put_colour(record, CARD_ART_CLUT, 2, ART_10);
    put_index(record, CARD_ART_PIXELS, CARD_ART_WIDTH, 3);
    put_colour(record, CARD_ART_CLUT, 3, ART_01);
    put_index(record, CARD_ART_PIXELS, CARD_ART_WIDTH * CARD_ART_HEIGHT - 1, 4);
    put_colour(record, CARD_ART_CLUT, 4, ART_LAST);
    put_index(record, CARD_THUMB_PIXELS, 0, 1);
    put_colour(record, CARD_THUMB_CLUT, 1, THUMB_00);
    put_index(record, CARD_THUMB_PIXELS, 1, 2);
    put_colour(record, CARD_THUMB_CLUT, 2, THUMB_10);
    put_index(record, CARD_THUMB_PIXELS, CARD_THUMB_WIDTH, 3);
    put_colour(record, CARD_THUMB_CLUT, 3, THUMB_01);
    put_index(record, CARD_THUMB_PIXELS, CARD_THUMB_WIDTH * CARD_THUMB_HEIGHT - 1, 4);
    put_colour(record, CARD_THUMB_CLUT, 4, THUMB_LAST);
}

int DiscCard_Record(int card, unsigned char *record)
{
    disc_calls++;
    last_card = card;
    if (card == 999) return 0;
    fill_record(record);
    return 1;
}

int CardArt_FromImage(const char *path, unsigned char *record, char *why, size_t why_size)
{
    art_calls++;
    snprintf(last_path, sizeof(last_path), "%s", path);
    if (strstr(path, "missing") != NULL) {
        snprintf(why, why_size, "%s is not a PNG it could read", path); /* as art.c says it */
        return 0;
    }
    fill_record(record);
    return 1;
}

int CardArt_FromImageSeeThrough(const char *path, unsigned char *record, char *why, size_t why_size)
{
    art_see_calls++;
    snprintf(last_path, sizeof(last_path), "%s", path);
    (void)why;
    (void)why_size;
    fill_record(record);
    return 1;
}

static int face_calls;
int CardArt_PortraitFromImage(const char *path, unsigned char *record, char *why, size_t why_size)
{
    int i;
    face_calls++;
    if (strstr(path, "missing") != NULL) {
        snprintf(why, why_size, "%s is not a PNG it could read", path);
        return 0;
    }
    /* Its left half red, its right half blue. */
    memset(record, 0, PORTRAIT_RECORD);
    for (i = 0; i < PORTRAIT_PIXELS; i++) record[i] = i % PORTRAIT_SIDE >= PORTRAIT_SIDE / 2;
    record[PORTRAIT_PIXELS] = 0x1F;
    record[PORTRAIT_PIXELS + 3] = 0x7C;
    return 1;
}

/* --- harness ------------------------------------------------------------ */

/* The editor's chooser (EditorWindow_SetPicturePicker's pick, yfm.ui.choose_picture). */
static int choose_calls, choose_card, choose_refuses;
static char choose_stem[128], choose_key[128];
static int test_choose(void *context, const char *stem, int card, const char *key, char *why, size_t why_size)
{
    (void)context;
    choose_calls++;
    choose_card = card;
    snprintf(choose_stem, sizeof(choose_stem), "%s", stem ? stem : "");
    snprintf(choose_key, sizeof(choose_key), "%s", key ? key : "");
    if (!choose_refuses) return 1;
    snprintf(why, why_size, "the chooser said no");
    return 0;
}

/* The editor's drop (EditorWindow_SetPicturePicker's, yfm.ui.drop_picture). */
static int drop_calls, drop_answer;
static char drop_folder[1024], drop_relative[1024];
static int test_drop(const char *mod_directory, const char *relative)
{
    drop_calls++;
    snprintf(drop_folder, sizeof(drop_folder), "%s", mod_directory);
    snprintf(drop_relative, sizeof(drop_relative), "%s", relative);
    return drop_answer;
}

static void reset_ui(void)
{
    for (int i = 0; i < CANVAS_HEIGHT * CANVAS_STRIDE; i++) canvas_pixels[i] = CANVAS_FILL;
    ui.canvas = &canvas;
    ui.clipped = 0;
    ui.closing = 0;
    ui.directory = NULL;
    ui.mod[0] = ui.folder[0] = '\0';
    ui.choose = NULL;
    choose_calls = choose_card = choose_refuses = 0;
    choose_stem[0] = choose_key[0] = '\0';
    ui.drop = NULL;
    drop_calls = drop_answer = 0;
    drop_folder[0] = drop_relative[0] = '\0';
    memset(ui.pictures, 0, sizeof(ui.pictures));
    ui.picture_count = ui.picture_next = 0;
    disc_calls = art_calls = art_see_calls = 0;
    last_card = 0;
    last_path[0] = '\0';
}

static void setup(void)
{
    memset(&ui, 0, sizeof(ui));
    canvas.pixels = canvas_pixels;
    canvas.stride = CANVAS_STRIDE;
    canvas.width = CANVAS_WIDTH;
    canvas.height = CANVAS_HEIGHT;
    canvas.alpha = 0;
    reset_ui();
    L = luaL_newstate();
    assert(L != NULL);
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 2);
    lua_newtable(L);
    lua_setglobal(L, "yfm");
    lua_pushlightuserdata(L, &ui);
    EditorUi_Install(L);
}

static void teardown(void) { lua_close(L); }

static void run(const char *line)
{
    int status = luaL_loadstring(L, line);
    if (status == LUA_OK) status = lua_pcall(L, 0, 0, 0);
    if (status != LUA_OK) fprintf(stderr, "lua: %s\n", lua_tostring(L, -1));
    assert(status == LUA_OK);
}

static uint32_t at(int x, int y) { return canvas_pixels[(size_t)y * CANVAS_STRIDE + (size_t)x]; }

static int global_is_nil(const char *name)
{
    int value;
    lua_getglobal(L, name);
    value = lua_isnil(L, -1);
    lua_pop(L, 1);
    return value;
}

static int global_is_true(const char *name)
{
    int value;
    lua_getglobal(L, name);
    value = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return value;
}

static const char *global_text(const char *name)
{
    const char *value;
    lua_getglobal(L, name);
    value = lua_tostring(L, -1);
    lua_pop(L, 1);
    return value ? value : "";
}

/* Everything outside the rectangle still holds the canvas's colour, the stride's margin too. */
static void outside_unchanged(int x, int y, int w, int h)
{
    for (int row = 0; row < CANVAS_HEIGHT; row++)
        for (int column = 0; column < CANVAS_STRIDE; column++) {
            int inside = column >= x && column < x + w && row >= y && row < y + h;
            if (!inside) assert(canvas_pixels[(size_t)row * CANVAS_STRIDE + (size_t)column] == CANVAS_FILL);
        }
}

/* --- cases -------------------------------------------------------------- */

/* 1. card 5 at 102 x 96 on (10, 20): the known pixels land where they should,
 * a see-through one leaves the canvas, nothing outside changes. */
static void case_card_5(void)
{
    reset_ui();
    run("ok = yfm.ui.picture(10, 20, 102, 96, '5')");
    assert(global_is_true("ok") && last_card == 5);
    assert(at(10, 20) == RGBA(ART_00));
    assert(at(11, 20) == RGBA(ART_10)); /* source x 1 at output x 1 */
    assert(at(10, 21) == RGBA(ART_01)); /* source y 1 at output y 1 */
    assert(at(10 + 101, 20 + 95) == RGBA(ART_LAST));
    assert(at(12, 20) == CANVAS_FILL); /* see-through: the canvas stays */
    outside_unchanged(10, 20, 102, 96);
}

/* 2. the same at 204 x 192: each pixel becomes two by two. */
static void case_card_5_double(void)
{
    reset_ui();
    run("ok = yfm.ui.picture(10, 20, 204, 192, '5')");
    assert(global_is_true("ok"));
    assert(at(10, 20) == RGBA(ART_00) && at(11, 20) == RGBA(ART_00));
    assert(at(10, 21) == RGBA(ART_00) && at(11, 21) == RGBA(ART_00));
    assert(at(12, 20) == RGBA(ART_10) && at(13, 20) == RGBA(ART_10));
    assert(at(10, 22) == RGBA(ART_01) && at(10, 23) == RGBA(ART_01));
    assert(at(10 + 203, 20 + 191) == RGBA(ART_LAST));
    assert(at(14, 20) == CANVAS_FILL); /* see-through, two by two */
    assert(at(14, 21) == CANVAS_FILL);
    outside_unchanged(10, 20, 204, 192);
}

/* 3. small: the 40 x 32 thumbnail, its own colours. */
static void case_thumbnail(void)
{
    reset_ui();
    run("ok = yfm.ui.picture(30, 40, 40, 32, '5', true)");
    assert(global_is_true("ok"));
    assert(at(30, 40) == RGBA(THUMB_00));
    assert(at(31, 40) == RGBA(THUMB_10));
    assert(at(30, 41) == RGBA(THUMB_01));
    assert(at(30 + 39, 40 + 31) == RGBA(THUMB_LAST));
    assert(at(32, 40) == CANVAS_FILL); /* see-through */
    outside_unchanged(30, 40, 40, 32);
}

/* 3b. a duelist's face: its own reading of the PNG, beside the same file as a card's picture; none of the disc's. */
static void case_face(void)
{
    reset_ui();
    run("yfm.ui.folder('x')");
    run("ok = yfm.ui.picture(10, 20, 96, 96, 'images/a.png', 'face', false)");
    assert(global_is_true("ok") && face_calls == 1 && art_calls == 0);
    assert(at(10, 20) == 0xFFFF0000u && at(57, 115) == 0xFFFF0000u && at(58, 20) == 0xFF0000FFu && at(105, 115) == 0xFF0000FFu);
    outside_unchanged(10, 20, 96, 96);
    run("yfm.ui.picture(10, 20, 96, 96, 'images/a.png', 'face', false)");
    assert(face_calls == 1);
    run("yfm.ui.picture(10, 20, 102, 96, 'images/a.png', false, false)");
    assert(face_calls == 1 && art_calls == 1);
    run("ok, why = yfm.ui.picture(0, 0, 48, 48, 'images/missing.png', 'face')");
    assert(global_is_nil("ok") && global_text("why")[0] != '\0');
    run("ok, why = yfm.ui.picture(0, 0, 48, 48, '5', 'face')");
    assert(global_is_nil("ok") && disc_calls == 0);
}

/* 4. the clip: only inside it changes; x and y negative show the picture's right part. */
static void case_clip(void)
{
    reset_ui();
    run("yfm.ui.clip(10, 20, 30, 25)");
    run("ok = yfm.ui.picture(-90, -70, 102, 96, '5')");
    assert(global_is_true("ok"));
    assert(at(11, 25) == RGBA(ART_LAST)); /* dx = 101, dy = 95: the picture's last pixel, inside the clip */
    assert(at(10, 20) == RGBA(REST)); /* dx = 100, dy = 90 */
    assert(at(12, 20) == CANVAS_FILL && at(10, 26) == CANVAS_FILL); /* the picture ends before the clip does */
    outside_unchanged(10, 20, 30, 25);
    run("yfm.ui.clip()");
    run("yfm.ui.fill(0, 0, 5, 5, 0xFFFFFF)");
    assert(at(0, 0) == 0xFFFFFFFFu);
}

/* 5. sources kept: the same twice reads once; a failed one, twice, reads once;
 * five drop the oldest, which is read again. */
static void case_sources(void)
{
    reset_ui();
    run("yfm.ui.folder('x')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/a.png')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/a.png')");
    assert(art_calls == 1);

    reset_ui();
    run("ok, why = yfm.ui.picture(0, 0, 10, 10, '999')");
    assert(global_is_nil("ok") && global_text("why")[0] != '\0');
    run("ok, why = yfm.ui.picture(0, 0, 10, 10, '999')");
    assert(global_is_nil("ok") && global_text("why")[0] != '\0');
    assert(disc_calls == 1);

    reset_ui();
    run("yfm.ui.folder('x')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/1.png')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/2.png')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/3.png')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/4.png')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/5.png')");
    assert(art_calls == 5);
    run("yfm.ui.picture(0, 0, 10, 10, 'images/1.png')");
    assert(art_calls == 6); /* the oldest was dropped, so it is read again */
    run("yfm.ui.picture(0, 0, 10, 10, 'images/3.png')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/4.png')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/5.png')");
    assert(art_calls == 6); /* and only it: the newer ones are still kept */
}

/* The player's folder comes first in a path: the test has one of its own (MEMORIES_USER_DIR). */
static int ends_with(const char *text, const char *end)
{
    size_t size = strlen(text), tail = strlen(end);
    return size > tail && strcmp(text + size - tail, end) == 0;
}

/* 6. paths: refused ones read nothing; the folder is part of the source. */
static void case_paths(void)
{
    reset_ui();
    run("yfm.ui.folder('x')"); /* with a mod open: it is the path that is refused */
    run("ok = yfm.ui.picture(0, 0, 10, 10, '../a.png')");
    assert(global_is_nil("ok"));
    run("ok = yfm.ui.picture(0, 0, 10, 10, '/a.png')");
    assert(global_is_nil("ok"));
    run("ok = yfm.ui.picture(0, 0, 10, 10, 'C:/a.png')");
    assert(global_is_nil("ok"));
    assert(art_calls == 0); /* none of them was read */
    run("yfm.ui.folder()");

    run("ok = yfm.ui.picture(0, 0, 10, 10, 'images/5.png')");
    assert(global_is_nil("ok")); /* no folder set */
    assert(art_calls == 0);

    run("yfm.ui.folder('x')");
    run("ok = yfm.ui.picture(0, 0, 10, 10, 'images/5.png')");
    assert(global_is_true("ok") && ends_with(last_path, "/mods/x/images/5.png"));
    assert(art_calls == 1);

    run("yfm.ui.folder('y')");
    run("ok = yfm.ui.picture(0, 0, 10, 10, 'images/5.png')");
    assert(global_is_true("ok") && ends_with(last_path, "/mods/y/images/5.png"));
    assert(art_calls == 2); /* another folder, another picture */

    /* Why a PNG is not drawn, in words that fit a phone: none of the path. */
    {
        char there[1024];
        FILE *file;
        run("ok, why = yfm.ui.picture(0, 0, 10, 10, 'images/missing.png')");
        assert(global_is_nil("ok") && strcmp(global_text("why"), "no such file in the mod") == 0);
        assert(Paths_User(there, sizeof(there), "mods/y/images/missing-sense.png") == 0);
        file = fopen(there, "wb");
        assert(file && fclose(file) == 0);
        run("ok, why = yfm.ui.picture(0, 0, 10, 10, 'images/missing-sense.png')");
        assert(global_is_nil("ok") && strcmp(global_text("why"), "not a PNG the game can read") == 0);
        remove(there);
        art_calls = 2;
        run("yfm.ui.folder()");
        run("yfm.ui.folder('y')");
        run("ok = yfm.ui.picture(0, 0, 10, 10, 'images/5.png')");
        art_calls = 2;
    }
    /* The name said again keeps what was read; a name that is a path is no mod. */
    run("yfm.ui.folder('y')");
    run("ok = yfm.ui.picture(0, 0, 10, 10, 'images/5.png')");
    assert(global_is_true("ok") && art_calls == 2);
    run("yfm.ui.folder('../y')");
    run("ok = yfm.ui.picture(0, 0, 10, 10, 'images/5.png')");
    assert(global_is_nil("ok") && art_calls == 2);
    run("yfm.ui.folder('y')");

    run("long = string.rep('a', 600)");
    run("ok = yfm.ui.picture(0, 0, 10, 10, long)");
    assert(global_is_nil("ok")); /* longer than a source can be kept */
    assert(art_calls == 2);
}

/* 8. choose_picture: no folder, a card of 0 and of 723, no chooser, one that
 * refuses with its why, one that takes card 58. */
static void case_choose_picture(void)
{
    reset_ui();
    ui.choose = test_choose;
    run("ok, why = yfm.ui.choose_picture(58)");
    assert(global_is_nil("ok") && global_text("why")[0] != '\0'); /* no folder */
    run("yfm.ui.folder('x')");
    run("ok, why = yfm.ui.choose_picture(0)");
    assert(global_is_nil("ok") && global_text("why")[0] != '\0');
    run("ok, why = yfm.ui.choose_picture(723)");
    assert(global_is_nil("ok") && global_text("why")[0] != '\0');
    assert(choose_calls == 0);
    ui.choose = NULL;
    run("ok, why = yfm.ui.choose_picture(58)");
    assert(global_is_nil("ok") && strcmp(global_text("why"), "no file chooser here") == 0);
    ui.choose = test_choose;
    choose_refuses = 1;
    run("ok, why = yfm.ui.choose_picture(58)");
    assert(global_is_nil("ok") && strcmp(global_text("why"), "the chooser said no") == 0);
    choose_refuses = 0;
    run("ok, why = yfm.ui.choose_picture(58)");
    assert(global_is_true("ok") && choose_card == 58 && !strcmp(choose_stem, "card-058") && !choose_key[0]);
    run("ok, why = yfm.ui.choose_picture(9)");
    assert(global_is_true("ok") && choose_card == 9 && !strcmp(choose_stem, "card-009") && !choose_key[0]);
    run("ok, why = yfm.ui.choose_picture('ding-1')");
    assert(global_is_true("ok") && choose_card == 0 && !strcmp(choose_stem, "new-ding-1") &&
           !strcmp(choose_key, "ding-1"));
    /* A number that is no whole card, or a text that is no key: refused, and the chooser is not called. */
    {
        static const char *const refused[] = {"''", "'a b'", "'../x'", "string.rep('k', 81)", "0", "723"};
        for (int i = 0; i < (int)(sizeof(refused) / sizeof(refused[0])); i++) {
            char script[160];
            int calls = choose_calls;
            snprintf(script, sizeof(script), "ok, why = yfm.ui.choose_picture(%s)", refused[i]);
            run(script);
            assert(global_is_nil("ok") && !strcmp(global_text("why"), "there is no such card"));
            assert(choose_calls == calls);
        }
        /* A number that is no whole one may be an error: either way no chooser is called. */
        {
            int calls = choose_calls;
            run("local good, a = pcall(yfm.ui.choose_picture, 5.5); ok = good and a");
            assert(!global_is_true("ok") && choose_calls == calls);
        }
    }
    /* drop_picture: no folder (the pointer is not called), no pointer, one saying 0, then 1. */
    reset_ui();
    ui.drop = test_drop;
    run("ok = yfm.ui.drop_picture('images/card-058-1.png')");
    assert(!global_is_true("ok") && drop_calls == 0);
    run("yfm.ui.folder('x')");
    ui.drop = NULL;
    run("ok = yfm.ui.drop_picture('images/card-058-1.png')");
    assert(!global_is_true("ok"));
    ui.drop = test_drop;
    run("ok = yfm.ui.drop_picture('images/card-058-1.png')");
    assert(!global_is_true("ok") && drop_calls == 1);
    drop_answer = 1;
    run("ok = yfm.ui.drop_picture('images/card-058-1.png')");
    assert(global_is_true("ok") && drop_calls == 2);
    assert(ends_with(drop_folder, "/mods/x") && !strcmp(drop_relative, "images/card-058-1.png"));
}

/* 9. see_through calls the other reader, and is kept apart from the plain one of the same path. */
static void case_see_through(void)
{
    reset_ui();
    run("yfm.ui.folder('x')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/a.png')");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/a.png', false, true)");
    run("yfm.ui.picture(0, 0, 10, 10, 'images/a.png', false, true)");
    assert(art_calls == 1 && art_see_calls == 1);
}

/* 10. canvas NULL (outside draw): no crash. */
static void case_no_canvas(void)
{
    reset_ui();
    ui.canvas = NULL;
    run("yfm.ui.fill(0, 0, 10, 10, 0xFFFFFF)");
    run("yfm.ui.text(0, 0, 'hello', 0xFFFFFF)");
    run("ok = yfm.ui.picture(0, 0, 10, 10, '5')");
    run("yfm.ui.clip(0, 0, 5, 5)");
    run("yfm.ui.fill(0, 0, 10, 10, 0xFFFFFF)");
    assert(global_is_true("ok") && at(0, 0) == CANVAS_FILL);
}

int main(void)
{
    setup();
    case_card_5();
    case_card_5_double();
    case_thumbnail();
    case_face();
    case_clip();
    case_sources();
    case_paths();
    case_choose_picture();
    case_see_through();
    case_no_canvas();
    teardown();
    puts("editor ui: passed");
    return 0;
}
