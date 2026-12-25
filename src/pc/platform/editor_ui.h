#ifndef MEMORIES_PC_EDITOR_UI_H
#define MEMORIES_PC_EDITOR_UI_H
/* `yfm.ui`: the canvas of the in-game editor, for its Lua scripts
 * (editor_window.h).
 *
 *   yfm.ui.fill(x, y, w, h, color)          a rectangle, 0xRRGGBB
 *   yfm.ui.text(x, middle, text, color)     a line; `middle` its vertical middle
 *   yfm.ui.text_width(text)                 its width in pixels
 *   yfm.ui.picture(x, y, w, h, source, small, see_through)
 *                                           the disc's picture of a card (its number) or a PNG of the mod's
 *                                           (its path) as the game makes it, scaled to w x h; `small` the
 *                                           40 x 32 thumbnail, `see_through` the card's "art_transparent".
 *                                           true, or nil and why
 *   yfm.ui.folder(name)                     the mod, by its folder's name, whose PNGs those are (nil: none)
 *   yfm.ui.choose_picture(card)             the system's file chooser for a PNG, which becomes card's picture
 *                                           in that mod: a card of the disc (1 to 722), a whole number, or a
 *                                           card a mod adds, by its key (a text of a-z A-Z 0-9 _ -, 80 at
 *                                           most); true when it opened, or nil and why. The answer arrives
 *                                           later as an event {type = "picture", card =, path =} or
 *                                           {type = "picture", card =, why =}, card as it was given
 *   yfm.ui.drop_picture(path)              takes back a picture this run copied into the mod ("images/..."):
 *                                           true when it was removed, else false (a file it did not make stays)
 *   yfm.ui.clip(x, y, w, h), yfm.ui.clip()  drawing kept inside, and no more
 *   yfm.ui.unit                             the menu's scale (1 at 480 lines)
 *   yfm.ui.touch                            a finger's smallest target in pixels, 0 with a mouse
 *   yfm.ui.close()                          closes the editor after this call
 *   yfm.ui.include(name)                    runs editor/<name> and gives what it returns
 *
 * fill, text, picture and clip do nothing outside the draw callback. */
#include "menu.h"
#include "pc/cards/art.h"
#include "pc/third_party/lua/lua.h"
#include <stdint.h>

/* The sources yfm.ui.picture keeps, the oldest replaced: a frame reads no file. */
#define UI_PICTURE_SOURCES 4
#define UI_PICTURE_SOURCE 512

typedef struct EditorUiPicture {
    char source[UI_PICTURE_SOURCE]; /* the card's number or the PNG's path; "" a slot never used */
    int ready;                /* it was read, or refused: nothing is read again */
    int see_through;          /* a PNG's mostly transparent parts are left out of it */
    uint32_t large[CARD_ART_WIDTH * CARD_ART_HEIGHT];
    uint32_t small[CARD_THUMB_WIDTH * CARD_THUMB_HEIGHT];
    uint32_t face[PORTRAIT_SIDE * PORTRAIT_SIDE]; /* only of a source asked for as a face (see_through 2) */
    char why[128];            /* why it failed, "" when it did not */
} EditorUiPicture;

typedef struct EditorUi {
    MenuCanvas *canvas;       /* the panel while draw() runs, NULL outside it */
    int clip_x, clip_y, clip_w, clip_h, clipped;
    int closing;              /* yfm.ui.close() was called */
    /* yfm.ui.choose_picture (EditorWindow_SetPicturePicker's pick, 1 opened, 0 with why): `stem` names
     * the pictures ("card-058", or "new-<key>" for a card a mod adds), `card` its number (0 for one a mod
     * adds), and `key` that card's key (NULL for a disc card). */
    int (*choose)(void *context, const char *stem, int card, const char *key, char *why, size_t why_size);
    /* yfm.ui.drop_picture (its drop: 1 removed, 0 not). */
    int (*drop)(const char *mod_directory, const char *relative);
    const char *directory;    /* the editor's scripts */
    char mod[64];             /* yfm.ui.folder's: the open mod's folder in mods/, "" for none */
    char folder[1024];        /* where that is */
    EditorUiPicture pictures[UI_PICTURE_SOURCES];
    int picture_count;        /* how many sources are kept */
    int picture_next;         /* the oldest's slot, once all are */
} EditorUi;

/* A lua_CFunction (MemoriesLua_Extend) with the EditorUi as a light userdata. */
int EditorUi_Install(lua_State *L);
/* The same: yfm.ui.unit and .touch as the menu has them now (the window was resized). */
int EditorUi_Measure(lua_State *L);
#endif
