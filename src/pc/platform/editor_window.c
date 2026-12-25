/* The in-game editor's panel (editor_window.h): the program's own Lua
 * scripts, run in a state made as the panel opens and ended as it closes. */
#include "editor_window.h"
#include "editor_data.h"
#include "editor_ui.h"
#include "paths.h"
#include "pc/debug/log.h"
#include "pc/mods/lua_runtime.h"
#include "pc/third_party/lua/lauxlib.h"
#include <stdio.h>
#include <string.h>

#define BACKGROUND 0x181b20u
#define WHITE 0xffffffffu
#define GREY 0xff9aa3b2u
#define ACCENT 0x356dd0u
/* The scripts are the program's own: their budgets only end an endless loop. A script that is ended takes the work not
 * saved with it, so the budget is more than six times what tests/pc/editor_screens_test.lua lets a screen cost. */
#define CALL_BUDGET 20000000L
#define MEMORY_LIMIT ((size_t)64 << 20)

static MemoriesLua *lua;
static EditorUi ui;
static char directory[1024], problem[512];
static int width, height, redraw;

/* The file chooser's functions (EditorWindow_SetPicturePicker), and the one
 * choice awaited. Its card and mod are kept here, apart from ui, so that an
 * answer arriving after the editor closed is taken and dropped, not fetched. */
static struct {
    int (*pick)(char *why, size_t why_size);
    int (*picked)(char *path, size_t size, char *why, size_t why_size);
    int (*fetch)(const char *mod_directory, const char *stem, const char *path, char *relative,
                 size_t relative_size, char *why, size_t why_size);
    int (*drop)(const char *mod_directory, const char *relative);
} picture;
/* The one choice awaited, copied: the stem of its pictures, the card's number or its key (a card a mod
 * adds), and the mod open when it was asked. */
static struct {
    int open, card, opening;
    char stem[96], key[81], mod[sizeof(ui.mod)];
} choice;
static int openings; /* how many times the editor opened: an answer is only the last one's */

static void log_line(void *context, const char *text)
{
    (void)context;
    LOG(LOG_MODS, "editor: %s", text);
}

static int log_enabled(void *context)
{
    (void)context;
    return Log_Wanted(LOG_MODS);
}

static int working(void) { return lua && !*problem; }

/* A call failed: the panel shows why from now on. */
static void failed(void)
{
    snprintf(problem, sizeof(problem), "%s", lua ? MemoriesLua_Status(lua)->why : "no memory for the editor's scripts");
    fprintf(stderr, "memories-pc: editor: %s\n", problem);
    redraw = 1;
}

/* yfm.ui.choose_picture (editor_ui.c): the chooser opens for this mod, and
 * its answer comes back in EditorWindow_Tick, on this thread. 1 when it was
 * opened, 0 with why. `context` is the EditorUi. */
static int choose(void *context, const char *stem, int card, const char *key, char *why, size_t why_size)
{
    EditorUi *open = context;
    if (choice.open) {
        snprintf(why, why_size, "a file is being chosen already");
        return 0;
    }
    if (!picture.pick) {
        snprintf(why, why_size, "no file chooser here");
        return 0;
    }
    choice.card = card;
    snprintf(choice.stem, sizeof(choice.stem), "%s", stem ? stem : "");
    snprintf(choice.key, sizeof(choice.key), "%s", key ? key : "");
    choice.opening = openings;
    snprintf(choice.mod, sizeof(choice.mod), "%s", open->mod);
    choice.open = 1;
    if (picture.pick(why, why_size) == 0) return 1;
    choice.open = 0;
    return 0;
}

/* yfm.ui.drop_picture (editor_ui.c): a picture this run copied is taken back. */
static int picture_drop(const char *mod_directory, const char *relative)
{
    return picture.drop ? picture.drop(mod_directory, relative) : 0;
}

void EditorWindow_Close(void)
{
    MemoriesLua_Free(lua);
    lua = NULL;
    memset(&ui, 0, sizeof(ui));
    *problem = '\0';
}

void EditorWindow_Init(void)
{
    MemoriesLuaHost host = {0};
    EditorWindow_Close();
    redraw = 1;
    openings++; /* an answer to the one before is dropped */
    Paths_Program(directory, sizeof(directory), "editor");
    ui.directory = directory;
    ui.choose = choose;
    ui.drop = picture_drop;
    host.mod_directory = directory;
    host.log = log_line;
    host.log_enabled = log_enabled;
    lua = MemoriesLua_New(&host, MEMORY_LIMIT);
    if (!lua || !MemoriesLua_Extend(lua, EditorUi_Install, &ui) ||
        !MemoriesLua_Extend(lua, EditorData_Install, NULL) ||
        !MemoriesLua_Load(lua, "main.lua", MEMORIES_LUA_LOAD_BUDGET))
        failed();
}

void EditorWindow_Resize(int w, int h)
{
    width = w;
    height = h;
    redraw = 1;
    if (working() && !MemoriesLua_Extend(lua, EditorUi_Measure, &ui)) failed();
}

/* --- a script's error ------------------------------------------------- */

static int row(void)
{
    int finger = Menu_TouchTarget();
    return finger > 28 * Menu_Scale() ? finger : 28 * Menu_Scale();
}

static void close_button(int *x, int *y, int *w, int *h)
{
    *w = Menu_TextWidthScaled("Close", Menu_Scale()) + 32 * Menu_Scale();
    *h = row();
    *x = 20 * Menu_Scale();
    *y = height - *h - 20 * Menu_Scale();
}

static void fill(MenuCanvas *c, int x, int y, int w, int h, uint32_t color)
{
    for (int line = y < 0 ? 0 : y; line < y + h && line < c->height; line++)
        for (int at = x < 0 ? 0 : x; at < x + w && at < c->width; at++)
            c->pixels[(size_t)line * (size_t)c->stride + (size_t)at] = 0xff000000u | color;
}

/* The reason, word by word, on as many lines as it takes. */
static void draw_problem(MenuCanvas *c)
{
    int unit = Menu_Scale(), y = 30 * unit, x, bx, by, bw, bh;
    const char *from = problem;
    char line[sizeof(problem)];
    Menu_DrawTextScaled(c, 20 * unit, y, "The editor stopped", WHITE, unit);
    while (*from && y < height) {
        size_t length = 0, fits = 0;
        do {
            length += strcspn(from + length, " ");
            snprintf(line, sizeof(line), "%.*s", (int)length, from);
            if (Menu_TextWidthScaled(line, unit) > width - 40 * unit && fits) break;
            fits = length;
            while (from[length] == ' ') length++;
        } while (from[length]);
        snprintf(line, sizeof(line), "%.*s", (int)fits, from);
        Menu_DrawTextScaled(c, 20 * unit, y += 22 * unit, line, GREY, unit);
        from += fits;
        while (*from == ' ') from++;
    }
    close_button(&bx, &by, &bw, &bh);
    fill(c, bx, by, bw, bh, ACCENT);
    x = bx + 16 * unit;
    Menu_DrawTextScaled(c, x, by + bh / 2, "Close", WHITE, unit);
}

/* --- the scripts' calls ------------------------------------------------ */

static int push_size(lua_State *L, void *context)
{
    (void)context;
    lua_pushinteger(L, width);
    lua_pushinteger(L, height);
    return 2;
}

void EditorWindow_Draw(MenuCanvas *canvas)
{
    redraw = 0;
    fill(canvas, 0, 0, canvas->width, canvas->height, BACKGROUND);
    if (working()) {
        int ran;
        ui.canvas = canvas;
        ui.clipped = 0;
        ran = MemoriesLua_CallWith(lua, "draw", push_size, NULL, CALL_BUDGET, NULL);
        ui.canvas = NULL;
        if (ran) return;
        failed();
        redraw = 0;
        fill(canvas, 0, 0, canvas->width, canvas->height, BACKGROUND);
    }
    draw_problem(canvas);
}

static const char *key_name(MenuKey key)
{
    switch (key) {
    case MENU_KEY_ESCAPE: return "escape";
    case MENU_KEY_LEFT: return "left";
    case MENU_KEY_RIGHT: return "right";
    case MENU_KEY_UP: return "up";
    case MENU_KEY_DOWN: return "down";
    case MENU_KEY_ENTER: return "enter";
    case MENU_KEY_TAB: return "tab";
    case MENU_KEY_BACKSPACE: return "backspace";
    case MENU_KEY_DELETE: return "delete";
    case MENU_KEY_HOME: return "home";
    case MENU_KEY_END: return "end";
    case MENU_KEY_PAGE_UP: return "page_up";
    case MENU_KEY_PAGE_DOWN: return "page_down";
    case MENU_KEY_A: return "a";
    case MENU_KEY_C: return "c";
    case MENU_KEY_V: return "v";
    case MENU_KEY_X: return "x";
    default: return NULL;
    }
}

static void set_integer(lua_State *L, const char *name, int value)
{
    lua_pushinteger(L, value);
    lua_setfield(L, -2, name);
}

static void set_string(lua_State *L, const char *name, const char *value)
{
    lua_pushstring(L, value);
    lua_setfield(L, -2, name);
}

/* The event as editor/widgets.lua reads it. */
static int push_event(lua_State *L, void *context)
{
    const MenuEvent *event = context;
    lua_newtable(L);
    switch (event->type) {
    case MENU_EVENT_BUTTON_DOWN: set_string(L, "type", "down"); break;
    case MENU_EVENT_BUTTON_UP: set_string(L, "type", "up"); break;
    case MENU_EVENT_MOTION: set_string(L, "type", "move"); break;
    case MENU_EVENT_WHEEL:
        set_string(L, "type", "wheel");
        set_integer(L, "wheel", event->wheel);
        break;
    case MENU_EVENT_LEAVE: set_string(L, "type", "leave"); break;
    case MENU_EVENT_KEY_DOWN:
        set_string(L, "type", "key");
        set_string(L, "key", key_name(event->key));
        lua_pushboolean(L, (event->modifiers & MENU_MOD_SHIFT) != 0);
        lua_setfield(L, -2, "shift");
        lua_pushboolean(L, (event->modifiers & MENU_MOD_CTRL) != 0);
        lua_setfield(L, -2, "ctrl");
        return 1;
    default:
        set_string(L, "type", "text");
        set_string(L, "text", event->text);
        return 1;
    }
    set_integer(L, "x", event->x);
    set_integer(L, "y", event->y);
    set_integer(L, "button", event->button);
    return 1;
}

/* A script's function with an answer: what it said, or `without` when there is none. */
static int ask(const char *name, MemoriesLuaPush push, void *context, int without)
{
    int answer = without;
    if (working() && !MemoriesLua_CallWith(lua, name, push, context, CALL_BUDGET, &answer)) {
        failed();
        return without;
    }
    return answer;
}

int EditorWindow_Event(const MenuEvent *event)
{
    if (!working()) {
        int x, y, w, h;
        close_button(&x, &y, &w, &h);
        return (event->type == MENU_EVENT_KEY_DOWN && event->button != ' ' && (event->key == MENU_KEY_ESCAPE || event->key == MENU_KEY_ENTER)) ||
               (event->type == MENU_EVENT_BUTTON_UP && event->x >= x && event->x < x + w && event->y >= y &&
                event->y < y + h);
    }
    if (event->type == MENU_EVENT_NONE || event->type == MENU_EVENT_KEY_UP ||
        (event->type == MENU_EVENT_KEY_DOWN && (!key_name(event->key) || event->button == ' ')))
        return 0; /* the Space bar's Enter: here it is a space, which comes as text */
    if (ask("event", push_event, (void *)event, 0)) redraw = 1;
    return ui.closing;
}

int EditorWindow_Redraws(void) { return redraw; }

void EditorWindow_SetPicturePicker(int (*pick)(char *why, size_t why_size),
                                   int (*picked)(char *path, size_t size, char *why, size_t why_size),
                                   int (*fetch)(const char *mod_directory, const char *stem, const char *path,
                                                char *relative, size_t relative_size, char *why, size_t why_size),
                                   int (*drop)(const char *mod_directory, const char *relative))
{
    picture.pick = pick;
    picture.picked = picked;
    picture.fetch = fetch;
    picture.drop = drop;
}

/* A choice's answer: the card as it was given (its number, or its key for a card a mod adds). */
typedef struct {
    int card, chosen;
    char key[81], path[1024], why[256];
} PictureAnswer;

/* The choice's answer as the scripts read an event (editor/widgets.lua): `card` the number, or the key. */
static int push_picture(lua_State *L, void *context)
{
    const PictureAnswer *answer = context;
    lua_newtable(L);
    set_string(L, "type", "picture");
    if (answer->key[0]) set_string(L, "card", answer->key);
    else set_integer(L, "card", answer->card);
    if (answer->chosen) set_string(L, "path", answer->path);
    else set_string(L, "why", answer->why);
    return 1;
}

int EditorWindow_Tick(void)
{
    static PictureAnswer answer;
    static char chosen[2048]; /* a path, or on a phone a content:// URI */
    int state;
    if (!choice.open || !picture.picked) return 0;
    memset(&answer, 0, sizeof(answer)); /* no word of the last one's */
    state = picture.picked(chosen, sizeof(chosen), answer.why, sizeof(answer.why));
    if (state == 0) return 0; /* the chooser is still open */
    choice.open = 0;
    if (state == -1) return 0; /* none chosen */
    if (choice.opening != openings || !ui.folder[0] || strcmp(choice.mod, ui.mod) != 0) {
        /* Asked by an editor that was closed, or for another mod: nothing is copied, and no one is told. */
        LOG(LOG_MODS, "editor: a picture chosen for %s is dropped: that mod is not open any more", choice.mod);
        return 0;
    }
    answer.card = choice.card;
    snprintf(answer.key, sizeof(answer.key), "%s", choice.key);
    answer.chosen = state == 1 && picture.fetch &&
                    picture.fetch(ui.folder, choice.stem, chosen, answer.path, sizeof(answer.path), answer.why,
                                  sizeof(answer.why));
    if (!answer.chosen && !answer.why[0]) snprintf(answer.why, sizeof(answer.why), "the picture was not taken");
    redraw = 1;
    ask("event", push_picture, &answer, 0);
    return 1;
}

static int push_place(lua_State *L, void *context)
{
    const int *place = context;
    lua_pushinteger(L, place[0]);
    lua_pushinteger(L, place[1]);
    return 2;
}

int EditorWindow_Grabs(int x, int y)
{
    int place[2] = {x, y};
    return ask("grabs", push_place, place, 0) != 0;
}

static int push_drag(lua_State *L, void *context)
{
    const int *moved = context;
    lua_newtable(L);
    set_string(L, "type", "drag");
    set_integer(L, "x", moved[0]);
    set_integer(L, "y", moved[1]);
    set_integer(L, "dy", moved[2]);
    return 1;
}

void EditorWindow_Drag(int x, int y, int dy)
{
    int moved[3] = {x, y, dy};
    if (ask("event", push_drag, moved, 0)) redraw = 1;
}

int EditorWindow_TextFocus(void) { return ask("text_focus", NULL, NULL, 0) != 0; }

/* The field with the focus, as a number (0: none): panel_after starts the keyboard again only when it changes. */
int EditorWindow_TextField(void) { return ask("text_field", NULL, NULL, 0); }

/* The system took the on-screen keyboard away (Panel_KeyboardHidden, sdl.c): the editor's event of it, as the event
 * scripts read them (editor/main.lua: the focused field is left as one Escape leaves it). 1 when it changed the
 * editor's state. */
static int push_keyboard(lua_State *L, void *context)
{
    (void)context;
    lua_newtable(L);
    set_string(L, "type", "keyboard");
    lua_pushboolean(L, 0);
    lua_setfield(L, -2, "shown");
    return 1;
}

int EditorWindow_KeyboardHidden(void)
{
    if (!working()) return 0;
    int changed = ask("event", push_keyboard, NULL, 0) != 0;
    if (changed) redraw = 1;
    return changed;
}

int EditorWindow_RequestClose(void)
{
    int now = ask("request_close", NULL, NULL, 1) != 0;
    redraw = 1;
    return now;
}
