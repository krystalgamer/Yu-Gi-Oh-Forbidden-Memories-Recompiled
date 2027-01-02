/* overlay_gl.h. A picture is kept by its address, size and hash, as the
 * canvas keeps its stretches, and sampled the way they are: linear between
 * texels, the color weighted by alpha (the texture is premultiplied, so the
 * clear texels at a picture's edge bring no color in). The quads are made
 * as the mods' calls come, while their pixels are what they were, and drawn
 * from then on without looking at them. */
#include "overlay_gl.h"
#include "pc/compat/fs.h"
#include "pc/mods/mods.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* macOS's core profile and Android's OpenGL ES have no glBegin. */
#if !defined(__APPLE__) && !defined(__ANDROID__) && !defined(SDL_PLATFORM_ANDROID)
#define FIXED_PIPELINE 1
#else
#define FIXED_PIPELINE 0
#endif

/* The textures past this many bytes go, the least lately drawn first: half
 * as many in ES, whose video memory is the phone's own. */
#define TEXTURE_BYTES ((profile == OVERLAY_GL_ES ? 96u : 192u) * 1024u * 1024u)
#define BUCKETS 1024u

typedef struct Texture {
    struct Texture *next;
    const uint32_t *pixels;
    int w, h;
    uint32_t hash;
    GLuint name;
    unsigned used; /* the pass that last drew it */
} Texture;

typedef struct {
    GLuint texture;
    int x, y, w, h;
    float color[4]; /* premultiplied */
    int clip[4];
} Quad;

#define FUNCTIONS(X) \
    X(PFNGLCREATESHADERPROC, CreateShader) \
    X(PFNGLSHADERSOURCEPROC, ShaderSource) \
    X(PFNGLCOMPILESHADERPROC, CompileShader) \
    X(PFNGLGETSHADERIVPROC, GetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog) \
    X(PFNGLDELETESHADERPROC, DeleteShader) \
    X(PFNGLCREATEPROGRAMPROC, CreateProgram) \
    X(PFNGLDELETEPROGRAMPROC, DeleteProgram) \
    X(PFNGLATTACHSHADERPROC, AttachShader) \
    X(PFNGLBINDATTRIBLOCATIONPROC, BindAttribLocation) \
    X(PFNGLLINKPROGRAMPROC, LinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, GetProgramiv) \
    X(PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog) \
    X(PFNGLUSEPROGRAMPROC, UseProgram) \
    X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation) \
    X(PFNGLUNIFORM1IPROC, Uniform1i) \
    X(PFNGLUNIFORM2FPROC, Uniform2f) \
    X(PFNGLGENVERTEXARRAYSPROC, GenVertexArrays) \
    X(PFNGLBINDVERTEXARRAYPROC, BindVertexArray) \
    X(PFNGLDELETEVERTEXARRAYSPROC, DeleteVertexArrays) \
    X(PFNGLGENBUFFERSPROC, GenBuffers) \
    X(PFNGLBINDBUFFERPROC, BindBuffer) \
    X(PFNGLBUFFERDATAPROC, BufferData) \
    X(PFNGLDELETEBUFFERSPROC, DeleteBuffers) \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray) \
    X(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer) \
    X(PFNGLACTIVETEXTUREPROC, ActiveTexture) \
    X(PFNGLBLENDEQUATIONPROC, BlendEquation) \
    X(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers) \
    X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus) \
    X(PFNGLDELETEFRAMEBUFFERSPROC, DeleteFramebuffers)
#define DECLARE(type, name) static type og_##name;
FUNCTIONS(DECLARE)
#undef DECLARE

typedef struct { float x, y, s, t, color[4]; } Vertex;
enum { CORNERS = 6 }; /* a quad's, as two triangles */

static int profile;
static int refused;
static GLuint program, vertex_array, vertex_buffer;
static GLint u_window;
static Vertex *vertices;
static int vertex_room;
static int vertices_stale; /* the buffer is not the quads' */

static Texture *buckets[BUCKETS];
static size_t texture_bytes;
static unsigned pass;
static GLuint white;
static Quad *quads;
static int quad_count, quad_room;
/* Textures let go of: when the quads that may name them have been replaced
 * the last of them are kept for a picture of the same size (text that is
 * another every frame), the others deleted. */
typedef struct { GLuint name; int w, h; } Spare;
#define SPARES 32
#define SPARE_BYTES (4 * 1024 * 1024)
static Spare spares[SPARES];
static int spare_count;
static Spare *dead;
static int dead_count, dead_room;
static uint32_t *upload;
static size_t upload_room;

static Texture **bucket_of(const uint32_t *pixels)
{
    return &buckets[((uint32_t)((uintptr_t)pixels >> 4) * 2654435761u) >> 22];
}

static void bury(const Texture *texture)
{
    if (dead_count == dead_room) {
        int room = dead_room ? dead_room * 2 : 64;
        Spare *more = realloc(dead, (size_t)room * sizeof(*more));
        if (!more) return; /* a texture left over; nothing shown is wrong */
        dead = more;
        dead_room = room;
    }
    dead[dead_count].name = texture->name;
    dead[dead_count].w = texture->w;
    dead[dead_count++].h = texture->h;
}

/* A new pass: no quad names the dead any more. */
static void spare_dead(void)
{
    int bytes = 0, kept = 0;
    Spare keep[SPARES];
    for (int from = 0; from < 2; from++) { /* the latest first, then those there were */
        for (int i = (from ? spare_count : dead_count) - 1; i >= 0; i--) {
            const Spare *one = from ? &spares[i] : &dead[i];
            if (kept < SPARES && one->w <= 1024 && one->h <= 1024 && bytes + one->w * one->h * 4 <= SPARE_BYTES) {
                bytes += one->w * one->h * 4;
                keep[kept++] = *one;
            } else {
                glDeleteTextures(1, &one->name);
            }
        }
    }
    dead_count = spare_count = 0;
    while (kept) spares[spare_count++] = keep[--kept]; /* the latest last */
}

static GLuint spare_take(int w, int h)
{
    for (int i = spare_count - 1; i >= 0; i--) {
        GLuint name = spares[i].name;
        if (spares[i].w != w || spares[i].h != h) continue;
        memmove(&spares[i], &spares[i + 1], (size_t)(--spare_count - i) * sizeof(spares[0]));
        return name;
    }
    return 0;
}

static void texture_drop(Texture **at)
{
    Texture *texture = *at;
    *at = texture->next;
    texture_bytes -= (size_t)texture->w * (size_t)texture->h * 4;
    bury(texture);
    free(texture);
}

/* ES 3.0 takes no BGRA: there red and blue change places as the texture is
 * read (new_texture). */
static GLenum texel_order(void) { return profile == OVERLAY_GL_ES ? GL_RGBA : GL_BGRA; }

/* Errors from before are not this call's. A few, not until none is left: a lost context may go on giving them. */
static void forget_errors(void)
{
    for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) continue;
}

/* The pixels, premultiplied, into the bound texture: 0 when they could not
 * go (no room to premultiply them, or none in the GL for a new texture). */
static int texture_fill(const uint32_t *pixels, int w, int h, int fresh)
{
    size_t count = (size_t)w * (size_t)h;
    if (count > upload_room) {
        uint32_t *more = realloc(upload, count * sizeof(*more));
        if (!more) return 0;
        upload = more;
        upload_room = count;
    }
    for (size_t i = 0; i < count; i++) {
        uint32_t q = pixels[i];
        unsigned a = q >> 24;
        if (a == 255) {
            upload[i] = q;
        } else if (!a) {
            upload[i] = 0;
        } else {
            unsigned rb = (q & 0xFF00FFu) * a + 0x800080u, g = (q & 0xFF00u) * a + 0x8000u;
            upload[i] = q & 0xFF000000u;
            upload[i] |= ((rb + (rb >> 8 & 0xFF00FFu)) >> 8 & 0xFF00FFu) | ((g + (g >> 8 & 0xFF00u)) >> 8 & 0xFF00u);
        }
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (!fresh) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, texel_order(), GL_UNSIGNED_BYTE, upload);
        return 1;
    }
    forget_errors();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, texel_order(), GL_UNSIGNED_BYTE, upload);
    return glGetError() == GL_NO_ERROR;
}

/* The largest side a texture may have here (GL_MAX_TEXTURE_SIZE). */
static int texture_most(void)
{
    static GLint most;
    const char *test = getenv("MEMORIES_TEST_OVERLAY_GL");
    if (test && !strcmp(test, "picture")) return 64;
    if (!most) {
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &most);
        if (most <= 0) most = 2048; /* what every GL has */
    }
    return most;
}

/* A texture, bound, that reads as the mods' pixels do. */
static GLuint new_texture(GLint filter)
{
    GLuint name = 0;
    glGenTextures(1, &name);
    glBindTexture(GL_TEXTURE_2D, name);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (profile == OVERLAY_GL_ES) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
    }
    return name;
}

static GLuint texture_for(const uint32_t *pixels, int w, int h, uint32_t hash)
{
    Texture **at, *texture;
    int fresh;
    for (texture = *bucket_of(pixels); texture; texture = texture->next) {
        if (texture->pixels != pixels || texture->w != w || texture->h != h || texture->hash != hash) continue;
        texture->used = pass;
        return texture->name;
    }
    for (at = bucket_of(pixels); (texture = *at) != NULL; at = &texture->next) {
        /* new pixels in the same buffer, but not where a quad of this pass has the old */
        if (texture->pixels != pixels || texture->w != w || texture->h != h || texture->used == pass) continue;
        glBindTexture(GL_TEXTURE_2D, texture->name);
        if (!texture_fill(pixels, w, h, 0)) { /* not the old picture: none */
            texture_drop(at);
            refused = 1;
            return 0;
        }
        texture->hash = hash;
        texture->used = pass;
        return texture->name;
    }
    /* A picture the GL cannot hold, or no room for it: not drawn (an
     * empty texture would draw as a solid block), and said, for the canvas
     * to draw them all. */
    if (w <= 0 || h <= 0) return 0;
    if (w > texture_most() || h > texture_most()) {
        fprintf(stderr, "memories-pc: overlay: a mod's %dx%d picture is past the GL's %d\n", w, h, texture_most());
        refused = 1;
        return 0;
    }
    if (!(texture = calloc(1, sizeof(*texture)))) {
        refused = 1;
        return 0;
    }
    texture->pixels = pixels;
    texture->w = w;
    texture->h = h;
    texture->hash = hash;
    texture->used = pass;
    texture->name = spare_take(w, h);
    fresh = !texture->name;
    if (fresh) texture->name = new_texture(GL_LINEAR);
    else glBindTexture(GL_TEXTURE_2D, texture->name);
    if (!texture_fill(pixels, w, h, fresh)) {
        glDeleteTextures(1, &texture->name);
        free(texture);
        refused = 1;
        return 0;
    }
    texture_bytes += (size_t)w * (size_t)h * 4;
    texture->next = *bucket_of(pixels);
    *bucket_of(pixels) = texture;
    return texture->name;
}

static Quad *quad_add(const int clip[4])
{
    Quad *quad;
    if (quad_count == quad_room) {
        int room = quad_room ? quad_room * 2 : 256;
        Quad *more = realloc(quads, (size_t)room * sizeof(*more));
        if (!more) return NULL;
        quads = more;
        quad_room = room;
    }
    quad = &quads[quad_count++];
    memcpy(quad->clip, clip, sizeof(quad->clip));
    return quad;
}

static void sink_begin(void)
{
    if (profile != OVERLAY_GL_COMPATIBILITY) og_ActiveTexture(GL_TEXTURE0);
    spare_dead();
    quad_count = 0;
    vertices_stale = 1;
    pass++;
    if (!white) {
        static const uint32_t one = 0xFFFFFFFFu;
        white = new_texture(GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, texel_order(), GL_UNSIGNED_BYTE, &one);
    }
}

static void sink_fill(const int clip[4], int x, int y, int w, int h, uint32_t rgb, unsigned alpha)
{
    Quad *quad = alpha ? quad_add(clip) : NULL;
    float a = (float)alpha / 255.0f;
    if (!quad) return;
    quad->texture = white;
    quad->x = x;
    quad->y = y;
    quad->w = w;
    quad->h = h;
    quad->color[0] = (float)(rgb >> 16 & 255) / 255.0f * a;
    quad->color[1] = (float)(rgb >> 8 & 255) / 255.0f * a;
    quad->color[2] = (float)(rgb & 255) / 255.0f * a;
    quad->color[3] = a;
}

static void sink_image(const int clip[4], const uint32_t *pixels, int w, int h, uint32_t hash, int x, int y, int dw,
                       int dh, unsigned alpha)
{
    GLuint name = alpha ? texture_for(pixels, w, h, hash) : 0;
    Quad *quad = name ? quad_add(clip) : NULL;
    float a = (float)alpha / 255.0f;
    if (!quad) return;
    quad->texture = name;
    quad->x = x;
    quad->y = y;
    quad->w = dw;
    quad->h = dh;
    quad->color[0] = quad->color[1] = quad->color[2] = quad->color[3] = a;
}

static void sink_end(void)
{
    /* The least lately drawn go until the rest fit; this pass's stay. */
    while (texture_bytes > TEXTURE_BYTES) {
        Texture **oldest = NULL;
        for (unsigned i = 0; i < BUCKETS; i++) {
            for (Texture **at = &buckets[i]; *at; at = &(*at)->next) {
                if ((*at)->used != pass && (!oldest || (*at)->used - (*oldest)->used > 0x80000000u)) oldest = at;
            }
        }
        if (!oldest) break;
        texture_drop(oldest);
    }
    if (profile != OVERLAY_GL_COMPATIBILITY) glBindTexture(GL_TEXTURE_2D, 0);
}

static void sink_forget(const uint32_t *pixels)
{
    Texture **at = bucket_of(pixels);
    while (*at) {
        if ((*at)->pixels == pixels) texture_drop(at);
        else at = &(*at)->next;
    }
}

static const ModsOverlaySink sink = {sink_begin, sink_fill, sink_image, sink_end, sink_forget};

/* --- the program, where there is no fixed pipeline ----------------------- */

static const char vertex_source[] =
    "in vec2 position;\n"
    "in vec2 texcoord;\n"
    "in vec4 color;\n"
    "uniform vec2 window;\n"
    "out vec2 uv;\n"
    "flat out vec4 tint;\n"
    "void main() {\n"
    "    uv = texcoord;\n"
    "    tint = color;\n"
    "    gl_Position = vec4(position.x * 2.0 / window.x - 1.0, 1.0 - position.y * 2.0 / window.y, 0.0, 1.0);\n"
    "}\n";
static const char fragment_source[] =
    "in vec2 uv;\n"
    "flat in vec4 tint;\n"
    "uniform sampler2D picture;\n"
    "out vec4 shown;\n"
    "void main() { shown = texture(picture, uv) * tint; }\n";

static GLuint compile(GLenum kind, const char *source)
{
    const char *parts[2] = {profile == OVERLAY_GL_ES ? "#version 300 es\nprecision highp float;\nprecision highp sampler2D;\n"
                                                     : "#version 150\n",
                            source};
    GLuint shader = og_CreateShader(kind);
    GLint ok = 0;
    og_ShaderSource(shader, 2, parts, NULL);
    og_CompileShader(shader);
    og_GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        og_GetShaderInfoLog(shader, sizeof(log), NULL, log);
        fprintf(stderr, "memories-pc: overlay: shader: %s\n", log);
        og_DeleteShader(shader);
        return 0;
    }
    return shader;
}

static int make_program(void)
{
    static const char *const names[] = {"position", "texcoord", "color"};
    static const int sizes[] = {2, 2, 4};
    static const size_t places[] = {offsetof(Vertex, x), offsetof(Vertex, s), offsetof(Vertex, color)};
    GLuint vertex = compile(GL_VERTEX_SHADER, vertex_source), fragment = compile(GL_FRAGMENT_SHADER, fragment_source);
    GLint ok = 0;
    if (vertex && fragment) {
        program = og_CreateProgram();
        og_AttachShader(program, vertex);
        og_AttachShader(program, fragment);
        for (GLuint i = 0; i < 3; i++) og_BindAttribLocation(program, i, names[i]);
        og_LinkProgram(program);
        og_GetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[1024] = "";
            og_GetProgramInfoLog(program, sizeof(log), NULL, log);
            fprintf(stderr, "memories-pc: overlay: program: %s\n", log);
        }
    }
    if (vertex) og_DeleteShader(vertex);
    if (fragment) og_DeleteShader(fragment);
    if (!ok) return 0;
    u_window = og_GetUniformLocation(program, "window");
    og_UseProgram(program);
    og_Uniform1i(og_GetUniformLocation(program, "picture"), 0);
    og_UseProgram(0);
    og_GenVertexArrays(1, &vertex_array);
    og_GenBuffers(1, &vertex_buffer);
    og_BindVertexArray(vertex_array);
    og_BindBuffer(GL_ARRAY_BUFFER, vertex_buffer);
    for (GLuint i = 0; i < 3; i++) {
        og_EnableVertexAttribArray(i);
        og_VertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)places[i]);
    }
    og_BindVertexArray(0);
    og_BindBuffer(GL_ARRAY_BUFFER, 0);
    return 1;
}

/* The quads' corners into the bound buffer, once for each pass. */
static int send_vertices(void)
{
    static const int across[CORNERS] = {0, 1, 0, 0, 1, 1}, down[CORNERS] = {0, 0, 1, 1, 0, 1};
    Vertex *out;
    if (!vertices_stale) return 1;
    if (quad_count * CORNERS > vertex_room) {
        Vertex *more = realloc(vertices, (size_t)quad_room * CORNERS * sizeof(*more));
        if (!more) return 0;
        vertices = more;
        vertex_room = quad_room * CORNERS;
    }
    out = vertices;
    for (int i = 0; i < quad_count; i++) {
        const Quad *quad = &quads[i];
        for (int corner = 0; corner < CORNERS; corner++, out++) {
            out->x = (float)(quad->x + across[corner] * quad->w);
            out->y = (float)(quad->y + down[corner] * quad->h);
            out->s = (float)across[corner];
            out->t = (float)down[corner];
            memcpy(out->color, quad->color, sizeof(out->color));
        }
    }
    og_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)quad_count * CORNERS * sizeof(*vertices)), vertices, GL_DYNAMIC_DRAW);
    vertices_stale = 0;
    return 1;
}

/* --- drawing -------------------------------------------------------------- */

static int draw_begin(int win_w, int win_h, int output_w, int output_h)
{
    if (profile != OVERLAY_GL_COMPATIBILITY) {
        og_BindVertexArray(vertex_array);
        og_BindBuffer(GL_ARRAY_BUFFER, vertex_buffer);
        if (!send_vertices()) return 0;
        og_ActiveTexture(GL_TEXTURE0);
        og_UseProgram(program);
        og_Uniform2f(u_window, (float)win_w, (float)win_h);
        og_BlendEquation(GL_FUNC_ADD);
        glEnable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
        glViewport(0, 0, output_w, output_h);
    }
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    return 1;
}

static void draw_quads(int first, int end)
{
#if FIXED_PIPELINE
    if (profile == OVERLAY_GL_COMPATIBILITY) {
        glBegin(GL_QUADS);
        for (int i = first; i < end; i++) {
            const Quad *quad = &quads[i];
            glColor4fv(quad->color);
            glTexCoord2f(0, 0); glVertex2i(quad->x, quad->y);
            glTexCoord2f(1, 0); glVertex2i(quad->x + quad->w, quad->y);
            glTexCoord2f(1, 1); glVertex2i(quad->x + quad->w, quad->y + quad->h);
            glTexCoord2f(0, 1); glVertex2i(quad->x, quad->y + quad->h);
        }
        glEnd();
        return;
    }
#endif
    glDrawArrays(GL_TRIANGLES, first * CORNERS, (end - first) * CORNERS);
}

static void draw_end(void)
{
#if FIXED_PIPELINE
    if (profile == OVERLAY_GL_COMPATIBILITY) {
        glColor4f(1, 1, 1, 1);
        return;
    }
#endif
    /* SDL's renderer has its own attributes in vertex array 0 and, where it
     * draws from memory, wants no buffer bound; the core presenter goes by
     * there being no program. */
    glBindTexture(GL_TEXTURE_2D, 0);
    og_UseProgram(0);
    og_BindVertexArray(0);
    og_BindBuffer(GL_ARRAY_BUFFER, 0);
}

static int clips(const Quad *quad, int win_w, int win_h)
{
    return quad->clip[0] > 0 || quad->clip[1] > 0 || quad->clip[2] < win_w || quad->clip[3] < win_h;
}

int OverlayGl_Any(void) { return quad_count != 0; }

static int draws_last, window_last[2];

static int inside(int from, int size, int least, int most)
{
    int to = from + size < most ? from + size : most;
    if (from < least) from = least;
    return to > from ? to - from : 0;
}

void OverlayGl_ReadStats(int *quads_drawn, int *draws, int *covered, size_t *bytes)
{
    const int w = window_last[0], h = window_last[1];
    long long area = 0;
    for (int i = 0; i < quad_count; i++) {
        const Quad *quad = &quads[i];
        const int *clip = quad->clip;
        area += (long long)inside(quad->x, quad->w, clip[0] > 0 ? clip[0] : 0, clip[2] < w ? clip[2] : w) *
                inside(quad->y, quad->h, clip[1] > 0 ? clip[1] : 0, clip[3] < h ? clip[3] : h);
    }
    *covered = w > 0 && h > 0 ? (int)(area * 100 / ((long long)w * h)) : 0;
    *quads_drawn = quad_count;
    *draws = draws_last;
    *bytes = texture_bytes;
}

void OverlayGl_Draw(int win_w, int win_h, int output_w, int output_h)
{
    int scissor = 0;
    draws_last = 0;
    window_last[0] = win_w;
    window_last[1] = win_h;
    if (!draw_begin(win_w, win_h, output_w, output_h)) {
        draw_end();
        return;
    }
    for (int i = 0, end; i < quad_count; i = end) {
        const Quad *quad = &quads[i];
        const int clipped = clips(quad, win_w, win_h);
        for (end = i + 1; end < quad_count; end++) {
            const Quad *next = &quads[end];
            if (next->texture != quad->texture || clips(next, win_w, win_h) != clipped ||
                (clipped && memcmp(next->clip, quad->clip, sizeof(quad->clip))))
                break;
        }
        glBindTexture(GL_TEXTURE_2D, quad->texture);
        if (clipped != scissor) {
            scissor = clipped;
            if (scissor) glEnable(GL_SCISSOR_TEST);
            else glDisable(GL_SCISSOR_TEST);
        }
        if (scissor) {
            /* In the window's pixels, from its bottom. */
            float sx = (float)output_w / (float)win_w, sy = (float)output_h / (float)win_h;
            int x0 = (int)((float)quad->clip[0] * sx + 0.5f), x1 = (int)((float)quad->clip[2] * sx + 0.5f);
            int y0 = (int)((float)quad->clip[1] * sy + 0.5f), y1 = (int)((float)quad->clip[3] * sy + 0.5f);
            glScissor(x0, output_h - y1, x1 - x0, y1 - y0);
        }
        draw_quads(i, end);
        draws_last++;
    }
    if (scissor) glDisable(GL_SCISSOR_TEST);
    draw_end();
}

/* --- the start and the end ------------------------------------------------ */

/* A picture under an opaque color and a clip, drawn into 4 x 4 pixels and
 * read back: the colors' order, what is up, the blending and the clip. */
static int sample_right(void)
{
    enum { SIDE = 4, OFF = 3 };
    static const uint32_t half = 0x80FF8040u;
    static const int all[4] = {0, 0, SIDE, SIDE}, left[4] = {0, 0, SIDE / 2, SIDE};
    uint8_t got[SIDE * SIDE * 4];
    GLuint target = 0, framebuffer = 0;
    GLint before = 0;
    int right = 0;
    forget_errors();
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &before);
    og_ActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &target);
    glBindTexture(GL_TEXTURE_2D, target);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, SIDE, SIDE, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    og_GenFramebuffers(1, &framebuffer);
    og_BindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    og_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
    if (og_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        sink_begin();
        sink_fill(all, 0, 0, SIDE, SIDE, 0x204060u, 255);
        sink_image(left, &half, 1, 1, 0, 0, 0, SIDE, SIDE / 2, 255);
        sink_end();
        OverlayGl_Draw(SIDE, SIDE, SIDE, SIDE);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        memset(got, 0, sizeof(got));
        glReadPixels(0, 0, SIDE, SIDE, GL_RGBA, GL_UNSIGNED_BYTE, got);
        right = glGetError() == GL_NO_ERROR && !refused;
        for (int i = 0; right && i < SIDE * SIDE; i++) {
            static const uint8_t under[4] = {0x20, 0x40, 0x60, 255}, over[4] = {0x90, 0x60, 0x50, 255};
            const uint8_t *want = i / SIDE >= SIDE / 2 && i % SIDE < SIDE / 2 ? over : under; /* rows from the bottom */
            for (int c = 0; c < 4; c++) right = right && abs(got[4 * i + c] - want[c]) <= OFF;
        }
        sink_forget(&half);
        quad_count = 0;
        glDisable(GL_BLEND);
    }
    og_BindFramebuffer(GL_FRAMEBUFFER, (GLuint)before);
    og_DeleteFramebuffers(1, &framebuffer);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDeleteTextures(1, &target);
    return right;
}

/* What the program needs, made and tried. MEMORIES_TEST_OVERLAY_GL=program or
 * =sample: as if that had gone wrong (=picture, texture_most: as if a mod's
 * picture were too large). */
static int start(void)
{
    const char *test = getenv("MEMORIES_TEST_OVERLAY_GL");
    const char *why = NULL;
#define LOAD(type, name) \
    if (!(og_##name = (type)SDL_GL_GetProcAddress("gl" #name))) why = "gl" #name " is missing";
    FUNCTIONS(LOAD)
#undef LOAD
    if (!why && (!make_program() || (test && !strcmp(test, "program")))) why = "no program";
    else if (!why && (!sample_right() || (test && !strcmp(test, "sample")))) why = "a sample came out wrong";
    if (!why) return 1;
    fprintf(stderr, "memories-pc: the mods' overlays are drawn by the CPU: %s\n", why);
    OverlayGl_Stop();
    return 0;
}

static const ModsOverlaySink *in_use;

const struct ModsOverlaySink *OverlayGl_SinkIn(int wanted)
{
    OverlayGl_Lost();
    profile = wanted;
    if (profile == OVERLAY_GL_COMPATIBILITY ? FIXED_PIPELINE : start()) in_use = &sink;
    return in_use;
}

const struct ModsOverlaySink *OverlayGl_Sink(void) { return in_use; }

int OverlayGl_Refused(void) { return refused; }

void OverlayGl_Stop(void)
{
    for (unsigned i = 0; i < BUCKETS; i++)
        for (Texture *texture = buckets[i]; texture; texture = texture->next) glDeleteTextures(1, &texture->name);
    for (int i = 0; i < dead_count; i++) glDeleteTextures(1, &dead[i].name);
    for (int i = 0; i < spare_count; i++) glDeleteTextures(1, &spares[i].name);
    if (white) glDeleteTextures(1, &white);
    if (program) og_DeleteProgram(program);
    if (vertex_array) og_DeleteVertexArrays(1, &vertex_array);
    if (vertex_buffer) og_DeleteBuffers(1, &vertex_buffer);
    OverlayGl_Lost();
}

void OverlayGl_Lost(void)
{
    in_use = NULL;
    for (unsigned i = 0; i < BUCKETS; i++) {
        while (buckets[i]) {
            Texture *texture = buckets[i];
            buckets[i] = texture->next;
            free(texture);
        }
    }
    texture_bytes = 0;
    white = program = vertex_array = vertex_buffer = 0;
    quad_count = dead_count = spare_count = refused = 0;
    vertices_stale = 1;
}
