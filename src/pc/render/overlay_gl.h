/* The mods' overlays drawn by the GPU: their pictures kept as textures,
 * their calls kept as quads, drawn over the game's picture every frame. On
 * the CPU the same calls are blended into a canvas the window's size and
 * sent to a texture, which takes longer the larger the window is and the
 * more of it a call changes; here a fade over the whole window costs one
 * quad. Desktop OpenGL's fixed pipeline on Linux and Windows; a small
 * program where there is none, in macOS's core profile and in OpenGL ES 3
 * (Android, and MEMORIES_GLES=1 on a desktop). Where neither can be had
 * the sink is NULL and the canvas draws them. */
#ifndef PC_RENDER_OVERLAY_GL_H
#define PC_RENDER_OVERLAY_GL_H

#include <stddef.h>

struct ModsOverlaySink;
enum { OVERLAY_GL_COMPATIBILITY, OVERLAY_GL_CORE, OVERLAY_GL_ES };
/* With a context of that profile current; NULL where it cannot be used.
 * CORE and ES make the program here, before anything is shown, and draw a
 * sample with it that has to come out right. Nothing of theirs stays bound,
 * nor after `end` or OverlayGl_Draw: in ES, SDL's renderer draws the window
 * in the same context. The sink calls OpenGL only in its `begin`, `image`
 * and `end`. */
const struct ModsOverlaySink *OverlayGl_SinkIn(int profile);
/* The one in use, or NULL: a name and a type that released SDKs lent to mods. */
const struct ModsOverlaySink *OverlayGl_Sink(void);
/* Whether a picture since then could not be a texture (too large, or no
 * memory for it): its quad is missing, so the canvas has to draw instead. */
int OverlayGl_Refused(void);
/* Whether the last pass left anything to draw. */
int OverlayGl_Any(void);
/* The quads, over what the window holds, in the projection it is drawn in
 * (win_w x win_h, y down), `output` pixels wide and high. In the fixed
 * pipeline blending is left on with the premultiplied function and the
 * color white; elsewhere blending is left on and no program bound. */
void OverlayGl_Draw(int win_w, int win_h, int output_w, int output_h);
/* What the last OverlayGl_Draw drew, how many times over that covers the
 * window (in hundredths: every frame blends all of it, where the canvas is
 * blended once however much went into it), and what the pictures kept take. */
void OverlayGl_ReadStats(int *quads, int *draws, int *covered, size_t *bytes);
/* The same deleted, in their context, for the canvas to go on without them. */
void OverlayGl_Stop(void);
/* The program, the textures and the quads forgotten, their context gone. */
void OverlayGl_Lost(void);

#endif
