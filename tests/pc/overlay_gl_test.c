/* The mods' overlays by each of the GPU's ways (overlay_gl.h): the fixed
 * pipeline, the core profile (macOS's) and, with an argument, OpenGL ES 3
 * have to give the same picture of the same calls, and the last two must
 * leave nothing of theirs bound: SDL's renderer draws in the same context.
 * tools/pc/test_overlay_gl.py builds and runs it, on SDL's offscreen driver. */
#include "pc/render/overlay_gl.h"
#include "pc/mods/mods.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 320, H = 240, BALL = 32, OFF = 2 };
static const char *const names[] = {"compatibility", "core", "ES"};
static uint32_t ball[BALL * BALL], live[4];
static uint8_t shots[3][3][W * H * 4];
static int failures;

static void fail(int profile, const char *what)
{
    fprintf(stderr, "overlay_gl_test: %s: %s\n", names[profile], what);
    failures++;
}

static int bound(GLenum what)
{
    GLint value = 0;
    glGetIntegerv(what, &value);
    return value;
}

static void left_behind(int profile, const char *after)
{
    static const struct { GLenum what; int want; const char *name; } states[] = {
        {GL_CURRENT_PROGRAM, 0, "a program"}, {GL_VERTEX_ARRAY_BINDING, 0, "a vertex array"},
        {GL_ARRAY_BUFFER_BINDING, 0, "a buffer"}, {GL_ACTIVE_TEXTURE, GL_TEXTURE0, "another texture unit"},
        {GL_FRAMEBUFFER_BINDING, 0, "a framebuffer"}, {GL_TEXTURE_BINDING_2D, 0, "a texture"}};
    char text[128];
    if (profile == OVERLAY_GL_COMPATIBILITY) return;
    for (unsigned i = 0; i < SDL_arraysize(states); i++) {
        if (bound(states[i].what) == states[i].want) continue;
        snprintf(text, sizeof(text), "%s was left by %s", states[i].name, after);
        fail(profile, text);
    }
    if (glIsEnabled(GL_SCISSOR_TEST)) fail(profile, "the scissor test was left on");
}

/* A pass, drawn over a grey window, and what it gave. */
static void shoot(int profile, const ModsOverlaySink *sink, int turn)
{
    static const int all[4] = {0, 0, W, H}, corner[4] = {200, 20, 260, 70};
    sink->begin();
    sink->fill(all, 0, 0, W / 2, H, 0x000040, 96);
    sink->fill(all, W / 4, 0, W / 2, H / 2, 0xFF8000, 128);
    sink->image(all, ball, BALL, BALL, 1, 10, 10, 100, 100, 255);
    sink->image(all, ball, BALL, BALL, 1, 120, 10, BALL, BALL, 100); /* the same picture: one draw with the last */
    sink->fill(corner, 0, 0, W, H, 0x20C040, 180);
    sink->image(corner, ball, BALL, BALL, 1, 220, 40, 64, 64, 255);
    sink->image(all, live, 2, 2, 100 + (uint32_t)turn, 20, 130, 80, 80, 200);
    {   /* one buffer, painted again between two calls: each has what it was then */
        static uint32_t buffer[4];
        for (int i = 0; i < 4; i++) buffer[i] = 0xFFC02010u;
        sink->image(all, buffer, 2, 2, 7, 150, 150, 20, 20, 255);
        for (int i = 0; i < 4; i++) buffer[i] = 0xFF10C020u;
        sink->image(all, buffer, 2, 2, 8, 180, 150, 20, 20, 255);
        memset(buffer, 0, sizeof(buffer));
    }
    sink->fill(all, W - 30, H - 30, 90, 90, 0xFF00FF, 60);
    sink->fill(all, 5, 5, 50, 50, 0xFFFFFF, 0); /* not there */
    sink->end();
    left_behind(profile, "the pass");
    if (!OverlayGl_Any() || OverlayGl_Refused()) fail(profile, "nothing to draw, or a picture refused");
    glViewport(0, 0, W, H);
    glClearColor(0.5f, 0.5f, 0.5f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (profile == OVERLAY_GL_COMPATIBILITY) {
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, W, H, 0, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
    }
    OverlayGl_Draw(W, H, W, H);
    left_behind(profile, "the drawing");
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, shots[profile][turn]);
    if (glGetError() != GL_NO_ERROR) fail(profile, "an OpenGL error");
    for (int i = 0; i < 2; i++) {
        static const uint8_t want[2][3] = {{0xC0, 0x20, 0x10}, {0x10, 0xC0, 0x20}};
        if (memcmp(shots[profile][turn] + ((H - 1 - 160) * W + 160 + 30 * i) * 4, want[i], 3))
            fail(profile, "a buffer painted again between two calls shows the wrong pixels");
    }
}

static int run(int profile)
{
    static const int masks[] = {SDL_GL_CONTEXT_PROFILE_COMPATIBILITY, SDL_GL_CONTEXT_PROFILE_CORE, SDL_GL_CONTEXT_PROFILE_ES};
    static const int versions[][2] = {{2, 1}, {3, 2}, {3, 0}};
    const ModsOverlaySink *sink;
    SDL_Window *window;
    SDL_GLContext context;
    SDL_GL_ResetAttributes();
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, versions[profile][0]);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, versions[profile][1]);
    if (profile != OVERLAY_GL_COMPATIBILITY) SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, masks[profile]);
    if (profile == OVERLAY_GL_CORE) SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    window = SDL_CreateWindow("overlay_gl_test", W, H, SDL_WINDOW_OPENGL);
    context = window ? SDL_GL_CreateContext(window) : NULL;
    if (!context) {
        fail(profile, SDL_GetError());
        if (window) SDL_DestroyWindow(window);
        return 0;
    }
    printf("%s: %s\n", names[profile], (const char *)glGetString(GL_VERSION));
    if (!(sink = OverlayGl_SinkIn(profile))) {
        fail(profile, "refused");
    } else {
        left_behind(profile, "the start");
        if (OverlayGl_Any()) fail(profile, "the sample's quads are still there");
        for (int turn = 0; turn < 3; turn++) { /* the second with new pixels in one buffer, the third with one let go of */
            for (int i = 0; i < 4; i++) live[i] = 0xFF000000u | (uint32_t)((turn + 1) * 0x102030 * (i + 1));
            if (turn == 2) sink->forget(ball);
            shoot(profile, sink, turn);
        }
    }
    if (sink && OverlayGl_Sink() != sink) fail(profile, "the sink in use is not told");
    OverlayGl_Stop();
    if (glGetError() != GL_NO_ERROR) fail(profile, "an OpenGL error at the end");
    if (OverlayGl_Sink()) fail(profile, "a sink left after the end");
    if (OverlayGl_Any()) fail(profile, "quads left after the context");
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    return sink != NULL;
}

int main(int argc, char **argv)
{
    int ran[3], profiles = argc > 1 && !strcmp(argv[1], "gles") ? 3 : 2;
    for (int y = 0; y < BALL; y++) {
        for (int x = 0; x < BALL; x++) {
            int far_off = (2 * x - 31) * (2 * x - 31) + (2 * y - 31) * (2 * y - 31), alpha = 1000 - far_off;
            alpha = alpha < 0 ? 0 : alpha > 255 ? 255 : alpha;
            ball[y * BALL + x] = (uint32_t)alpha << 24 | (uint32_t)(x * 8) << 16 | 40u << 8 | (uint32_t)(y * 8);
        }
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "overlay_gl_test: %s\n", SDL_GetError());
        return 1;
    }
    for (int profile = 0; profile < profiles; profile++) ran[profile] = run(profile);
    for (int profile = 1; profile < profiles; profile++) {
        if (!ran[0] || !ran[profile]) continue;
        for (int turn = 0; turn < 3; turn++) {
            int most = 0, past = 0;
            for (int i = 0; i < W * H * 4; i++) {
                int apart = abs(shots[0][turn][i] - shots[profile][turn][i]);
                if (apart > most) most = apart;
                past += apart > OFF;
            }
            printf("%s, pass %d: at most %d off the fixed pipeline's\n", names[profile], turn, most);
            if (past) fail(profile, "another picture than the fixed pipeline's");
        }
    }
    if (ran[0] && !memcmp(shots[0][0], shots[0][1], sizeof(shots[0][0]))) fail(0, "the new pixels do not show");
    SDL_Quit();
    puts(failures ? "overlay_gl_test: FAILED" : "overlay_gl_test: ok");
    return failures != 0;
}
