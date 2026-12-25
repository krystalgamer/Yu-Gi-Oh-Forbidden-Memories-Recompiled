/* yfm.ui (editor_ui.h). Every argument is checked: a script's mistake is a
 * Lua error, shown on the panel. */
#include "editor_ui.h"
#include "paths.h"
#include "game/card_constants.h"
#include "pc/cards/card_picture.h"
#include "pc/cards/disc_card.h"
#include "pc/compat/fs.h"
#include "pc/mods/lua_runtime.h"
#include "pc/mods/mods.h"
#include "pc/third_party/lua/lauxlib.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static EditorUi *ui_of(lua_State *L) { return lua_touserdata(L, lua_upvalueindex(1)); }

/* A coordinate, held to what no sum of two can overflow. */
static int coordinate(lua_State *L, int index)
{
    lua_Number value = luaL_checknumber(L, index);
    return value < -0x1000000 ? -0x1000000 : value > 0x1000000 ? 0x1000000 : (int)value;
}

static uint32_t color_of(lua_State *L, int index)
{
    return 0xFF000000u | ((uint32_t)luaL_checkinteger(L, index) & 0xFFFFFFu);
}

/* The part of the canvas the clip leaves, as a canvas of its own: 0 when nothing is left. */
static int clipped(const EditorUi *ui, MenuCanvas *part, int *left, int *top)
{
    int x0 = 0, y0 = 0, x1, y1;
    if (!ui->canvas) return 0;
    x1 = ui->canvas->width;
    y1 = ui->canvas->height;
    if (ui->clipped) {
        if (ui->clip_x > x0) x0 = ui->clip_x;
        if (ui->clip_y > y0) y0 = ui->clip_y;
        if (ui->clip_x + ui->clip_w < x1) x1 = ui->clip_x + ui->clip_w;
        if (ui->clip_y + ui->clip_h < y1) y1 = ui->clip_y + ui->clip_h;
    }
    if (x1 <= x0 || y1 <= y0) return 0;
    *part = *ui->canvas;
    part->pixels += (size_t)y0 * (size_t)part->stride + (size_t)x0;
    part->width = x1 - x0;
    part->height = y1 - y0;
    *left = x0;
    *top = y0;
    return 1;
}

static int ui_fill(lua_State *L)
{
    int x0 = coordinate(L, 1), y0 = coordinate(L, 2), x1 = x0 + coordinate(L, 3), y1 = y0 + coordinate(L, 4);
    uint32_t color = color_of(L, 5);
    MenuCanvas part;
    int left, top;
    if (!clipped(ui_of(L), &part, &left, &top)) return 0;
    x0 = x0 - left > 0 ? x0 - left : 0;
    y0 = y0 - top > 0 ? y0 - top : 0;
    x1 = x1 - left < part.width ? x1 - left : part.width;
    y1 = y1 - top < part.height ? y1 - top : part.height;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) part.pixels[(size_t)y * (size_t)part.stride + (size_t)x] = color;
    return 0;
}

static int ui_text(lua_State *L)
{
    int x = coordinate(L, 1), middle = coordinate(L, 2);
    const char *text = luaL_checkstring(L, 3);
    uint32_t color = color_of(L, 4);
    MenuCanvas part;
    int left, top;
    if (clipped(ui_of(L), &part, &left, &top))
        Menu_DrawTextScaled(&part, x - left, middle - top, text, color, Menu_Scale());
    return 0;
}

static int ui_text_width(lua_State *L)
{
    lua_pushinteger(L, Menu_TextWidthScaled(luaL_checkstring(L, 1), Menu_Scale()));
    return 1;
}

/* --- pictures ----------------------------------------------------------- */

#define AS_FACE 2 /* a slot's see_through: a duelist's face, which has no such parts */

/* A card's number or a PNG's path into the slot's two pictures, or its face, once. */
static void read_picture(EditorUi *ui, EditorUiPicture *slot)
{
    unsigned char record[CARD_ART_RECORD];
    const char *source = slot->source;
    char path[sizeof(ui->folder) + sizeof(slot->source) + 1];
    char told[1300];
    int card = *source != '\0' && strlen(source) < 6; /* no more digits than an int holds */
    for (const char *at = source; *at; at++)
        if (*at < '0' || *at > '9') card = 0;
    slot->ready = 1;
    if (card) {
        if (slot->see_through == AS_FACE || !DiscCard_Record(atoi(source), record)) {
            snprintf(slot->why, sizeof(slot->why), "no such card, or the disc cannot be read");
            return;
        }
    } else {
        if (!Paths_Contained(source)) {
            snprintf(slot->why, sizeof(slot->why), "refused: a picture's path stays inside the mod's folder");
            return;
        }
        if (!ui->folder[0] || snprintf(path, sizeof(path), "%s/%s", ui->folder, source) >= (int)sizeof(path)) {
            snprintf(slot->why, sizeof(slot->why), "no mod's folder to find it in");
            return;
        }
        if (!(slot->see_through == AS_FACE ? CardArt_PortraitFromImage : slot->see_through ? CardArt_FromImageSeeThrough :
              CardArt_FromImage)(path, record, told, sizeof(told))) {
            /* Its own words name the whole path, for the log: on a phone nothing else of them would fit. */
            FILE *file = fopen(path, "rb");
            if (file) fclose(file);
            snprintf(slot->why, sizeof(slot->why), "%s", file ? "not a PNG the game can read" : "no such file in the mod");
            return;
        }
    }
    if (slot->see_through == AS_FACE) {
        CardPicture_FromPortrait(record, slot->face);
        return;
    }
    CardPicture_FromRecord(record, 0, slot->large);
    CardPicture_FromRecord(record, 1, slot->small);
}

/* The source's slot: kept from an earlier frame, or read now; the oldest goes. */
static EditorUiPicture *picture_of(EditorUi *ui, const char *source, int see_through)
{
    EditorUiPicture *slot;
    for (int i = 0; i < ui->picture_count; i++)
        if (strcmp(ui->pictures[i].source, source) == 0 && ui->pictures[i].see_through == see_through)
            return &ui->pictures[i];
    slot = &ui->pictures[ui->picture_next];
    if (ui->picture_count < UI_PICTURE_SOURCES) ui->picture_count++;
    else memset(slot, 0, sizeof(*slot));
    ui->picture_next = (ui->picture_next + 1) % UI_PICTURE_SOURCES;
    snprintf(slot->source, sizeof(slot->source), "%s", source);
    slot->see_through = see_through;
    read_picture(ui, slot);
    return slot;
}

/* One pixel of the picture nearest to each of the w x h, inside the clip; a see-through one is left. */
static int ui_picture(lua_State *L)
{
    EditorUi *ui = ui_of(L);
    int x = coordinate(L, 1), y = coordinate(L, 2), w = coordinate(L, 3), h = coordinate(L, 4);
    const char *source = luaL_checkstring(L, 5);
    int small = lua_toboolean(L, 6), see_through = lua_toboolean(L, 7);
    int face = lua_type(L, 6) == LUA_TSTRING && strcmp(lua_tostring(L, 6), "face") == 0;
    EditorUiPicture *slot;
    MenuCanvas part;
    int left, top, sw, sh;
    const uint32_t *pixels;
    if (w <= 0 || h <= 0 || w > 0x1000000 || h > 0x1000000) {
        lua_pushnil(L);
        lua_pushliteral(L, "a picture needs a positive width and height");
        return 2;
    }
    if (strlen(source) >= sizeof(ui->pictures[0].source)) { /* it would be kept cut short, and read at each frame */
        lua_pushnil(L);
        lua_pushliteral(L, "the picture's path is too long");
        return 2;
    }
    slot = picture_of(ui, source, face ? AS_FACE : see_through);
    if (slot->why[0]) {
        lua_pushnil(L);
        lua_pushstring(L, slot->why);
        return 2;
    }
    lua_pushboolean(L, 1);
    if (!clipped(ui, &part, &left, &top)) return 1;
    if (face) {
        pixels = slot->face;
        sw = sh = PORTRAIT_SIDE;
    } else if (small) {
        pixels = slot->small;
        sw = CARD_THUMB_WIDTH;
        sh = CARD_THUMB_HEIGHT;
    } else {
        pixels = slot->large;
        sw = CARD_ART_WIDTH;
        sh = CARD_ART_HEIGHT;
    }
    for (int dy = top - y > 0 ? top - y : 0; dy < h && y + dy - top < part.height; dy++) {
        int at = y + dy - top;
        for (int dx = left - x > 0 ? left - x : 0; dx < w && x + dx - left < part.width; dx++) {
            int across = x + dx - left;
            uint32_t colour = pixels[(size_t)((long long)dy * sh / h) * (size_t)sw + (size_t)((long long)dx * sw / w)];
            if ((colour >> 24) == 0) continue;
            part.pixels[(size_t)at * (size_t)part.stride + (size_t)across] = colour;
        }
    }
    return 1;
}

/* The mod a picture's path is taken inside, by its folder's name: mods/<name> of the player's own folder. */
static int ui_folder(lua_State *L)
{
    EditorUi *ui = ui_of(L);
    const char *name = luaL_optstring(L, 1, "");
    char relative[sizeof(ui->mod) + 8];
    if (strcmp(ui->mod, name) == 0) return 0; /* said at each frame: looked up once */
    /* The same path is another picture in another mod. */
    memset(ui->pictures, 0, sizeof(ui->pictures));
    ui->picture_count = ui->picture_next = 0;
    ui->mod[0] = ui->folder[0] = '\0';
    if (strlen(name) >= sizeof(ui->mod) || strchr(name, '/') || !Paths_Contained(name)) return 0;
    snprintf(ui->mod, sizeof(ui->mod), "%s", name);
    snprintf(relative, sizeof(relative), "mods/%s", name);
    if (Paths_User(ui->folder, sizeof(ui->folder), relative)) ui->folder[0] = '\0';
    return 0;
}

/* yfm.ui.drop_picture(path): a picture this run copied into the mod open is
 * taken back, so a choice changed or thrown away leaves nothing. true when
 * it was removed; false with no folder, no chooser, or a file it did not make. */
static int ui_drop_picture(lua_State *L)
{
    EditorUi *ui = ui_of(L);
    const char *relative = luaL_checkstring(L, 1);
    int dropped = 0;
    if (ui->folder[0] && ui->drop) dropped = ui->drop(ui->folder, relative);
    lua_pushboolean(L, dropped);
    return 1;
}

static int ui_clip(lua_State *L)
{
    EditorUi *ui = ui_of(L);
    ui->clipped = 0;
    if (lua_isnoneornil(L, 1)) return 0;
    ui->clip_x = coordinate(L, 1);
    ui->clip_y = coordinate(L, 2);
    ui->clip_w = coordinate(L, 3);
    ui->clip_h = coordinate(L, 4);
    ui->clipped = 1;
    return 0;
}

static int ui_close(lua_State *L)
{
    ui_of(L)->closing = 1;
    return 0;
}

/* The text is copied into Lua before it runs, so an error leaves nothing of C's behind. */
static int ui_include(lua_State *L)
{
    const char *name = luaL_checkstring(L, 1);
    char why[256];
    size_t size = 0;
    char *text = MemoriesLua_ReadScript(ui_of(L)->directory, name, &size, why, sizeof(why));
    int status;
    if (!text) return luaL_error(L, "%s", why);
    status = luaL_loadbufferx(L, text, size, name, "t");
    free(text);
    if (status != LUA_OK) return lua_error(L);
    lua_call(L, 0, 1);
    return 1;
}

/* The longest key of a card a mod adds: the picture's stem is "new-" and it. */
#define KEY_MAX 80

/* Whether `key` may name a card a mod adds: 1 to KEY_MAX letters of a-z A-Z 0-9 _ -, and no other. */
static int key_ok(const char *key)
{
    size_t length, i;
    if (!key) return 0;
    length = strlen(key);
    if (length < 1 || length > KEY_MAX) return 0;
    for (i = 0; i < length; i++) {
        char c = key[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') continue;
        return 0;
    }
    return 1;
}

/* Opens the system's file chooser: its answer comes later, as an event (EditorWindow_Tick).
 * A card is the disc's, by its number, or one a mod adds, by its key. */
static int ui_choose_picture(lua_State *L)
{
    EditorUi *ui = ui_of(L);
    char stem[KEY_MAX + 5] = "", why[256] = "";
    const char *key = NULL;
    int card = 0;
    if (lua_type(L, 1) == LUA_TNUMBER && lua_isinteger(L, 1) && lua_tointeger(L, 1) >= 1 &&
        lua_tointeger(L, 1) <= CARD_COUNT) {
        card = (int)lua_tointeger(L, 1);
        snprintf(stem, sizeof(stem), "card-%03d", card);
    } else if (lua_type(L, 1) == LUA_TSTRING && key_ok(lua_tostring(L, 1))) {
        key = lua_tostring(L, 1);
        snprintf(stem, sizeof(stem), "new-%s", key);
    } else {
        snprintf(why, sizeof(why), "there is no such card");
    }
    if (card || key) {
        if (!ui->folder[0]) snprintf(why, sizeof(why), "no mod's folder to put it in");
        else if (!ui->choose) snprintf(why, sizeof(why), "no file chooser here");
        else if (ui->choose(ui, stem, card, key, why, sizeof(why))) {
            lua_pushboolean(L, 1);
            return 1;
        }
    }
    lua_pushnil(L);
    lua_pushstring(L, why[0] ? why : "the file chooser did not open");
    return 2;
}

int EditorUi_Measure(lua_State *L)
{
    lua_getglobal(L, "yfm");
    lua_getfield(L, -1, "ui");
    lua_pushinteger(L, Menu_Scale());
    lua_setfield(L, -2, "unit");
    lua_pushinteger(L, Menu_TouchTarget());
    lua_setfield(L, -2, "touch");
    return 0;
}

int EditorUi_Install(lua_State *L)
{
    static const luaL_Reg functions[] = {
        {"clip", ui_clip}, {"close", ui_close}, {"choose_picture", ui_choose_picture}, {"drop_picture", ui_drop_picture},
        {"fill", ui_fill},
        {"folder", ui_folder},
        {"include", ui_include}, {"picture", ui_picture}, {"text", ui_text}, {"text_width", ui_text_width},
        {NULL, NULL}
    };
    void *ui = lua_touserdata(L, 1);
    lua_getglobal(L, "yfm");
    lua_newtable(L);
    lua_pushlightuserdata(L, ui);
    luaL_setfuncs(L, functions, 1);
    lua_setfield(L, -2, "ui");
    return EditorUi_Measure(L);
}
