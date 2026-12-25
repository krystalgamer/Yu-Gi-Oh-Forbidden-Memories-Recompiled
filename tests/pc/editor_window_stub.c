/* The in-game editor for tests that link panel.c without the game and its scripts: it shows nothing. */
#include "pc/platform/editor_window.h"

void EditorWindow_Init(void) {}
void EditorWindow_Close(void) {}
void EditorWindow_Resize(int width, int height) { (void)width, (void)height; }
void EditorWindow_Draw(MenuCanvas *canvas) { (void)canvas; }
int EditorWindow_Event(const MenuEvent *event) { return (void)event, 0; }
int EditorWindow_Redraws(void) { return 0; }
int EditorWindow_Grabs(int x, int y) { return (void)x, (void)y, 0; }
void EditorWindow_Drag(int x, int y, int dy) { (void)x, (void)y, (void)dy; }
int EditorWindow_TextFocus(void) { return 0; }
int EditorWindow_TextField(void) { return 0; }
int EditorWindow_KeyboardHidden(void) { return 0; }
int EditorWindow_RequestClose(void) { return 1; }
void EditorWindow_SetPicturePicker(int (*pick)(char *, size_t), int (*picked)(char *, size_t, char *, size_t),
                                   int (*fetch)(const char *, const char *, const char *, char *, size_t, char *,
                                                size_t),
                                   int (*drop)(const char *, const char *))
{
    (void)pick;
    (void)picked;
    (void)fetch;
    (void)drop;
}
int EditorWindow_Tick(void) { return 0; }
