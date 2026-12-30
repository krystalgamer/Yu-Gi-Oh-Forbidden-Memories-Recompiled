#ifndef MEMORIES_PC_SETTINGS_H
#define MEMORIES_PC_SETTINGS_H

#include <stddef.h>

/* The port's stored settings (settings.txt in the user directory, see
 * paths.h; MEMORIES_SETTINGS names another file). Every key has a default, a
 * range and an environment override MEMORIES_<KEY IN UPPER CASE> (legacy
 * names are also honoured). Settings are never part of save states.
 *
 * Code mods are built against these numbers (Settings_Get(SET_PGXP)), so an
 * id keeps its number from release to release: a new one goes at the end,
 * before SET_COUNT, and one no longer used stays, retired, with no key
 * (Settings_Key is NULL, Settings_Get 0). tools/pc/check_mod_abi.py fails
 * the build otherwise. */
typedef enum {
    SET_MASTER_VOLUME,
    SET_MUSIC_VOLUME,
    SET_SFX_VOLUME,
    SET_STREAM_VOLUME,
    SET_SCALE,
    SET_FULLSCREEN,
    SET_BORDERLESS,
    SET_SCALING,
    SET_ASPECT,
    SET_FILTER,
    SET_VSYNC,
    SET_SPEED,
    SET_FPS,
    SET_SHOW_MENU_FULLSCREEN,
    SET_PAUSE_ON_FOCUS_LOSS,
    SET_MUTE_ON_FOCUS_LOSS,
    SET_HIDE_CURSOR,
    SET_SHOW_HUD,
    SET_MENU_SCALE,
    SET_WINDOW_X,
    SET_WINDOW_Y,
    SET_AUDIO_INTERPOLATION,
    SET_INTERNAL_SCALE,
    SET_RETURN_AFTER_CREDITS,   /* retired: no key, always 0 */
    SET_DECK_SLOTS,
    SET_BRIGHTNESS,
    SET_CONTRAST,
    SET_SATURATION,
    SET_GAMMA,
    SET_CRT,
    SET_FLASH,
    SET_XBR,
    SET_HD_TEXT,
    SET_FUSION_HELPER,
    SET_MSAA,
    SET_HD_HUD,                 /* retired: part of SET_HD_TEXT */
    SET_OPPONENT_NAME,
    SET_PGXP,
    SET_CARD_DROPS,
    /* Everything up to here is where release v0.1.2 had it. */
    SET_FREE_DUEL_PROGRESS,
    SET_UPDATE_CHECK,
    SET_UPDATE_PRERELEASES,
    SET_RANK_METER,
    SET_REWIND,                 /* retired: rewind was removed */
    SET_LIBRARY_ALL_CARDS,
    SET_CHEAT_LIFE_POINTS,
    SET_CHEAT_SHOW_HAND,
    SET_CHEAT_FREE_SPENDING,
    SET_CARD_PASSWORDS,
    SET_JP_BUTTONS,
    SET_CARD_BROWSE,
    SET_LANGUAGE,
    SET_CONFIRM_QUIT,
    SET_TOUCH_PAD,
    SET_CRASH_REPORT_OFFER,
    SET_SCREEN_ROTATION,
    SET_HD_FAST,
    SET_TOUCH_OPACITY,
    SET_TOUCH_STYLE,
    SET_DUEL_HUD_EDGES,         /* widescreen: the duel's life-point panel and FIELD box at the picture's edges */
    SET_LIBRARY_FOLD_VARIANTS,  /* the Library shows a card and its variants as one entry */
    SET_BUILD_DECK_FOLD_VARIANTS,  /* the Build Deck's chest does too */
    SET_AUDIO_REVERB,           /* the SPU's reverb (src/pc/audio/spu_reverb.h) */
    SET_SKIP_INTRO,             /* the intro movie is not played (title_screen.c) */
    SET_CAMPAIGN_DUEL_MUSIC,    /* a Free Duel plays the opponent's campaign song (free_duel/campaign_music.h) */
    SET_CARD_CLICK_EDIT,        /* a click on the big card opens the editor on it (cards_on_screen.h) */
    SET_CARD_PRECISE,           /* the big card (inspect, Mulligan, mods) is drawn at exact sub-pixel places */
    SET_GPU_MODELS,             /* 3D models drawn by the GPU (render/gpu_model.h) */
    SET_ORIGINAL_LOOK,          /* the console's resolution and drawing, over the player's (Settings_LookHolds) */
    SET_COUNT
} SettingId;

void Settings_Load(void);
#ifndef MEMORIES_MOD
/* The first thing main does. A new install (the user directory has nothing that a start of the game leaves: no
 * settings.txt, reports/, cache/ and the like; a memory card or a mod put there by hand is none) gets a settings.txt of
 * its own, Internal 2x, Precise geometry at Textures and positions (Off on macOS) and "new_install=1", before anything
 * else is written there. An older one keeps what it had: a file without internal_scale, or no file beside its other
 * files, is 1x, and without pgxp Off. Nothing is made for a headless game or one whose settings file is named
 * (MEMORIES_SETTINGS).
 * Settings_NewInstall: that mark, 0 once it is gone; Settings_SetNewInstall changes it, for the next save (0 takes it
 * away). What its values mean is menu.c's, Menu_FirstPicture.
 * Settings_StartAt: what an install starts at instead, where 2x cannot be had: the player's value, as if it had
 * been the file's (a variable's and the console look's stay over it). No observer is told.
 * On Android a new install also has 4x anti-aliasing and SETTINGS_MSAA_MARK=1, which stays while that is the game's own
 * choice and not yet proved, over as many runs as it takes (2 while a run draws with it); SETTINGS_MSAA_GOOD is how far the
 * proof got (picture_guard.h). Both are named keys, menu.c's to read and write.
 * Settings_Stored: the player's value, whatever a variable, a replay or the console look has over it. */
#define SETTINGS_MSAA_NEW_INSTALL 4
#define SETTINGS_MSAA_MARK "new_install_msaa"
#define SETTINGS_MSAA_GOOD "new_install_msaa_good"
void Settings_FirstStart(void);
int Settings_NewInstall(void);
void Settings_SetNewInstall(int mark);
void Settings_StartAt(SettingId id, int value);
int Settings_Stored(SettingId id);
#endif
/* Returns nonzero after settings were successfully written. */
int Settings_Save(void);
/* Why the last save failed, "Could not save settings to <path>: <reason>."
 * (paths.h, Paths_WriteError), or "" once one has succeeded. */
const char *Settings_LastError(void);
/* That text the first time it is asked for after saves began failing, or
 * failing for another reason; NULL otherwise. Whoever tells the player takes
 * it (a notice, menu.c; the Mods window's status, manager.c), so a failure
 * is told once and not on every save a moved window makes. */
const char *Settings_TakeNewError(void);
int Settings_Get(SettingId id);
int Settings_Default(SettingId id);
void Settings_Set(SettingId id, int value);
const char *Settings_Key(SettingId id);
/* The id a key (or a legacy key) names, -1 when no setting has it. */
int Settings_IdForKey(const char *key);

/* A replay's settings (notes/replays.md, Playing). A replay plays with the settings it was recorded with and
 * never with the viewer's, and never writes the viewer's: the replay's value is laid over the setting, and
 * is never saved.
 *
 * Settings_InReplay: whether a replay carries the setting, 1 for the game's (what the guest computes or
 * reads: card drops, deck slots, cheats, ...) and the picture's (aspect, HD text, the duel HUD at the edges:
 * what is in guest RAM or VRAM), 0 for the host's (window, sound, the GL picture, speed), which stay the
 * viewer's.
 *
 * Settings_Override: Settings_Get gives `value` from now on. It stays over a Settings_Load (Game > Reload
 * settings), and may be registered before the first one (the replay is read before the settings are:
 * Recorder_Prepare). Settings_Set on it changes the player's value only (what Settings_Save writes, and what
 * the setting goes back to), never what Settings_Get says. It also beats an environment variable
 * (MEMORIES_<KEY>), with a line on stderr. Only the port sets these: mods cannot (build_config.py).
 *
 * Settings_DropOverrides: the replay is over (a host action ended it, or the end came) and the game goes on
 * in this process: every setting is the player's again, as they would be without the replay, and the
 * observers are told of each that changed. Returns how many there were. */
int Settings_InReplay(SettingId id);
int Settings_Overridden(SettingId id);
#ifndef MEMORIES_MOD /* the port's alone: a mod may not hold the viewer's game to a value (tools/pc/build_config.py) */
void Settings_Override(SettingId id, int value);
int Settings_DropOverrides(void);
/* A recording holds a change of a game or picture setting until its next safe point (recorder.c, notes/replays.md,
 * "Host actions"), so that the recording and the play change it at the same place: Settings_Hold registers who may
 * hold, and Settings_Set asks it, after the clamp and the save's copy (what Settings_Save writes is the player's
 * choice at once) and before the value or the observers change. 1: held, the caller applies it later with
 * Settings_SetNow; 0: applied as ever. Never asked for an overridden setting (a play's). One at a time, set once.
 * Settings_SetNow is Settings_Set without the question. The game's thread only. */
void Settings_Hold(int (*hold)(SettingId id, int value));
void Settings_SetNow(SettingId id, int value);
/* What a menu shows and steps from: the change a hold keeps back while one waits (the row ticks at once, a second click
 * asks to undo it, two slider presses are two steps), else Settings_Get. */
int Settings_GetPending(SettingId id);
/* Video > Original console look (SET_ORIGINAL_LOOK): while it is on, Settings_Get gives the console's value of the
 * settings it holds (internal_scale 1; gpu_models, msaa, xbr, hd_text and pgxp 0). The player's own stay stored, a
 * Settings_Set on one of them changes only those, and they are back when it is turned off. A replay's value stays over
 * it, and so does a variable's: a setting whose MEMORIES_<KEY> was set at the load is left alone until the next load.
 * 1: the switch is on and `id` has its value from it. */
int Settings_LookHolds(SettingId id);
#endif
/* Every fixed setting that has a key as "key=value" words, one space apart, in
 * id order: what a crash report's `settings` fact and a replay's `F settings:`
 * line say. Like snprintf: the length the whole line needs (without its NUL),
 * at most size - 1 bytes written and the NUL always when size is not 0. A
 * caller that must not cut it asks Settings_Line(NULL, 0) first and makes
 * the buffer that long, one more. */
size_t Settings_Line(char *out, size_t size);
int Settings_Min(SettingId id);
int Settings_Max(SettingId id);
void Settings_Observe(void (*changed)(SettingId id, int value));

/* Keys outside the fixed list, kept in the same file and written back
 * unchanged if nothing claims them: whether a mod is applied (`mod.<id>`)
 * and a mod's own settings (`mod.<id>.<key>`). Unlike the fixed settings
 * these have no range, so a mod validates its own values. */
int Settings_GetNamed(const char *key, int fallback);
void Settings_SetNamed(const char *key, int value);
/* The key gone, as if it had never been set: Settings_GetNamed gives its
 * fallback again, and the next save leaves it out. */
void Settings_RemoveNamed(const char *key);

/* What the game sees: a replay's values (Settings_OverrideNamed) and the player's own, but not the player's
 * under a prefix a replay holds (Settings_OverrideNamedPrefix). Mods_Signature reads it, so that a replay's
 * start state is checked against the mods and options it was made with. */
void Settings_VisitNamed(void (*visit)(const char *, int, void *), void *context);

/* A replay's mod settings (notes/replays.md, Mods). The mod set and options a replay was recorded with are laid
 * over the player's own, as Settings_Override does for the fixed settings, and are never saved:
 *
 *  - Settings_OverrideNamed: Settings_GetNamed gives `value` for `key` (`mod.<id>`, `mod.<id>.order`,
 *    `mod.<id>.<key>`) from now on. May be registered before the first Settings_Load.
 *  - Settings_OverrideNamedPrefix: the player's own values under `prefix` ("mod.<id>.") are not seen: a key the
 *    replay does not have reads as not set. That is what keeps an option of the viewer's out of the play.
 *  - Settings_SetNamed and Settings_RemoveNamed on a key under a prefix, or that has a value of the replay's,
 *    change the replay's alone: a mod's set_setting during a play goes nowhere.
 *  - Settings_Save writes the player's own, as ever. The Stored functions are what the files that keep the
 *    player's mod settings aside (modpacks) and write a profile see and set: never the replay's.
 *
 * Nothing releases them: the process that played a replay keeps the mods the replay turned on until it ends
 * (recorder.h, "When a replay stops"). Only the port sets these: mods cannot (build_config.py). */
#ifndef MEMORIES_MOD
int Settings_OverrideNamed(const char *key, int value);   /* 1 kept, 0 not (a bad key, or the overlay is full) */
void Settings_OverrideNamedPrefix(const char *prefix);
int Settings_NamedOverridden(void);
int Settings_GetStoredNamed(const char *key, int fallback);
void Settings_SetStoredNamed(const char *key, int value);
void Settings_RemoveStoredNamed(const char *key);
void Settings_VisitStoredNamed(void (*visit)(const char *, int, void *), void *context);
#endif

#endif
