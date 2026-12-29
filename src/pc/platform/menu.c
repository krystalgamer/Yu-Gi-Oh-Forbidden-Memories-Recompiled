/* The window's menu bar, composited in software (see menu.h).
 *
 * Nothing here touches the X server: Menu_Draw paints into the frame the
 * platform is about to show, and Menu_Bounds tells the platform which part
 * of that frame the menu covers so that a hover or a slider drag repaints
 * and uploads only that rectangle, not a whole 1280x960 frame. The bar is
 * repainted with every game frame, which is about a thousand pixels of
 * text over a flat fill and costs nothing measurable.
 *
 * Text is anti-aliased through FreeType, in whatever face fontconfig names
 * for "sans-serif" at 13 px, cached as coverage bitmaps: printable ASCII
 * once at start, any other character (text is UTF-8) the first time it is
 * drawn or measured, "?" where the face has none. A machine without either
 * falls back to the 5x7 bitmap font at the end of the file, drawn at twice
 * its size. */
#include "menu.h"
#include "platform.h"
#include "settings.h"
#include "pc/audio/spu.h"
#include "pc/audio/replace.h"
#include "pc/debug/cheats.h"
#include "pc/tower/tower.h"
#include "pc/debug/log.h"
#include "pc/guest/state.h"
#include "pc/mods/mods.h"
#include "pc/cards/tables.h"
#include "pc/render/texture_pack.h"
#include "paths.h"
#include "pc/sdk/display.h"
#include "title_jump.h"
#include "quit_prompt.h"
#include "picture_guard.h"
#include "button_layout.h"
#include "controls_runtime.h"
#include "update_check.h"
#include "pc/debug/monitor.h"
#include "pc/overlays/model_module_class.h"
#include "pc/saves/deck_menu.h"
#include "pc/saves/save_menu.h"
#include "pc/saves/save_slots.h"
#include "pc/saves/save_transfer.h"
#include "game/mem_card.h"
#include "pc/sdk/disc.h"
#include "pc/text/language.h"
#include "pc/debug/recorder.h"
#include "pc/debug/replay_file.h"
#include "pc/debug/replay_remote.h"
#include "host_actions.h"
#ifdef __ANDROID__
#include "pc/debug/replay_list.h"             /* File > My replays */
#include "pc/guest/translated_state_memory.h" /* MEMORIES_STATE_REGIONS_FORMAT */
#include <time.h>
#endif
#ifdef _WIN32
#include "win32.h"
#else
#ifdef __APPLE__
#include "macos_fonts.h"
#else
#include <fontconfig/fontconfig.h>
#endif
#endif
#include "pc/debug/crash.h"
#include "pc/text/glyphs.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include "pc/compat/font.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Geometry, in multiples of `ui` (Menu_SetScale): 1 suits a 720p window,
 * a 4K display wants 3. On a touch screen the bar and the rows are at least
 * a finger's target tall (Menu_SetTouchTarget), whatever `ui` is. */
static int ui = 1, touch_row;
#define MENU_H (26 * ui > touch_row ? 26 * ui : touch_row)
#define ITEM_H (26 * ui > touch_row ? 26 * ui : touch_row)
#define BAR_PAD (12 * ui)    /* left and right of a bar label */
#define ITEM_PAD (12 * ui)   /* dropdown edge to the mark column */
#define MARK_W (22 * ui)     /* the check or radio column */
#define SHORTCUT_GAP (28 * ui)
#define DROP_PAD (4 * ui)    /* dropdown border to the first item */
#define SEP_H (9 * ui)
#define SLIDER_W (160 * ui)
#define SLIDER_H (4 * ui)
#define KNOB_R (6 * ui)
#define SHADOW (6 * ui)
#define FONT_PX (13 * ui)

/* Colors: a dark bar that stays out of the picture's way. */
#define C_BAR 0x1e1f22u
#define C_BAR_EDGE 0x0b0b0dU
#define C_BAR_HOVER 0x33353aU
#define C_ACCENT 0x3b82f6u
#define C_TEXT 0xe8e8ea
#define C_TEXT_DIM 0x8b8d93
#define C_TEXT_ON_ACCENT 0xffffffu
#define C_DROP 0x27282cU
#define C_DROP_EDGE 0x3f4147u
#define C_SEP 0x3f4147u
#define C_TRACK 0x4c4e55u
#define C_KNOB 0xf2f2f4u
#define C_KNOB_EDGE 0x1e1f22u
#define C_MARK 0x9a9ca3u

/* ITEM_SUBMENU opens submenus[value] beside its row; one level deep. An
 * ITEM_SLIDER's value is how far a key or wheel step moves it (0: 5). */
typedef enum { ITEM_ACTION, ITEM_CHECK, ITEM_RADIO, ITEM_SLIDER, ITEM_SEPARATOR, ITEM_SUBMENU } ItemKind;
enum { ITEM_DISABLED = 1, ITEM_GROUP_BREAK = 2 };

enum {
    ACT_SAVE_STATE = 1, ACT_LOAD_STATE, ACT_SCREENSHOT, ACT_EXIT, ACT_GIVE_CARDS,
    ACT_MODS, ACT_CONTROLS, ACT_RELOAD_SETTINGS, ACT_PAUSE, ACT_FRAME_STEP, ACT_DUMP_FRAME, ACT_DUMP_VRAM,
    SLIDER_MASTER, SLIDER_MUSIC, SLIDER_SFX, CHECK_MUTE,
    CHECK_HUD, CHECK_HUD_FULL, RADIO_STATE_SLOT, ACT_UNLOCK_FREE_DUELISTS, ACT_RESET_COLOR,
    ACT_CHECK_UPDATES, ACT_RELEASES, ACT_VERSION, ACT_SET_STARCHIPS, RADIO_LANGUAGE, ACT_SYSTEM_INFO, ACT_JUMP,
    ACT_RECORD_REPLAY, ACT_PLAY_REPLAY, ACT_STOP_REPLAY, ACT_RECORD_BOOT, ACT_REPLAY_REMOTE, ACT_MY_REPLAY,
    ACT_EXPORT_SAVES, ACT_IMPORT_SAVES, ACT_EDIT_TOUCH, ACT_EDITOR, ACT_EDIT_CARD,
    CHECK_TRACE = 300  /* value is a LogChannel */
};

typedef struct {
    const char *label;
    const char *shortcut;
    ItemKind kind;
    int id;
    SettingId setting;
    int value;
    int flags;
} Item;
typedef struct { const char *label; Item items[20]; int count; int x, w; } Menu;

/* Whether a replay's value is laid over the item's setting (settings.h, Settings_Override): while a replay
 * plays, its game settings are the replay's, so these rows are dimmed, with the reason, and change nothing. The
 * rows come back by themselves when the replay stops driving the game (Settings_DropOverrides). */
static int item_locked(const Item *item)
{
    return item->setting >= 0 && Settings_Overridden(item->setting);
}

static int look_holds(const Item *item);

static int item_off(const Item *item)
{
    return (item->flags & ITEM_DISABLED) || item_locked(item) || look_holds(item);
}

static const char *item_shortcut(const Item *item)
{
    return item_locked(item) ? "set by the replay" : look_holds(item) ? "set by Original console look" : item->shortcut;
}

enum { MENU_FILE, MENU_VIDEO, MENU_AUDIO, MENU_GAME, MENU_VIEW, MENU_DEBUG, MENU_HELP, MENU_COUNT };
#ifdef __ANDROID__
#define HELP_ITEMS 7 /* with Offer crash reports at start */
#else
#define HELP_ITEMS 6
#endif
enum { SUB_SCALE, SUB_MENU_SIZE, SUB_SPEED, SUB_FPS, SUB_CHEATS, SUB_TRACE, SUB_SCALING, SUB_ASPECT, SUB_RESOLUTION, SUB_COLOR, SUB_EFFECTS, SUB_JUMP, SUB_ANTIALIAS, SUB_FILTER, SUB_RANK, SUB_LANGUAGE, SUB_PGXP, SUB_TOUCH, SUB_ROTATION, SUB_HD_FAST, SUB_REPLAY, SUB_MY_REPLAYS, SUB_COUNT };
#ifdef __ANDROID__
#define RESOLUTION_ITEMS 3
#else
#define RESOLUTION_ITEMS 4 /* with Internal 8x */
#endif
#define RESOLUTION_8X_HINT "needs a strong graphics card"
#ifdef __ANDROID__
#define VIDEO_ITEMS 18 /* with Screen rotation */
#else
#define VIDEO_ITEMS 17
#endif
/* Replays (notes/replays.md): File > Play replay... and Stop replay, Game > Record replay and Record replay from
 * boot..., File > Replay (the replay remote's rows), and File > My replays on Android (the app's own
 * replays, which no file manager there shows). Export saves... and Import saves...: save_transfer.h. */
#ifdef __ANDROID__
#define FILE_ITEMS 16 /* with My replays */
#else
#define FILE_ITEMS 15
#endif
#define GAME_ITEMS 17 /* every row of it: one past the count is not drawn (Restart game... was, for a while) */
static Menu menus[MENU_COUNT] = {
    {"File", {{"Save state", "F5", ITEM_ACTION, ACT_SAVE_STATE, -1},
              {"Load state", "F7", ITEM_ACTION, ACT_LOAD_STATE, -1},
              {"State slot 1", 0, ITEM_RADIO, RADIO_STATE_SLOT, -1, 1, ITEM_GROUP_BREAK},
              {"State slot 2", 0, ITEM_RADIO, RADIO_STATE_SLOT, -1, 2},
              {"State slot 3", 0, ITEM_RADIO, RADIO_STATE_SLOT, -1, 3},
              {"State slot 4", 0, ITEM_RADIO, RADIO_STATE_SLOT, -1, 4},
              {"Play replay...", 0, ITEM_ACTION, ACT_PLAY_REPLAY, -1, 0, ITEM_GROUP_BREAK},
              {"Stop replay", 0, ITEM_ACTION, ACT_STOP_REPLAY, -1, 0, ITEM_DISABLED},
#ifdef __ANDROID__
              {"My replays", 0, ITEM_SUBMENU, 0, -1, SUB_MY_REPLAYS},
#endif
              {"Replay", 0, ITEM_SUBMENU, 0, -1, SUB_REPLAY, ITEM_DISABLED},
              {"Screenshot", "F12", ITEM_ACTION, ACT_SCREENSHOT, -1, 0, ITEM_GROUP_BREAK},
              {"Export saves...", 0, ITEM_ACTION, ACT_EXPORT_SAVES, -1, 0, ITEM_GROUP_BREAK},
              {"Import saves...", 0, ITEM_ACTION, ACT_IMPORT_SAVES, -1},
              {"Reload settings", 0, ITEM_ACTION, ACT_RELOAD_SETTINGS, -1, 0, ITEM_GROUP_BREAK},
              {"Confirm before quitting", 0, ITEM_CHECK, 0, SET_CONFIRM_QUIT, 0, ITEM_GROUP_BREAK},
              {"Exit", "Esc", ITEM_ACTION, ACT_EXIT, -1}}, FILE_ITEMS},
    {"Video", {{"Window scale", 0, ITEM_SUBMENU, 0, -1, SUB_SCALE},
              {"Menu size", 0, ITEM_SUBMENU, 0, -1, SUB_MENU_SIZE},
              {"Fullscreen", "F11", ITEM_CHECK, MENU_ITEM_FULLSCREEN, SET_FULLSCREEN, 0, ITEM_GROUP_BREAK},
              {"Borderless fullscreen", 0, ITEM_CHECK, MENU_ITEM_BORDERLESS, SET_BORDERLESS},
#ifdef __ANDROID__
              {"Screen rotation", 0, ITEM_SUBMENU, 0, -1, SUB_ROTATION},
#endif
              {"Scaling", 0, ITEM_SUBMENU, 0, -1, SUB_SCALING, ITEM_GROUP_BREAK},
              {"Aspect Ratio", 0, ITEM_SUBMENU, 0, -1, SUB_ASPECT},
              {"Original console look", "console resolution and drawing", ITEM_CHECK, 0, SET_ORIGINAL_LOOK},
              {"Resolution", 0, ITEM_SUBMENU, 0, -1, SUB_RESOLUTION},
              {"HD text", 0, ITEM_CHECK, MENU_ITEM_HD_TEXT, SET_HD_TEXT},
              {"Fast HD pack drawing", 0, ITEM_SUBMENU, MENU_ITEM_HD_FAST, -1, SUB_HD_FAST},
              {"3D models on the GPU", 0, ITEM_CHECK, MENU_ITEM_GPU_MODELS, SET_GPU_MODELS},
              {"Anti-aliasing", 0, ITEM_SUBMENU, 0, -1, SUB_ANTIALIAS},
              {"Filtering", 0, ITEM_SUBMENU, MENU_ITEM_FILTER, -1, SUB_FILTER, ITEM_GROUP_BREAK},
              {"VSync", 0, ITEM_CHECK, MENU_ITEM_VSYNC, SET_VSYNC},
              {"Color", 0, ITEM_SUBMENU, MENU_ITEM_COLOR, -1, SUB_COLOR, ITEM_GROUP_BREAK},
              {"Effects", 0, ITEM_SUBMENU, 0, -1, SUB_EFFECTS},
              {"Precise geometry", 0, ITEM_SUBMENU, MENU_ITEM_PGXP, -1, SUB_PGXP, ITEM_GROUP_BREAK}}, VIDEO_ITEMS},
    {"Audio", {{"Master", 0, ITEM_SLIDER, SLIDER_MASTER, SET_MASTER_VOLUME},
               {"Music", 0, ITEM_SLIDER, SLIDER_MUSIC, SET_MUSIC_VOLUME},
               {"Sound FX", 0, ITEM_SLIDER, SLIDER_SFX, SET_SFX_VOLUME},
               {0, 0, ITEM_SEPARATOR, 0, -1},
               {"Mute all", "M", ITEM_CHECK, CHECK_MUTE, -1},
               {"Mute on focus loss", 0, ITEM_CHECK, 0, SET_MUTE_ON_FOCUS_LOSS},
               {"Console sound (Gaussian)", 0, ITEM_RADIO, 0, SET_AUDIO_INTERPOLATION, 0, ITEM_GROUP_BREAK},
               {"Sharper sound (cubic)", 0, ITEM_RADIO, 0, SET_AUDIO_INTERPOLATION, 1},
               {"Reverb", 0, ITEM_CHECK, 0, SET_AUDIO_REVERB, 0, ITEM_GROUP_BREAK},
               {"Campaign music in Free Duel", 0, ITEM_CHECK, 0, SET_CAMPAIGN_DUEL_MUSIC}}, 10},
    /* Game speed scales the game clock (music keeps its tempo); the frame
     * rate is how many of those game frames reach the window. Tab holds 400%. */
    {"Game", {{"Controls...", 0, ITEM_ACTION, ACT_CONTROLS, -1},
              {"Mods", 0, ITEM_ACTION, ACT_MODS, -1},
              {"Editor...", 0, ITEM_ACTION, ACT_EDITOR, -1},
              {"Edit this card", 0, ITEM_ACTION, ACT_EDIT_CARD, -1},
              {"Game speed", 0, ITEM_SUBMENU, 0, -1, SUB_SPEED},
              {"Frame rate", 0, ITEM_SUBMENU, 0, -1, SUB_FPS},
              {"Card drops", 0, ITEM_SLIDER, 0, SET_CARD_DROPS, 1, ITEM_GROUP_BREAK},
              {"Deck slots...", "F6", ITEM_ACTION, MENU_ITEM_DECKS, -1, 0, ITEM_GROUP_BREAK | ITEM_DISABLED},
              {"Use deck slots", 0, ITEM_CHECK, 0, SET_DECK_SLOTS},
              {"Browse cards with Up/Down", 0, ITEM_CHECK, 0, SET_CARD_BROWSE, 0, ITEM_GROUP_BREAK},
              {"Edit a card by clicking it", 0, ITEM_CHECK, 0, SET_CARD_CLICK_EDIT},
              {"Skip the intro movie", 0, ITEM_CHECK, 0, SET_SKIP_INTRO},
              {"Cheats", 0, ITEM_SUBMENU, 0, -1, SUB_CHEATS, ITEM_GROUP_BREAK},
              {"Language", 0, ITEM_SUBMENU, 0, -1, SUB_LANGUAGE},
              {"Record replay", 0, ITEM_ACTION, ACT_RECORD_REPLAY, -1, 0, ITEM_GROUP_BREAK},
              {"Record replay from boot...", 0, ITEM_ACTION, ACT_RECORD_BOOT, -1},
              {"Restart game...", 0, ITEM_ACTION, MENU_ITEM_RESTART, -1, 0, ITEM_GROUP_BREAK | ITEM_DISABLED}}, GAME_ITEMS},
    {"View", {{"Fusion helper", 0, ITEM_CHECK, 0, SET_FUSION_HELPER},
              {"Card passwords", 0, ITEM_CHECK, 0, SET_CARD_PASSWORDS},
              {"Library: show every card", 0, ITEM_CHECK, 0, SET_LIBRARY_ALL_CARDS},
              {"Library: variants in one entry", 0, ITEM_CHECK, 0, SET_LIBRARY_FOLD_VARIANTS},
              {"Build Deck: variants in one row", 0, ITEM_CHECK, 0, SET_BUILD_DECK_FOLD_VARIANTS},
              {"Free Duel progress", 0, ITEM_CHECK, 0, SET_FREE_DUEL_PROGRESS},
              {"Duel rank", 0, ITEM_SUBMENU, 0, -1, SUB_RANK},
              {"Duel HUD at the 16:9 edges", 0, ITEM_CHECK, 0, SET_DUEL_HUD_EDGES},
              {"Opponent's name for COM", 0, ITEM_CHECK, MENU_ITEM_OPPONENT_NAME, SET_OPPONENT_NAME, 0, ITEM_GROUP_BREAK},
              {"Japanese buttons (Circle confirms)", 0, ITEM_CHECK, 0, SET_JP_BUTTONS},
              {"Touch controls", 0, ITEM_SUBMENU, 0, -1, SUB_TOUCH}}, 11},
    {"Debug", {{"Jump to", 0, ITEM_SUBMENU, 0, -1, SUB_JUMP},
               {"Show HUD", "F3", ITEM_CHECK, CHECK_HUD, -1, 0, ITEM_GROUP_BREAK},
               {"Full stats", 0, ITEM_CHECK, CHECK_HUD_FULL, -1},
               {"Pause", "P", ITEM_CHECK, ACT_PAUSE, -1, 0, ITEM_GROUP_BREAK},
               {"Frame step", ".", ITEM_ACTION, ACT_FRAME_STEP, -1},
               {"Dump frame (PPM)", 0, ITEM_ACTION, ACT_DUMP_FRAME, -1, 0, ITEM_GROUP_BREAK},
               {"Dump VRAM (PPM)", 0, ITEM_ACTION, ACT_DUMP_VRAM, -1},
               {"Trace", 0, ITEM_SUBMENU, 0, -1, SUB_TRACE, ITEM_GROUP_BREAK}}, 8},
    /* Update checks against the project's GitHub releases (update_check.h).
     * On Android, whether the last crash's report is offered at start
     * (android_report.c), the way back from its "Don't ask again". The last
     * row's label is this build's version, set by Menu_Init. */
    {"Help", {{"Check for updates at start", 0, ITEM_CHECK, 0, SET_UPDATE_CHECK},
              {"Include pre-releases", 0, ITEM_CHECK, 0, SET_UPDATE_PRERELEASES},
              {"Check for updates now", 0, ITEM_ACTION, ACT_CHECK_UPDATES, -1, 0, ITEM_GROUP_BREAK},
              {"Releases page", 0, ITEM_ACTION, ACT_RELEASES, -1},
              {"System info for bug reports...", 0, ITEM_ACTION, ACT_SYSTEM_INFO, -1, 0, ITEM_GROUP_BREAK},
#ifdef __ANDROID__
              {"Offer crash reports at start", 0, ITEM_CHECK, 0, SET_CRASH_REPORT_OFFER},
#endif
              {"Version", 0, ITEM_ACTION, ACT_VERSION, -1, 0, ITEM_GROUP_BREAK | ITEM_DISABLED}}, HELP_ITEMS},
};
static Menu submenus[SUB_COUNT] = {
    {"Window scale", {{"1x", 0, ITEM_RADIO, MENU_ITEM_SCALE_1, SET_SCALE, 1},
                      {"2x", 0, ITEM_RADIO, MENU_ITEM_SCALE_2, SET_SCALE, 2},
                      {"3x", 0, ITEM_RADIO, MENU_ITEM_SCALE_3, SET_SCALE, 3},
                      {"4x", 0, ITEM_RADIO, MENU_ITEM_SCALE_4, SET_SCALE, 4},
                      {"5x", 0, ITEM_RADIO, MENU_ITEM_SCALE_5, SET_SCALE, 5},
                      {"6x", 0, ITEM_RADIO, MENU_ITEM_SCALE_6, SET_SCALE, 6}}, 6},
    {"Menu size", {{"Automatic", 0, ITEM_RADIO, 0, SET_MENU_SCALE, 0},
                   {"1x", 0, ITEM_RADIO, 0, SET_MENU_SCALE, 1, ITEM_GROUP_BREAK},
                   {"2x", 0, ITEM_RADIO, 0, SET_MENU_SCALE, 2},
                   {"3x", 0, ITEM_RADIO, 0, SET_MENU_SCALE, 3},
                   {"4x", 0, ITEM_RADIO, 0, SET_MENU_SCALE, 4}}, 5},
    {"Game speed", {{"50%", 0, ITEM_RADIO, 0, SET_SPEED, 50},
                    {"100%", 0, ITEM_RADIO, 0, SET_SPEED, 100},
                    {"150%", 0, ITEM_RADIO, 0, SET_SPEED, 150},
                    {"200%", 0, ITEM_RADIO, 0, SET_SPEED, 200},
                    {"300%", 0, ITEM_RADIO, 0, SET_SPEED, 300},
                    {"400%", "Tab", ITEM_RADIO, 0, SET_SPEED, 400},
                    {"Uncapped", 0, ITEM_RADIO, 0, SET_SPEED, -1}}, 7},
    {"Frame rate", {{"Display refresh", 0, ITEM_RADIO, 0, SET_FPS, 0},
                    {"30", 0, ITEM_RADIO, 0, SET_FPS, 30},
                    {"60", 0, ITEM_RADIO, 0, SET_FPS, 60},
                    {"120", 0, ITEM_RADIO, 0, SET_FPS, 120},
                    {"144", 0, ITEM_RADIO, 0, SET_FPS, 144},
                    {"240", 0, ITEM_RADIO, 0, SET_FPS, 240},
                    {"Every game frame", 0, ITEM_RADIO, 0, SET_FPS, -1}}, 7},
    /* Give N: the row's value is the copies of every card (cheats.h). */
    {"Cheats", {{"Give 1 of every card", 0, ITEM_ACTION, ACT_GIVE_CARDS, -1, 1},
                {"Give 2 of every card", 0, ITEM_ACTION, ACT_GIVE_CARDS, -1, 2},
                {"Give 3 of every card", 0, ITEM_ACTION, ACT_GIVE_CARDS, -1, 3},
                {"Unlock all Free Duel CPU duelists", 0, ITEM_ACTION, ACT_UNLOCK_FREE_DUELISTS, -1, 0, ITEM_GROUP_BREAK},
                {"Set StarChips to 999999", 0, ITEM_ACTION, ACT_SET_STARCHIPS, -1, 999999, ITEM_GROUP_BREAK},
                {"Free spending (Password)", 0, ITEM_CHECK, 0, SET_CHEAT_FREE_SPENDING},
                {"Starting LP 1000", 0, ITEM_RADIO, 0, SET_CHEAT_LIFE_POINTS, 1000, ITEM_GROUP_BREAK},
                {"Starting LP 4000", 0, ITEM_RADIO, 0, SET_CHEAT_LIFE_POINTS, 4000},
                {"Starting LP 8000 (console)", 0, ITEM_RADIO, 0, SET_CHEAT_LIFE_POINTS, 8000},
                {"Starting LP 9999", 0, ITEM_RADIO, 0, SET_CHEAT_LIFE_POINTS, 9999},
                {"Show CPU's hand", 0, ITEM_CHECK, 0, SET_CHEAT_SHOW_HAND, 0, ITEM_GROUP_BREAK}}, 11},
    {"Trace", {{"Frames", 0, ITEM_CHECK, CHECK_TRACE, -1, LOG_FRAMES},
               {"Disc", 0, ITEM_CHECK, CHECK_TRACE, -1, LOG_DISC},
               {"SPU", 0, ITEM_CHECK, CHECK_TRACE, -1, LOG_SPU},
               {"Input", 0, ITEM_CHECK, CHECK_TRACE, -1, LOG_INPUT},
               {"State", 0, ITEM_CHECK, CHECK_TRACE, -1, LOG_STATE}}, 5},
    {"Scaling", {{"Integer scaling", 0, ITEM_RADIO, MENU_ITEM_SCALING_INTEGER, SET_SCALING, 0},
                  {"Fit to window", 0, ITEM_RADIO, MENU_ITEM_SCALING_FIT, SET_SCALING, 1},
                  {"Stretch", 0, ITEM_RADIO, MENU_ITEM_SCALING_STRETCH, SET_SCALING, 2}}, 3},
    {"Aspect Ratio", {{"4:3 aspect", 0, ITEM_RADIO, MENU_ITEM_ASPECT_4_3, SET_ASPECT, 0},
                       {"Square pixels", 0, ITEM_RADIO, MENU_ITEM_ASPECT_SQUARE, SET_ASPECT, 1},
                       {"Widescreen (16:9)", 0, ITEM_RADIO, MENU_ITEM_ASPECT_WIDESCREEN, SET_ASPECT, 2}}, 3},
    /* 8x is a desktop's: the picture and its copy are 128 MiB each (1 GB with
     * 8x anti-aliasing), more than OpenGL ES here gives (gl_picture.c). */
    {"Resolution", {{"Console resolution", 0, ITEM_RADIO, 0, SET_INTERNAL_SCALE, 1},
                     {"Internal 2x", 0, ITEM_RADIO, 0, SET_INTERNAL_SCALE, 2},
                     {"Internal 4x", 0, ITEM_RADIO, 0, SET_INTERNAL_SCALE, 4}
#ifndef __ANDROID__
                     , {"Internal 8x", RESOLUTION_8X_HINT, ITEM_RADIO, 0, SET_INTERNAL_SCALE, 8}
#endif
                     }, RESOLUTION_ITEMS},
    /* The present pass (src/pc/render/present_pass.c); 100 is the picture as is. */
    {"Color", {{"Brightness", 0, ITEM_SLIDER, 0, SET_BRIGHTNESS},
               {"Contrast", 0, ITEM_SLIDER, 0, SET_CONTRAST},
               {"Saturation", 0, ITEM_SLIDER, 0, SET_SATURATION},
               {"Gamma", 0, ITEM_SLIDER, 0, SET_GAMMA},
               {"Reset", 0, ITEM_ACTION, ACT_RESET_COLOR, -1, 0, ITEM_GROUP_BREAK}}, 5},
    {"Effects", {{"CRT scanlines", 0, ITEM_CHECK, MENU_ITEM_CRT, SET_CRT},
                 {"Reduce flashes", 0, ITEM_CHECK, MENU_ITEM_FLASH, SET_FLASH},
                 {"xBR pixel smoothing", 0, ITEM_CHECK, MENU_ITEM_XBR, SET_XBR}}, 3},
    /* The others go by way of the title and the game's debug menu, as the
     * control channel's `jump` does (title_jump.h); a duel needs a deck. */
    {"Jump to", {{"Title Screen", 0, ITEM_ACTION, MENU_ITEM_TITLE, -1, 0, ITEM_DISABLED},
                 {"Debug Menu", 0, ITEM_ACTION, ACT_JUMP, -1, JUMP_DEBUG_MENU, ITEM_GROUP_BREAK},
                 {"Free Duel", 0, ITEM_ACTION, ACT_JUMP, -1, JUMP_FREE_DUEL},
                 {"Build Deck", 0, ITEM_ACTION, ACT_JUMP, -1, JUMP_BUILD_DECK},
                 {"Library", 0, ITEM_ACTION, ACT_JUMP, -1, JUMP_LIBRARY},
                 {"Password", 0, ITEM_ACTION, ACT_JUMP, -1, JUMP_PASSWORD},
                 {"Map", 0, ITEM_ACTION, ACT_JUMP, -1, JUMP_MAP},
                 {"Options", 0, ITEM_ACTION, ACT_JUMP, -1, JUMP_OPTIONS},
                 {"Credits", 0, ITEM_ACTION, ACT_JUMP, -1, JUMP_CREDITS}}, 9},
    {"Anti-aliasing", {{"Off", 0, ITEM_RADIO, 0, SET_MSAA, 0},
                       {"2x", 0, ITEM_RADIO, 0, SET_MSAA, 2},
                       {"4x", 0, ITEM_RADIO, 0, SET_MSAA, 4},
                       {"8x", 0, ITEM_RADIO, 0, SET_MSAA, 8}}, 4},
    {"Filtering", {{"Nearest", 0, ITEM_RADIO, MENU_ITEM_FILTER_NEAREST, SET_FILTER, 0},
                   {"Smooth (bilinear)", 0, ITEM_RADIO, MENU_ITEM_FILTER_LINEAR, SET_FILTER, 1},
                   {"Sharp bilinear", 0, ITEM_RADIO, MENU_ITEM_FILTER_SHARP, SET_FILTER, 2}}, 3},
    /* The rank a duel against the computer is heading for (rank_meter.h). */
    {"Duel rank", {{"Off", 0, ITEM_RADIO, 0, SET_RANK_METER, 0},
                   {"Rank", 0, ITEM_RADIO, 0, SET_RANK_METER, 1},
                   {"Rank and score", 0, ITEM_RADIO, 0, SET_RANK_METER, 2}}, 3},
    /* The game's own translations (language.h); labels and states set by
     * update_language_items. */
    {"Language", {{"", 0, ITEM_RADIO, RADIO_LANGUAGE, SET_LANGUAGE, LANGUAGE_US},
                  {"", 0, ITEM_RADIO, RADIO_LANGUAGE, SET_LANGUAGE, LANGUAGE_EN_EU, ITEM_GROUP_BREAK},
                  {"", 0, ITEM_RADIO, RADIO_LANGUAGE, SET_LANGUAGE, LANGUAGE_FR},
                  {"", 0, ITEM_RADIO, RADIO_LANGUAGE, SET_LANGUAGE, LANGUAGE_DE},
                  {"", 0, ITEM_RADIO, RADIO_LANGUAGE, SET_LANGUAGE, LANGUAGE_IT},
                  {"", 0, ITEM_RADIO, RADIO_LANGUAGE, SET_LANGUAGE, LANGUAGE_ES}}, 6},
    /* PGXP recovers the GTE's discarded depth to fix affine texture warping
     * on tilted polygons, and the fractions of a pixel it rounds away, which
     * makes them wobble (pgxp.h). */
    {"Precise geometry", {{"Off", 0, ITEM_RADIO, 0, SET_PGXP, 0},
                          {"Textures", 0, ITEM_RADIO, 0, SET_PGXP, 1},
                          {"Textures and positions", 0, ITEM_RADIO, 0, SET_PGXP, 2}}, 3},
    /* The on-screen controller for touch screens (touch_pad.h). */
    {"Touch controls", {{"Automatic (after a touch)", 0, ITEM_RADIO, 0, SET_TOUCH_PAD, 0},
                        {"Show", 0, ITEM_RADIO, 0, SET_TOUCH_PAD, 1},
                        {"Hide", 0, ITEM_RADIO, 0, SET_TOUCH_PAD, 2},
                        {"Style: Game", 0, ITEM_RADIO, 0, SET_TOUCH_STYLE, 0, ITEM_GROUP_BREAK},
                        {"Style: Simple", 0, ITEM_RADIO, 0, SET_TOUCH_STYLE, 1},
                        {"Opacity: style's own", 0, ITEM_RADIO, 0, SET_TOUCH_OPACITY, 0, ITEM_GROUP_BREAK},
                        {"Opacity 25%", 0, ITEM_RADIO, 0, SET_TOUCH_OPACITY, 25},
                        {"Opacity 50%", 0, ITEM_RADIO, 0, SET_TOUCH_OPACITY, 50},
                        {"Opacity 75%", 0, ITEM_RADIO, 0, SET_TOUCH_OPACITY, 75},
                        {"Edit touch layout", 0, ITEM_ACTION, ACT_EDIT_TOUCH, -1, 0, ITEM_GROUP_BREAK}}, 10},
    /* Android (android.c, Android_ApplyScreenRotation): turned over with the
     * phone by its sensor, or only as the system's auto-rotate allows. */
    {"Screen rotation", {{"Turn with the phone", 0, ITEM_RADIO, 0, SET_SCREEN_ROTATION, 0},
                         {"Follow auto-rotate", 0, ITEM_RADIO, 0, SET_SCREEN_ROTATION, 1}}, 2},
    /* A texture pack's images by a shorter program (gl_picture.c,
     * lean_program); Automatic turns it on once frames fall behind. */
    {"Fast HD pack drawing", {{"Off", 0, ITEM_RADIO, 0, SET_HD_FAST, 0},
                              {"On", 0, ITEM_RADIO, 0, SET_HD_FAST, 1},
                              {"Automatic", 0, ITEM_RADIO, 0, SET_HD_FAST, 2}}, 3},
    /* File > Replay: the replay remote's presses (replay_remote.h), the pad's button beside each; the value is the press.
     * Enabled while a player's replay plays (update_replay_items). Not host actions: none ends the replay. */
    {"Replay", {{"Back 10 s", "Left", ITEM_ACTION, ACT_REPLAY_REMOTE, -1, REPLAY_REMOTE_BACK, ITEM_DISABLED},
                {"Forward 10 s", "Right", ITEM_ACTION, ACT_REPLAY_REMOTE, -1, REPLAY_REMOTE_FORWARD, ITEM_DISABLED},
                {"To the start", "L2", ITEM_ACTION, ACT_REPLAY_REMOTE, -1, REPLAY_REMOTE_TO_START, ITEM_DISABLED},
                {"Show timeline", "Select", ITEM_ACTION, ACT_REPLAY_REMOTE, -1, REPLAY_REMOTE_STRIP,
                 ITEM_DISABLED | ITEM_GROUP_BREAK}}, 4},
    /* File > My replays (Android): the newest replays of the app's replays/ (received/ too), a row each, made as the
     * File menu opens (update_my_replays); the value is the row's place in that list. */
    {"My replays", {{"No replays yet", 0, ITEM_ACTION, ACT_MY_REPLAY, -1, 0, ITEM_DISABLED}}, 1},
};

/* Whether Video > Original console look gives the item its value (Settings_LookHolds), or every row of its submenu:
 * dimmed with that as the reason, the player's own value kept for when it is turned off. */
static int look_holds(const Item *item)
{
    const Menu *menu;
    int i;
    if (item->kind != ITEM_SUBMENU) return Settings_LookHolds(item->setting);
    if (item->value == SUB_HD_FAST) return Settings_LookHolds(SET_INTERNAL_SCALE); /* nothing to draw fast at 1x */
    menu = &submenus[item->value];
    for (i = 0; i < menu->count; i++)
        if (!Settings_LookHolds(menu->items[i].setting)) return 0;
    return menu->count > 0;
}

static int open_menu = -1, hot_item = -1, hover_bar = -1, grabbed, ready, visible = 1;
/* The open submenu (index into submenus), its row in the bar menu, and its hot row. */
static int open_sub = -1, sub_item = -1, hot_sub = -1;
static int consumed_press[8];
/* A menu taller than the window is cut to it and its rows scroll (by a
 * drag, the wheel, the arrow bands at its ends, or the keyboard keeping
 * the lit row in view): how far each open level is scrolled, in pixels.
 * A press on a row of such a menu acts when it comes up without having
 * dragged, so a finger can scroll it without choosing what it lands on. */
static int scroll[2];
static struct { int active, level, x, y, from, dragged; } drag;
#define SCROLL_BAND (ITEM_H / 2)
/* The part of the window overlays keep within (Menu_SetOverlayArea). */
static int span_left, span_right, span_top = -1;

/* One notice at a time, over the middle of the picture (menu.h). */
#define NOTICE_MAX_W (500 * ui)
#define NOTICE_PAD (18 * ui)
#define NOTICE_LINE (19 * ui)
#define NOTICE_BUTTON_H (28 * ui > touch_row ? 28 * ui : touch_row)
#define NOTICE_BUTTON_PAD (14 * ui)
#define NOTICE_BUTTON_GAP (8 * ui)
#define NOTICE_LINES 24

static struct {
    int shown, count, focus, hover;
    char title[128], text[1024], buttons[MENU_NOTICE_BUTTONS][48];
    void (*chosen)(int button, int *quit);
    /* The text wrapped to the box: where each line starts and its length. */
    int line_start[NOTICE_LINES], line_length[NOTICE_LINES], lines, wrapped_ui, wrapped_width;
} notice;
static int changed;

/* --- text ------------------------------------------------------------ */

typedef struct { unsigned char *coverage; int w, h, left, top, advance; } Glyph;
static Glyph glyphs[96];
static int font_ascent, font_descent, font_loaded, font_scale;
/* Past ASCII: the face stays open and each character is rendered the first
 * time it is asked for, kept in an open-addressed table (code 0 is a free
 * slot); `missing` marks one the face has no glyph for. */
typedef struct { uint32_t code; int missing; Glyph glyph; } ExtraGlyph;
#define EXTRA_GLYPHS_MAX 4096
static FT_Library font_library;
static FT_Face font_face;
static FT_Face emoji_face;
static ExtraGlyph *extra_glyphs;
static unsigned extra_mask, extra_count;

typedef struct { char code; unsigned char rows[7]; } BitmapGlyph;
/* --- the fallback font ----------------------------------------------- */

/* 5x7 glyphs, one bit per pixel, the top row first. */
static const BitmapGlyph bitmap_font[] = {
    {' ', {0, 0, 0, 0, 0, 0, 0}},
    {'0', {0x0e, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0e}}, {'1', {0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e}},
    {'2', {0x0e, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1f}}, {'3', {0x1f, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0e}},
    {'4', {0x02, 0x06, 0x0a, 0x12, 0x1f, 0x02, 0x02}}, {'5', {0x1f, 0x10, 0x1e, 0x01, 0x01, 0x11, 0x0e}},
    {'6', {0x06, 0x08, 0x10, 0x1e, 0x11, 0x11, 0x0e}}, {'7', {0x1f, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0e, 0x11, 0x11, 0x0e, 0x11, 0x11, 0x0e}}, {'9', {0x0e, 0x11, 0x11, 0x0f, 0x01, 0x02, 0x0c}},
    {'A', {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}}, {'B', {0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e}},
    {'C', {0x0e, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0e}}, {'D', {0x1e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1e}},
    {'E', {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x1f}}, {'F', {0x1f, 0x10, 0x10, 0x1e, 0x10, 0x10, 0x10}},
    {'G', {0x0e, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0f}}, {'H', {0x11, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}},
    {'I', {0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e}}, {'J', {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0c}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}}, {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f}},
    {'M', {0x11, 0x1b, 0x15, 0x15, 0x11, 0x11, 0x11}}, {'N', {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11}},
    {'O', {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e}}, {'P', {0x1e, 0x11, 0x11, 0x1e, 0x10, 0x10, 0x10}},
    {'Q', {0x0e, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0d}}, {'R', {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11}},
    {'S', {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e}}, {'T', {0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e}}, {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0a}}, {'X', {0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x11, 0x0a, 0x04, 0x04, 0x04}}, {'Z', {0x1f, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1f}},
    {'a', {0x00, 0x00, 0x0e, 0x01, 0x0f, 0x11, 0x0f}}, {'b', {0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x1e}},
    {'c', {0x00, 0x00, 0x0e, 0x10, 0x10, 0x11, 0x0e}}, {'d', {0x01, 0x01, 0x0d, 0x13, 0x11, 0x11, 0x0f}},
    {'e', {0x00, 0x00, 0x0e, 0x11, 0x1f, 0x10, 0x0e}}, {'f', {0x06, 0x09, 0x08, 0x1c, 0x08, 0x08, 0x08}},
    {'g', {0x00, 0x0f, 0x11, 0x11, 0x0f, 0x01, 0x0e}}, {'h', {0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x11}},
    {'i', {0x04, 0x00, 0x0c, 0x04, 0x04, 0x04, 0x0e}}, {'j', {0x02, 0x00, 0x06, 0x02, 0x02, 0x12, 0x0c}},
    {'k', {0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12}}, {'l', {0x0c, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e}},
    {'m', {0x00, 0x00, 0x1a, 0x15, 0x15, 0x15, 0x15}}, {'n', {0x00, 0x00, 0x16, 0x19, 0x11, 0x11, 0x11}},
    {'o', {0x00, 0x00, 0x0e, 0x11, 0x11, 0x11, 0x0e}}, {'p', {0x00, 0x00, 0x1e, 0x11, 0x1e, 0x10, 0x10}},
    {'q', {0x00, 0x00, 0x0d, 0x13, 0x0f, 0x01, 0x01}}, {'r', {0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10}},
    {'s', {0x00, 0x00, 0x0f, 0x10, 0x0e, 0x01, 0x1e}}, {'t', {0x08, 0x08, 0x1c, 0x08, 0x08, 0x09, 0x06}},
    {'u', {0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0d}}, {'v', {0x00, 0x00, 0x11, 0x11, 0x11, 0x0a, 0x04}},
    {'w', {0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0a}}, {'x', {0x00, 0x00, 0x11, 0x0a, 0x04, 0x0a, 0x11}},
    {'y', {0x00, 0x00, 0x11, 0x11, 0x0f, 0x01, 0x0e}}, {'z', {0x00, 0x00, 0x1f, 0x02, 0x04, 0x08, 0x1f}},
    {'-', {0x00, 0x00, 0x00, 0x1f, 0x00, 0x00, 0x00}}, {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0c, 0x0c}},
    {':', {0x00, 0x0c, 0x0c, 0x00, 0x0c, 0x0c, 0x00}}, {'(', {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}},
    {')', {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}}, {'/', {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10}},
    {',', {0x00, 0x00, 0x00, 0x00, 0x0c, 0x04, 0x08}}, {';', {0x00, 0x0c, 0x0c, 0x00, 0x0c, 0x04, 0x08}},
    {'\'', {0x0c, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00}}, {'!', {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04}},
    {'?', {0x0e, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04}},
};
static const int bitmap_font_count = (int)(sizeof(bitmap_font) / sizeof(bitmap_font[0]));

/* Renders one character of `face` into `g`; 0 when the face cannot. */
static int render_glyph(FT_Face face, FT_ULong character, Glyph *g)
{
    FT_Bitmap *b;
    /* Outlines only: a font's embedded bitmaps (Wine's Tahoma has them
     * at 8-16 px) come back 1 bit per pixel, not the bytes read below. */
    if (FT_Load_Char(face, character, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT | FT_LOAD_NO_BITMAP)) {
        return 0;
    }
    b = &face->glyph->bitmap;
    g->w = (int)b->width;
    g->h = (int)b->rows;
    g->left = face->glyph->bitmap_left;
    g->top = face->glyph->bitmap_top;
    g->advance = (int)((face->glyph->advance.x + 32) >> 6);
    g->coverage = malloc((size_t)g->w * (size_t)g->h + 1);
    if (g->coverage) {
        int row;
        for (row = 0; row < g->h; row++) {
            memcpy(g->coverage + row * g->w, b->buffer + row * b->pitch, (size_t)g->w);
        }
    }
    return 1;
}

/* Forgets the characters past ASCII and closes the face (a new size renders
 * them again). */
static void forget_big_glyphs(void);

static void free_extra_glyphs(void)
{
    unsigned i;
    forget_big_glyphs();
    for (i = 0; extra_glyphs && i <= extra_mask; i++) free(extra_glyphs[i].glyph.coverage);
    free(extra_glyphs);
    extra_glyphs = NULL;
    extra_mask = extra_count = 0;
    if (font_face) FT_Done_Face(font_face);
    if (emoji_face) FT_Done_Face(emoji_face);
    emoji_face = NULL;
    if (font_library) FT_Done_FreeType(font_library);
    font_face = NULL;
    font_library = NULL;
}

static void load_font(void)
{
    FT_Library library;
    FT_Face face;
#if defined(_WIN32) || defined(__APPLE__)
#ifdef _WIN32
    const char *file = Win32_FontPath(0);
#else
    const char *file = MacOS_FontPath(MEMORIES_FONT_UI);
#endif
#else
    FcPattern *pattern, *match;
    FcResult result;
    FcChar8 *file = NULL;
#endif
    int c;
    for (c = 0; c < 96; c++) {
        free(glyphs[c].coverage);
        memset(&glyphs[c], 0, sizeof(glyphs[c]));
    }
    free_extra_glyphs();
    font_loaded = 0;
#if defined(_WIN32) || defined(__APPLE__)
    if (!file || FT_Init_FreeType(&library)) {
        return;
    }
    if (FT_New_Face(library, file, 0, &face) || FT_Set_Pixel_Sizes(face, 0, FONT_PX)) {
        return;
    }
#else
    if (!FcInit() || FT_Init_FreeType(&library)) {
        return;
    }
    pattern = FcNameParse((const FcChar8 *)"sans-serif");
    FcConfigSubstitute(NULL, pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);
    match = FcFontMatch(NULL, pattern, &result);
    if (!match || FcPatternGetString(match, FC_FILE, 0, &file) != FcResultMatch ||
        FT_New_Face(library, (const char *)file, 0, &face) || FT_Set_Pixel_Sizes(face, 0, FONT_PX)) {
        return;
    }
#endif
    for (c = 32; c < 127; c++) {
        render_glyph(face, (FT_ULong)c, &glyphs[c - 32]);
    }
    font_ascent = (int)(face->size->metrics.ascender >> 6);
    font_descent = (int)(-face->size->metrics.descender >> 6);
    font_loaded = 1;
    font_scale = ui;
#if !defined(_WIN32) && !defined(__APPLE__)
    FcPatternDestroy(pattern);
    FcPatternDestroy(match);
#endif
    font_face = face;
    font_library = library;
#ifdef _WIN32
    /* Windows' emoji outlines also cover symbols absent from the UI face.
     * Render monochrome, matching the menu's coverage-based text renderer. */
    {
        const char *root = getenv("WINDIR");
        char path[1024];
        if (root && (size_t)snprintf(path, sizeof(path), "%s/Fonts/seguiemj.ttf", root) < sizeof(path) &&
            !FT_New_Face(library, path, 0, &emoji_face)) {
            if (FT_Set_Pixel_Sizes(emoji_face, 0, FONT_PX)) {
                FT_Done_Face(emoji_face);
                emoji_face = NULL;
            }
        }
    }
#endif
}
static FT_Face character_face(uint32_t character)
{
    if (!FT_Get_Char_Index(font_face, character) && emoji_face && FT_Get_Char_Index(emoji_face, character))
        return emoji_face;
    return font_face;
}

/* The glyph a character is drawn with: control characters (and DEL) take
 * the space's room as they always have; anything the face cannot draw, and
 * any byte that is not UTF-8, is "?". Needs font_loaded. */
static const Glyph *glyph_for(uint32_t character)
{
    const Glyph *unknown = &glyphs['?' - 32];
    unsigned slot;
    if (character < 128) return &glyphs[character >= 32 && character < 127 ? character - 32 : 0];
    if (character == GLYPHS_NOT_UTF8 || !font_face) return unknown;
    if (extra_glyphs) {
        for (slot = (character * 2654435761u) & extra_mask; extra_glyphs[slot].code; slot = (slot + 1) & extra_mask)
            if (extra_glyphs[slot].code == character)
                return extra_glyphs[slot].missing ? unknown : &extra_glyphs[slot].glyph;
    }
    if (extra_count >= EXTRA_GLYPHS_MAX) return unknown;
    /* Keep the table at most half full: grow it (and rehash) first. */
    if (!extra_glyphs || (extra_count + 1) * 2 > extra_mask + 1) {
        unsigned size = extra_glyphs ? (extra_mask + 1) * 2 : 256, i;
        ExtraGlyph *table = calloc(size, sizeof(*table));
        if (!table) return unknown;
        for (i = 0; extra_glyphs && i <= extra_mask; i++) {
            if (!extra_glyphs[i].code) continue;
            for (slot = (extra_glyphs[i].code * 2654435761u) & (size - 1); table[slot].code;
                 slot = (slot + 1) & (size - 1)) {}
            table[slot] = extra_glyphs[i];
        }
        free(extra_glyphs);
        extra_glyphs = table;
        extra_mask = size - 1;
    }
    for (slot = (character * 2654435761u) & extra_mask; extra_glyphs[slot].code; slot = (slot + 1) & extra_mask) {}
    extra_glyphs[slot].code = character;
    FT_Face face = character_face(character);
    extra_glyphs[slot].missing = !FT_Get_Char_Index(face, (FT_ULong)character) ||
                                 !render_glyph(face, (FT_ULong)character, &extra_glyphs[slot].glyph);
    extra_count++;
    return extra_glyphs[slot].missing ? unknown : &extra_glyphs[slot].glyph;
}

static void layout_bar(void);

int Menu_Scale(void) { return ui; }

void Menu_SetScale(int scale)
{
    if (scale < 1) scale = 1;
    if (scale > 4) scale = 4;
    if (scale == ui) return;
    ui = scale;
    if (ready) {
        load_font();
        layout_bar();
    }
}

/* One step below the original automatic size, with a 1x minimum:
 * a 4x window is 1, a 4K display 2. Manual sizes are unchanged. */
int Menu_AutoScale(int window_h)
{
    int scale = (window_h + 240) / 480;
    scale = scale < 1 ? 1 : scale > 3 ? 3 : scale;
    return scale > 1 ? scale - 1 : 1;
}

static MenuCanvas *canvas;
/* Rows drawn outside these canvas rows are cut (a scrolled menu's). */
static int clip_top, clip_bottom = 1 << 30;

static int text_width(const char *text)
{
    int width = 0;
    while (*text) {
        uint32_t character = Glyphs_NextCharacter(&text);
        width += font_loaded ? glyph_for(character)->advance : 12 * ui;
    }
    return width;
}

/* Source over destination. On an opaque canvas the destination's alpha is
 * ignored and the result is fully opaque (a backend may upload the canvas to
 * a texture that blends by alpha); on an overlay both alphas take part (straight, not premultiplied)
 * so the platform can blend the result over the picture. */
static inline uint32_t blend(uint32_t under, uint32_t over, unsigned alpha)
{
    unsigned inverse = 255 - alpha, r, g, b;
    if (canvas->alpha) {
        unsigned da = under >> 24, out_a = alpha + da * inverse / 255, back = da * inverse / 255;
        if (!out_a) {
            return 0;
        }
        r = ((over >> 16 & 0xff) * alpha + (under >> 16 & 0xff) * back) / out_a;
        g = ((over >> 8 & 0xff) * alpha + (under >> 8 & 0xff) * back) / out_a;
        b = ((over & 0xff) * alpha + (under & 0xff) * back) / out_a;
        return out_a << 24 | r << 16 | g << 8 | b;
    }
    r = ((over >> 16 & 0xff) * alpha + (under >> 16 & 0xff) * inverse + 127) / 255;
    g = ((over >> 8 & 0xff) * alpha + (under >> 8 & 0xff) * inverse + 127) / 255;
    b = ((over & 0xff) * alpha + (under & 0xff) * inverse + 127) / 255;
    return 0xff000000u | r << 16 | g << 8 | b;
}

static void put(int x, int y, uint32_t color, unsigned alpha)
{
    uint32_t *at;
    if (x < 0 || y < 0 || x >= canvas->width || y >= canvas->height || !alpha || y < clip_top || y >= clip_bottom) {
        return;
    }
    at = canvas->pixels + (size_t)y * (size_t)canvas->stride + (size_t)x;
    *at = alpha >= 255 ? (color | 0xff000000u) : blend(*at, color, alpha);
}

static void fill(int x, int y, int w, int h, uint32_t color, unsigned alpha)
{
    int i, j;
    if (x < 0) { w += x; x = 0; }
    if (y < clip_top) { h -= clip_top - y; y = clip_top; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > canvas->width) { w = canvas->width - x; }
    if (y + h > canvas->height) { h = canvas->height - y; }
    if (y + h > clip_bottom) { h = clip_bottom - y; }
    for (j = 0; j < h; j++) {
        uint32_t *row = canvas->pixels + (size_t)(y + j) * (size_t)canvas->stride + (size_t)x;
        if (alpha >= 255) {
            for (i = 0; i < w; i++) row[i] = color | 0xff000000u;
        } else {
            for (i = 0; i < w; i++) row[i] = blend(row[i], color, alpha);
        }
    }
}

static void clear_alpha_rect(int x, int y, int w, int h)
{
    int row;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > canvas->width) w = canvas->width - x;
    if (y + h > canvas->height) h = canvas->height - y;
    if (w <= 0 || h <= 0) return;
    for (row = y; row < y + h; row++) {
        memset(canvas->pixels + (size_t)row * (size_t)canvas->stride + (size_t)x, 0, (size_t)w * 4);
    }
}

static void outline(int x, int y, int w, int h, uint32_t color)
{
    fill(x, y, w, 1, color, 255);
    fill(x, y + h - 1, w, 1, color, 255);
    fill(x, y, 1, h, color, 255);
    fill(x + w - 1, y, 1, h, color, 255);
}

/* An anti-aliased disc: coverage from the distance to the edge. */
static void disc(int cx, int cy, int radius, uint32_t color)
{
    int x, y;
    for (y = -radius - 1; y <= radius + 1; y++) {
        for (x = -radius - 1; x <= radius + 1; x++) {
            float d = (float)__builtin_sqrtf((float)(x * x + y * y)) - (float)radius + 0.5f;
            unsigned alpha = d <= 0 ? 255 : d >= 1 ? 0 : (unsigned)((1 - d) * 255);
            put(cx + x, cy + y, color, alpha);
        }
    }
}

static void draw_bitmap_text(int x, int middle, const char *text, uint32_t color)
{
    for (; *text; x += 12 * ui) {
        uint32_t character = Glyphs_NextCharacter(&text);
        char code = character < 128 ? (char)character : '?';
        int i;
        for (i = 0; i < bitmap_font_count; i++) {
            int row, column;
            if (bitmap_font[i].code != code) {
                continue;
            }
            for (row = 0; row < 7; row++) {
                for (column = 0; column < 5; column++) {
                    if (bitmap_font[i].rows[row] & (0x10 >> column)) {
                        fill(x + column * 2 * ui, middle - 7 * ui + row * 2 * ui, 2 * ui, 2 * ui, color, 255);
                    }
                }
            }
            break;
        }
    }
}

/* Text with its vertical centre on `middle`. */
static void draw_text(int x, int middle, const char *text, uint32_t color)
{
    int baseline;
    if (!font_loaded) {
        draw_bitmap_text(x, middle, text, color);
        return;
    }
    baseline = middle + (font_ascent - font_descent + 1) / 2;
    while (*text) {
        const Glyph *g = glyph_for(Glyphs_NextCharacter(&text));
        int row, column;
        for (row = 0; row < g->h && g->coverage; row++) {
            for (column = 0; column < g->w; column++) {
                put(x + g->left + column, baseline - g->top + row, color, g->coverage[row * g->w + column]);
            }
        }
        x += g->advance;
    }
}

void Menu_DrawText(MenuCanvas *into, int x, int y, const char *text, uint32_t color)
{
    canvas = into;
    draw_text(x, y, text, color);
}

int Menu_TextWidth(const char *text) { return text_width(text); }

static int text_width_px(const char *text, int px);

int Menu_TextWidthScaled(const char *text, int scale)
{
    if (scale & MENU_TEXT_PX_FLAG) return text_width_px(text, scale & 0xFFFF);
    return text_width(text) * scale / ui;
}
/* Characters bigger than the menu's own (Menu_DrawTextScaled at a scale
 * above it: the title's text lines, the side windows), rendered at their
 * size rather than magnified, kept by character and scale until the table
 * fills, or its coverage reaches BIG_GLYPH_BYTES, when it starts again. The
 * byte bound is for a mod's text at large pixel sizes (draw_text_px goes to
 * 512, about 256 KB a glyph): at the title's sizes the table holds well under
 * a megabyte and only the count clears it. */
typedef struct { uint32_t code; int px, missing; Glyph glyph; } BigGlyph;
#define BIG_GLYPHS 1024
#define BIG_GLYPH_BYTES (8u << 20)
static BigGlyph big_glyphs[BIG_GLYPHS];
static int big_count;
static size_t big_bytes;

static void forget_big_glyphs(void)
{
    int i;
    for (i = 0; i < BIG_GLYPHS; i++) free(big_glyphs[i].glyph.coverage);
    memset(big_glyphs, 0, sizeof(big_glyphs));
    big_count = 0;
    big_bytes = 0;
}

static const Glyph *big_glyph_at(uint32_t character, int px)
{
    unsigned slot = (character * 2654435761u + (unsigned)px * 40503u) & (BIG_GLYPHS - 1);
    BigGlyph *b;
    for (b = &big_glyphs[slot]; b->code; slot = (slot + 1) & (BIG_GLYPHS - 1), b = &big_glyphs[slot]) {
        if (b->code == character && b->px == px) return b->missing ? NULL : &b->glyph;
    }
    if (big_count * 2 >= BIG_GLYPHS || big_bytes >= BIG_GLYPH_BYTES) {
        forget_big_glyphs();
        slot = (character * 2654435761u + (unsigned)px * 40503u) & (BIG_GLYPHS - 1);
        b = &big_glyphs[slot];
    }
    b->code = character;
    b->px = px;
    big_count++;
    /* The face is the menu's: at the character's size for this one, then
     * back to the menu's for everything else. */
    FT_Face face = character_face(character);
    b->missing = FT_Set_Pixel_Sizes(face, 0, (FT_UInt)px) ||
                 !FT_Get_Char_Index(face, (FT_ULong)character) ||
                 !render_glyph(face, (FT_ULong)character, &b->glyph);
    FT_Set_Pixel_Sizes(face, 0, FONT_PX);
    if (!b->missing) big_bytes += (size_t)b->glyph.w * (size_t)b->glyph.h + 1;
    return b->missing ? NULL : &b->glyph;
}

static const Glyph *big_glyph_for(uint32_t character, int scale) { return big_glyph_at(character, 13 * scale); }

/* Text at any size in pixels (MENU_TEXT_PX): each glyph rendered at that size, advanced by its own advance; a
 * character the face has no glyph at that size for is the menu-size one, scaled. */
static int text_width_px(const char *text, int px)
{
    int width = 0;
    if (px < 1) px = 1;
    if (!font_loaded) return text_width(text) * px / FONT_PX;
    while (*text) {
        uint32_t character = Glyphs_NextCharacter(&text);
        const Glyph *big = font_face ? big_glyph_at(character, px) : NULL;
        width += big ? big->advance : glyph_for(character)->advance * px / FONT_PX;
    }
    return width;
}

static void draw_text_px(int x, int middle, const char *text, uint32_t color, int px)
{
    int baseline;
    if (px < 1) px = 1;
    if (!font_loaded) {
        int previous = ui;
        ui = (px + 6) / 13 < 1 ? 1 : (px + 6) / 13;
        draw_bitmap_text(x, middle, text, color);
        ui = previous;
        return;
    }
    baseline = middle + (font_ascent - font_descent + 1) * px / (2 * FONT_PX);
    while (*text) {
        uint32_t character = Glyphs_NextCharacter(&text);
        const Glyph *g = glyph_for(character), *big = font_face ? big_glyph_at(character, px) : NULL;
        if (big) {
            for (int row = 0; row < big->h && big->coverage; row++)
                for (int col = 0; col < big->w; col++)
                    put(x + big->left + col, baseline - big->top + row, color, big->coverage[row * big->w + col]);
            x += big->advance;
            continue;
        }
        for (int row = 0; row < g->h * px / FONT_PX && g->coverage; row++)
            for (int col = 0; col < g->w * px / FONT_PX; col++)
                put(x + g->left * px / FONT_PX + col, baseline - g->top * px / FONT_PX + row, color,
                    g->coverage[(row * FONT_PX / px) * g->w + col * FONT_PX / px]);
        x += g->advance * px / FONT_PX;
    }
}

void Menu_DrawTextScaled(MenuCanvas *into, int x, int middle, const char *text, uint32_t color, int scale)
{
    canvas = into;
    if (scale & MENU_TEXT_PX_FLAG) { draw_text_px(x, middle, text, color, scale & 0xFFFF); return; }
    if (scale == ui) { draw_text(x, middle, text, color); return; }
    if (!font_loaded) {
        int previous = ui; ui = scale; draw_bitmap_text(x, middle, text, color); ui = previous; return;
    }
    int baseline = middle + (font_ascent - font_descent + 1) * scale / (2 * ui);
    int advance = 0;
    while (*text) {
        uint32_t character = Glyphs_NextCharacter(&text);
        const Glyph *g = glyph_for(character), *big = scale > ui && font_face ? big_glyph_for(character, scale) : NULL;
        /* Placed by the menu-size glyph's advance, so widths are what
         * Menu_TextWidthScaled says; drawn from the one at its size. */
        if (big) {
            for (int row = 0; row < big->h && big->coverage; row++)
                for (int col = 0; col < big->w; col++)
                    put(x + advance * scale / ui + big->left + col, baseline - big->top + row, color,
                        big->coverage[row * big->w + col]);
            advance += g->advance;
            continue;
        }
        for (int row = 0; row < g->h * scale / ui && g->coverage; row++)
            for (int col = 0; col < g->w * scale / ui; col++)
                put(x + advance * scale / ui + g->left * scale / ui + col,
                    baseline - g->top * scale / ui + row, color,
                    g->coverage[(row * ui / scale) * g->w + col * ui / scale]);
        advance += g->advance;
    }
}

/* The picture Menu_TextBitmap hands a mod: on the translated arm64 build this unit's blocks are on the host heap
 * (HOST_HEAP_UNITS, tools/pc/build_arm64.py), but this one stays on the guest heap, as a mod's own blocks are. A mod may
 * hand it on to the game, which reaches memory by token, and a block of the host heap has none. */
#ifdef MEMORIES_TRANSLATED
void *GuestRuntime_calloc(size_t count, size_t length);
void GuestRuntime_free(void *pointer);
#define bitmap_calloc GuestRuntime_calloc
#define bitmap_free GuestRuntime_free
#else
#define bitmap_calloc calloc
#define bitmap_free free
#endif

/* The text as a picture: `px` pixels (4 to 512, as MENU_TEXT_PX), white on transparent, straight alpha, a margin of a
 * few pixels all round for what a glyph reaches past its box. *pixels is malloc'ed (Menu_TextBitmapFree); *middle_row
 * is the row of the line's vertical middle (what Menu_DrawTextScaled's `middle` is). For a mod that makes pictures of its own (bank sprites) of text at any size. */
int Menu_TextBitmap(const char *text, int px, uint32_t **pixels, int *width, int *height, int *middle_row)
{
    MenuCanvas into;
    const int ascent = (font_loaded ? font_ascent : 10) * px / (font_loaded ? FONT_PX : 13);
    const int descent = (font_loaded ? font_descent : 3) * px / (font_loaded ? FONT_PX : 13);
    int pad, w, h, middle;
    if (!text || !pixels || px < 4 || px > 512) return 0;
    pad = px / 4 + 2;
    w = Menu_TextWidthScaled(text, MENU_TEXT_PX(px)) + 2 * pad;
    h = ascent + descent + 2 * pad;
    if (w < 1 || h < 1 || w > 8192 || !(into.pixels = bitmap_calloc((size_t)w * (size_t)h, sizeof(uint32_t)))) return 0;
    into.stride = w;
    into.width = w;
    into.height = h;
    into.alpha = 1;
    /* Menu_DrawTextScaled puts the baseline at middle + (ascent - descent + 1) / 2 of the size's own. */
    middle = pad + ascent - (ascent - descent + 1) / 2;
    Menu_DrawTextScaled(&into, pad, middle, text, 0xFFFFFFu, MENU_TEXT_PX(px));
    *pixels = into.pixels;
    if (width) *width = w;
    if (height) *height = h;
    if (middle_row) *middle_row = middle;
    return 1;
}

void Menu_TextBitmapFree(uint32_t *pixels)
{
    bitmap_free(pixels);
}

void Menu_LoadSettingsWithoutMods(void)
{
    Paths_MigrateLegacySaves(); /* what older builds left in ./saves */
    Settings_Load();
    Spu_SetOutputVolume(Settings_Get(SET_MASTER_VOLUME));
    Spu_SetBusVolume(SPU_BUS_MUSIC, Settings_Get(SET_MUSIC_VOLUME));
    Spu_SetBusVolume(SPU_BUS_SFX, Settings_Get(SET_SFX_VOLUME));
    Spu_SetBusVolume(SPU_BUS_STREAM, Settings_Get(SET_STREAM_VOLUME));
    Spu_SetInterpolation((SpuInterpolation)Settings_Get(SET_AUDIO_INTERPOLATION));
    Spu_SetReverbOutput(Settings_Get(SET_AUDIO_REVERB));
    Platform_SetScale(Settings_Get(SET_SCALE));
    Memories_SetInternalScale(Settings_Get(SET_INTERNAL_SCALE));
    Platform_SetClockRate(Settings_Get(SET_SPEED));
    Platform_SetPresentCap(Settings_Get(SET_FPS));
    Mods_SetTexturePack(TexturePack_Load, TexturePack_Unload);
    Mods_SetAssets(TexturePack_LoadAssets, TexturePack_LoadAssetFolder);
    Mods_SetAudio(AudioReplace_Load, AudioReplace_Unload);
    Mods_SetAudioDecoder(AudioReplace_Decode);
    Mods_SetAudioClips(AudioReplace_AddClip, AudioReplace_PlayClip, AudioReplace_FreeClip);
#ifdef __ANDROID__
    {   /* a folder chosen in the system's picker that the last process did not live to read */
        char path[1024], why[400];
        if (Platform_TakePendingModsFolder(path, sizeof(path))) {
            Mods_SetFolder(path, why, sizeof(why)); /* a note on a success, the reason on a failure */
            if (*why)
                fprintf(stderr, "memories-pc: mods folder %s: %s\n", path, why);
        }
    }
#endif
}

void Menu_LoadMods(void)
{
    /* Which mods' models still need the MIPS interpreter, and which a code
     * mod's C runs (model_module_class.h, mod API 29). */
    ModelModule_SetModRows(Memories_ModelModRowOwner);
    Mods_SetModuleCheck(ModelModule_StagesMips, Memories_DiscReadSectorsUntracked, ModelModule_DiscShape);
    Mods_Load(); /* the mods the settings say are applied, once they are read */
}

void Menu_LoadSettings(void)
{
    Menu_LoadSettingsWithoutMods();
    Menu_LoadMods();
}

static void update_hd_items(void);

static void setting_changed(SettingId id, int value)
{
    switch (id) {
    case SET_MASTER_VOLUME: Spu_SetOutputVolume(value); break;
    case SET_MUSIC_VOLUME: Spu_SetBusVolume(SPU_BUS_MUSIC, value); break;
    case SET_SFX_VOLUME: Spu_SetBusVolume(SPU_BUS_SFX, value); break;
    case SET_STREAM_VOLUME: Spu_SetBusVolume(SPU_BUS_STREAM, value); break;
    case SET_AUDIO_INTERPOLATION: Spu_SetInterpolation((SpuInterpolation)value); break;
    case SET_AUDIO_REVERB: Spu_SetReverbOutput(value); break;
    case SET_SCALE: Platform_SetScale(value); break;
    case SET_INTERNAL_SCALE: Memories_SetInternalScale(value); update_hd_items(); break;
    case SET_SPEED: Platform_SetClockRate(value); break;
    case SET_FPS: Platform_SetPresentCap(value); break;
    case SET_MENU_SCALE: Platform_ApplyDisplaySettings(); break;
    case SET_SCREEN_ROTATION: Platform_ApplyDisplaySettings(); break;
    default: break;
    }
}

/* --- layout ---------------------------------------------------------- */

int Menu_Height(void) { return MENU_H; }

static void layout_bar(void)
{
    int i, at = 0;
    for (i = 0; i < MENU_COUNT; i++) {
        menus[i].w = text_width(menus[i].label) + BAR_PAD * 2;
        menus[i].x = at;
        at += menus[i].w;
    }
}

/* A language whose text is not there (language.h) cannot be chosen. */
static void update_language_items(void)
{
    Menu *menu = &submenus[SUB_LANGUAGE];
    int i;
    for (i = 0; i < LANGUAGE_COUNT; i++) {
        Item *item = &menu->items[i];
        int available = Language_Available(item->value);
        item->label = Language_Label(item->value);
        item->flags = (item->flags & ~ITEM_DISABLED) | (available ? 0 : ITEM_DISABLED);
        if (!available) LOG(LOG_MENU, "menu: no text for %s; its Language entry is off", item->label);
    }
}

static int language_before;

static void language_chosen(int button, int *quit)
{
    static const char *const ok[] = {"OK"};
    (void)quit;
    if (button == 0 && Platform_RestartGame() < 0) {
        Menu_ShowNotice("Language", "The game could not restart itself. The language is saved; start the game "
                        "again to change it.", ok, 1, 0, NULL);
    } else if (button == 2) {
        Settings_Set(SET_LANGUAGE, language_before);
        Settings_Save();
    }
}

/* Saved at once, taken up at the next launch (the text is compiled at
 * startup, as a mod's translation is): restart now, later, or cancel. */
static void choose_language(int language)
{
    static const char *const buttons[] = {"Restart now", "Later", "Cancel"};
    static const char *const ok[] = {"OK"};
    char text[400];
    if (language == Settings_Get(SET_LANGUAGE)) return;
    language_before = Settings_Get(SET_LANGUAGE);
    Settings_Set(SET_LANGUAGE, language);
    if (!Settings_Save()) {
        char why[sizeof(notice.text)];
        Settings_Set(SET_LANGUAGE, language_before);
        snprintf(why, sizeof(why), "%s The language stays as it was.", Settings_LastError());
        Settings_TakeNewError(); /* told here */
        Menu_ShowNotice("Language", why, ok, 1, 0, NULL);
        return;
    }
    if (language == Language_Current()) return; /* back to the one this launch has */
    snprintf(text, sizeof(text),
             "%s takes effect when the game starts again. Restart now? Progress since your last save is lost.",
             Language_Label(language));
    Menu_ShowNotice("Language", text, buttons, 3, 0, language_chosen);
}

void Menu_PrepareFont(void)
{
    if (!font_loaded || font_scale != ui) load_font();
}

void Menu_Init(void)
{
    int i;
    for (i = 0; i < menus[MENU_HELP].count; i++)
        if (menus[MENU_HELP].items[i].id == ACT_VERSION) menus[MENU_HELP].items[i].label = Update_VersionLabel();
    if (!font_loaded || font_scale != ui) load_font(); /* Menu_PrepareFont may have */
    layout_bar();
    Settings_Observe(setting_changed);
    update_hd_items(); /* until the backend says its picture pass is on */
    update_language_items();
    ready = 1;
}

void Menu_SetItemEnabled(int id, int enabled)
{
    int menu, item;
    for (menu = 0; menu < MENU_COUNT + SUB_COUNT; menu++) {
        Menu *m = menu < MENU_COUNT ? &menus[menu] : &submenus[menu - MENU_COUNT];
        for (item = 0; item < m->count; item++) {
            if (m->items[item].id == id) {
                if (enabled) m->items[item].flags &= ~ITEM_DISABLED;
                else m->items[item].flags |= ITEM_DISABLED;
            }
        }
    }
}

void Menu_SetPlatformItems(int windows, int window_modes, int update_check)
{
    int menu, item;
    for (menu = 0; menu < MENU_COUNT + SUB_COUNT; menu++) {
        Menu *m = menu < MENU_COUNT ? &menus[menu] : &submenus[menu - MENU_COUNT];
        for (item = 0; item < m->count; item++) {
            Item *it = &m->items[item];
            int keep = 1;
            if (it->kind == ITEM_ACTION && (it->id == ACT_CONTROLS || it->id == ACT_MODS)) keep = windows;
            if ((it->kind == ITEM_SUBMENU && it->value == SUB_SCALE) || it->id == MENU_ITEM_FULLSCREEN ||
                it->id == MENU_ITEM_BORDERLESS)
                keep = keep && window_modes;
            if ((it->kind == ITEM_ACTION && it->id == ACT_CHECK_UPDATES) || it->setting == SET_UPDATE_CHECK ||
                it->setting == SET_UPDATE_PRERELEASES)
                keep = keep && update_check;
            if (!keep) it->flags |= ITEM_DISABLED;
        }
    }
}

static int hd_picture, present_pass = 1, models_refused;

/* Video > Resolution rows. A scale the picture could not be made at
 * (Memories_ScaleRefused) is dimmed with the reason beside it, and so is every
 * scale above it; the scale that runs instead is the one shown as chosen
 * (item_state), the saved setting being left as it was so that the next start
 * tries again, say after a driver update or with another program closed.
 * Internal 8x is for the OpenGL picture pass: with no pass (the X11 backend,
 * MEMORIES_GL_PICTURE=0, an older GL) the software GPU would draw every
 * primitive 64 times, far too slow to play, so the row says what it needs
 * instead of "needs a strong graphics card". */
static int refused_why[9];   /* by scale: 0, or MEMORIES_REFUSED_* */
static int scale_ceiling = 8; /* the highest scale that works this session */

static const char *refused_text(int why)
{
    return why == MEMORIES_REFUSED_SIZE ? "too large for this graphics card"
         : why == MEMORIES_REFUSED_ES ? "not with OpenGL ES" : "no room on this graphics card";
}

static void update_resolution_rows(void)
{
    Menu *m = &submenus[SUB_RESOLUTION];
    int i;
    for (i = 0; i < m->count; i++) {
        Item *item = &m->items[i];
        int scale = item->value;
        if (item->setting != SET_INTERNAL_SCALE || scale < 2 || scale > 8) continue;
        if (refused_why[scale]) {
            item->shortcut = refused_text(refused_why[scale]);
            item->flags |= ITEM_DISABLED;
        } else if (scale == 8 && !hd_picture) {
            item->shortcut = "needs OpenGL 3";
            item->flags |= ITEM_DISABLED;
        } else {
            item->shortcut = scale == 8 ? RESOLUTION_8X_HINT : NULL;
            item->flags &= ~ITEM_DISABLED;
        }
    }
}

/* One notice for what was refused, shown as soon as no other is up
 * (Menu_TakeChanged). A second refusal before it is shown (8x, then 4x) is
 * told in the same notice. */
static int notice_top, notice_low, notice_why, notice_fallback;

/* A run of a new install, until the player picks a resolution (Menu_FirstPicture). */
static int starting;
/* The mark's values in the settings file: 2x was not drawn yet, and it is being tried. */
enum { INSTALL_NEW = 1, INSTALL_TRYING };
#define TRIAL_PICTURES 120

/* A new install's anti-aliasing (menu.h, Menu_FirstPicture): the mark, 0 once it is the player's or proved. */
static int smooth_mark;
static PictureGuard smooth_guard;
static struct { int shown, busy, tell; unsigned waited_us; } smooth; /* the picture just shown; a notice is due */

/* No longer the game's choice to take back. For the caller to save. */
static void smooth_forget(void)
{
    if (!smooth_mark) return;
    smooth_mark = 0;
    Settings_RemoveStoredNamed(SETTINGS_MSAA_MARK);
    Settings_RemoveStoredNamed(SETTINGS_MSAA_GOOD);
}

static void smooth_off(const char *why)
{
    fprintf(stderr, "memories-pc: a new install's anti-aliasing is turned off: %s\n", why);
    smooth_forget();
    Settings_StartAt(SET_MSAA, 0);
}

/* The player picked a resolution: the anti-aliasing is as much the game's choice as before, under another load. */
static void smooth_afresh(void)
{
    if (!smooth_mark) return;
    PictureGuard_Begin(&smooth_guard, 0);
    smooth_mark = 1; /* until a picture is drawn with it again: at 1x none is */
    Settings_SetStoredNamed(SETTINGS_MSAA_MARK, smooth_mark);
    Settings_RemoveStoredNamed(SETTINGS_MSAA_GOOD);
}

static void start_at_console(const char *why)
{
    if (smooth_mark) smooth_off(why); /* nobody saw how it is drawn here, should 2x be picked later */
    starting = 0;
    Settings_SetNewInstall(0);
    LOG(LOG_MENU, "a new install without the 2x picture (%s): it starts at the console's resolution", why);
    Settings_StartAt(SET_INTERNAL_SCALE, 1);
    Settings_Save();
    Memories_SetInternalScale(Settings_Get(SET_INTERNAL_SCALE));
}

void Menu_ScaleRefused(int refused, int fallback, int why)
{
    int scale, quiet = starting && fallback < 2;
    for (scale = refused; scale <= 8; scale++) {
        if (scale >= 2 && !refused_why[scale]) refused_why[scale] = why;
    }
    scale_ceiling = fallback;
    update_resolution_rows();
    if (quiet) {
        start_at_console("refused");
        update_hd_items();
        changed = 1;
        return;
    }
    if (!notice_top) {
        notice_top = refused;
        notice_why = why;
    }
    notice_low = refused;
    notice_fallback = fallback;
    LOG(LOG_MENU, "internal %dx refused (%s), running at %dx", refused, refused_text(why), fallback);
    changed = 1;
}

static void tell_scale_refused(void)
{
    static const char *const ok[] = {"OK"};
    char text[320], what[160], now[64];
    if (!notice_top || Menu_NoticeShown()) return;
    if (notice_top != notice_low) {
        snprintf(what, sizeof(what), "This graphics card could not make Internal %dx or %dx", notice_top, notice_low);
    } else if (notice_why == MEMORIES_REFUSED_SIZE) {
        snprintf(what, sizeof(what), "This graphics card cannot make a picture as large as Internal %dx", notice_top);
    } else if (notice_why == MEMORIES_REFUSED_ES) {
        snprintf(what, sizeof(what), "OpenGL ES does not do Internal %dx", notice_top);
    } else {
        snprintf(what, sizeof(what), "This graphics card has no room for Internal %dx", notice_top);
    }
    if (notice_fallback < 2) snprintf(now, sizeof(now), "the console's resolution");
    else snprintf(now, sizeof(now), "Internal %dx", notice_fallback);
    snprintf(text, sizeof(text), "%s, so the game runs at %s for now. Your setting stays, and the next start tries again.",
             what, now);
    Menu_ShowNotice("Internal resolution lowered", text, ok, 1, 0, NULL);
    notice_top = notice_low = 0;
}

/* An item's reason beside it, and dimmed while it has one. Only a row
 * dimmed here is enabled again (these rows have no shortcut of their own):
 * a backend may dim one for good (x11.c, Sharp bilinear). */
static void set_reason(int id, const char *why)
{
    int menu, item, had = 0;
    for (menu = 0; menu < MENU_COUNT + SUB_COUNT; menu++) {
        Menu *m = menu < MENU_COUNT ? &menus[menu] : &submenus[menu - MENU_COUNT];
        for (item = 0; item < m->count; item++) {
            if (m->items[item].id != id) continue;
            had |= m->items[item].shortcut != NULL;
            m->items[item].shortcut = why;
        }
    }
    if (why || had) Menu_SetItemEnabled(id, !why);
}

/* The effects (present_pass.c) need the desktop presenter or an OpenGL ES 3
 * context (Android): the SDL fallback does not run them.
 * xBR is also the OpenGL picture pass's, on the textures, at Internal 2x
 * and up (gl_picture.c). */
static void update_effect_items(int console, const char *no_picture)
{
#ifdef __ANDROID__
    const char *why = present_pass ? NULL : "needs OpenGL ES 3";
#else
    const char *why = present_pass ? NULL : "needs desktop OpenGL";
#endif
    set_reason(MENU_ITEM_COLOR, why);
    set_reason(MENU_ITEM_CRT, why);
    set_reason(MENU_ITEM_FLASH, why);
    set_reason(MENU_ITEM_FILTER_SHARP, why);
    set_reason(MENU_ITEM_XBR, present_pass == MENU_PRESENT_PASS_ALL ? NULL : !hd_picture ? no_picture : console ? "needs Internal 2x" : NULL);
}

/* HD text takes effect in the OpenGL pass at Internal 2x and up; the
 * opponent's name also at 1x, where the software GPU draws it. */
static const char *models_why(void)
{
    return models_refused == 2 ? "not with this graphics driver" : "off for now: a graphics error";
}

static void update_hd_items(void)
{
    static const int ids[] = {MENU_ITEM_HD_TEXT, MENU_ITEM_OPPONENT_NAME, MENU_ITEM_PGXP, MENU_ITEM_HD_FAST, MENU_ITEM_GPU_MODELS};
    int console = Settings_Get(SET_INTERNAL_SCALE) < 2;
#ifdef __ANDROID__ /* the system's GL is GLES (sdl.c, es_wanted) */
    const char *hd_why = !hd_picture ? "needs OpenGL ES 3" : console ? "needs Internal 2x" : NULL;
    const char *name_why = !hd_picture && !console ? "needs OpenGL ES 3 or 1x" : NULL;
#else
    const char *hd_why = !hd_picture ? "needs OpenGL 3" : console ? "needs Internal 2x" : NULL;
    const char *name_why = !hd_picture && !console ? "needs OpenGL 3 or 1x" : NULL;
#endif
    int menu, item;
    unsigned i;
    for (i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
        const char *why = ids[i] == MENU_ITEM_OPPONENT_NAME ? name_why : hd_why;
        if (ids[i] == MENU_ITEM_GPU_MODELS && models_refused && !why) why = models_why();
        Menu_SetItemEnabled(ids[i], !why);
    }
    for (menu = 0; menu < MENU_COUNT; menu++) {
        for (item = 0; item < menus[menu].count; item++) {
            for (i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
                if (menus[menu].items[item].id == ids[i]) {
                    menus[menu].items[item].shortcut = ids[i] == MENU_ITEM_OPPONENT_NAME ? name_why : hd_why;
                    if (ids[i] == MENU_ITEM_GPU_MODELS && models_refused && !hd_why)
                        menus[menu].items[item].shortcut = models_why();
                }
            }
        }
    }
#ifdef __ANDROID__
    update_effect_items(console, "needs OpenGL ES 3");
#else
    update_effect_items(console, "needs OpenGL 3");
#endif
    update_resolution_rows();
}

void Menu_SetModelsRefused(int how)
{
    if (models_refused == how) return;
    models_refused = how;
    update_hd_items();
}

void Menu_SetHdPicture(int on)
{
    hd_picture = !!on;
    if (starting && !on) start_at_console("the picture pass stopped");
    update_hd_items();
}

/* `mark` for the resolution's trial, 0 for none; what the anti-aliasing's is now goes with it. */
static void mark_install(int mark)
{
    Settings_SetNewInstall(mark);
    if (smooth_mark) Settings_SetStoredNamed(SETTINGS_MSAA_MARK, smooth_mark);
    Settings_Save();
}

void Menu_FirstPicture(int software, int way)
{
    const int mark = Settings_NewInstall();
    const char *why;
    smooth_mark = Settings_GetStoredNamed(SETTINGS_MSAA_MARK, 0);
    if (smooth_mark && Settings_Stored(SET_MSAA) != SETTINGS_MSAA_NEW_INSTALL) smooth_forget(); /* changed in the file */
    if (smooth_mark) {
        const int good = Settings_GetStoredNamed(SETTINGS_MSAA_GOOD, 0);
        PictureGuard_Begin(&smooth_guard, good > 0 ? (unsigned)good : 0);
        why = PictureGuard_Refuses(smooth_mark, mark && mark != INSTALL_NEW, hd_picture, way);
        if (why) {
            smooth_off(why);
            Settings_Save();
        }
    }
    if (smooth_mark || mark) atexit(Menu_PauseTrial);
    if (!mark) return;
    starting = 1;
    if (mark != INSTALL_NEW) {
        /* Their programs may be what the driver died of: 2x picked later must not make them again, with no trial. */
        Settings_StartAt(SET_PGXP, 0);
        Settings_StartAt(SET_GPU_MODELS, 0);
        start_at_console("the last run ended while it tried it");
    } else if (!hd_picture) start_at_console("no picture pass");
    else if (software) start_at_console("OpenGL drawn by the CPU");
    update_hd_items();
}

void Menu_PictureTried(void)
{
    const int first = starting && Settings_NewInstall() == INSTALL_NEW, smooths = smooth_mark == 1 && Settings_Get(SET_MSAA) >= 2;
    if ((!first && !smooths) || Settings_Get(SET_INTERNAL_SCALE) < 2) return;
    if (smooths) smooth_mark = 2;
    mark_install(first ? INSTALL_TRYING : Settings_NewInstall());
}

int Menu_PictureWatched(void) { return smooth_mark != 0; }

/* A variable decides, not the setting whose keeping is watched. */
static int smooth_forced(void)
{
    static int forced = -1;
    if (forced < 0) forced = getenv("MEMORIES_MSAA") || getenv("MEMORIES_INTERNAL_SCALE");
    return forced;
}

static void smooth_shown(unsigned waited_us, int way, int busy)
{
    if (!smooth_mark) return;
    if (Settings_Stored(SET_MSAA) != SETTINGS_MSAA_NEW_INSTALL) {
        smooth_forget();
        Settings_Save();
    } else if (way < 0 && Settings_Get(SET_MSAA)) {
        smooth_off("the samples do not stay in the GPU's tiles");
        Settings_Save();
        changed = 1;
    } else {
        smooth.shown = way > 0 && !smooth_forced();
        smooth.waited_us = waited_us;
        smooth.busy = busy;
    }
}

/* The game runs as a player has it, with nothing over it. */
static int smooth_plays(void)
{
    return !smooth.busy && open_menu < 0 && !notice.shown && Platform_PlainPace() && !Recorder_PadsInReplay() && !Recorder_PlayingReplay() &&
           !Recorder_SeekRunning();
}

void Menu_PictureFrame(unsigned interval_us, unsigned vblanks)
{
    extern unsigned char gMain_bActiveModeState; /* main_mode_state.h: the active mode and its flags */
    PictureGuardFrame frame = {gMain_bActiveModeState & 31, interval_us, vblanks, smooth.waited_us};
    unsigned slow;
    int cpu, now;
    if (!smooth_mark) return;
    if (!smooth.shown) return; /* the movie, a screen the software GPU draws, no anti-aliasing (the console look, 1x) */
    smooth.shown = 0;
    if (!smooth_plays()) {
        PictureGuard_Leave(&smooth_guard, PICTURE_GUARD_SETTLE_OTHER);
        return;
    }
    if ((gMain_bActiveModeState & 0xC0) != 0xC0) { /* not started yet, or on its way out */
        PictureGuard_Leave(&smooth_guard, PICTURE_GUARD_SETTLE_SCREEN);
        return;
    }
    if (Platform_VirtualClock() && Platform_TestPicture(&slow, &cpu)) {
        frame.interval_us = vblanks * PICTURE_GUARD_VBLANK + (slow > PICTURE_GUARD_VBLANK ? slow - PICTURE_GUARD_VBLANK : 0);
        frame.waited_us = cpu ? 0 : slow;
    }
    now = PictureGuard_Frame(&smooth_guard, &frame);
    if (smooth_guard.window) {
        static const char *const what[] = {"", "in time", "behind, but not for the GPU", "behind, waiting for the GPU"};
        LOG(LOG_FRAMES, "anti-aliasing's watch: mode %d, %u frames, %u late, %u.%u%% behind, a late one waited %u us: %s; slow windows %d, good ones %u",
            frame.mode, smooth_guard.window_frames, smooth_guard.window_late, smooth_guard.window_over / 10, smooth_guard.window_over % 10,
            smooth_guard.window_waited, what[smooth_guard.window], smooth_guard.score[frame.mode], smooth_guard.good);
    }
    if (now == PICTURE_GUARD_PROVED) {
        fprintf(stderr, "memories-pc: a new install's anti-aliasing stays: the game kept its pace with it\n");
        smooth_forget();
        Settings_Save();
    } else if (now == PICTURE_GUARD_OFF) {
        fprintf(stderr, "memories-pc: the game did not keep its pace: in mode %d, %u.%u%% behind, a late frame waiting %u us for the GPU\n",
                frame.mode, smooth_guard.window_over / 10, smooth_guard.window_over % 10, smooth_guard.window_waited);
        smooth_off("too slow here");
        Settings_Save();
        smooth.tell = changed = 1;
    }
}

/* What the watch did, in the port's words (language.h). The menu's own are English in all of them. */
static void tell_smooth_off(void)
{
    static const char *const ok[] = {"OK"};
    static const char *const title[LANGUAGE_COUNT] = {
        [LANGUAGE_US] = "Anti-aliasing turned off",
        [LANGUAGE_FR] = "Anticrénelage désactivé",
        [LANGUAGE_DE] = "Kantenglättung ausgeschaltet",
        [LANGUAGE_IT] = "Antialiasing disattivato",
        [LANGUAGE_ES] = "Antialiasing desactivado",
    };
    static const char *const text[LANGUAGE_COUNT] = {
        [LANGUAGE_US] = "This phone could not keep the game's speed with it. To turn it on again: Video > Anti-aliasing.",
        [LANGUAGE_FR] = "Ce téléphone ne tenait pas la vitesse du jeu avec. Pour le réactiver : Video > Anti-aliasing.",
        [LANGUAGE_DE] = "Damit hielt dieses Handy das Tempo des Spiels nicht. Wieder einschalten: Video > Anti-aliasing.",
        [LANGUAGE_IT] = "Con l'antialiasing questo telefono non teneva la velocità del gioco. Per riattivarlo: Video > Anti-aliasing.",
        [LANGUAGE_ES] = "Este teléfono no mantenía la velocidad del juego con él. Para volver a activarlo: Video > Anti-aliasing.",
    };
    const int language = Language_Current(), at = language >= 0 && language < LANGUAGE_COUNT && text[language] ? language : LANGUAGE_US;
    if (!smooth.tell || Menu_NoticeShown() || open_menu >= 0) return;
    smooth.tell = 0;
    Menu_ShowNotice(title[at], text[at], ok, 1, 0, NULL);
}

void Menu_PictureShown(unsigned waited_us, int way, int busy)
{
    static int shown;
    smooth_shown(waited_us, way, busy);
    if (!starting || Settings_NewInstall() != INSTALL_TRYING || ++shown < TRIAL_PICTURES) return;
    LOG(LOG_MENU, "a new install: Internal %dx works here", Settings_Get(SET_INTERNAL_SCALE));
    mark_install(0);
}

void Menu_PauseTrial(void)
{
    const int tried = starting && Settings_NewInstall() == INSTALL_TRYING;
    const int good = smooth_mark && Settings_GetStoredNamed(SETTINGS_MSAA_GOOD, 0) != (int)smooth_guard.good;
    if (!tried && smooth_mark < 2 && !good) return;
    if (smooth_mark) {
        smooth_mark = 1;
        PictureGuard_Leave(&smooth_guard, PICTURE_GUARD_SETTLE_START);
    }
    if (good) Settings_SetStoredNamed(SETTINGS_MSAA_GOOD, (int)smooth_guard.good);
    mark_install(tried ? INSTALL_NEW : Settings_NewInstall());
}

void Menu_SetPresentPass(int on)
{
    present_pass = on;
    update_hd_items();
}

void Menu_SetVisible(int wanted) { visible = !!wanted; }
int Menu_IsOpen(void) { return open_menu >= 0; }

void Menu_SetTouchTarget(int pixels) { touch_row = pixels > 0 ? pixels : 0; }
int Menu_TouchTarget(void) { return touch_row; }

static void close_menu(void);

_Static_assert(MENU_BAR_FILE == MENU_FILE && MENU_BAR_GAME == MENU_GAME, "menu.h's bar indices");

void Menu_OpenAt(int which)
{
    if (!ready || notice.shown || which < 0 || which >= MENU_COUNT) return;
    close_menu();
    open_menu = which;
    changed = 1;
}

void Menu_Open(void) { Menu_OpenAt(MENU_BAR_FILE); }

void Menu_SetOverlayArea(int left, int right, int top)
{
    span_left = left;
    span_right = right;
    span_top = top;
}

void Menu_OverlayArea(const MenuCanvas *on, int *left, int *right, int *top)
{
    *left = 0;
    *right = on ? on->width : 0;
    *top = span_top < 0 ? MENU_H : span_top;
    if (span_right <= span_left || !on) return;
    if (span_left > 0 && span_left < on->width) *left = span_left;
    if (span_right < on->width && span_right > *left) *right = span_right;
}

static int item_height(const Item *item)
{
    return item->kind == ITEM_SEPARATOR ? SEP_H : ITEM_H + (item->flags & ITEM_GROUP_BREAK ? SEP_H : 0);
}

/* Level 0 is the open bar menu, level 1 the open submenu. */
static const Menu *level_menu(int level) { return level ? &submenus[open_sub] : &menus[open_menu]; }

static int item_top(int level, int index);

/* A menu's box as drawn, without its shadow, and the height its rows need
 * (`full`). A submenu sits beside its parent row, or to its left when the
 * window is too narrow; one that would run off the bottom moves up. A menu
 * still taller than the window is cut to it and scrolls (`full` > `h`). */
static void drop_box(int level, int *x, int *y, int *w, int *h, int *full)
{
    const Menu *menu = level_menu(level);
    int i, widest = 0, shortcuts = 0, height = DROP_PAD * 2;
    for (i = 0; i < menu->count; i++) {
        const Item *item = &menu->items[i];
        int wide;
        height += item_height(item);
        if (item->kind == ITEM_SEPARATOR) {
            continue;
        }
        wide = text_width(item->label);
        if (item->kind == ITEM_SLIDER) {
            wide += 12 * ui + SLIDER_W + 12 * ui + text_width("100");
        }
        widest = wide > widest ? wide : widest;
        if (item_shortcut(item)) {
            int s = text_width(item_shortcut(item));
            shortcuts = s > shortcuts ? s : shortcuts;
        } else if (item->kind == ITEM_SUBMENU) {
            shortcuts = shortcuts > 8 * ui ? shortcuts : 8 * ui;
        }
    }
    *w = ITEM_PAD + MARK_W + widest + (shortcuts ? SHORTCUT_GAP + shortcuts : 0) + ITEM_PAD;
    *h = *full = height;
    if (level == 0) {
        *x = menu->x;
        *y = MENU_H;
        if (*w < menu->w) {
            *w = menu->w;
        }
        if (canvas && *x + *w > canvas->width) *x = canvas->width > *w ? canvas->width - *w : 0;
    } else {
        int px, py, pw, ph, pfull;
        drop_box(0, &px, &py, &pw, &ph, &pfull);
        *x = px + pw - 2;
        *y = item_top(0, sub_item) - DROP_PAD;
        if (canvas && *x + *w + SHADOW > canvas->width && px - *w + 2 >= 0) *x = px - *w + 2;
        else if (canvas && *x + *w > canvas->width) *x = canvas->width > *w ? canvas->width - *w : 0;
        if (canvas && *y + *h > canvas->height) *y = canvas->height - *h > MENU_H ? canvas->height - *h : MENU_H;
    }
    if (canvas && *y + *h > canvas->height) {
        int most;
        *h = canvas->height - *y;
        if (*h < 2 * SCROLL_BAND + ITEM_H) *h = 2 * SCROLL_BAND + ITEM_H;
        most = *full - 2 * DROP_PAD - (*h - 2 * SCROLL_BAND);
        if (scroll[level] > most) scroll[level] = most;
        if (scroll[level] < 0) scroll[level] = 0;
    } else {
        scroll[level] = 0;
    }
}

static void drop_geometry(int level, int *x, int *y, int *w, int *h)
{
    int full;
    drop_box(level, x, y, w, h, &full);
}

/* Where a menu's rows start (scrolled), and whether it scrolls. */
static int rows_origin(int level, int *origin)
{
    int x, y, w, h, full;
    drop_box(level, &x, &y, &w, &h, &full);
    *origin = full > h ? y + SCROLL_BAND - scroll[level] : y + DROP_PAD;
    return full > h;
}

static void notice_geometry(int *x, int *y, int *w, int *h);

void Menu_Bounds(int *x, int *y, int *w, int *h)
{
    int level;
    *x = *y = *w = *h = 0;
    if (visible) {
        *w = canvas ? canvas->width : 0;
        *h = MENU_H;
        for (level = 0; level < (open_sub >= 0 ? 2 : open_menu >= 0 ? 1 : 0); level++) {
            int dx, dy, dw, dh;
            drop_geometry(level, &dx, &dy, &dw, &dh);
            if (dy + dh + SHADOW > *h) *h = dy + dh + SHADOW;
            if (dx + dw + SHADOW > *w) *w = dx + dw + SHADOW;
        }
    }
    if (notice.shown && ready && canvas) {
        /* From the top, as the bar is: one rectangle holds both. */
        int nx, ny, nw, nh;
        notice_geometry(&nx, &ny, &nw, &nh);
        if (*w < canvas->width) *w = canvas->width;
        if (*h < ny + nh + SHADOW) *h = ny + nh + SHADOW;
    }
}

/* Row `index` of a menu: its top. */
static int item_top(int level, int index)
{
    int y, i;
    const Menu *menu = level_menu(level);
    rows_origin(level, &y);
    for (i = 0; i < index; i++) {
        y += item_height(&menu->items[i]);
    }
    if (menu->items[index].flags & ITEM_GROUP_BREAK) y += SEP_H;
    return y;
}

static int inside_drop(int level, int px, int py)
{
    int x, y, w, h;
    drop_geometry(level, &x, &y, &w, &h);
    return px >= x && px < x + w && py >= y && py < y + h;
}

static int item_at(int level, int px, int py)
{
    int x, y, w, h, i, full;
    const Menu *menu = level_menu(level);
    drop_box(level, &x, &y, &w, &h, &full);
    if (full > h) {
        if (px < x || px >= x + w || py < y + SCROLL_BAND || py >= y + h - SCROLL_BAND) return -1;
        y += SCROLL_BAND - scroll[level];
    } else {
        if (px < x || px >= x + w || py < y + DROP_PAD || py >= y + h - DROP_PAD) {
            return -1;
        }
        y += DROP_PAD;
    }
    for (i = 0; i < menu->count; i++) {
        const Item *item = &menu->items[i];
        int height = item_height(item);
        if ((item->flags & ITEM_GROUP_BREAK) && py < y + SEP_H) return -1;
        if (py < y + height) {
            return item->kind == ITEM_SEPARATOR ? -1 : i;
        }
        y += height;
    }
    return -1;
}

/* -1 on a scrolling menu's top arrow band, 1 on its bottom one, else 0. */
static int scroll_band_at(int level, int px, int py)
{
    int x, y, w, h, full;
    drop_box(level, &x, &y, &w, &h, &full);
    if (full <= h || px < x || px >= x + w || py < y || py >= y + h) return 0;
    return py < y + SCROLL_BAND ? -1 : py >= y + h - SCROLL_BAND ? 1 : 0;
}

/* Scroll a menu so that row `index` is in view. */
static void keep_shown(int level, int index)
{
    int x, y, w, h, full, top;
    if (index < 0) return;
    drop_box(level, &x, &y, &w, &h, &full);
    if (full <= h) return;
    top = item_top(level, index);
    if (top < y + SCROLL_BAND) scroll[level] -= y + SCROLL_BAND - top;
    else if (top + ITEM_H > y + h - SCROLL_BAND) scroll[level] += top + ITEM_H - (y + h - SCROLL_BAND);
    drop_box(level, &x, &y, &w, &h, &full); /* clamps it */
}

static int bar_item_at(int x, int y)
{
    int i;
    if (y < 0 || y >= MENU_H) {
        return -1;
    }
    for (i = 0; i < MENU_COUNT; i++) {
        if (x >= menus[i].x && x < menus[i].x + menus[i].w) {
            return i;
        }
    }
    return -1;
}

int Menu_BarItemAt(int x, int y) { return bar_item_at(x, y); }

static void slider_geometry(int level, int index, int *sx, int *middle)
{
    int x, y, w, h;
    drop_geometry(level, &x, &y, &w, &h);
    *sx = x + ITEM_PAD + MARK_W + text_width(level_menu(level)->items[index].label) + 12 * ui;
    *middle = item_top(level, index) + ITEM_H / 2;
}

/* A small triangle pointing right, for rows that open a submenu. */
static void draw_arrow(int x, int middle, uint32_t color)
{
    int span = 4 * ui, c;
    for (c = 0; c < span; c++) {
        int half = (span - c) * 7 * ui / (2 * span);
        fill(x + c, middle - half, 1, 2 * half + 1, color, 255);
    }
}

/* A triangle pointing up (-1) or down (1) with its middle at cx, middle:
 * a scrolling menu's arrow band. */
static void draw_band_arrow(int cx, int middle, int direction, uint32_t color)
{
    int span = 5 * ui, r;
    for (r = 0; r < span; r++) {
        int half = direction < 0 ? r : span - 1 - r;
        fill(cx - half * 3 / 2, middle - span / 2 + r, half * 3 + 1, 1, color, 255);
    }
}

/* --- drawing --------------------------------------------------------- */

static void draw_check(int x, int middle, int checked)
{
    int size = 14 * ui, top = middle - size / 2;
    if (checked) {
        int i;
        fill(x, top, size, size, C_ACCENT, 255);
        /* A tick: a short stroke down-right, a long one up-right. */
        for (i = 0; i < 3 * ui; i++) {
            fill(x + 3 * ui + i, top + 7 * ui + i, 2 * ui, 2 * ui, C_TEXT_ON_ACCENT, 255);
        }
        for (i = 0; i < 6 * ui; i++) {
            fill(x + 5 * ui + i, top + 9 * ui - i, 2 * ui, 2 * ui, C_TEXT_ON_ACCENT, 255);
        }
    } else {
        int i;
        for (i = 0; i < ui; i++) outline(x + i, top + i, size - 2 * i, size - 2 * i, C_MARK);
    }
}

static void draw_radio(int x, int middle, int on)
{
    if (on) {
        disc(x + 7 * ui, middle, 7 * ui, C_ACCENT);
        disc(x + 7 * ui, middle, 3 * ui, C_TEXT_ON_ACCENT);
    } else {
        disc(x + 7 * ui, middle, 7 * ui, C_MARK);
        disc(x + 7 * ui, middle, 6 * ui, C_DROP);
    }
}

static int item_state(const Item *item)
{
    if (item->id == CHECK_MUTE) return Spu_Muted();
    if (item->id == CHECK_HUD) return Settings_Get(SET_SHOW_HUD) != 0;
    if (item->id == CHECK_HUD_FULL) return Settings_Get(SET_SHOW_HUD) == 2;
    if (item->id == ACT_PAUSE) return Platform_ClockRate() == 0;
    if (item->id == RADIO_STATE_SLOT) return Platform_StateSlot() == item->value;
    if (item->id == CHECK_TRACE) return Log_Enabled((LogChannel)item->value);
    if (item->setting >= 0 && item->kind == ITEM_CHECK) return Settings_GetPending(item->setting) != 0;
    if (item->setting == SET_INTERNAL_SCALE && item->kind == ITEM_RADIO) {
        int scale = Settings_Get(item->setting); /* the one that runs, when the saved one did not fit */
        return (scale > scale_ceiling ? scale_ceiling : scale) == item->value;
    }
    if (item->setting >= 0 && item->kind == ITEM_RADIO) return Settings_GetPending(item->setting) == item->value;
    return 0;
}

static void close_menu(void);

/* --- notices --------------------------------------------------------- */


static int span_width(const char *text, int length)
{
    char part[256];
    if (length >= (int)sizeof(part)) length = (int)Menu_TextFit(text, sizeof(part) - 1);
    memcpy(part, text, (size_t)length);
    part[length] = '\0';
    return text_width(part);
}

static int notice_buttons_width(void)
{
    int i, width = 0;
    for (i = 0; i < notice.count; i++)
        width += text_width(notice.buttons[i]) + NOTICE_BUTTON_PAD * 2 + (i ? NOTICE_BUTTON_GAP : 0);
    return width;
}

/* Break the text at spaces to fit `width`, and at every newline. */
static void wrap_notice(int width)
{
    const char *text = notice.text;
    int at = 0;
    notice.lines = 0;
    while (text[at] && notice.lines < NOTICE_LINES) {
        int end = at, fit = -1;
        while (text[end] && text[end] != '\n') {
            int next = end;
            while (text[next] && text[next] != ' ' && text[next] != '\n') next++;
            if (fit >= 0 && span_width(text + at, next - at) > width) break;
            fit = next;
            end = next;
            if (text[end] == ' ') end++;
        }
        if (fit < 0) fit = end;
        notice.line_start[notice.lines] = at;
        notice.line_length[notice.lines++] = fit - at;
        at = fit;
        while (text[at] == ' ') at++;
        if (text[at] == '\n') at++;
    }
    notice.wrapped_ui = ui;
    notice.wrapped_width = width;
}

static void notice_geometry(int *x, int *y, int *w, int *h)
{
    int canvas_w = canvas ? canvas->width : 640, canvas_h = canvas ? canvas->height : 480;
    int inner = NOTICE_MAX_W, least = notice_buttons_width(), title = text_width(notice.title);
    if (least < title) least = title;
    if (inner < least) inner = least;
    if (inner > canvas_w - NOTICE_PAD * 2 - 16 * ui) inner = canvas_w - NOTICE_PAD * 2 - 16 * ui;
    if (notice.wrapped_ui != ui || notice.wrapped_width != inner) wrap_notice(inner);
    *w = inner + NOTICE_PAD * 2;
    *h = NOTICE_PAD + NOTICE_LINE + 6 * ui + notice.lines * NOTICE_LINE + NOTICE_PAD + NOTICE_BUTTON_H + NOTICE_PAD;
    *x = (canvas_w - *w) / 2;
    *y = (canvas_h - *h) / 2;
    if (*y < MENU_H + 8 * ui) *y = MENU_H + 8 * ui;
}

static void notice_button(int index, int *bx, int *by, int *bw)
{
    int x, y, w, h, i, at;
    notice_geometry(&x, &y, &w, &h);
    at = x + w - NOTICE_PAD - notice_buttons_width();
    for (i = 0; i < index; i++) at += text_width(notice.buttons[i]) + NOTICE_BUTTON_PAD * 2 + NOTICE_BUTTON_GAP;
    *bx = at;
    *by = y + h - NOTICE_PAD - NOTICE_BUTTON_H;
    *bw = text_width(notice.buttons[index]) + NOTICE_BUTTON_PAD * 2;
}

static int notice_button_at(int px, int py)
{
    int i, bx, by, bw;
    for (i = 0; i < notice.count; i++) {
        notice_button(i, &bx, &by, &bw);
        if (px >= bx && px < bx + bw && py >= by && py < by + NOTICE_BUTTON_H) return i;
    }
    return -1;
}

static void draw_notice(void)
{
    int x, y, w, h, i, top;
    notice_geometry(&x, &y, &w, &h);
    if (canvas->alpha) clear_alpha_rect(x, y, w + SHADOW, h + SHADOW);
    for (i = SHADOW; i > 0; i--) {
        unsigned alpha = (unsigned)(10 + (SHADOW - i) * 8 / ui);
        fill(x + w, y + i, i, h, 0x000000u, alpha);
        fill(x + i, y + h, w, i, 0x000000u, alpha);
    }
    fill(x, y, w, h, C_DROP, 255);
    outline(x, y, w, h, C_DROP_EDGE);
    fill(x, y, w, 3 * ui, C_ACCENT, 255);
    top = y + NOTICE_PAD;
    draw_text(x + NOTICE_PAD, top + NOTICE_LINE / 2, notice.title, C_TEXT_ON_ACCENT);
    top += NOTICE_LINE + 6 * ui;
    for (i = 0; i < notice.lines; i++, top += NOTICE_LINE) {
        char line[256];
        const char *start = notice.text + notice.line_start[i];
        int length = notice.line_length[i] < (int)sizeof(line) - 1 ? notice.line_length[i]
                                                                   : (int)Menu_TextFit(start, sizeof(line) - 1);
        memcpy(line, start, (size_t)length);
        line[length] = '\0';
        draw_text(x + NOTICE_PAD, top + NOTICE_LINE / 2, line, C_TEXT);
    }
    for (i = 0; i < notice.count; i++) {
        int bx, by, bw, focus = i == notice.focus;
        notice_button(i, &bx, &by, &bw);
        fill(bx, by, bw, NOTICE_BUTTON_H, focus ? C_ACCENT : i == notice.hover ? C_TRACK : C_BAR_HOVER, 255);
        if (!focus) outline(bx, by, bw, NOTICE_BUTTON_H, C_DROP_EDGE);
        draw_text(bx + NOTICE_BUTTON_PAD, by + NOTICE_BUTTON_H / 2, notice.buttons[i], focus ? C_TEXT_ON_ACCENT : C_TEXT);
    }
}

void Menu_ShowNotice(const char *title, const char *text, const char *const *buttons, int count, int focus,
                     void (*chosen)(int button, int *quit))
{
    int i;
    if (count < 1) count = 1;
    if (count > MENU_NOTICE_BUTTONS) count = MENU_NOTICE_BUTTONS;
    close_menu();
    snprintf(notice.title, sizeof(notice.title), "%s", title ? title : "");
    snprintf(notice.text, sizeof(notice.text), "%s", text ? text : "");
    Menu_TextTrim(notice.title);
    Menu_TextTrim(notice.text);
    for (i = 0; i < count; i++) {
        snprintf(notice.buttons[i], sizeof(notice.buttons[i]), "%s", buttons && buttons[i] ? buttons[i] : "OK");
        Menu_TextTrim(notice.buttons[i]);
    }
    notice.count = count;
    notice.focus = focus >= 0 && focus < count ? focus : count - 1;
    notice.hover = -1;
    notice.chosen = chosen;
    notice.wrapped_ui = 0;
    notice.shown = 1;
    changed = 1;
    LOG(LOG_MENU, "notice \"%s\" with %d buttons", notice.title, count);
}

static void choose_notice(int button, int *quit);

int Menu_NoticeShown(void) { return ready && notice.shown; }

int Menu_NoticePad(uint16_t pressed, int *quit)
{
    if (!Menu_NoticeShown() || !pressed) return 0;
    /* In the game's own layout: Cross confirms and Circle backs out, or the
     * other way round with View > Japanese buttons. */
    pressed = ButtonLayout_Apply(pressed, 0, Settings_Get(SET_JP_BUTTONS));
    if (pressed & BUTTON_LAYOUT_CROSS) choose_notice(notice.focus, quit);
    else if (pressed & BUTTON_LAYOUT_CIRCLE) choose_notice(notice.count - 1, quit);
    else if (pressed & 0x0090) notice.focus = (notice.focus + notice.count - 1) % notice.count; /* Up, Left */
    else if (pressed & 0x0060) notice.focus = (notice.focus + 1) % notice.count;               /* Right, Down */
    else return 0;
    changed = 1;
    return 1;
}

void Menu_CloseNotice(void)
{
    if (!notice.shown) return;
    notice.shown = 0;
    changed = 1;
}

/* A settings save that failed (settings.h), told once in a notice: most
 * saves (a menu item, a slider, a moved window, a hotkey) do not look at
 * the result themselves. Waits while another notice is up. */
static void tell_settings_error(void)
{
    static const char *const ok[] = {"OK"};
    const char *error;
    if (Menu_NoticeShown() || !(error = Settings_TakeNewError())) return;
    Menu_ShowNotice("Settings not saved", error, ok, 1, 0, NULL);
}

static void update_saves(void);
int Menu_TakeChanged(void)
{
    int was;
    tell_settings_error();
    tell_scale_refused();
    tell_smooth_off();
    update_saves();
    was = changed;
    changed = 0;
    return was;
}

static void choose_notice(int button, int *quit)
{
    void (*chosen)(int, int *) = notice.chosen;
    LOG(LOG_MENU, "notice \"%s\": %s", notice.title, notice.buttons[button]);
    notice.shown = 0; /* before the callback, which may show the next one */
    if (chosen) chosen(button, quit);
}

/* The notice has the window's mouse and keyboard while it is up. */
static int notice_event(const MenuEvent *event, int *quit)
{
    switch (event->type) {
    case MENU_EVENT_BUTTON_DOWN: {
        int button = event->button == 1 ? notice_button_at(event->x, event->y) : -1;
        if (button >= 0) choose_notice(button, quit);
        return 1;
    }
    case MENU_EVENT_MOTION: {
        int hover = notice_button_at(event->x, event->y);
        if (hover == notice.hover) return 0;
        notice.hover = hover;
        return 1;
    }
    case MENU_EVENT_LEAVE:
        if (notice.hover < 0) return 0;
        notice.hover = -1;
        return 1;
    case MENU_EVENT_KEY_DOWN:
        switch (event->key) {
        case MENU_KEY_LEFT: case MENU_KEY_UP:
            notice.focus = (notice.focus + notice.count - 1) % notice.count;
            break;
        case MENU_KEY_RIGHT: case MENU_KEY_DOWN: case MENU_KEY_TAB:
            notice.focus = (notice.focus + 1) % notice.count;
            break;
        case MENU_KEY_ENTER: choose_notice(notice.focus, quit); break;
        case MENU_KEY_ESCAPE: choose_notice(notice.count - 1, quit); break;
        default: break;
        }
        return 1;
    case MENU_EVENT_NONE:
        return 0;
    default:
        return 1; /* button up, wheel, key up, text */
    }
}


static void update_card_drops_item(void);
static void update_replay_items(void);
static int slider_value(const Item *item);

/* A menu's rows as they are shown, and those of its submenus, in the log as it opens (MEMORIES_TRACE=menu; the tests). */
static void log_rows(const Menu *menu, int inner)
{
    int i;
    for (i = 0; i < menu->count; i++) {
        const Item *item = &menu->items[i];
        const char *hint = item_shortcut(item);
        if (item->kind == ITEM_SEPARATOR) continue;
        Log_Printf(LOG_MENU, "row: %s | %s | %s | %s", menu->label, item->label, item_off(item) ? "dimmed" : "live", hint ? hint : "");
        if (item->kind == ITEM_SUBMENU && !inner) log_rows(&submenus[item->value], 1);
    }
}

void Menu_Draw(MenuCanvas *into)
{
    static int logged = -1;
    int i, level;
    canvas = into;
    if (!ready) {
        return;
    }
    update_card_drops_item();
    update_replay_items();
    if (open_menu != logged) {
        logged = open_menu;
        if (open_menu >= 0 && Log_Wanted(LOG_MENU)) log_rows(&menus[open_menu], 0);
    }
    if (!visible) {
        if (notice.shown) draw_notice();
        return;
    }
    if (canvas->alpha) {
        clear_alpha_rect(0, 0, canvas->width, MENU_H);
        for (level = 0; level < (open_sub >= 0 ? 2 : open_menu >= 0 ? 1 : 0); level++) {
            int x, y, w, h;
            drop_geometry(level, &x, &y, &w, &h);
            clear_alpha_rect(x, y, w + SHADOW, h + SHADOW);
        }
    }
    fill(0, 0, canvas->width, MENU_H - 1, C_BAR, 255);
    fill(0, MENU_H - 1, canvas->width, 1, C_BAR_EDGE, 255);
    for (i = 0; i < MENU_COUNT; i++) {
        const Menu *menu = &menus[i];
        uint32_t ink = C_TEXT;
        if (i == open_menu) {
            fill(menu->x, 0, menu->w, MENU_H - 1, C_ACCENT, 255);
            ink = C_TEXT_ON_ACCENT;
        } else if (i == hover_bar) {
            fill(menu->x, 0, menu->w, MENU_H - 1, C_BAR_HOVER, 255);
        }
        draw_text(menu->x + BAR_PAD, MENU_H / 2, menu->label, ink);
    }
    for (level = 0; level < (open_sub >= 0 ? 2 : open_menu >= 0 ? 1 : 0); level++) {
        const Menu *menu = level_menu(level);
        int x, y, w, h, top, hot_row = level ? hot_sub : hot_item, full, scrolls;
        drop_box(level, &x, &y, &w, &h, &full);
        /* The shadow: SHADOW copies of the box, each offset one more pixel,
         * blended over each other. Only the part outside the box shows (the
         * box is opaque), so blend just each copy's right and bottom strips:
         * blending whole boxes was 12 alpha passes over a 4K dropdown every
         * frame, and the game crawled while a menu was open. */
        for (i = SHADOW; i > 0; i--) {
            unsigned alpha = (unsigned)(10 + (SHADOW - i) * 8 / ui);
            fill(x + w, y + i, i, h, 0x000000u, alpha);
            fill(x + i, y + h, w, i, 0x000000u, alpha);
        }
        fill(x, y, w, h, C_DROP, 255);
        outline(x, y, w, h, C_DROP_EDGE);
        scrolls = rows_origin(level, &top);
        if (scrolls) {
            clip_top = y + SCROLL_BAND;
            clip_bottom = y + h - SCROLL_BAND;
        }
        for (i = 0; i < menu->count; i++) {
            const Item *item = &menu->items[i];
            int middle, hot = i == hot_row;
            int disabled = item_off(item);
            uint32_t ink = disabled ? C_TEXT_DIM : hot ? C_TEXT_ON_ACCENT : C_TEXT;
            uint32_t dim = disabled ? C_TEXT_DIM : hot ? C_TEXT_ON_ACCENT : C_TEXT_DIM;
            if (item->kind == ITEM_SEPARATOR) {
                fill(x + ITEM_PAD, top + SEP_H / 2, w - ITEM_PAD * 2, 1, C_SEP, 255);
                top += SEP_H;
                continue;
            }
            if (item->flags & ITEM_GROUP_BREAK) {
                fill(x + ITEM_PAD, top + SEP_H / 2, w - ITEM_PAD * 2, 1, C_SEP, 255);
                top += SEP_H;
            }
            middle = top + ITEM_H / 2;
            if (hot && !disabled) {
                fill(x + 3 * ui, top, w - 6 * ui, ITEM_H, C_ACCENT, 255);
            }
            if (item->kind == ITEM_CHECK) {
                draw_check(x + ITEM_PAD, middle, item_state(item));
            } else if (item->kind == ITEM_RADIO) {
                draw_radio(x + ITEM_PAD, middle, item_state(item));
            }
            draw_text(x + ITEM_PAD + MARK_W, middle, item->label, ink);
            if (item_shortcut(item)) {
                draw_text(x + w - ITEM_PAD - text_width(item_shortcut(item)), middle, item_shortcut(item), dim);
            } else if (item->kind == ITEM_SUBMENU) {
                draw_arrow(x + w - ITEM_PAD - 6 * ui, middle, ink);
            }
            if (item->kind == ITEM_SLIDER) {
                int sx, sm, knob, filled;
                char value[8];
                int minimum = Settings_Min(item->setting), maximum = Settings_Max(item->setting);
                int setting = slider_value(item);
                slider_geometry(level, i, &sx, &sm);
                knob = sx + KNOB_R + (setting - minimum) * (SLIDER_W - KNOB_R * 2) / (maximum - minimum);
                filled = knob - sx;
                fill(sx, sm - SLIDER_H / 2, SLIDER_W, SLIDER_H, C_TRACK, 255);
                /* A slider that is off (a mod's Card drops) is grey all
                 * through, as its label is. */
                fill(sx, sm - SLIDER_H / 2, filled, SLIDER_H,
                     disabled ? C_TEXT_DIM : hot ? C_TEXT_ON_ACCENT : C_ACCENT, 255);
                disc(knob, sm, KNOB_R, C_KNOB_EDGE);
                disc(knob, sm, KNOB_R - 1, disabled ? C_TEXT_DIM : C_KNOB);
                snprintf(value, sizeof(value), "%d", setting);
                draw_text(sx + SLIDER_W + 12 * ui, middle, value, setting ? ink : dim);
            }
            top += ITEM_H;
        }
        clip_top = 0;
        clip_bottom = 1 << 30;
        if (scrolls) {
            /* The arrow bands: lit while there is more that way. */
            int most = full - 2 * DROP_PAD - (h - 2 * SCROLL_BAND);
            fill(x + ITEM_PAD, y + SCROLL_BAND - 1, w - ITEM_PAD * 2, 1, C_SEP, 255);
            fill(x + ITEM_PAD, y + h - SCROLL_BAND, w - ITEM_PAD * 2, 1, C_SEP, 255);
            draw_band_arrow(x + w / 2, y + SCROLL_BAND / 2, -1, scroll[level] > 0 ? C_TEXT : C_SEP);
            draw_band_arrow(x + w / 2, y + h - SCROLL_BAND / 2, 1, scroll[level] < most ? C_TEXT : C_SEP);
        }
    }
    if (notice.shown) draw_notice();
}


/* --- behaviour ------------------------------------------------------- */

/* A change of a setting that is in a replay (the cheats', the game's and the picture's: settings.h, Settings_InReplay)
 * is not a host action that ends a recording: Settings_Set hands it to the recorder (Settings_Hold), which holds it
 * for its next safe point and writes it there as a P line, so that a play changes it at the same place. Here
 * is only what takes a setting to its value. */
/* A slider that is off (Card drops while a mod locks it) keeps the
 * player's value as it is, whichever way it is reached. */
static void set_slider(const Item *item, int value)
{
    int minimum = Settings_Min(item->setting), maximum = Settings_Max(item->setting);
    if (item_off(item)) return;
    value = value < minimum ? minimum : value > maximum ? maximum : value;
    Settings_Set(item->setting, value);
}

static int slider_step(const Item *item)
{
    return item->value > 0 ? item->value : 5;
}

static void slider_from_pointer(int level, int index, int px)
{
    const Item *item = &level_menu(level)->items[index];
    int sx, middle, span = SLIDER_W - KNOB_R * 2;
    int minimum = Settings_Min(item->setting), maximum = Settings_Max(item->setting);
    slider_geometry(level, index, &sx, &middle);
    set_slider(item, minimum + ((px - sx - KNOB_R) * (maximum - minimum) + span / 2) /
               (span > 0 ? span : 1));
}

static void close_submenu(void)
{
    open_sub = -1;
    sub_item = -1;
    hot_sub = -1;
    scroll[1] = 0;
    if (drag.level == 1) drag.active = 0;
}

static void close_menu(void)
{
    open_menu = -1;
    hot_item = -1;
    grabbed = 0;
    close_submenu();
    scroll[0] = 0;
    drag.active = 0;
}

static void open_submenu(int index)
{
    const Item *item = &menus[open_menu].items[index];
    if (open_sub == item->value && sub_item == index) return;
    close_submenu();
    open_sub = item->value;
    sub_item = index;
    hot_item = index;
}

static void activate(const Item *item, int *quit);

/* A press on row `index` of an open menu: a submenu opens, a slider takes
 * the pointer, anything else is done. */
static void press_row(int level, int index, int px, int *quit)
{
    const Item *item = &level_menu(level)->items[index];
    if (level == 0 && item->kind == ITEM_SUBMENU) {
        open_submenu(index);
    } else if (item->kind == ITEM_SLIDER && !item_off(item)) {
        *(level ? &hot_sub : &hot_item) = index;
        slider_from_pointer(level, index, px);
        grabbed = level + 1;
    } else {
        activate(item, quit);
    }
}

/* A press in a menu that scrolls: an arrow band moves it a row; on a row it
 * waits for the release (a drag scrolls instead), but for a slider's,
 * which takes the pointer at once. 0 when the menu does not scroll. */
static int scroll_press(int level, int px, int py)
{
    int x, y, w, h, full, band = scroll_band_at(level, px, py), index;
    drop_box(level, &x, &y, &w, &h, &full);
    if (full <= h) return 0;
    if (band) {
        scroll[level] += band * ITEM_H;
        if (level == 0) close_submenu();
        drop_box(level, &x, &y, &w, &h, &full);
        return 1;
    }
    index = item_at(level, px, py);
    if (index >= 0 && level_menu(level)->items[index].kind == ITEM_SLIDER) return 0;
    drag.active = 1;
    drag.level = level;
    drag.x = px;
    drag.y = py;
    drag.from = scroll[level];
    drag.dragged = 0;
    return 1;
}

/* The row the keyboard works on: the submenu's when one is open. */
static int active_level(void) { return open_sub >= 0 ? 1 : 0; }
static int *active_hot(void) { return open_sub >= 0 ? &hot_sub : &hot_item; }

/* The cheats that change the save refuse before a game is loaded. */
/* Help > System info for bug reports: this build's version and what a crash
 * report starts with (monitor.h: the build, the system, the GPU, the
 * settings, the mods), put on the clipboard and in system-info.txt in the
 * user folder, so a report carries them without a crash. The notice shows
 * it but for the settings, a long line. The file is opened before the facts
 * are read, so their "user dir" line (paths.h) carries its outcome when
 * nothing had been saved yet. */
static void show_system_info(void)
{
    static const char *const ok[] = {"OK"};
    static char facts[MONITOR_FACTS_SIZE], text[MONITOR_FACTS_SIZE + 128];
    char shown[sizeof(notice.text)], path[1100], why[400] = "", full[1400];
    const char *at;
    size_t used;
    int copied, saved = 0;
    FILE *file;
    snprintf(path, sizeof(path), "%s/system-info.txt", Paths_UserDir());
    Paths_WriteBegin();
    file = fopen(path, "w");
    if (file) {
        Paths_WriteDone(path);
    } else { /* before anything changes the reason */
        Paths_WriteError(full, sizeof(full), path);
        Paths_WriteReason(why, sizeof(why), path);
    }
    Monitor_Facts(facts, sizeof(facts));
    snprintf(text, sizeof(text), "YFM Re-Decomp %s\n%s", Update_VersionLabel(), facts);
    if (file) {
        saved = fputs(text, file) >= 0;
        saved = !fclose(file) && saved;
        if (!saved) {
            Paths_WriteError(full, sizeof(full), path);
            Paths_WriteReason(why, sizeof(why), path);
        }
    }
    if (!saved) fprintf(stderr, "memories-pc: could not write %s\n", full); /* the folder is the "user dir" fact's */
    copied = Platform_CopyText(text);
    used =(size_t)snprintf(shown, sizeof(shown), "%s\n", Update_VersionLabel());
    for (at = facts; *at && used < sizeof(shown);) {
        const char *end = strchr(at, '\n');
        size_t length = end ? (size_t)(end - at) + 1 : strlen(at);
        if (strncmp(at, "settings:", 9) && strncmp(at, "started:", 8))
            used += (size_t)snprintf(shown + used, sizeof(shown) - used, "%.*s", (int)length, at);
        at += length;
    }
    if (used < sizeof(shown)) {
        snprintf(shown + used, sizeof(shown) - used, "\n%s%s%s%s%s%s",
                 copied ? "Copied to the clipboard: paste it into your bug report." : "",
                 copied && saved ? " Also in " : saved ? "Attach this file to your bug report: " : "",
                 saved ? path : "", saved ? "." : "",
                 saved ? "" : copied ? " Could not write system-info.txt: " : "Could not write system-info.txt: ",
                 saved ? "" : why);
    }
    Menu_ShowNotice("System info", shown, ok, 1, 0, NULL);
}

static void need_save(int done)
{
    static const char *const ok[] = {"OK"};
    if (!done) {
        Menu_ShowNotice("Load a save first", "This cheat changes the game in progress. "
                        "Start a new game or load a save, then choose it again.", ok, 1, 0, NULL);
    }
}

/* Build Deck lists its own copy of the chest and puts it back on leaving,
 * so cards given while it is open would be taken away again. */
static void give_cards(int count)
{
    static const char *const ok[] = {"OK"};
    if (Cheats_SaveLoaded() && Cheats_ChestOnScreen()) {
        Menu_ShowNotice("Leave Build Deck first", "Build Deck works on its own copy of the chest and "
                        "puts it back when you leave, so cards given now would be lost. "
                        "Leave Build Deck, then choose this again.", ok, 1, 0, NULL);
        return;
    }
    need_save(Cheats_TopUpAllCards(count));
}

static const char *replay_breaker(const Item *item)
{
    switch (item->id) {
    case ACT_LOAD_STATE: return "Load state";
    case ACT_GIVE_CARDS: case ACT_UNLOCK_FREE_DUELISTS: case ACT_SET_STARCHIPS: return "A cheat";
    case ACT_JUMP: case MENU_ITEM_TITLE: case MENU_ITEM_RESTART: return "Jump to";
    default: break;
    }
    /* The deck slots and the settings a replay carries are in the file (recorder.h); the rest of the rows are not host actions. */
    return NULL;
}

static void replay_not_played(const char *why)
{
    static const char *const ok[] = {"OK"};
    Menu_ShowNotice("Replay not played", why, ok, 1, 0, NULL);
}

/* The file File > Play replay... chose: the game restarts into it. */
static char replay_chosen[1024];

static void play_replay(const char *file)
{
    char why[sizeof(notice.text)];
    if (ReplayFile_SetNext(file)) {
        snprintf(why, sizeof(why), "The replay could not be named for the restart in %s.", Paths_UserDir());
        replay_not_played(why);
    } else if (Platform_RestartGame() < 0) {
        ReplayFile_DropNext(); /* the request is taken back: no later start may play from it */
        replay_not_played("The game could not restart itself, so the replay was not played.");
    }
}

static void stop_replay_chosen(int button, int *quit)
{
    (void)quit;
    if (button == 0 && Platform_RestartGame() < 0)
        replay_not_played("The game could not restart itself. Start it again to go back to the title.");
}

/* Its question answered (play_replay_ask). */
static void play_replay_chosen(int button, int *quit)
{
    (void)quit;
    if (button == 0) play_replay(replay_chosen);
}

/* Once the file is chosen: asked, as Game > Restart game is, since the
 * restart drops unsaved progress. The dialog runs on its own thread while
 * the game plays on, so a tower's duel (Tower_Guard) is asked about again
 * here, before the question, as well as at the click. */
static void play_replay_ask(const char *file)
{
    static const char *const buttons[] = {"Restart and play", "Cancel"}, *const anyway[] = {"Play anyway", "Cancel"};
    char warning[300], question[sizeof(notice.text)];
    if (Tower_Guard(TOWER_GUARD_JUMP, 1, NULL, 0)) return;
    snprintf(replay_chosen, sizeof(replay_chosen), "%s", file);
    /* A mod it was made with that is not here, or its language: told in the same question, whose OK then reads
     * "Play anyway" (nothing is refused after it). Cancel is focused and last, so Enter and Escape both keep
     * playing. */
    if (Recorder_PlayWarning(file, warning, sizeof(warning))) {
        snprintf(question, sizeof(question), "Restart the game and play the replay? Unsaved progress is lost. %s",
                 warning);
        Menu_ShowNotice("Play replay", question, anyway, 2, 1, play_replay_chosen);
        return;
    }
    Menu_ShowNotice("Play replay", "Restart the game and play the replay? Unsaved progress is lost.", buttons, 2, 1,
                    play_replay_chosen);
}

/* Record replay from boot...: asked first, as Restart game, Stop replay and
 * Play replay... do. The restart records from the next start's first frame
 * (Recorder_BootRequest). */
static void record_boot_chosen(int button, int *quit)
{
    char why[sizeof(notice.text)];
    (void)quit;
    if (button != 0) return;
    if (Recorder_BootRequest(NULL, why, sizeof(why)) || Recorder_BootRestart(why, sizeof(why))) {
        static const char *const ok[] = {"OK"};
        Menu_ShowNotice("Recording not started", why, ok, 1, 0, NULL);
    }
}

#ifdef __ANDROID__
/* --- Android: replays the app keeps, takes in and sends on (notes/replays.md, "Android") ------------------------- */

#ifdef MEMORIES_TRANSLATED
#define START_TRANSLATED 1 /* the app's arm64 game: its states are the translated build's */
#else
#define START_TRANSLATED 0
#endif
#define REPLAY_MIME "application/zip"            /* what Share says it is (OpenWith's filters take it back) */
#define REPLAY_SAVE_MIME "application/octet-stream" /* Downloads keeps a .yfmreplay's name under it */

/* The one way into a play on Android, whatever chose the file (the picker's copy, My replays, Open with, the Mods
 * import's hand-over): not a replay, or one whose start cannot load here, is refused before the restart; then the
 * desktop's question. A copy taken in for it (`received`) that is refused goes. */
static void ignore_mod(const char *id, const char *detail, void *context) { (void)id, (void)detail, (void)context; }

static void android_play_ask(const char *file, int received)
{
    char why[sizeof(notice.text)];
    int language;
    if (ReplayFile_Peek(file, ignore_mod, NULL, &language)) {
        fprintf(stderr, "memories-pc: replay: %s is not a replay (no replay.json): not played\n", file);
        if (received) remove(file);
        replay_not_played("That file is not a replay of this game, or it is damaged.");
        return;
    }
    if (ReplayList_StartRefusal(file, START_TRANSLATED, "Android", (int)sizeof(void *) * 8,
                                MEMORIES_STATE_REGIONS_FORMAT, why, sizeof(why)) != REPLAY_START_FINE) {
        fprintf(stderr, "memories-pc: replay: %s refused before the restart: %s\n", file, why);
        if (received) remove(file);
        replay_not_played(why);
        return;
    }
    play_replay_ask(file);
}

/* The file a notice's Share or Save to Downloads sends (a recording just saved, a row of My replays, an export of
 * the saves), and whether it is the saves. */
static char replay_offered[1100];
static int offered_saves;

static void share_replay(const char *file)
{
    static const char *const ok[] = {"OK"};
    char why[600];
    if (!Android_ShareFile(file, offered_saves ? REPLAY_SAVE_MIME : REPLAY_MIME,
                           offered_saves ? "YFM Re-Decomp saves" : "YFM Re-Decomp replay", why, sizeof(why)))
        Menu_ShowNotice(offered_saves ? "Saves not shared" : "Replay not shared", why, ok, 1, 0, NULL);
}

static void save_replay(const char *file)
{
    static const char *const ok[] = {"OK"};
    char why[600], saved[160], text[400];
    if (!Android_SaveToDownloads(file, REPLAY_SAVE_MIME, saved, sizeof(saved), why, sizeof(why))) {
        Menu_ShowNotice(offered_saves ? "Saves not saved to Downloads" : "Replay not saved to Downloads", why, ok, 1, 0,
                        NULL);
        return;
    }
    snprintf(text, sizeof(text), "It is in your Downloads folder as %s.", saved);
    Menu_ShowNotice("Saved to Downloads", text, ok, 1, 0, NULL);
}

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

/* "Replay saved": its file named (the path would not fit a phone's notice), with Share and Save to Downloads. */
static void saved_chosen(int button, int *quit)
{
    (void)quit;
    if (button == 0) share_replay(replay_offered);
    else if (button == 1 && Android_DownloadsOffered()) save_replay(replay_offered);
}

static void show_saved(const char *file)
{
    static const char *const with_save[] = {"Share", "Save to Downloads", "OK"}, *const share_only[] = {"Share", "OK"};
    char text[300];
    int save = Android_DownloadsOffered();
    offered_saves = 0;
    snprintf(replay_offered, sizeof(replay_offered), "%s", file);
    snprintf(text, sizeof(text), "Saved as %s. File > My replays has it.", base_name(file));
    Menu_ShowNotice("Replay saved", text, save ? with_save : share_only, save ? 3 : 2, save ? 2 : 1, saved_chosen);
}

/* "Saves exported": as "Replay saved"; `note` says what was left out, if anything was. */
static void show_exported(const char *file, const char *note)
{
    static const char *const with_save[] = {"Share", "Save to Downloads", "OK"}, *const share_only[] = {"Share", "OK"};
    char text[900];
    int save = Android_DownloadsOffered();
    offered_saves = 1;
    snprintf(replay_offered, sizeof(replay_offered), "%s", file);
    snprintf(text, sizeof(text), "Your progress is in %s. Send it to the other device, and use File > Import saves... "
             "there.%s%s", base_name(file), note[0] ? " " : "", note);
    Menu_ShowNotice("Saves exported", text, save ? with_save : share_only, save ? 3 : 2, 0, saved_chosen);
}

/* File > My replays: the list as the File menu last opened (replay_list.h), and its rows' labels. */
static ReplayListed my_replays[REPLAY_LIST_MAX];
static int my_replay_count;
static char my_labels[REPLAY_LIST_MAX][64];

static void update_my_replays(void)
{
    Menu *menu = &submenus[SUB_MY_REPLAYS];
    int i;
    my_replay_count = ReplayList_Take(my_replays, REPLAY_LIST_MAX);
    for (i = 0; i < my_replay_count; i++) {
        Item *item = &menu->items[i];
        time_t when = (time_t)my_replays[i].modified;
        struct tm local;
        char date[32] = "?";
        int boot = ReplayList_FromBoot(my_replays[i].path);
        if (localtime_r(&when, &local)) strftime(date, sizeof(date), "%Y-%m-%d %H:%M", &local);
        snprintf(my_labels[i], sizeof(my_labels[i]), "%s, %s", date,
                 boot > 0 ? "from boot" : boot == 0 ? "from here" : "unreadable");
        memset(item, 0, sizeof(*item));
        item->label = my_labels[i];
        item->shortcut = my_replays[i].received ? "received" : NULL;
        item->kind = ITEM_ACTION;
        item->id = ACT_MY_REPLAY;
        item->setting = -1;
        item->value = i;
    }
    if (!my_replay_count) {
        Item *item = &menu->items[0];
        memset(item, 0, sizeof(*item));
        item->label = "No replays yet";
        item->kind = ITEM_ACTION;
        item->id = ACT_MY_REPLAY;
        item->setting = -1;
        item->flags = ITEM_DISABLED;
    }
    menu->count = my_replay_count ? my_replay_count : 1;
}

static void my_replay_chosen(int button, int *quit)
{
    (void)quit;
    if (button == 0) android_play_ask(replay_offered, 0);
    else if (button == 1) share_replay(replay_offered);
    else if (button == 2 && Android_DownloadsOffered()) save_replay(replay_offered);
}

/* A row of My replays: Play, Share, Save to Downloads (Android 10 and later) or Cancel. */
static void my_replay_ask(int index)
{
    static const char *const with_save[] = {"Play", "Share", "Save to Downloads", "Cancel"},
                             *const share_only[] = {"Play", "Share", "Cancel"};
    char text[400];
    int save = Android_DownloadsOffered();
    if (index < 0 || index >= my_replay_count) return;
    offered_saves = 0;
    snprintf(replay_offered, sizeof(replay_offered), "%s", my_replays[index].path);
    snprintf(text, sizeof(text), "%s%s, %lld KB, %s.", my_replays[index].name,
             my_replays[index].received ? " (received)" : "", (my_replays[index].size + 1023) / 1024,
             my_labels[index]);
    Menu_ShowNotice("My replays", text, save ? with_save : share_only, save ? 4 : 3, save ? 3 : 2, my_replay_chosen);
}

/* A replay being copied in (android.c): its progress in a notice of its own, whose Stop ends the copy. */
#define COPY_TITLE "Copying the replay"
static int copy_shown = -1; /* the MB the notice says, -1 when it is not up */
static int copy_stopping;   /* Stop was pressed: nothing shown until the copy has ended */

static void copy_chosen(int button, int *quit)
{
    (void)button, (void)quit;
    copy_shown = -1;
    copy_stopping = 1;
    Platform_StopReplayCopy();
}

static void update_copy(void)
{
    static const char *const stop[] = {"Stop"};
    unsigned done, total;
    char text[160];
    if (!Platform_ReplayCopying(&done, &total)) {
        if (copy_shown >= 0 && notice.shown && !strcmp(notice.title, COPY_TITLE)) Menu_CloseNotice();
        copy_shown = -1;
        copy_stopping = 0;
        return;
    }
    if (copy_stopping) return;
    if (copy_shown == (int)(done >> 20) && notice.shown) return;
    if (notice.shown && strcmp(notice.title, COPY_TITLE)) return; /* another notice first */
    copy_shown = (int)(done >> 20);
    if (total)
        snprintf(text, sizeof(text), "Into the game's replays: %u of %u MB.", done >> 20, (total + (1u << 20) - 1) >> 20);
    else
        snprintf(text, sizeof(text), "Into the game's replays: %u MB.", done >> 20);
    Menu_ShowNotice(COPY_TITLE, text, stop, 1, 0, copy_chosen);
}
#endif

/* --- File > Export saves... and Import saves... (save_transfer.h) --- */

static const char *const saves_ok[] = {"OK"};

static void export_saves(const char *file)
{
    char why[600], ids[1000] = "", text[1500];
    size_t used = 0;
    int i;
    for (i = 0; i < Mods_Count(); i++) {
        const char *id = Mods_Id(i);
        if (Mods_Active(i) && id && used + strlen(id) + 2 < sizeof(ids))
            used += (size_t)snprintf(ids + used, sizeof(ids) - used, "%s%s", used ? " " : "", id);
    }
    if (!SaveTransfer_Export(Paths_UserDir(), file, ids, why, sizeof(why))) {
        Menu_ShowNotice("Saves not exported", why, saves_ok, 1, 0, NULL);
        return;
    }
#ifdef __ANDROID__
    show_exported(file, why);
    (void)text;
#else
    snprintf(text, sizeof(text), "Your progress is in %s.%s%s", file, why[0] ? " " : "", why);
    Menu_ShowNotice("Saves exported", text, saves_ok, 1, 0, NULL);
#endif
}

static void export_chosen(int button, int *quit)
{
    (void)quit;
    if (button) return;
#ifdef __ANDROID__
    {
        /* In the app's own folder, then Share or Save to Downloads, as a replay. */
        char name[64], relative[80], file[1100];
        SaveTransfer_NewName(name, sizeof(name));
        snprintf(relative, sizeof(relative), "exports/%s", name);
        if (!Paths_User(file, sizeof(file), relative)) export_saves(file);
    }
#else
    Platform_ChooseSavesExport();
#endif
}

static void import_confirmed(int button, int *quit)
{
    char why[600];
    (void)quit;
    if (button) {
        SaveTransfer_Cancel(Paths_UserDir());
        return;
    }
    if (!SaveTransfer_Commit(Paths_UserDir(), why, sizeof(why))) {
        SaveTransfer_Cancel(Paths_UserDir());
        Menu_ShowNotice("Saves not imported", why, saves_ok, 1, 0, NULL);
        return;
    }
    Platform_RestartGame();
    /* Still here: the restart did not start. */
    Menu_ShowNotice("Import saves", "The game could not restart. Close it and open it again: the saves are imported then.",
                    saves_ok, 1, 0, NULL);
}

static int save_sound(unsigned char *state) { return SaveData_ValidateIntegrity((SaveDataSeals *)state); }

/* An emulator's memory card goes into empty slots at once: nothing the player has is replaced. Not under an open
 * list of the saves, which would still show those slots as empty, nor in a replay, whose saves are its own. 1 when the
 * file is not an export's (a zip) and the player was told what became of it. */
static int import_card(const char *file)
{
    char magic[2] = "", text[300] = "";
    FILE *card = fopen(file, "rb");
    size_t had = card ? fread(magic, 1, sizeof(magic), card) : 0;
    if (card) fclose(card);
    if (!card || (had == 2 && magic[0] == 'P' && magic[1] == 'K')) return 0; /* save_transfer.h's, or its error */
    if (SaveMenu_Active())
        snprintf(text, sizeof(text), "Close the list of saves first, then import the file again.");
    else if (Recorder_Recording() || Recorder_PlayingReplay())
        snprintf(text, sizeof(text), "A replay is being recorded or played. Stop it first, then import the file again.");
    else if (SaveSlots_ImportCard(file, save_sound, text, sizeof(text)) > 0) {
        Menu_ShowNotice("Import saves", text, saves_ok, 1, 0, NULL);
        return 1;
    } else
        snprintf(text, sizeof(text), "There is no save of this game in that file. It takes a .yfmsaves file (File > Export "
                 "saves...) or a memory card file from an emulator (.mcr, .mcd, .srm, .gme, .mcs...), not a save state.");
    Menu_ShowNotice("Saves not imported", text, saves_ok, 1, 0, NULL);
    return 1;
}

static void import_saves(const char *file)
{
    static const char *const buttons[] = {"Replace and restart", "Cancel"};
    char why[600], holds[400], text[700];
    int card = import_card(file);
    int ok = !card && SaveTransfer_Prepare(Paths_UserDir(), file, save_sound, holds, sizeof(holds), why, sizeof(why));
#ifdef __ANDROID__
    remove(file);   /* the copy the picker's document was read into */
#endif
    if (card) return;
    if (!ok) {
        Menu_ShowNotice("Saves not imported", why, saves_ok, 1, 0, NULL);
        return;
    }
    snprintf(text, sizeof(text),
             "The file holds %s. Replace all your progress on this device with it? The game restarts, and unsaved "
             "progress is lost. The saves you have now are kept in the backups folder.", holds);
    Menu_ShowNotice("Import saves", text, buttons, 2, 1, import_confirmed);
}

/* The dialogs' answers, and what the start did with an import, once the menu can show it: asked each frame
 * (Menu_TakeChanged), since the menu is drawn only when it changed. */
static void update_saves(void)
{
    static int told;
    char file[1200], why[600], text[sizeof(notice.text)], ids[1000];
    if (!ready) return;
#ifndef __ANDROID__
    switch (Platform_ChosenSavesExport(file, sizeof(file), why, sizeof(why))) {
    case 1: export_saves(file); break;
    case -2: Menu_ShowNotice("Saves not exported", why, saves_ok, 1, 0, NULL); break;
    default: break;
    }
#endif
    switch (Platform_ChosenSavesImport(file, sizeof(file), why, sizeof(why))) {
    case 1: import_saves(file); break;
    case -2: Menu_ShowNotice("Saves not imported", why, saves_ok, 1, 0, NULL); break;
    default: break;
    }
    if (told || notice.shown) return;
    told = 1;
    if (!SaveTransfer_TakeNotice(text, sizeof(text), ids, sizeof(ids))) return;
    {
        /* The file's mods that are not on here: their cards are missing until they are. */
        char missing[300] = "", *id;
        size_t used = 0;
        for (id = strtok(ids, " "); id; id = strtok(NULL, " ")) {
            int i, on = 0;
            for (i = 0; i < Mods_Count() && !on; i++) on = Mods_Active(i) && Mods_Id(i) && !strcmp(Mods_Id(i), id);
            if (!on && used + strlen(id) + 3 < sizeof(missing))
                used += (size_t)snprintf(missing + used, sizeof(missing) - used, "%s%s", used ? ", " : "", id);
        }
        used = strlen(text);
        if (missing[0])
            snprintf(text + used, sizeof(text) - used,
                     " They were made with mods that are not on here (%s): turn those on before you play, or their "
                     "cards are missing.", missing);
    }
    Menu_ShowNotice("Import saves", text, saves_ok, 1, 0, NULL);
}

/* The replay rows as the recorder is, and its notices. */
static void update_replay_items(void)
{
    char title[64], text[sizeof(notice.text)];
    char chosen[1024];
    int recording = Recorder_Recording(), replay = Recorder_PlayingReplay(), remote, m, i;
#ifdef __ANDROID__
    static int file_open;
    /* My replays as the File menu opens (a directory read and each zip's directory: not at every draw). */
    if ((open_menu == MENU_FILE) != file_open) {
        file_open = open_menu == MENU_FILE;
        if (file_open) update_my_replays();
    }
    update_copy();
#endif
    remote = ReplayRemote_On();
    for (m = 0; m < MENU_COUNT; m++)
        for (i = 0; i < menus[m].count; i++) {
            Item *item = &menus[m].items[i];
            if (item->id == ACT_RECORD_REPLAY) {
                item->label = recording ? "Stop recording" : "Record replay";
                item->flags = (item->flags & ~ITEM_DISABLED) | (replay ? ITEM_DISABLED : 0);
            } else if (item->id == ACT_STOP_REPLAY) {
                item->flags = (item->flags & ~ITEM_DISABLED) | (replay ? 0 : ITEM_DISABLED);
            } else if (item->id == ACT_RECORD_BOOT || item->id == ACT_EXPORT_SAVES || item->id == ACT_IMPORT_SAVES) {
                item->flags = (item->flags & ~ITEM_DISABLED) | (replay || recording ? ITEM_DISABLED : 0);
            } else if (item->kind == ITEM_SUBMENU && item->value == SUB_REPLAY) {
                item->flags = (item->flags & ~ITEM_DISABLED) | (remote ? 0 : ITEM_DISABLED);
            }
        }
    for (i = 0; i < submenus[SUB_REPLAY].count; i++) {
        Item *item = &submenus[SUB_REPLAY].items[i];
        item->flags = (item->flags & ~ITEM_DISABLED) | (remote ? 0 : ITEM_DISABLED);
    }
    if (!notice.shown && Recorder_TakeNotice(title, sizeof(title), text, sizeof(text))) {
        static const char *const ok[] = {"OK"};
#ifdef __ANDROID__
        /* "Replay saved" names its file (the recorder says the whole path), with Share and Save to Downloads. */
        if (!strcmp(title, "Replay saved") && ReplayFile_Is(text)) show_saved(text);
        else
#endif
        Menu_ShowNotice(title, text, ok, 1, 0, NULL);
    }
    switch (Platform_ChosenReplay(chosen, sizeof(chosen), text, sizeof(text))) {
#ifdef __ANDROID__
    case 1: android_play_ask(chosen, 1); break; /* a copy in replays/received/ */
#else
    case 1: play_replay_ask(chosen); break;
#endif
    case -2: replay_not_played(text); break;
    default: break;
    }
}

static void activate(const Item *item, int *quit)
{
    const char *breaker;
    if (item_off(item)) return;
    if ((breaker = replay_breaker(item)) != NULL) Recorder_HostAction(breaker);
    switch (item->id) {
    case ACT_RECORD_REPLAY: HostActions_ToggleRecording(); break;
    case ACT_PLAY_REPLAY:
        /* A restart: a tower's duel is not left by one, asked before the dialog (and its question). */
        if (!Tower_Guard(TOWER_GUARD_JUMP, 1, NULL, 0)) Platform_ChooseReplay();
        break;
    case ACT_RECORD_BOOT: {
        static const char *const buttons[] = {"Restart and record", "Cancel"};
        /* A restart: a tower's duel is not left by one (Tower_Guard, with its notice), asked before the question. */
        if (Tower_Guard(TOWER_GUARD_JUMP, 1, NULL, 0)) break;
        /* Cancel is focused and last, so Enter and Escape both keep playing. */
        Menu_ShowNotice("Record replay from boot",
                        "Restart the game and record a replay from its first frame? Unsaved progress is lost. "
                        "The replay holds none of the game's data, only what you press and your saves as they "
                        "are now.", buttons, 2, 1, record_boot_chosen);
        break;
    }
    case ACT_EXPORT_SAVES: {
        static const char *const buttons[] = {"Export", "Cancel"};
        Menu_ShowNotice("Export saves",
                        "Put all your saved progress in one file, to take it to another phone or PC? What you did since "
                        "your last save in the game is not in it.", buttons, 2, 0, export_chosen);
        break;
    }
    case ACT_IMPORT_SAVES:
        /* It ends in a restart, as Play replay... does. */
        if (!Tower_Guard(TOWER_GUARD_JUMP, 1, NULL, 0)) Platform_ChooseSavesImport();
        break;
    case ACT_STOP_REPLAY: {
        static const char *const buttons[] = {"Back to the title", "Cancel"};
        Menu_ShowNotice("Stop replay", "Stop the replay and go back to the title? The game restarts.", buttons, 2, 0,
                        stop_replay_chosen);
        break;
    }
#ifdef __ANDROID__
    case ACT_MY_REPLAY: my_replay_ask(item->value); break;
#endif
    case ACT_REPLAY_REMOTE: ReplayRemote_Press(item->value, "File > Replay"); break;   /* as the pad's button: no host action */
    case ACT_MODS: Platform_OpenMods(); break;
    case ACT_EDITOR: Platform_OpenEditor(); break;
    case ACT_EDIT_CARD: Platform_EditCard(); break;
    case ACT_CONTROLS: Platform_OpenControls(); break;
    /* The pad itself, over the game: the menu closes, the game pauses under
     * the edit, and Done or Cancel ends it (sdl.c). */
    case ACT_EDIT_TOUCH: Platform_EditTouchLayout(); break;
    case ACT_SAVE_STATE: Memories_StateRequest(1, Platform_StateSlot()); break;
    case ACT_LOAD_STATE: Memories_StateRequest(2, Platform_StateSlot()); break;
    case ACT_SCREENSHOT: Platform_Screenshot(0); break;
    case ACT_EXIT: QuitPrompt_Request(quit); break;
    /* A tower whose mod turns cheats off refuses them while the player is
     * in it (tower.h, Tower_Guard), with a notice. */
    case ACT_GIVE_CARDS: if (!Tower_Guard(TOWER_GUARD_CHEAT, 1, NULL, 0)) give_cards(item->value); break;
    case ACT_UNLOCK_FREE_DUELISTS:
        if (!Tower_Guard(TOWER_GUARD_CHEAT, 1, NULL, 0)) need_save(Cheats_UnlockAllFreeDuelists());
        break;
    case ACT_SET_STARCHIPS:
        if (!Tower_Guard(TOWER_GUARD_CHEAT, 1, NULL, 0)) need_save(Cheats_SetStarchips((unsigned)item->value));
        break;
    case ACT_RESET_COLOR:
        Settings_Set(SET_BRIGHTNESS, 100);
        Settings_Set(SET_CONTRAST, 100);
        Settings_Set(SET_SATURATION, 100);
        Settings_Set(SET_GAMMA, 100);
        Settings_Save();
        break;
    case ACT_CHECK_UPDATES: Update_CheckNow(); break;
    case ACT_RELEASES: Update_OpenReleases(); break;
    case ACT_SYSTEM_INFO: show_system_info(); break;
    case MENU_ITEM_TITLE: TitleJump_Request(); break;
    case ACT_JUMP: {
        char why[120];
        if (Tower_Guard(TOWER_GUARD_JUMP, 1, NULL, 0)) break;   /* a tower's duel: refused, with a notice */
        if (TitleJump_RequestTo(item->value, 0, NULL, why, sizeof(why))) fprintf(stderr, "memories-pc: jump: %s\n", why);
        break;
    }
    case MENU_ITEM_RESTART: TitleJump_Confirm(); break;
    case MENU_ITEM_DECKS: Recorder_DeckSlots(); break; /* a recording holds it for its next safe point; a play ignores it */
    case ACT_RELOAD_SETTINGS:
        /* The file may hold other game settings than the ones the recording started with. A play keeps the
         * replay's (Settings_Load lays them over again). */
        if (Recorder_Recording()) Recorder_HostAction("Reload settings");
        Menu_LoadSettings();
        smooth_mark = Settings_GetStoredNamed(SETTINGS_MSAA_MARK, 0) ? smooth_mark : 0;
        Platform_ApplyDisplaySettings();
        break;
    case ACT_PAUSE:
        Platform_SetClockRate(Platform_ClockRate() == 0 ? Settings_Get(SET_SPEED) : 0);
        break;
    case ACT_FRAME_STEP: Platform_StepFrame(); break;
    case ACT_DUMP_FRAME: case ACT_DUMP_VRAM: {
        char path[640];
        snprintf(path, sizeof(path), "%s/%s.ppm", Crash_ReportDir, item->id == ACT_DUMP_VRAM ? "vram" : "frame");
        Memories_DumpFrame(path, item->id == ACT_DUMP_VRAM);
        break;
    }
    case CHECK_MUTE: Spu_SetMuted(!Spu_Muted()); break;
    case CHECK_HUD:
        Settings_Set(SET_SHOW_HUD, Settings_Get(SET_SHOW_HUD) ? 0 : 1);
        Settings_Save();
        break;
    case CHECK_HUD_FULL:
        Settings_Set(SET_SHOW_HUD, Settings_Get(SET_SHOW_HUD) == 2 ? 1 : 2);
        Settings_Save();
        break;
    case RADIO_STATE_SLOT: Platform_SetStateSlot(item->value); break;
    case RADIO_LANGUAGE: choose_language(item->value); break;
    case CHECK_TRACE: Log_Enable((LogChannel)item->value, !Log_Enabled((LogChannel)item->value)); break;
    default:
        if (item->setting == SET_INTERNAL_SCALE) { /* the player's choice from here on, also when it is the same */
            starting = 0;
            Settings_SetNewInstall(0);
        }
        if (item->setting == SET_INTERNAL_SCALE) smooth_afresh();
        if (item->setting == SET_MSAA) smooth_forget(); /* the player's from here on, also when it is the same */
        if (item->setting >= 0 && item->kind == ITEM_CHECK) {
            Settings_Set(item->setting, !Settings_GetPending(item->setting));
        } else if (item->setting >= 0 && item->kind == ITEM_RADIO) {
            Settings_Set(item->setting, item->value);
        }
        Settings_Save();
        if (item->id >= MENU_ITEM_SCALE_1 && item->id <= MENU_ITEM_VSYNC) {
            Platform_ApplyDisplaySettings();
        }
    }
    close_menu();
}

/* The next selectable row after `from` in `direction`, wrapping. */
static int step_item(int level, int from, int direction)
{
    const Menu *menu = level_menu(level);
    int i, index = from;
    for (i = 0; i < menu->count; i++) {
        index = (index + direction + menu->count) % menu->count;
        if (menu->items[index].kind != ITEM_SEPARATOR && !item_off(&menu->items[index])) {
            return index;
        }
    }
    return -1;
}

/* The Game list action an item does, or -1: its shortcut hint is that
 * action's keyboard binding (Game > Controls), or none while unbound. */
static int item_action(const Item *item)
{
    switch (item->id) {
    case ACT_EXIT: return CTRL_HOST_EXIT;
    case ACT_SAVE_STATE: return CTRL_HOST_SAVE_STATE;
    case ACT_LOAD_STATE: return CTRL_HOST_LOAD_STATE;
    case RADIO_STATE_SLOT: return CTRL_HOST_SLOT_1 + item->value - 1;
    case ACT_SCREENSHOT: return CTRL_HOST_SCREENSHOT;
    case MENU_ITEM_FULLSCREEN: return CTRL_HOST_FULLSCREEN;
    case CHECK_MUTE: return CTRL_HOST_MUTE;
    case MENU_ITEM_DECKS: return CTRL_HOST_DECK_SLOTS;
    case ACT_RECORD_REPLAY: return CTRL_HOST_RECORD_REPLAY;
    case CHECK_HUD: return CTRL_HOST_HUD;
    case ACT_PAUSE: return CTRL_HOST_PAUSE;
    case ACT_FRAME_STEP: return CTRL_HOST_FRAME_STEP;
    case ACT_EDIT_CARD: return CTRL_HOST_EDIT_CARD;
    default: return -1;
    }
}
/* Game > Card drops while a mod locks it ("limits": {"card_drops": n},
 * notes/card-drops.md): the row is off, its slider stands at the mod's
 * number and its label names the mod. The player's own value stays in the
 * settings, untouched, for when the mod is gone. The lock is read at
 * startup (tables.c), after the menu is made, so this is asked as the menu
 * is drawn and used. */
static int card_drops_lock;
static void update_card_drops_item(void)
{
    static char label[96];
    static Item *item;
    static int shown = -1;
    const char *id = NULL, *name = NULL;
    int i;
    card_drops_lock = Tables_CardDropsLock(&id);
    if (!item) {
        for (i = 0; i < menus[MENU_GAME].count && !item; i++)
            if (menus[MENU_GAME].items[i].setting == SET_CARD_DROPS) item = &menus[MENU_GAME].items[i];
        if (!item) return;
    }
    if (card_drops_lock == shown) return;
    shown = card_drops_lock;
    if (!card_drops_lock) {
        item->label = "Card drops";
        item->flags &= ~ITEM_DISABLED;
        return;
    }
    for (i = 0; i < Mods_Count() && !name; i++)
        if (id && !strcmp(Mods_Id(i), id)) name = Mods_Name(i);
    snprintf(label, sizeof(label), "Card drops (set by %.48s)", name ? name : id ? id : "a mod");
    item->label = label;
    item->flags |= ITEM_DISABLED;
}

/* What a slider shows: Card drops shows a mod's lock in place of the
 * player's own value. */
static int slider_value(const Item *item)
{
    if (item->setting == SET_CARD_DROPS && card_drops_lock) return card_drops_lock;
    return Settings_GetPending(item->setting);
}

static void update_shortcuts(void)
{
    static char labels[CTRL_HOST_COUNT][32];
    const ControlsProfile *kb = &ControlsRuntime_Config()->kb;
    for (int h = 0; h < CTRL_HOST_COUNT; h++) {
        snprintf(labels[h], sizeof(labels[h]), "%s",
                 kb->host[h][0].kind == CTRL_SRC_KEY ? Controls_SourceName(&kb->host[h][0]) : "");
        if (labels[h][0] >= 'a' && labels[h][0] <= 'z' && !labels[h][1]) labels[h][0] -= 'a' - 'A'; /* "M", as it was */
    }
    for (int m = 0; m < MENU_COUNT; m++)
        for (int i = 0; i < menus[m].count; i++) {
            int h = item_action(&menus[m].items[i]);
            if (h >= 0) menus[m].items[i].shortcut = labels[h][0] ? labels[h] : NULL;
        }
}

int Menu_Event(const MenuEvent *event, int *quit)
{
    update_shortcuts();
    update_card_drops_item();
    if (ready && notice.shown) {
        return notice_event(event, quit);
    }
    if (!ready || !visible) {
        return 0;
    }
    switch (event->type) {
    case MENU_EVENT_BUTTON_DOWN: {
        int px = event->x, py = event->y, bar = bar_item_at(px, py);
        LOG(LOG_MENU, "press b%d at %d,%d open=%d", event->button, px, py, open_menu);
        if (event->button < 1 || event->button > 3) {
            return 0;
        }
        /* While a menu is open the window belongs to it: nothing reaches the
         * pad, not even the wheel, which would otherwise step the game's
         * cursor and play its sound behind the menu. */
        if (py >= MENU_H && open_menu < 0) {
            return 0;
        }
        if (py < MENU_H) {
            if (event->button == 1) {
                if (bar >= 0 && bar != open_menu) {
                    close_menu();
                    open_menu = bar;
                } else {
                    close_menu();
                }
            }
        } else if (open_sub >= 0 && inside_drop(1, px, py)) {
            int index = item_at(1, px, py);
            if (event->button == 1 && !scroll_press(1, px, py) && index >= 0) press_row(1, index, px, quit);
        } else if (inside_drop(0, px, py)) {
            int index = item_at(0, px, py);
            if (event->button == 1 && !scroll_press(0, px, py) && index >= 0) press_row(0, index, px, quit);
        } else {
            close_menu(); /* a click outside an open menu only closes it */
        }
        consumed_press[event->button] = 1;
        return 1;
    }
    case MENU_EVENT_BUTTON_UP:
        if (event->button < 1 || event->button > 3 || !consumed_press[event->button]) {
            return 0;
        }
        consumed_press[event->button] = 0;
        if (grabbed && event->button == 1) {
            grabbed = 0;
            Settings_Save();
        }
        if (drag.active && event->button == 1) {
            int level = drag.level, index;
            drag.active = 0;
            if (!drag.dragged && open_menu >= 0 && (level == 0 || open_sub >= 0) &&
                (index = item_at(level, drag.x, drag.y)) >= 0)
                press_row(level, index, drag.x, quit);
        }
        return 1;
    case MENU_EVENT_WHEEL:
        if (open_menu >= 0 && *active_hot() >= 0) {
            int level = active_level(), index = *active_hot(), x, y, w, h, full, sx = 0, middle;
            const Item *item = &level_menu(level)->items[index];
            /* In a menu that scrolls, the wheel scrolls it unless the pointer
             * is on the slider itself (its row, right of the label): the lit
             * row is where the pointer last was, and a wheel meant to scroll
             * past it changed the setting. A menu that fits keeps the
             * wheel on a lit slider, as before. */
            drop_box(level, &x, &y, &w, &h, &full);
            if (full > h) slider_geometry(level, index, &sx, &middle);
            if (item->kind == ITEM_SLIDER && !item_off(item) &&
                (full <= h || (item_at(level, event->x, event->y) == index && event->x >= sx))) {
                set_slider(item, Settings_GetPending(item->setting) + slider_step(item) * event->wheel);
                Settings_Save();
                return 1;
            }
        }
        if (open_menu >= 0) {
            int level = open_sub >= 0 && inside_drop(1, event->x, event->y) ? 1 : 0, x, y, w, h, full;
            drop_box(level, &x, &y, &w, &h, &full);
            if (full > h) {
                scroll[level] -= event->wheel * ITEM_H;
                if (level == 0) close_submenu();
                drop_box(level, &x, &y, &w, &h, &full);
                return 1;
            }
        }
        return open_menu >= 0 || event->y < MENU_H;
    case MENU_EVENT_MOTION: {
        int px = event->x, py = event->y;
        int bar = bar_item_at(px, py), was_hot = hot_item, was_sub = hot_sub, was_open = open_sub;
        int was_bar = hover_bar, index;
        if (grabbed) {
            slider_from_pointer(grabbed - 1, grabbed == 2 ? hot_sub : hot_item, px);
            return 1;
        }
        if (drag.active) {
            int x, y, w, h, full;
            if (!drag.dragged && (py - drag.y > ITEM_H / 3 || drag.y - py > ITEM_H / 3)) drag.dragged = 1;
            if (drag.dragged) {
                scroll[drag.level] = drag.from - (py - drag.y);
                if (drag.level == 0) {
                    close_submenu();
                    hot_item = -1;
                }
                hot_sub = -1;
                drop_box(drag.level, &x, &y, &w, &h, &full);
                return 1;
            }
        }
        hover_bar = bar;
        if (open_menu >= 0) {
            if (bar >= 0 && bar != open_menu) {
                close_menu(); /* dragging along the bar opens the next menu */
                open_menu = bar;
                return 1;
            }
            if (open_sub >= 0 && inside_drop(1, px, py)) {
                hot_sub = item_at(1, px, py);
            } else if ((index = item_at(0, px, py)) >= 0) {
                hot_item = index;
                if (menus[open_menu].items[index].kind == ITEM_SUBMENU) open_submenu(index);
                else close_submenu();
            } else if (open_sub < 0) {
                hot_item = -1; /* with a submenu open its parent row stays lit */
            } else {
                hot_sub = -1;
            }
            return was_hot != hot_item || was_sub != hot_sub || was_open != open_sub || was_bar != hover_bar;
        }
        return was_bar != hover_bar;
    }
    case MENU_EVENT_LEAVE:
        if (hover_bar >= 0 && open_menu < 0) {
            hover_bar = -1;
            return 1;
        }
        return 0;
    case MENU_EVENT_KEY_DOWN:
        LOG(LOG_MENU, "key %d open=%d sub=%d hot=%d/%d", (int)event->key, open_menu, open_sub, hot_item, hot_sub);
        if (open_menu < 0) {
            if (event->key == MENU_KEY_F10) {
                open_menu = 0;
                hot_item = step_item(0, -1, 1);
                keep_shown(0, hot_item);
                return 1;
            }
            return 0;
        }
        switch (event->key) {
        case MENU_KEY_ESCAPE:
            if (open_sub >= 0) close_submenu();
            else close_menu();
            return 1;
        case MENU_KEY_LEFT: case MENU_KEY_RIGHT: {
            int level = active_level(), *hot = active_hot();
            const Item *item = *hot >= 0 ? &level_menu(level)->items[*hot] : NULL;
            if (item && item->kind == ITEM_SLIDER) {
                /* The pointer can rest on a slider that is off: the key
                 * does nothing there. */
                if (!item_off(item)) {
                    set_slider(item, Settings_GetPending(item->setting) + (event->key == MENU_KEY_RIGHT ? 1 : -1) * slider_step(item));
                    Settings_Save();
                }
            } else if (event->key == MENU_KEY_RIGHT && item && item->kind == ITEM_SUBMENU) {
                open_submenu(*hot);
                hot_sub = step_item(1, -1, 1);
                keep_shown(1, hot_sub);
            } else if (event->key == MENU_KEY_LEFT && open_sub >= 0) {
                close_submenu();
            } else {
                int next = (open_menu + (event->key == MENU_KEY_RIGHT ? 1 : MENU_COUNT - 1)) % MENU_COUNT;
                close_menu();
                open_menu = next;
                hot_item = step_item(0, -1, 1);
                keep_shown(0, hot_item);
            }
            return 1;
        }
        case MENU_KEY_UP:
            *active_hot() = step_item(active_level(), *active_hot() < 0 ? 0 : *active_hot(), -1);
            keep_shown(active_level(), *active_hot());
            return 1;
        case MENU_KEY_DOWN:
            *active_hot() = step_item(active_level(), *active_hot(), 1);
            keep_shown(active_level(), *active_hot());
            return 1;
        case MENU_KEY_ENTER: {
            int level = active_level(), *hot = active_hot();
            const Item *item = *hot >= 0 ? &level_menu(level)->items[*hot] : NULL;
            if (item && item->kind == ITEM_SUBMENU) {
                open_submenu(*hot);
                hot_sub = step_item(1, -1, 1);
                keep_shown(1, hot_sub);
            } else if (item && item->kind != ITEM_SLIDER) {
                activate(item, quit);
            }
            return 1;
        }
        default: return 1; /* the open menu swallows other keys */
        }
    case MENU_EVENT_KEY_UP:
        return open_menu >= 0;
    default:
        return 0;
    }
}
