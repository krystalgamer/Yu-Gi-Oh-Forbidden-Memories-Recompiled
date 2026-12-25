#ifndef MEMORIES_PC_EDITOR_WINDOW_H
#define MEMORIES_PC_EDITOR_WINDOW_H
/* The in-game editor (Game > Editor...; notes/in-game-editor.md): a panel
 * (panel.h) whose screens are the program's own Lua scripts, editor/main.lua
 * and the files it includes. Opening it starts them afresh in a state of
 * their own and closing it ends that state, so a script changed on the disk
 * is the one the next opening runs.
 *
 * The scripts get what a script mod gets (`yfm`, lua_yfm.h) and `yfm.ui`
 * (editor_ui.c), which a mod never does. A script's error shows on the panel
 * in place of its screen, with a way out: it never takes the game down.
 * Main thread only; the interface is the Mods window's (mods_window.h). */
#include "menu.h"

void EditorWindow_Init(void);
/* Ends the scripts' state (the panel closed). */
void EditorWindow_Close(void);
void EditorWindow_Resize(int width, int height);
void EditorWindow_Draw(MenuCanvas *canvas);
/* Returns 1 to close the panel. */
int EditorWindow_Event(const MenuEvent *event);
/* Whether the last event or drag changed what is shown. */
int EditorWindow_Redraws(void);
/* A press at x, y follows the finger (a scrollbar); a finger that went down
 * at x, y moved dy pixels; a field takes typing. */
int EditorWindow_Grabs(int x, int y);
void EditorWindow_Drag(int x, int y, int dy);
int EditorWindow_TextFocus(void);
/* The field with the focus, as a number (0: none), so one field is told from another. */
int EditorWindow_TextField(void);
/* The system took the on-screen keyboard away while we showed it: the editor's event of
 * it ({type = "keyboard", shown = false}), which leaves the focused field as one Escape
 * does (the picker stays open, its search's text kept). 1 when the editor changed. */
int EditorWindow_KeyboardHidden(void);
/* 1 to close now, 0 when the scripts ask about unsaved changes first. */
int EditorWindow_RequestClose(void);
/* The system's file chooser for a picture (yfm.ui.choose_picture, editor_ui.h),
 * as the Mods window's pickers (mods_window.h): `pick` opens it for a PNG and
 * returns at once (0, or -1 with why); `picked`, asked once per
 * EditorWindow_Tick, is 0 while it is open, 1 with the file's path, -1 when
 * none was chosen, -2 on a failure (why); `fetch` copies that file into the
 * mod's folder as the pictures named by `stem` ("card-058", or "new-<key>"
 * for a card a mod adds), giving its name inside the mod (1, or 0 with
 * why); `drop` takes back a picture copied this run, by the mod's folder and
 * its name inside it (1 removed, 0 not, nothing touched else). NULL for any
 * of them: no chooser, no fetch, or no drop.
 * Main thread only; the chooser may answer on another thread. */
void EditorWindow_SetPicturePicker(int (*pick)(char *why, size_t why_size),
                                   int (*picked)(char *path, size_t size, char *why, size_t why_size),
                                   int (*fetch)(const char *mod_directory, const char *stem, const char *path,
                                                char *relative, size_t relative_size, char *why, size_t why_size),
                                   int (*drop)(const char *mod_directory, const char *relative));
/* Once per pump while the panel shows: an awaited choice's answer is given to
 * the scripts as an "event" {type = "picture", card = n or key, path = "images/..."}
 * or {type = "picture", card = n or key, why = "..."} (none chosen: nothing,
 * card as choose_picture was given it); an
 * answer that comes after the editor closed, or with another mod open, is
 * dropped without fetching. 1 when the panel must be drawn again. */
int EditorWindow_Tick(void);
#endif
