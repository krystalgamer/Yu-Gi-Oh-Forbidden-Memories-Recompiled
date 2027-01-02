/* The internal resolution drawn by OpenGL: see gl_picture.h.
 *
 * Recording. The software GPU hands over every GP0 batch and every transfer
 * made outside one (soft_gpu.h, SoftGpuRecorder), in order, and they are
 * appended to an arena as they come. A transfer can arrive from the
 * interrupt tick in the middle of a batch being appended, so an append
 * reserves its words with an atomic add and an arena never moves or grows;
 * a replay takes the full one and gives an empty one for it, with the tick
 * held off. When it is full the frame is replayed from VRAM instead (a
 * resync).
 *
 * Replay, at present, with the clock held. VRAM is a 16-bit integer texture
 * that the fragment shader decodes (4, 8 and 16 bits per texel through the
 * palette) exactly as the software GPU samples it; the picture is a color
 * texture on a framebuffer, scale x scale pixels per word. Loads, fills and
 * copies are applied to both in order; primitives are drawn into the
 * picture only. After the replay the texture is to be VRAM as the software GPU
 * left it, so that the next frame's textures are what the console's
 * would be: it mostly is, from the record, and is uploaded whole where VRAM
 * has more than that (upload_vram; what a primitive draws is not sampled by a later primitive of
 * the same frame: that would be render-to-texture, which the game does
 * only through a read-back and a load, and where it matters the game code
 * says so: SoftGpu_Capture, below). Blending: a fragment's color comes out pre-multiplied and its alpha
 * is the destination's factor, so opaque pixels and modes 0, 1 and 3 share
 * one draw; mode 2 (subtractive) draws its opaque texels first and then
 * its semi-transparent ones with a subtracting equation, or, on a phone's
 * GPU that lets a shader read the picture, in the same draws as the rest
 * (see "framebuffer fetch" below). No dithering, and
 * no mask checks: the game only ever sets the mask bit. The rules are the
 * software picture pass's (soft_gpu.c), which is this pass's oracle
 * (MEMORIES_GL_PICTURE=0 selects it on the same build). */
#include "pc/compat/fs.h"
#include "gl_picture.h"
#include "bank_marks.h"
#include "soft_gpu.h"
#include "gpu_model.h"
#include "gpu_scene.h"
#include "whole_quad.h"
#include "texture_pack.h"
#include "pc/cards/card_layout.h"
#include "pc/cards/art.h"
#include "pc/text/hd_text.h"
#include "pc/platform/settings.h"
#include "pc/compat/signal.h"
#include "pc/debug/log.h"
#include "pc/sdk/display.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* --- the functions past OpenGL 1.1, from the driver ---------------------- */
#define GL_FUNCTIONS(X) \
    X(PFNGLCREATESHADERPROC, CreateShader) \
    X(PFNGLSHADERSOURCEPROC, ShaderSource) \
    X(PFNGLCOMPILESHADERPROC, CompileShader) \
    X(PFNGLGETSHADERIVPROC, GetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog) \
    X(PFNGLCREATEPROGRAMPROC, CreateProgram) \
    X(PFNGLATTACHSHADERPROC, AttachShader) \
    X(PFNGLBINDATTRIBLOCATIONPROC, BindAttribLocation) \
    X(PFNGLLINKPROGRAMPROC, LinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, GetProgramiv) \
    X(PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog) \
    X(PFNGLDELETESHADERPROC, DeleteShader) \
    X(PFNGLUSEPROGRAMPROC, UseProgram) \
    X(PFNGLDELETEPROGRAMPROC, DeleteProgram) \
    X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation) \
    X(PFNGLUNIFORM1IPROC, Uniform1i) \
    X(PFNGLUNIFORM2IPROC, Uniform2i) \
    X(PFNGLUNIFORM3IPROC, Uniform3i) \
    X(PFNGLUNIFORM4IPROC, Uniform4i) \
    X(PFNGLUNIFORM2FPROC, Uniform2f) \
    X(PFNGLUNIFORM2FVPROC, Uniform2fv) \
    X(PFNGLUNIFORM4FVPROC, Uniform4fv) \
    X(PFNGLGENBUFFERSPROC, GenBuffers) \
    X(PFNGLDELETEBUFFERSPROC, DeleteBuffers) \
    X(PFNGLBINDBUFFERPROC, BindBuffer) \
    X(PFNGLBUFFERDATAPROC, BufferData) \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray) \
    X(PFNGLDISABLEVERTEXATTRIBARRAYPROC, DisableVertexAttribArray) \
    X(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer) \
    X(PFNGLVERTEXATTRIBIPOINTERPROC, VertexAttribIPointer) \
    X(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers) \
    X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus) \
    X(PFNGLDELETEFRAMEBUFFERSPROC, DeleteFramebuffers) \
    X(PFNGLBLITFRAMEBUFFERPROC, BlitFramebuffer) \
    X(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers) \
    X(PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer) \
    X(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC, RenderbufferStorageMultisample) \
    X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, FramebufferRenderbuffer) \
    X(PFNGLDELETERENDERBUFFERSPROC, DeleteRenderbuffers) \
    X(PFNGLBLENDEQUATIONPROC, BlendEquation) \
    X(PFNGLACTIVETEXTUREPROC, ActiveTexture) \
    X(PFNGLUNIFORM1FPROC, Uniform1f) \
    X(PFNGLCLEARBUFFERUIVPROC, ClearBufferuiv) \
    X(PFNGLTEXIMAGE3DPROC, TexImage3D) \
    X(PFNGLTEXSUBIMAGE3DPROC, TexSubImage3D) \
    X(PFNGLGENERATEMIPMAPPROC, GenerateMipmap)

#define DECLARE(type, name) static type gl_##name;
GL_FUNCTIONS(DECLARE)
#undef DECLARE
static PFNGLGENVERTEXARRAYSPROC glGenVertexArrays_; /* optional: a core profile needs one bound */
static PFNGLBINDVERTEXARRAYPROC glBindVertexArray_;
static PFNGLDELETEVERTEXARRAYSPROC glDeleteVertexArrays_;
/* The context is OpenGL ES 3 (Android; MEMORIES_GLES=1 on a desktop): the
 * shaders are made GLSL ES (es_source), and the context is the SDL
 * renderer's, which sdl.c hands over around every call here. */
static int es;

static int load_functions(void)
{
#define LOAD(type, name) \
    gl_##name = (type)SDL_GL_GetProcAddress("gl" #name); \
    if (!gl_##name) { \
        fprintf(stderr, "memories-pc: OpenGL picture: no gl" #name "\n"); \
        return 0; \
    }
    GL_FUNCTIONS(LOAD)
#undef LOAD
    glGenVertexArrays_ = (PFNGLGENVERTEXARRAYSPROC)SDL_GL_GetProcAddress("glGenVertexArrays");
    glBindVertexArray_ = (PFNGLBINDVERTEXARRAYPROC)SDL_GL_GetProcAddress("glBindVertexArray");
    glDeleteVertexArrays_ = (PFNGLDELETEVERTEXARRAYSPROC)SDL_GL_GetProcAddress("glDeleteVertexArrays");
    return 1;
}

/* --- the record ---------------------------------------------------------- */
enum { OP_GP0 = 1, OP_LOAD, OP_MOVE, OP_FILL, OP_RESYNC, OP_PRECISE, OP_CAPTURE, OP_EDGES };
#define ARENA_WORDS (8u << 20) /* 32 MiB: a frame's list is at most 10 MiB (sdk/libgpu.c, MAX_FRAME_WORDS) */
static uint32_t *arena;
static volatile size_t arena_used;
static volatile int arena_overflow, want_resync; /* want_resync: a resync could not be recorded */
static int on; /* the pass is available and the recorder is set */

/* The clock's tick held off, which may record; only MEMORIES_CLOCK=interrupt has one (soft_gpu.h, SoftGpu_HoldClock). Each is
 * a call into the kernel, and on Android through the runtime's own list of handlers: some 10 us on a phone. */
static void tick_off(sigset_t *previous)
{
    sigset_t held;
    if (!SoftGpu_HoldClock) return;
    sigemptyset(&held);
    sigaddset(&held, SIGALRM);
    sigprocmask(SIG_BLOCK, &held, previous);
}

static void tick_on(const sigset_t *previous)
{
    if (SoftGpu_HoldClock) sigprocmask(SIG_SETMASK, previous, NULL);
}

static uint32_t *reserve(size_t words)
{
    size_t at;
    if (!arena) return NULL;
    at = __sync_fetch_and_add(&arena_used, words);
    if (at + words > ARENA_WORDS) {
        arena_overflow = 1;
        return NULL;
    }
    return arena + at;
}

/* PGXP: the precise vertices of the batch that follows, as they are
 * (index, x, y, w, kept: PGXP_WORDS words each). */
#define PGXP_WORDS (sizeof(PgxpVertex) / 4)
static void record_precise(const PgxpVertex *vertices, size_t count)
{
    uint32_t *at = reserve(2 + count * PGXP_WORDS);
    if (!at) return;
    at[0] = OP_PRECISE;
    at[1] = (uint32_t)count;
    memcpy(at + 2, vertices, count * sizeof(PgxpVertex));
}

/* ...and the polygons it draws beside that batch's (PgxpEdge). */
#define EDGE_WORDS (sizeof(PgxpEdge) / 4)
static void record_edges(const PgxpEdge *edges, size_t count)
{
    uint32_t *at = reserve(2 + count * EDGE_WORDS);
    if (!at) return;
    at[0] = OP_EDGES;
    at[1] = (uint32_t)count;
    memcpy(at + 2, edges, count * sizeof(PgxpEdge));
}

static void record_gp0(const uint32_t *words, size_t count)
{
    uint32_t *at = reserve(2 + count);
    if (!at) return;
    at[0] = OP_GP0;
    at[1] = (uint32_t)count;
    memcpy(at + 2, words, count * sizeof(uint32_t));
}

static void record_load(int x, int y, int w, int h, const uint16_t *pixels)
{
    size_t data = ((size_t)w * (size_t)h + 1) / 2;
    uint32_t *at = reserve(5 + data);
    if (!at) return;
    at[0] = OP_LOAD;
    at[1] = (uint32_t)x;
    at[2] = (uint32_t)y;
    at[3] = (uint32_t)w;
    at[4] = (uint32_t)h;
    memcpy(at + 5, pixels, (size_t)w * (size_t)h * 2);
}

static void record_move(int sx, int sy, int dx, int dy, int w, int h)
{
    uint32_t *at = reserve(7);
    if (!at) return;
    at[0] = OP_MOVE;
    at[1] = (uint32_t)sx;
    at[2] = (uint32_t)sy;
    at[3] = (uint32_t)dx;
    at[4] = (uint32_t)dy;
    at[5] = (uint32_t)w;
    at[6] = (uint32_t)h;
}

static void record_capture(int sx, int sy, int dx, int dy, int w, int h)
{
    uint32_t *at = reserve(7);
    if (!at) return;
    at[0] = OP_CAPTURE;
    at[1] = (uint32_t)sx;
    at[2] = (uint32_t)sy;
    at[3] = (uint32_t)dx;
    at[4] = (uint32_t)dy;
    at[5] = (uint32_t)w;
    at[6] = (uint32_t)h;
}

static void record_fill(int x, int y, int w, int h, uint32_t rgb24)
{
    uint32_t *at = reserve(6);
    if (!at) return;
    at[0] = OP_FILL;
    at[1] = (uint32_t)x;
    at[2] = (uint32_t)y;
    at[3] = (uint32_t)w;
    at[4] = (uint32_t)h;
    at[5] = rgb24;
}

static void record_resync(int scale, const uint32_t state[6])
{
    uint32_t *at = reserve(8);
    if (!at) {
        want_resync = 1;
        return;
    }
    at[0] = OP_RESYNC;
    at[1] = (uint32_t)scale;
    memcpy(at + 2, state, 6 * sizeof(uint32_t));
}

static void apply_patch(int x, int y, int w, int h, const uint16_t *words); /* replay: GL (below) */
static const SoftGpuRecorder recorder = {record_gp0, record_load, record_move, record_fill, record_resync,
                                          record_precise, record_capture, apply_patch, record_edges};

/* --- GL objects ---------------------------------------------------------- */
/* What the replays cost the GPU beyond the primitives, summed over 120 of
 * them for MEMORIES_TRACE=frames: multisample resolves, other blits and
 * copies, quads drawn to copy pictures in, and draw calls, with the pixels
 * each touched; and what goes up from the CPU: VRAM whole after each
 * replay (upload_vram) and the texture pack's two maps whenever they
 * changed (sync_pack), as counts: the log turns them into bytes. */
static struct {
    unsigned resolves, blits, copies, quads, draws, vram_uploads, map_uploads, patches;
    unsigned moves_left; /* moves that would have changed nothing (known_moves) */
    unsigned vram_fills, vram_fills_left; /* fills made in VRAM's texture, and those it had already */
    unsigned triangles, plain, deep; /* the picture's, those plain_programs drew, and of these the ones with depths */
    unsigned plain_subtracted, plain_fetched; /* and of these the subtractive in two passes, and those in framebuffer fetch's runs */
    unsigned flushes; /* that drew something, and the banks' bytes they compared and uploaded */
    size_t bank_compared, bank_uploaded;
    unsigned passes, halves, parted; /* anti-aliased on OpenGL ES: times drawing went on in another target; a list half drawn was gone on with; and that in another pass */
    unsigned join_triangles, join_opaque, join_draws; /* gl_join.inc: subtractive ones, those with opaque texels, and the draws they and what lies between took */
    double resolve_px, blit_px, copy_px, quad_px;
} stats;
/* Where a replay's time goes, for MEMORIES_TRACE=frames: each part is what passes until the next is named (part), so that they
 * add up to the replay's. A part that calls another names its own again after it. Without the trace no clock is read. */
enum { PART_START, PART_READ, PART_FILL, PART_LOAD, PART_MOVE, PART_STATE, PART_VERTICES, PART_DRAW, PART_VRAM, PART_END, PARTS };
static const char *const part_names[PARTS] = {"start", "reading", "fills", "loads", "moves", "textures and state", "vertices", "draws", "VRAM", "end"};
static struct {
    int on, now;
    unsigned replays; /* counted: the log may be turned on between two lines */
    unsigned long long since, ns[PARTS], cpu; /* cpu: the thread's own time, which a wait for the driver has none of */
} parts;

static unsigned long long clock_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned long long)t.tv_sec * 1000000000ull + (unsigned long long)t.tv_nsec;
}

static unsigned long long thread_ns(void) /* 0 on Windows, whose own counts in timer ticks (sdl.c, thread_us) */
{
#if defined(CLOCK_THREAD_CPUTIME_ID) && !defined(_WIN32)
    struct timespec t;
    if (!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t)) return (unsigned long long)t.tv_sec * 1000000000ull + (unsigned long long)t.tv_nsec;
#endif
    return 0;
}

/* From here on it is `next`'s time; returns whose it was. */
static int part(int next)
{
    const int was = parts.now;
    if (parts.on && next != was) {
        const unsigned long long now = clock_ns();
        parts.ns[was] += now - parts.since;
        parts.since = now;
    }
    parts.now = next;
    return was;
}

static int scale;                 /* of the picture in the framebuffer, 0 before the first resync */
static GLuint vram_texture, vram_scratch, vram_fbo, vram_scratch_fbo;
static GLuint picture_texture, picture_scratch, picture_fbo, picture_scratch_fbo;
/* Anti-aliasing (Video > Anti-aliasing, `msaa`): with `samples` above 0 the
 * picture and widescreen's targets are drawn into multisampled renderbuffers
 * (these framebuffers), and resolved into their textures where something
 * reads them: a move's source, a target's centre, and after a replay the
 * part the presenter shows or a frame dump reads (picture_unresolved). The
 * whole of VRAM at 4x is 4096 x 2048 pixels, seven times the shown area,
 * and resolving all of it after every replay took an older GPU from 59 to
 * 18 fps. Nothing can be copied into a multisampled buffer, so what is
 * copied in is drawn, as a quad. 0: the textures are drawn into straight,
 * as before. */
static int samples, samples_scale;
/* The samples the driver allows for the setting (set_samples), whatever the
 * picture could make at the scale it has: `samples` drops to 0 when the
 * multisampled buffer did not fit, and a new scale tries again with these. */
static int samples_given;
static GLuint picture_ms_fbo, picture_ms_buffer;
/* On OpenGL ES with GL_EXT_multisampled_render_to_texture (Mali, Adreno and
 * PowerVR have it) those framebuffers have the textures themselves, drawn
 * into with samples that live in the GPU's tiles for one pass and leave them
 * resolved: a renderbuffer's go out to memory and back each time. Then
 * there is no buffer (picture_ms_buffer, GlWide.ms_buffer 0), nothing to
 * resolve, and a pass that comes after another begins with each pixel's
 * samples alike. MEMORIES_GL_TILE_MSAA=0: renderbuffers, as without the
 * extension; =old: those, and all of the picture resolved for each frame
 * shown, as until December 2026, to compare; =drop: the samples and the
 * depths are lost whenever a pass ends, which a driver may do or not
 * (target_bind), to test (notes/pc-build.md). */
static int tile_msaa, tile_drop, msaa_whole;
static int tile_samples; /* how many it gave for `samples`, 4 for 2, say: asked for by that number the picture and a depth buffer agree */
static int plain_offset; /* the plain programs find a pixel's corner by interpolateAtOffset, which a Mali-G52 does for nothing: 2.8 to
                          * 3.7 cycles a pixel, as without anti-aliasing, for 4.5 to 5.6 by derivatives (malioc) */
/* Where VRAM's texture is known to have one word all over: the game clears
 * its two buffers in turn, frame after frame, with the same colour, and what
 * it draws over them is the picture's alone. Such a clear is left out of the
 * texture: it changes nothing, and it is a pass of its own, which a phone's
 * GPU gets a job for. */
#define BLANKS 4
static struct { int x, y, w, h; uint16_t word; } blanks[BLANKS];
static int blank_count;
/* Moves made whose words, and the picture's pixels of them, are at both places
 * as they were left: made again they change nothing. A 3D battle moves one of
 * three strips of its ground's texels onto the same place in every frame, and
 * goes on to the next each eight or ten VBlanks; a move is three copies between
 * textures and a quad, each a pass. Not one that a widescreen target sees. */
#define KNOWN_MOVES 2
static struct { int sx, sy, dx, dy, w, h; } known_moves[KNOWN_MOVES];
static int known_move_count;
/* Zink (Mesa's OpenGL over Vulkan, what nouveau's users on Linux have) may
 * make a copy into a texture before draws that were asked for first and sample
 * it, where nothing else wrote that texture since its last flush: it takes the
 * copy for one that nobody waits for. OpenGL promises the order, and the same
 * calls are right with ZINK_DEBUG=noreorder and on llvmpipe. A 3D
 * battle's torches had the next frame's flame. So there the draws are
 * sent off before VRAM's texture, a scratch copy or the capture is written. */
static int early_copies; /* the driver is one of those */
static int draws_queued; /* draws that sample one of those textures, since the last glFlush of ours */

static void texture_written(void)
{
    if (!early_copies || !draws_queued) return;
    glFlush();
    draws_queued = 0;
}

static int fill_count; /* fills that wait for the next flush (fills_vram) */
static int vram_steady; /* VRAM's texture is written only where it changes (vram_fill, upload_vram); MEMORIES_GL_VRAM_COPY=always: every fill, and all of it after each replay, to compare */
static int fills_late; /* whether they do; MEMORIES_GL_LATE_FILLS=0: made as they come, to compare */
static unsigned samples_tried; /* the counts the driver was tried with in this context, a bit each (samples_try) */
static int tile_used; /* some framebuffer has its samples there, in this context */
static void (APIENTRY *tile_texture)(GLenum, GLenum, GLenum, GLuint, GLint, GLsizei);
static void (APIENTRY *tile_storage)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
static PFNGLGETRENDERBUFFERPARAMETERIVPROC tile_parameter;
/* A replay drew into the multisampled picture since it was last resolved
 * whole: its texture is current only where a resolve has reached since. */
static int picture_unresolved;
static GLuint program, buffer, vertex_array;
static GLint u_ground; /* gl_scene.inc */
static GLint u_picture_size, u_window, u_op, u_pass, u_scale, u_copy_offset, u_vram, u_scratch, u_banks;
static GLint u_tex_xbr;
/* The texture banks (soft_gpu.h) a primitive can sample instead of VRAM:
 * layers 0..14 of an array texture for banks 1..15. A layer holds the words
 * of the copy kept here: a mod writes a bank directly, so nothing announces a
 * change, and each flush compares what its primitives sample of the bank with
 * the copy (sync_banks) and uploads what changed. What no primitive of the
 * flush samples may be older in both. The texture has 15 layers until a bank
 * past 15 is sampled, then all 31 (a megabyte each). */
static GLuint banks_texture;
static int bank_layers;
static uint16_t *bank_copy[SOFT_GPU_BANKS];
static BankMarks bank_marks[SOFT_GPU_BANKS]; /* what the flush samples of each */
/* The texture pack (texture_pack.h): its maps as integer textures,
 * uploaded again when they change, and its images as textures, made as
 * primitives need them, dropped when the entries change. */
static GLuint entry_map_texture, place_map_texture, *entry_textures;
static int entry_texture_count;
static unsigned pack_generation = ~0u, map_generation = ~0u;
static GLint u_entry_map, u_place_map, u_pack, u_pack_entry, u_pack_size, u_bank_sprite, u_bank_source, u_bank_level, u_burn_box, u_burn_par;
/* Bank sprites' PNGs (TexturePack_AddBankSprite): one texture to a PNG,
 * with its levels, by its key; apart from the pack's, so that a sprite
 * placed or a PNG let go leaves those be. */
typedef struct BankTexture {
    unsigned key;
    GLuint texture;
    int levels;
} BankTexture;
static BankTexture *bank_textures;
static int bank_texture_count;
static unsigned bank_generation = ~0u;
/* HD text (hd_text.h): whether it is on for this replay, and its atlas of
 * glyph pictures, 8-bit indices, as an integer texture on unit 6; and HD
 * numbers and labels, whose pictures are in the same atlas. */
static int hd_text, hd_hud, field_word, opponent_name;
/* A capture (SoftGpu_Capture): the scaled picture of what the game loaded
 * at capture_rect (x, y, w, h in VRAM words; w 0 for none), on unit 7,
 * which 16-bit textures there take their color from. It holds until a
 * load, copy or fill reaches that rect, a resync or a new scale. */
static GLuint capture_texture;
static int capture_rect[4], capture_w, capture_h;
static GLint u_captured, u_capture;
static void capture_touch(int x, int y, int w, int h);
static GLuint glyphs_texture;
static int glyphs_side;
static unsigned glyphs_generation = ~0u;
static GLint u_glyphs;

static const char *vertex_source =
#ifdef __APPLE__
    "#version 150\n"
#else
    "#version 130\n"
#endif
    "uniform vec2 picture_size;\n"
    "uniform vec4 ground;\n" /* the depth over the screen of what lies on the ground of a mod's scene (gl_scene.inc); else 0 */
    "in vec2 position;\n"
    "in vec2 texcoord;\n"
    "in vec4 color;\n"
    "in ivec4 texture_page;\n"
    "in ivec4 texture_mode;\n"
    "in float persp;\n"
    "noperspective out float q;\n"
    "noperspective out vec2 ppos;\n"
    "in ivec4 texture_bounds;\n"
    "noperspective out vec2 uv;\n"
    "noperspective out vec3 rgb;\n"
    "flat out int flags;\n"
    "flat out ivec4 page;\n"
    "flat out ivec4 mode;\n"
    "flat out ivec4 bounds;\n"
    "void main() {\n"
    "    gl_Position = vec4(position.x / picture_size.x * 2.0 - 1.0, position.y / picture_size.y * 2.0 - 1.0,\n"
    "                       clamp(dot(ground.xyz, vec3(position, 1.0)), -1.0, 1.0), 1.0);\n"
    /* PGXP: a triangle with its depths (flag 32) interpolates uv / w and
     * 1 / w across the screen, and divides back, which is perspective. */
    "    uv = (int(color.a) & 32) != 0 ? texcoord * persp : texcoord;\n"
    "    q = persp;\n"
    "    ppos = position;\n"
    "    rgb = color.rgb;\n"
    "    flags = int(color.a);\n"
    "    page = texture_page;\n"
    "    mode = texture_mode;\n"
    "    bounds = texture_bounds;\n"
    "}\n";

/* Texture xBR (Video > Effects > xBR at 2x and up): present_pass.c's xBR,
 * level 2, on the texels of each textured primitive instead of the finished
 * picture, so a sprite's edges are smoothed at the internal resolution and
 * against what lies under it. The same rules and neighbourhood (see there),
 * with three changes. A texel is its word: transparent (0) is one color,
 * as far from every other as black from white, so outlines against
 * transparency round too, and where the fill is transparent the pixel is
 * not drawn. Texels are those of the primitive's rectangle of texture
 * (bounds: first u, v, last u, v); past it the edge repeats, so a picture
 * put together from several rectangles shows no seams. And the colors
 * blend by coverage only between two opaque texels. centre_word and
 * near_word are the texel's word and its fill's. Compiled in only while it
 * is on (TEXTURE_XBR, make_program): its 25-texel neighbourhood made the
 * NVIDIA program of every primitive 51 registers and a local array where 8
 * do without it, and an older GPU (a GTX 550 Ti) ran a battle's effects at
 * 4x at half speed although xBR was off. The neighbourhood is kept as its
 * words alone, each color made where it is read (nbc), and the outer 16
 * are fetched one by one rather than in a loop: on a phone (Adreno 660) an
 * array of the 25 colors, filled in a loop, made the Free Duel screen at
 * Internal 4x take 120 ms a frame (7.5 frames a second, 60 with xBR off;
 * 44 like this, 60 at 2x), and that array filled one by one gave black
 * corners where the driver read some of its texels as transparent. */
#define TEXTURE_XBR_SOURCE \
    "uint centre_word, near_word;\n" \
    "uint nb_word[25];\n" \
    "int nbi(int x, int y) { return (y + 2) * 5 + x + 2; }\n" \
    "vec4 nbc(int i) { uint w = nb_word[i]; return w == 0u ? vec4(0.0) : vec4(expand(w) / 255.0, 1.0); }\n" \
    "float tdist(vec4 a, vec4 b) {\n" \
    "    if (a.a != b.a) return 1.0;\n" \
    "    vec3 k = a.rgb - b.rgb;\n" \
    "    vec3 yuv = abs(vec3(dot(k, vec3(0.299, 0.587, 0.114)), dot(k, vec3(-0.169, -0.331, 0.5)),\n" \
    "                        dot(k, vec3(0.5, -0.419, -0.081))));\n" \
    "    return dot(yuv, vec3(48.0, 7.0, 6.0)) / 48.0;\n" \
    "}\n" \
    "bool tsame(vec4 a, vec4 b) { return tdist(a, b) < 0.06; }\n" \
    "float tcover(float f, float slope, float w) { return clamp(f / (slope * w) + 0.5, 0.0, 1.0); }\n" \
    "vec2 tcorner(int dx, int dy, vec2 q, float w) {\n" \
    "    vec4 E = nbc(12), B = nbc(nbi(0, -dy)), C = nbc(nbi(dx, -dy)), D = nbc(nbi(-dx, 0)), F = nbc(nbi(dx, 0));\n" \
    "    vec4 G = nbc(nbi(-dx, dy)), H = nbc(nbi(0, dy)), I = nbc(nbi(dx, dy)), F4 = nbc(nbi(2 * dx, 0));\n" \
    "    vec4 I4 = nbc(nbi(2 * dx, dy)), H5 = nbc(nbi(0, 2 * dy)), I5 = nbc(nbi(dx, 2 * dy));\n" \
    "    bool may = !tsame(E, F) && !tsame(E, H) &&\n" \
    "               (!tsame(F, B) && !tsame(H, D) || tsame(E, I) && !tsame(F, I4) && !tsame(H, I5) ||\n" \
    "                tsame(E, G) || tsame(E, C));\n" \
    "    float across = tdist(E, C) + tdist(E, G) + tdist(I, F4) + tdist(I, H5) + 4.0 * tdist(H, F);\n" \
    "    float along = tdist(H, D) + tdist(H, I5) + tdist(F, I4) + tdist(F, B) + 4.0 * tdist(E, I);\n" \
    "    if (!may || across >= along) return vec2(12.0, 0.0);\n" \
    "    float cut = tcover(q.x + q.y - 1.5, 1.4142, w);\n" \
    "    if (2.0 * tdist(F, G) <= tdist(H, C) && !tsame(E, G) && !tsame(D, G))\n" \
    "        cut = max(cut, tcover(0.5 * q.x + q.y - 1.0, 1.118, w));\n" \
    "    if (tdist(F, G) >= 2.0 * tdist(H, C) && !tsame(E, C) && !tsame(B, C))\n" \
    "        cut = max(cut, tcover(q.x + 0.5 * q.y - 1.0, 1.118, w));\n" \
    "    return vec2(float(tdist(E, F) <= tdist(E, H) ? nbi(dx, 0) : nbi(0, dy)), cut);\n" \
    "}\n" \
    "void fetch(ivec2 e, int x, int y, ivec2 lo, ivec2 hi) {\n" \
    "    ivec2 t = clamp(e + ivec2(x, y), lo, hi);\n" \
    "    uint word = texel_word(t.x, t.y);\n" \
    "    nb_word[nbi(x, y)] = word;\n" \
    "}\n" \
    "vec4 texture_xbr(vec2 p, vec2 half_step, float w) {\n" \
    "    ivec2 e = ivec2(floor(p));\n" \
    "    vec2 q = clamp(p + half_step - vec2(e), 0.0, 1.0);\n" \
    "    ivec2 lo = min(bounds.xy, e), hi = max(bounds.zw, e);\n" \
    "    fetch(e, 0, 0, lo, hi);\n" \
    "    fetch(e, 1, 0, lo, hi);\n" \
    "    fetch(e, -1, 0, lo, hi);\n" \
    "    fetch(e, 0, 1, lo, hi);\n" \
    "    fetch(e, 0, -1, lo, hi);\n" \
    "    centre_word = near_word = nb_word[12];\n" \
    /* Like the four beside it (every corner's F and H): no corner is cut. */ \
    "    if (tsame(nbc(12), nbc(13)) && tsame(nbc(12), nbc(11)) && tsame(nbc(12), nbc(17)) && tsame(nbc(12), nbc(7)))\n" \
    "        return vec4(expand(centre_word), 0.0);\n" \
    "    fetch(e, -1, -2, lo, hi);\n" \
    "    fetch(e, 0, -2, lo, hi);\n" \
    "    fetch(e, 1, -2, lo, hi);\n" \
    "    fetch(e, -2, -1, lo, hi);\n" \
    "    fetch(e, -1, -1, lo, hi);\n" \
    "    fetch(e, 1, -1, lo, hi);\n" \
    "    fetch(e, 2, -1, lo, hi);\n" \
    "    fetch(e, -2, 0, lo, hi);\n" \
    "    fetch(e, 2, 0, lo, hi);\n" \
    "    fetch(e, -2, 1, lo, hi);\n" \
    "    fetch(e, -1, 1, lo, hi);\n" \
    "    fetch(e, 1, 1, lo, hi);\n" \
    "    fetch(e, 2, 1, lo, hi);\n" \
    "    fetch(e, -1, 2, lo, hi);\n" \
    "    fetch(e, 0, 2, lo, hi);\n" \
    "    fetch(e, 1, 2, lo, hi);\n" \
    "    vec2 best = tcorner(1, 1, q, w), k = tcorner(-1, 1, vec2(1.0 - q.x, q.y), w);\n" \
    "    if (k.y > best.y) best = k;\n" \
    "    k = tcorner(1, -1, vec2(q.x, 1.0 - q.y), w);\n" \
    "    if (k.y > best.y) best = k;\n" \
    "    k = tcorner(-1, -1, 1.0 - q, w);\n" \
    "    if (k.y > best.y) best = k;\n" \
    "    centre_word = nb_word[12];\n" \
    "    near_word = nb_word[int(best.x)];\n" \
    "    return vec4(expand(near_word), best.y);\n" \
    "}\n"

/* op 0: a primitive. flags: 1 raw texture, 2 semi-transparent, 4 textured.
 * page: page x, page y, palette x, palette y. mode: depth, blend mode, bank.
 * window: mask x, mask y, offset x, offset y in texels, as soft_gpu.c has
 * them. pass: 0 every fragment, 1 the opaque ones, 2 the semi-transparent.
 * op 1: VRAM into the picture. op 2: the scratch copy into the picture.
 * Flag 128: a full-bleed card title, whose HD atlas ink is white instead of
 * the retail title CLUT's black. */
static const char *fragment_source =
#ifdef __APPLE__
    "#version 150\n"
#else
    "#version 130\n"
#endif
    "uniform usampler2D vram;\n"
    "uniform usampler2DArray banks;\n"
    "uniform sampler2D scratch;\n"
    "uniform usampler2D entry_map;\n"
    "uniform usampler2D place_map;\n"
    "uniform sampler2D pack;\n"
    "uniform usampler2D glyphs;\n"
    /* MODEL_PACK: a model that texture packs' images lie on, whose polygons have an image each, side by side in one. */
    "#if defined(MODEL) && !defined(MODEL_PACK)\n"
    "#define UNLESS_PLAIN_MODEL(x) false\n"
    "#else\n"
    "#define UNLESS_PLAIN_MODEL(x) (x)\n"
    "#endif\n"
    "#ifdef MODEL_PACK\n"
    "flat in ivec4 pack_entry;\n"
    "flat in ivec3 pack_size;\n"
    "flat in ivec2 pack_at;\n"
    "#else\n"
    "uniform ivec4 pack_entry;\n" /* entry index + 1, crop left, crop width, rows */
    "uniform ivec3 pack_size;\n"  /* image width, height, texels per word */
    "#define pack_at ivec2(0)\n"
    "#endif\n"
    "uniform ivec4 bank_sprite;\n" /* u, v, width, height; width 0 is a normal pack */
    "uniform vec4 burn_box[16];\n" /* a card burning away (soft_gpu.h): its rectangle in the pixels of the picture, per entry (mode.w bits 10-13) */
    "uniform vec2 burn_par[16];\n" /* how far it has burnt (0 to 1) and the number of the card */
    "noperspective in vec2 ppos;\n"
    "uniform ivec4 bank_source;\n" /* source x, y, width, height in the PNG */
    "uniform int bank_level;\n"    /* the PNG's level sampled */
    "uniform sampler2D captured;\n" /* a capture's scaled picture (SoftGpu_Capture) */
    "uniform ivec4 capture;\n"      /* its rect in VRAM words, w 0 for none */
    /* A model the GPU draws (gl_models.inc) is drawn by this with MODEL: each
     * polygon has a window of its own, and what no polygon of a model can be is
     * false here, for the compiler to leave out. */
    "#ifdef MODEL\n"
    "flat in ivec4 window;\n"
    "#define UNLESS_MODEL(x) false\n"
    "#else\n"
    "uniform ivec4 window;\n"
    "#define UNLESS_MODEL(x) (x)\n"
    "#endif\n"
    "uniform int op;\n"
    "uniform int pass;\n"
    "uniform int scale;\n"
    "uniform ivec2 copy_offset;\n"
    "uniform int tex_xbr;\n"
    "noperspective in vec2 uv;\n"
    "noperspective in float q;\n"
    "noperspective in vec3 rgb;\n"
    "flat in int flags;\n"
    "flat in ivec4 page;\n"
    "flat in ivec4 mode;\n"
    "flat in ivec4 bounds;\n"
    "#ifdef FRAMEBUFFER_FETCH_INOUT\n"
    "inout vec4 fragment;\n"
    "#else\n"
    "out vec4 fragment;\n"
    "#endif\n"
    "vec3 expand(uint word) {\n"
    "    uint r = word & 31u, g = (word >> 5) & 31u, b = (word >> 10) & 31u;\n"
    "    return vec3(float((r << 3) | (r >> 2)), float((g << 3) | (g >> 2)), float((b << 3) | (b >> 2)));\n"
    "}\n"
    "uint word_at(int x, int y) {\n"
    "    if (mode.z != 0) return texelFetch(banks, ivec3(x & 1023, y & 511, mode.z - 1), 0).r;\n"
    "    return texelFetch(vram, ivec2(x & 1023, y & 511), 0).r;\n"
    "}\n"
    /* Texel u,v (0 to 255) of the primitive's page through the window. */
    "uint texel_word(int u, int v) {\n"
    "    u = ((u & ~window.x) | window.z) & 255;\n"
    "    v = ((v & ~window.y) | window.w) & 255;\n"
    "    int y = page.y + v;\n"
    "    if (mode.x == 0) {\n"
    "        uint w = word_at(page.x + u / 4, y);\n"
    "        return word_at(page.z + int((w >> uint((u & 3) * 4)) & 15u), page.w);\n"
    "    }\n"
    "    if (mode.x == 1) {\n"
    "        uint w = word_at(page.x + u / 2, y);\n"
    "        return word_at(page.z + int((w >> uint((u & 1) * 8)) & 255u), page.w);\n"
    "    }\n"
    "    return word_at(page.x + u, y);\n"
    "}\n"
    "#ifdef TEXTURE_XBR\n"
    TEXTURE_XBR_SOURCE
    "#endif\n"
    "void main() {\n"
    "    if (UNLESS_MODEL(op == 1)) {\n"
    "        ivec2 at = ivec2(gl_FragCoord.xy) / scale;\n"
    "        fragment = vec4(expand(word_at(at.x, at.y)) / 255.0, 0.0);\n"
    "        return;\n"
    "    }\n"
    "    if (UNLESS_MODEL(op == 2)) {\n"
    "        fragment = vec4(texelFetch(scratch, ivec2(gl_FragCoord.xy) - copy_offset, 0).rgb, 0.0);\n"
    "        return;\n"
    "    }\n"
    /* An anti-aliased triangle (flag 64, triangle()) stands half a pixel up
     * and left of the others: its attributes are taken at the pixel's
     * top-left corner, which is where the others' are at its centre. They
     * vary linearly across the screen, so the step is exact. Taken before
     * any discard. */
    "    bool corner = (flags & 64) != 0;\n"
    "    vec2 uv_step = dFdx(uv) + dFdy(uv);\n"
    "    float q_step = dFdx(q) + dFdy(q);\n"
    "    vec3 rgb_step = dFdx(rgb) + dFdy(rgb);\n"
    "    vec2 uv_at = corner ? uv - 0.5 * uv_step : uv;\n"
    "    float q_at = corner ? q - 0.5 * q_step : q;\n"
    "    vec3 rgb_at = corner ? rgb - 0.5 * rgb_step : rgb;\n"
    "    vec3 c = floor(rgb_at + 1.0 / 256.0);\n"
    "    bool semi = (flags & 2) != 0;\n"
    /* PGXP's perspective triangles (flag 32) carry uv / w; st is the texel.
     * Taken before any discard: where in its texel the pixel's centre lies,
     * and how many texels a pixel spans (texture xBR). */
    "    vec2 st = (flags & 32) != 0 ? uv_at / q_at : uv_at;\n"
    /* The console takes a pixel's texel at its top-left corner. Where the
     * texels run backwards across the screen, the rest of the pixel lies
     * below that texel: moved back up (by at most one), a mirrored sprite
     * shows the console's texels, not the next picture's column. The
     * vertices' attributes are at the picture pixels' corners (triangle()),
     * so the last of a pixel's `scale` columns is (scale - 1) / scale on,
     * as soft_gpu.c moves it; at 1x nothing moves. */
    "    vec2 back = min(max(-dFdx(st), 0.0) * float(scale), 1.0) + min(max(-dFdy(st), 0.0) * float(scale), 1.0);\n"
    "    st += back * (1.0 - 1.0 / float(scale));\n"
    "    vec2 half_step = 0.5 * (dFdx(st) + dFdy(st));\n"
    "    float spread = max(fwidth(st.x), fwidth(st.y));\n"
    "    vec2 st_span = fwidth(st);\n"
    "    float cover = 1.0;\n"
    "    if ((flags & 4) != 0) {\n"
    "        float ub = st.x + 1.0 / 256.0, vb = st.y + 1.0 / 256.0;\n"
    /* Only the primitive's own texels: a pixel drawn for a sample it
     * covers (anti-aliasing) can have its centre past the edge. */
    "        int u = clamp(int(floor(ub)), bounds.x, bounds.z) & 255, v = clamp(int(floor(vb)), bounds.y, bounds.w) & 255;\n"
    "        uint word;\n"
    "        int y;\n"
    "        vec3 t;\n"
    "        bool replaced = false;\n"
    "        if (UNLESS_PLAIN_MODEL((flags & 8) != 0)) {\n"
    /* The pack's image, where it paints this texel (texture_pack.c, sample). */
    "            int per = pack_size.z;\n"
    "            int vx = (page.x + u / per) & 1023, vy = (page.y + v) & 511;\n"
    "            if (bank_sprite.z > 0 && u >= bank_sprite.x && u < bank_sprite.x + bank_sprite.z && v >= bank_sprite.y && v < bank_sprite.y + bank_sprite.w) {\n"
    "                vec2 at = vec2(bank_source.xy) + (vec2(u - bank_sprite.x, v - bank_sprite.y) + fract(vec2(ub, vb))) * vec2(bank_source.zw) / vec2(bank_sprite.zw);\n"
    "                ivec2 level = textureSize(pack, bank_level);\n"
    "                vec4 p = texelFetch(pack, clamp(ivec2(floor(at * vec2(level) / vec2(pack_size.xy))), ivec2(0), level - 1), bank_level);\n"
    "                if (p.a < 8.0 / 255.0) discard;\n"
    "                cover = p.a; t = floor(p.rgb * 255.0 + 0.5); replaced = true;\n"
    "            } else if (int(texelFetch(entry_map, ivec2(vx, vy), 0).r) == pack_entry.x) {\n"
    "                uint place = texelFetch(place_map, ivec2(vx, vy), 0).r;\n"
    "                int row = int(place >> 16), word_in = int(place & 0xffffu);\n"
    "                int texel_x = word_in * per + (u - (u / per) * per) - pack_entry.y;\n"
    "                if (texel_x >= 0 && texel_x < pack_entry.z) {\n"
    /* A sprite drawn smaller than its own size (a card shrunk by a mod): a
     * pixel spans several of the pack image's pixels and the one read skips
     * the rest, so a numeral's strokes clump and drop out. The image's pixels
     * the pixel covers are averaged (as many as it spans each way, up to 6,
     * inside the sprite's own texels so the next digit of a sheet does not
     * bleed in), colors weighted by their alpha. At its own size or larger
     * the single read below is all there is. */
    "                        vec2 per_px = vec2(pack_size.xy) / vec2(float(pack_entry.z), float(pack_entry.w));\n"
    "                        ivec2 ptaps = ivec2(1);\n"
    "                        if ((mode.w & 256) != 0 && max(st_span.x, st_span.y) * float(scale) > 1.05) ptaps = ivec2(clamp(ceil(st_span * per_px - 0.05), 1.0, 6.0));\n"
    "                        vec4 p;\n"
    "                        if (ptaps.x > 1 || ptaps.y > 1) {\n"
    "                            vec2 centre = vec2(float(texel_x) + fract(ub), float(row) + fract(vb)) * per_px;\n"
    "                            vec2 lo = vec2(float(texel_x + bounds.x - u), float(row + bounds.y - v)) * per_px;\n"
    "                            vec2 hi = vec2(float(texel_x + bounds.z + 1 - u), float(row + bounds.w + 1 - v)) * per_px;\n"
    "                            vec2 foot_p = st_span * per_px;\n"
    "                            vec4 acc = vec4(0.0);\n"
    "                            for (int j = 0; j < ptaps.y; j++) {\n"
    "                                for (int i = 0; i < ptaps.x; i++) {\n"
    "                                    vec2 o = ((vec2(float(i), float(j)) + 0.5) / vec2(ptaps) - 0.5) * foot_p;\n"
    "                                    vec2 at_p = clamp(centre + o, lo, hi - 0.001);\n"
    "                                    vec4 q = texelFetch(pack, pack_at + clamp(ivec2(floor(at_p)), ivec2(0), pack_size.xy - 1), 0);\n"
    "                                    acc += vec4(q.rgb * q.a, q.a);\n"
    "                                }\n"
    "                            }\n"
    "                            p = acc.a > 0.0 ? vec4(acc.rgb / acc.a, acc.a / float(ptaps.x * ptaps.y)) : vec4(0.0);\n"
    "                        } else {\n"
    "                            int px = int(floor((float(texel_x) + fract(ub)) * float(pack_size.x) / float(pack_entry.z)));\n"
    "                            int py = int(floor((float(row) + fract(vb)) * float(pack_size.y) / float(pack_entry.w)));\n"
    "                            p = texelFetch(pack, pack_at + ivec2(clamp(px, 0, pack_size.x - 1), clamp(py, 0, pack_size.y - 1)), 0);\n"
    "                        }\n"
    /* A partly clear pixel (a letter's smoothed edge) is mixed over what
     * lies beneath as much as it covers (texture_pack.c, sample). */
    "                    if (p.a < 8.0 / 255.0) discard;\n"
    "                    cover = p.a;\n"
    "                    t = floor(p.rgb * 255.0 + 0.5);\n"
    "                    replaced = true;\n"
    "                }\n"
    "            }\n"
    "        }\n"
    /* The texel's own word: its color unless replaced, and its
     * semi-transparency bit either way. */
    "        if (UNLESS_MODEL((flags & 16) != 0)) {\n"
    /* HD text (hd_text.h): the index from the glyph's picture, through the
     * glyph's palette as ever. */
    "            ivec2 at = clamp(ivec2(floor(vec2(ub, vb) * float(scale))), ivec2(0), textureSize(glyphs, 0) - 1);\n"
    "            uint ink = texelFetch(glyphs, at, 0).r;\n"
    "            word = word_at(page.z + int(ink), page.w);\n"
    "            if ((flags & 128) != 0) {\n"
    "                uint level = ink == 0u ? 0u : (8u - min(ink, 7u)) * 31u / 7u;\n"
    "                word = level | (level << 5u) | (level << 10u);\n"
    "            }\n"
    /* Drawn smaller than the glyph's picture is (a card shrunk, a panel scaled
     * down), a pixel spans several of the picture's texels and the one read
     * above is a sample that skips the rest: a thin stroke of a card's title
     * vanishes and the letters look torn. Then the texels the pixel covers
     * are averaged, as many as it spans each way (up to 6), through the
     * palette, and the pixel is mixed over what is under it as much as they
     * cover it. At its own size, or larger, a pixel spans one and nothing
     * above changes. */
    "            vec2 foot = st_span * float(scale);\n"
    "            ivec2 taps = ivec2(clamp(ceil(foot - 0.05), 1.0, 6.0));\n"
    "            if (taps.x > 1 || taps.y > 1) {\n"
    "                vec2 pos = vec2(ub, vb) * float(scale);\n"
    "                vec3 sum = vec3(0.0);\n"
    "                float hit = 0.0;\n"
    "                uint first = 0u;\n"
    "                for (int j = 0; j < taps.y; j++) {\n"
    "                    for (int i = 0; i < taps.x; i++) {\n"
    "                        vec2 o = ((vec2(float(i), float(j)) + 0.5) / vec2(taps) - 0.5) * foot;\n"
    "                        ivec2 tap = clamp(ivec2(floor(pos + o)), ivec2(0), textureSize(glyphs, 0) - 1);\n"
    "                        uint k = texelFetch(glyphs, tap, 0).r;\n"
    "                        uint w = word_at(page.z + int(k), page.w);\n"
    "                        if ((flags & 128) != 0) {\n"
    "                            uint lv = k == 0u ? 0u : (8u - min(k, 7u)) * 31u / 7u;\n"
    "                            w = lv | (lv << 5u) | (lv << 10u);\n"
    "                        }\n"
    "                        if (w != 0u) {\n"
    "                            sum += expand(w);\n"
    "                            hit += 1.0;\n"
    "                            if (first == 0u) first = w;\n"
    "                        }\n"
    "                    }\n"
    "                }\n"
    "                if (hit == 0.0) discard;\n"
    "                word = first;\n"
    "                t = sum / hit;\n"
    "                cover = hit / float(taps.x * taps.y);\n"
    "                replaced = true;\n"
    "            }\n"
    /* A capture (SoftGpu_Capture): a 16-bit texel there keeps its word,
     * which says whether it is transparent and semi-transparent, and takes
     * its color from the picture the game read it from. */
    "        } else if (UNLESS_MODEL(!replaced && capture.z > 0) && mode.x == 2 && mode.z == 0 &&\n"
    "                   ((page.x + (((u & ~window.x) | window.z) & 255)) & 1023) - capture.x >= 0 &&\n"
    "                   ((page.x + (((u & ~window.x) | window.z) & 255)) & 1023) - capture.x < capture.z &&\n"
    "                   ((page.y + (((v & ~window.y) | window.w) & 255)) & 511) - capture.y >= 0 &&\n"
    "                   ((page.y + (((v & ~window.y) | window.w) & 255)) & 511) - capture.y < capture.w) {\n"
    "            word = texel_word(u, v);\n"
    "            if (word != 0u) {\n"
    /* The texel texel_word read, through the texture window as there. */
    "                ivec2 texel = ivec2((page.x + (((u & ~window.x) | window.z) & 255)) & 1023,\n"
    "                                    (page.y + (((v & ~window.y) | window.w) & 255)) & 511);\n"
    "                vec2 at = vec2(texel - capture.xy) + fract(vec2(ub, vb));\n"
    "                ivec2 px = clamp(ivec2(floor(at * float(scale))), ivec2(0), textureSize(captured, 0) - 1);\n"
    "                t = floor(texelFetch(captured, px, 0).rgb * 255.0 + 0.5);\n"
    "                replaced = true;\n"
    "            }\n"
    "        }\n"
    "#ifdef TEXTURE_XBR\n"
    "        else if (tex_xbr != 0 && (flags & 8) == 0) {\n"
    "            vec4 k = texture_xbr(vec2(ub, vb), half_step, spread);\n"
    "            word = k.a > 0.5 ? near_word : centre_word;\n"
    "            if (word == 0u) discard;\n"
    "            t = centre_word != 0u && near_word != 0u ? mix(expand(centre_word), k.rgb, k.a) : expand(word);\n"
    "            replaced = true;\n"
    "        }\n"
    "#endif\n"
    "        else {\n"
    "            word = texel_word(u, v);\n"
    "        }\n"
    "        semi = semi && (word & 0x8000u) != 0u;\n"
    "        if (!replaced) {\n"
    "            if (word == 0u) discard;\n"
    "            t = expand(word);\n"
    "        }\n"
    "        if ((flags & 1) != 0) c = t;\n"
    "        else c = floor(t * c / 128.0);\n"
    "    }\n"
    "    if (pass == 1 && semi) discard;\n"
    "    if (pass == 2 && !semi) discard;\n"
    "    c = clamp(c, 0.0, 255.0);\n"
    /* The card's numbers and labels are drawn by taking their texel from what is
     * under them (blend mode 2). Over a lighter plate than the retail one, as a
     * texture pack's frame, the same amount leaves them a light brown: where
     * HD text takes them over from the pack's near-black images they take
     * half as much again. */
    "    if (semi && mode.y == 2 && (mode.w & 512) != 0) c = min(c * 1.5, 255.0);\n"
    "    float alpha = 0.0;\n"
    "    if (semi) {\n"
    "        if (mode.y == 0) { c *= 0.5; alpha = 0.5; }\n"
    "        else if (mode.y == 3) { c = floor(c * 0.25); alpha = 1.0; }\n"
    "        else alpha = 1.0;\n"
    "    }\n"
    /* With the blend (one, source alpha): the result over the picture as
     * much as the pixel covers; the subtracting pass takes it as it is. */
    "    c *= cover;\n"
    "    if (!semi) alpha = 1.0 - cover;\n"
    "    else if (mode.y == 0) alpha = 1.0 - 0.5 * cover;\n"
    /* A fading polygon (soft_gpu.h): the result mixed with what is under it. */
    "    if ((mode.w & 255) != 0) {\n"
    "        float f = float(mode.w & 255) / 255.0;\n"
    "        c *= 1.0 - f;\n"
    "        alpha = 1.0 - (1.0 - alpha) * (1.0 - f);\n"
    "    }\n"
    /* The art or model a mod stands on a card that burns away goes with it, grain by grain from the bottom up as the card does (gl_mesh.inc); the card's rectangle is the grid. */
    "    int burn = (mode.w >> 10) & 15;\n"
    "    if (UNLESS_MODEL(burn != 0)) {\n"
    "        vec4 bb = burn_box[burn];\n"
    "        vec2 cuv = (ppos - bb.xy) / max(bb.zw - bb.xy, vec2(1.0));\n"
    "        vec2 g = floor((ppos - bb.xy) / max((bb.z - bb.x) / 72.0, 1.0));\n"
    "        float n = fract(sin(dot(g + burn_par[burn].y * 31.0, vec2(12.9898, 78.233))) * 43758.5453);\n"
    "        float th = 0.5 * (1.0 - cuv.y) + 0.42 * n;\n"
    "        float d = burn_par[burn].x * 1.12 - 0.04 - th;\n"
    "        float hot = smoothstep(-0.16, 0.0, d) * (1.0 - smoothstep(0.0, 0.07, d));\n"
    "        float keep = d < 0.0 ? 1.0 : 1.0 - smoothstep(0.0, 0.07, d);\n"
    "        c = mix(c, vec3(255.0, 128.0, 26.0) * cover, clamp(hot * 0.85, 0.0, 1.0)) + vec3(255.0, 166.0, 51.0) * cover * hot * 0.5;\n"
    "        c *= keep;\n"
    "        alpha = 1.0 - (1.0 - alpha) * keep;\n"
    "    }\n"
    /* Framebuffer fetch (fetch_program): a semi-transparent texel of mode 2
     * subtracted here from the pixel under it, as the subtracting pass's
     * equation does (its source alpha is 1, so the alpha comes out 0); its
     * alpha 0 makes the blend (one, source alpha) take that as it is. */
    "#ifdef FRAMEBUFFER_FETCH\n"
    "    if (semi && mode.y == 2) {\n"
    "        fragment = vec4(max(FRAMEBUFFER_FETCH.rgb - c / 255.0, 0.0), 0.0);\n"
    "        return;\n"
    "    }\n"
    "#endif\n"
    "    fragment = vec4(c / 255.0, alpha);\n"
    "}\n";

/* GLSL ES 3.00 from a source above: its first line (#version 130) replaced
 * by ES's, with the precisions ES leaves unset (int, the integer and array
 * samplers) or low (sampler2D) stated high, and without "noperspective",
 * which GLSL ES does not have. Every vertex's w is 1.0 (vertex_source), so
 * the perspective-correct interpolation ES does instead is the same
 * interpolation, up to rounding. NULL when the first line is another (what
 * is changed holds for GLSL 1.30 alone) or out of memory. */
static char *es_source(const char *source)
{
    static const char header[] = "#version 300 es\n"
                                 "precision highp float;\n"
                                 "precision highp int;\n"
                                 "precision highp sampler2D;\n"
                                 "precision highp usampler2D;\n"
                                 "precision highp isampler2D;\n"
                                 "precision highp usampler2DArray;\n";
    static const char desktop[] = "#version 130\n";
    const char *body = source + sizeof(desktop) - 2, *from; /* at the first line's end */
    char *out, *to;
    if (strncmp(source, desktop, sizeof(desktop) - 1)) {
        fprintf(stderr, "memories-pc: OpenGL picture: a shader for OpenGL ES that is not GLSL 1.30 (\"%.*s\")\n",
                (int)strcspn(source, "\n"), source);
        return NULL;
    }
    out = malloc(sizeof(header) + strlen(body));
    if (!out) {
        fprintf(stderr, "memories-pc: OpenGL picture: no memory for a shader\n");
        return NULL;
    }
    memcpy(out, header, sizeof(header) - 1);
    to = out + sizeof(header) - 1;
    for (from = body + 1; *from;) {
        if (!strncmp(from, "noperspective ", 14)) {
            from += 14;
            continue;
        }
        *to++ = *from++;
    }
    *to = 0;
    return out;
}

/* `define`, when given, is a line put right after the #version line;
 * `extension` (an #extension line, ES only) goes right after the version
 * line of the shader ES gets, before its precisions, where GLSL ES wants
 * it. */
static GLuint compile(GLenum kind, const char *source, const char *define, const char *extension)
{
    GLuint shader = gl_CreateShader(kind);
    GLint ok = 0;
    char *defined = NULL, *converted;
    if (define) {
        const char *rest = strchr(source, '\n');
        size_t first = rest ? (size_t)(rest + 1 - source) : strlen(source);
        defined = malloc(strlen(source) + strlen(define) + 1);
        if (!defined) {
            gl_DeleteShader(shader);
            return 0;
        }
        memcpy(defined, source, first);
        strcpy(defined + first, define);
        strcat(defined, source + first);
        source = defined;
    }
    converted = es ? es_source(source) : NULL;
    if (es) {
        if (!converted) {
            free(defined);
            gl_DeleteShader(shader);
            return 0;
        }
        if (extension) {
            size_t first = strcspn(converted, "\n") + 1, length = strlen(converted);
            char *more = realloc(converted, length + strlen(extension) + 1);
            if (!more) {
                free(converted);
                free(defined);
                gl_DeleteShader(shader);
                return 0;
            }
            converted = more;
            memmove(converted + first + strlen(extension), converted + first, length - first + 1);
            memcpy(converted + first, extension, strlen(extension));
        }
        source = converted;
    }
    gl_ShaderSource(shader, 1, &source, NULL);
    gl_CompileShader(shader);
    free(converted);
    free(defined);
    gl_GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        gl_GetShaderInfoLog(shader, sizeof(log), NULL, log);
        fprintf(stderr, "memories-pc: OpenGL picture: %s shader: %s\n",
                kind == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        gl_DeleteShader(shader);
        return 0;
    }
    return shader;
}

/* The program, with texture xBR's code or without (TEXTURE_XBR_SOURCE),
 * made `program` when it links; the one it replaces is the caller's. */
static int program_xbr;

/* The vertex shader and the fragment shader (`defines` and `extension` as
 * compile puts them) linked; 0 when one does not compile or they do not
 * link. */
static GLuint link_program(const char *defines, const char *extension)
{
    GLuint vs = compile(GL_VERTEX_SHADER, vertex_source, NULL, NULL), fs, made;
    GLint ok = 0;
    if (!vs) return 0;
    fs = compile(GL_FRAGMENT_SHADER, fragment_source, defines, extension);
    if (!fs) {
        gl_DeleteShader(vs);
        return 0;
    }
    made = gl_CreateProgram();
    gl_AttachShader(made, vs);
    gl_AttachShader(made, fs);
    gl_BindAttribLocation(made, 0, "position");
    gl_BindAttribLocation(made, 1, "texcoord");
    gl_BindAttribLocation(made, 2, "color");
    gl_BindAttribLocation(made, 3, "texture_page");
    gl_BindAttribLocation(made, 4, "texture_mode");
    gl_BindAttribLocation(made, 5, "persp");
    gl_BindAttribLocation(made, 6, "texture_bounds");
    gl_LinkProgram(made);
    gl_DeleteShader(vs);
    gl_DeleteShader(fs);
    gl_GetProgramiv(made, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        gl_GetProgramInfoLog(made, sizeof(log), NULL, log);
        fprintf(stderr, "memories-pc: OpenGL picture: program: %s\n", log);
        gl_DeleteProgram(made);
        return 0;
    }
    return made;
}

static void make_fetch_program(int xbr); /* framebuffer fetch's (below) */

static int make_program(int xbr)
{
    GLuint made = link_program(xbr ? "#define TEXTURE_XBR 1\n" : NULL, NULL);
    if (!made) return 0;
    program = made;
    program_xbr = xbr;
    u_picture_size = gl_GetUniformLocation(program, "picture_size");
    u_ground = gl_GetUniformLocation(program, "ground");
    u_window = gl_GetUniformLocation(program, "window");
    u_op = gl_GetUniformLocation(program, "op");
    u_pass = gl_GetUniformLocation(program, "pass");
    u_scale = gl_GetUniformLocation(program, "scale");
    u_copy_offset = gl_GetUniformLocation(program, "copy_offset");
    u_tex_xbr = gl_GetUniformLocation(program, "tex_xbr");
    u_vram = gl_GetUniformLocation(program, "vram");
    u_scratch = gl_GetUniformLocation(program, "scratch");
    u_banks = gl_GetUniformLocation(program, "banks");
    u_entry_map = gl_GetUniformLocation(program, "entry_map");
    u_place_map = gl_GetUniformLocation(program, "place_map");
    u_pack = gl_GetUniformLocation(program, "pack");
    u_glyphs = gl_GetUniformLocation(program, "glyphs");
    u_pack_entry = gl_GetUniformLocation(program, "pack_entry");
    u_pack_size = gl_GetUniformLocation(program, "pack_size");
    u_bank_sprite = gl_GetUniformLocation(program, "bank_sprite");
    u_bank_source = gl_GetUniformLocation(program, "bank_source");
    u_bank_level = gl_GetUniformLocation(program, "bank_level");
    u_burn_box = gl_GetUniformLocation(program, "burn_box");
    u_burn_par = gl_GetUniformLocation(program, "burn_par");
    u_captured = gl_GetUniformLocation(program, "captured");
    u_capture = gl_GetUniformLocation(program, "capture");
    make_fetch_program(xbr);
    return 1;
}

/* --- framebuffer fetch ----------------------------------------------------
 * A subtractive primitive is a run of its own, drawn twice (flush_runs), and
 * the normal stretch after it is another run. In a 3D battle's attack effect
 * (about 31 frames) the game draws about 400 subtractive triangles a frame,
 * one at a time between normal ones: about 890 runs and 1,360 draw calls in
 * one flush, against 35 runs before the effect. Measured on a Samsung A22
 * (Mali-G52, OpenGL ES 3.2) at 2x: that flush took 42 ms of CPU a frame, and
 * about 180 ms on the effect's first frame, 27 to 44 VBlanks missed around it
 * over the runs measured; the same state and uniform calls without the draws took 1.6 ms,
 * so the time is in glDrawArrays (likely the driver's cost per draw: the
 * PC's driver makes the same calls in 0.2 ms).
 *
 * Where the driver has GL_ARM_shader_framebuffer_fetch (Mali), fetch_program
 * is the program with FRAMEBUFFER_FETCH: a semi-transparent texel of mode 2
 * reads the pixel under it (gl_LastFragColorARM) and subtracts itself there,
 * with the blend as before for everything else, so a subtractive primitive
 * needs no run of its own. In a flush with many subtractive runs
 * (FETCH_MIN_RUNS), fetch_join joins each stretch of them, from its first
 * subtractive run to its last, into one run drawn with fetch_program; the
 * rest of the flush, and every other flush, is drawn as before. Reading the
 * picture costs the GPU (on the A22 at 4x the map lost frames when every
 * flush with a subtractive primitive used it), hence both limits.
 * Not with anti-aliasing (the color read is then not the pixel's), nor
 * without the extension (desktop GL, GPUs without it: as before), nor when
 * the program does not build, nor with MEMORIES_GL_FETCH=0.
 * GL_EXT_shader_framebuffer_fetch (Adreno, PowerVR) is not used: it has not
 * been tried on a device. MEMORIES_GL_FETCH=ext takes it, for the test
 * (tools/pc/test_gpu_models.py): Mesa has it and not ARM's. */
#define FETCH_ARM_DEFINE "#define FRAMEBUFFER_FETCH gl_LastFragColorARM\n"
#define FETCH_ARM_LINE "#extension GL_ARM_shader_framebuffer_fetch : require\n"
#define FETCH_EXT_DEFINE "#define FRAMEBUFFER_FETCH fragment\n#define FRAMEBUFFER_FETCH_INOUT 1\n"
#define FETCH_EXT_LINE "#extension GL_EXT_shader_framebuffer_fetch : require\n"
static int fetch_ext; /* EXT's, not ARM's */
/* How subtractive primitives are drawn, and the word of MEMORIES_GL_FETCH that asks for it: as they come, in two passes (`0`); by
 * framebuffer fetch (`pixel`; with anti-aliasing wrong along edges); the same with the shader run once a sample (`sample`); in
 * two passes put together (`join`, gl_join.inc). Without a word: fetch where there is some, and with
 * anti-aliasing on OpenGL ES `join`. */
enum { WAY_NONE, WAY_TWO, WAY_PIXEL, WAY_SAMPLE, WAY_JOIN };
static int way_asked; /* WAY_NONE: no word */
static int subtract_way(void);
#ifndef GL_FETCH_PER_SAMPLE_ARM
#define GL_FETCH_PER_SAMPLE_ARM 0x8F65
#endif
static GLuint fetch_program;
static int fetch_allowed; /* the driver has the extension and MEMORIES_GL_FETCH is not 0 */
static int flush_fetching; /* the flush being drawn has runs for fetch_program (fetch_join) */
static int fetch_in_use;   /* fetch_program is the program in use, its uniforms swapped in (fetch_use) */
static unsigned fetch_flushes; /* such flushes in the last 120 replays, for MEMORIES_TRACE=frames */
static int tex_xbr_now;    /* tex_xbr as this replay set it */
/* fetch_program's uniforms: those the flush sets, swapped with `program`'s
 * for a fetch flush (fetch_swap), and those set once a replay there. */
#define FETCH_SWAPPED(X) X(window) X(pass) X(pack_entry) X(pack_size) X(ground) X(bank_sprite) X(bank_source) X(bank_level)
#define DECLARE(name) static GLint uf_##name;
FETCH_SWAPPED(DECLARE)
#undef DECLARE
static GLint uf_op, uf_scale, uf_picture_size, uf_tex_xbr, uf_capture, uf_units[8];
static GLint uf_burn_box, uf_burn_par;

static void make_fetch_program(int xbr)
{
    static const char *const units[8] = {"vram", "scratch", "banks", "entry_map", "place_map", "pack", "glyphs", "captured"};
    GLuint made;
    int i;
    if (fetch_program) gl_DeleteProgram(fetch_program);
    fetch_program = 0;
    if (!fetch_allowed) return;
    if (fetch_ext) made = link_program(xbr ? "#define TEXTURE_XBR 1\n" FETCH_EXT_DEFINE : FETCH_EXT_DEFINE, FETCH_EXT_LINE);
    else made = link_program(xbr ? "#define TEXTURE_XBR 1\n" FETCH_ARM_DEFINE : FETCH_ARM_DEFINE, FETCH_ARM_LINE);
    if (!made) {
        fetch_allowed = 0; /* tried once: subtractive primitives in two passes, as without the extension */
        fprintf(stderr, "memories-pc: OpenGL picture: no framebuffer fetch (its program did not build)\n");
        return;
    }
    fetch_program = made;
#define LOCATE(name) uf_##name = gl_GetUniformLocation(made, #name);
    FETCH_SWAPPED(LOCATE)
#undef LOCATE
    uf_op = gl_GetUniformLocation(made, "op");
    uf_scale = gl_GetUniformLocation(made, "scale");
    uf_picture_size = gl_GetUniformLocation(made, "picture_size");
    uf_tex_xbr = gl_GetUniformLocation(made, "tex_xbr");
    uf_capture = gl_GetUniformLocation(made, "capture");
    uf_burn_box = gl_GetUniformLocation(made, "burn_box");
    uf_burn_par = gl_GetUniformLocation(made, "burn_par");
    for (i = 0; i < 8; i++) uf_units[i] = gl_GetUniformLocation(made, units[i]);
}

static void fetch_swap(void)
{
#define SWAP(name) { GLint t = u_##name; u_##name = uf_##name; uf_##name = t; }
    FETCH_SWAPPED(SWAP)
#undef SWAP
}

static GLuint make_texture(GLenum internal, int w, int h, GLenum format, GLenum type)
{
    GLuint texture;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)internal, w, h, 0, format, type, NULL);
    return texture;
}

static int framebuffers_made; /* a name may be another framebuffer's by now (gl_scene.inc) */
static GLuint make_framebuffer(GLuint texture)
{
    GLuint fbo;
    framebuffers_made++;
    gl_GenFramebuffers(1, &fbo);
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    if (gl_CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "memories-pc: OpenGL picture: framebuffer incomplete\n");
        gl_DeleteFramebuffers(1, &fbo);
        fbo = 0;
    }
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    return fbo;
}

static void wide_free(void); /* widescreen's targets (below) */

/* MEMORIES_GL_SAMPLES_CHECK, for tests of the trial below: `refuse`, no framebuffer in the tiles is complete; `error`, an
 * OpenGL error comes of it; `wrong`, the samples are not there; `seam`, they are lost in the middle of a pass; `depth`, a depth
 * buffer hides nothing; `depth-room`, a scene's has no room with 24 bits. */
static int samples_check(const char *what)
{
    const char *env = getenv("MEMORIES_GL_SAMPLES_CHECK");
    return env && !strcmp(env, what);
}

/* The texture's own framebuffer of `samples` samples in the tiles, or 0: also
 * where a scene's depth buffer (gl_scene.inc) would not go with it. */
static GLuint make_tiled(GLuint texture)
{
    static const GLenum kinds[2] = {GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT16};
    static int told;
    GLuint fbo, depth;
    GLenum status;
    GLint given = 0;
    int i;
    framebuffers_made++;
    while (glGetError() != GL_NO_ERROR) continue;
    gl_GenRenderbuffers(1, &depth);
    gl_BindRenderbuffer(GL_RENDERBUFFER, depth);
    tile_storage(GL_RENDERBUFFER, samples, kinds[0], 16, 16);
    tile_parameter(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &given);
    tile_samples = given > samples ? given : samples;
    gl_GenFramebuffers(1, &fbo);
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    tile_texture(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0, tile_samples);
    status = gl_CheckFramebufferStatus(GL_FRAMEBUFFER);
    for (i = 0; i < 2 && status == GL_FRAMEBUFFER_COMPLETE; i++) {
        tile_storage(GL_RENDERBUFFER, tile_samples, kinds[i], 16, 16);
        gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        status = gl_CheckFramebufferStatus(GL_FRAMEBUFFER);
    }
    gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
    gl_BindRenderbuffer(GL_RENDERBUFFER, 0);
    gl_DeleteRenderbuffers(1, &depth);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (samples_check("refuse")) status = GL_FRAMEBUFFER_UNSUPPORTED;
    if (glGetError() == GL_NO_ERROR && status == GL_FRAMEBUFFER_COMPLETE) {
        if (told != samples * 100 + tile_samples) fprintf(stderr, "memories-pc: OpenGL picture: %dx anti-aliasing in the tiles, %d samples\n", samples, tile_samples);
        told = samples * 100 + tile_samples;
        tile_used = 1;
        return fbo;
    }
    fprintf(stderr, "memories-pc: OpenGL picture: no %dx anti-aliasing in the tiles (framebuffer status 0x%x); in renderbuffers\n",
            tile_samples, (unsigned)status);
    gl_DeleteFramebuffers(1, &fbo);
    return 0;
}

/* --- does the driver do what is asked of its samples? -----------------------
 * Some have the extension, say the framebuffer is complete and draw wrong (ANGLE and Skia keep lists of them). So before anti-aliasing is
 * used in a context, a small picture is drawn into such a framebuffer and read back through its texture, as the game's is:
 * whole pixels as they should be, pixels between along a slanted edge, all of it kept by a second pass, no seam between two
 * triangles of one pass, a depth buffer that hides, and a subtraction. Wrong, or an OpenGL error: renderbuffers, and the log says
 * why. */
#define TRY_SIDE 32
typedef struct SamplesTrial {
    GLuint texture, plain, fbo, depth, name; /* the last is its program */
    GLint corners, color;
    uint8_t seen[TRY_SIDE][TRY_SIDE][4];
} SamplesTrial;

static GLuint try_link(GLint *corners, GLint *color)
{
    static const char *const vertex = "#version 130\n"
        "uniform vec4 corners[3];\n"
        "void main() { gl_Position = corners[gl_VertexID]; }\n";
    static const char *const fragment_text = "#version 130\n"
        "uniform vec4 color;\n"
        "out vec4 fragment;\n"
        "void main() { fragment = color; }\n";
    GLuint vs = compile(GL_VERTEX_SHADER, vertex, NULL, NULL), fs = vs ? compile(GL_FRAGMENT_SHADER, fragment_text, NULL, NULL) : 0, made = 0;
    GLint ok = 0;
    if (fs) {
        made = gl_CreateProgram();
        gl_AttachShader(made, vs);
        gl_AttachShader(made, fs);
        gl_LinkProgram(made);
        gl_GetProgramiv(made, GL_LINK_STATUS, &ok);
        gl_DeleteShader(fs);
    }
    if (vs) gl_DeleteShader(vs);
    if (!ok) {
        if (made) gl_DeleteProgram(made);
        return 0;
    }
    *corners = gl_GetUniformLocation(made, "corners");
    *color = gl_GetUniformLocation(made, "color");
    return made;
}

/* A triangle of a color (0 to 255) at depth z, its corners in sides of the picture, past which it goes: half 0 what is under a
 * slanted line, 1 what is over it, 2 all of it. */
static void try_draw(const SamplesTrial *t, int half, float z, int r, int g, int b)
{
    static const float at[3][6] = {{-1, 1.4f, 2, -0.7f, -1, -0.7f}, {-1, 1.4f, 2, -0.7f, 2, 1.4f}, {0, 0, 3, 0, 0, 3}};
    const float color[4] = {(float)r / 255.0f, (float)g / 255.0f, (float)b / 255.0f, 0.0f};
    float corners[3][4];
    int i;
    for (i = 0; i < 3; i++) {
        corners[i][0] = at[half][i * 2] * 2.0f - 1.0f;
        corners[i][1] = at[half][i * 2 + 1] * 2.0f - 1.0f;
        corners[i][2] = z;
        corners[i][3] = 1.0f;
    }
    gl_UseProgram(t->name);
    gl_Uniform4fv(t->corners, 3, &corners[0][0]);
    gl_Uniform4fv(t->color, 1, color);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

/* A pass begins, over a color or over what there is (r below 0); and it ends, the picture read as the game's is. */
static void try_begin(const SamplesTrial *t, int r, int g, int b)
{
    gl_BindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glViewport(0, 0, TRY_SIDE, TRY_SIDE);
    if (r < 0) return;
    glClearColor((float)r / 255.0f, (float)g / 255.0f, (float)b / 255.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

static void try_end(SamplesTrial *t)
{
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, t->plain);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    memset(t->seen, 0x5a, sizeof(t->seen));
    glReadPixels(0, 0, TRY_SIDE, TRY_SIDE, GL_RGBA, GL_UNSIGNED_BYTE, t->seen);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
}

/* How far a pixel is from a color: the most of its three. */
static int try_far(const uint8_t *seen, int r, int g, int b)
{
    const int want[3] = {r, g, b};
    int i, apart = 0;
    for (i = 0; i < 3; i++) apart = abs(seen[i] - want[i]) > apart ? abs(seen[i] - want[i]) : apart;
    return apart;
}

/* The most that any pixel is from a color. */
static int try_all(const SamplesTrial *t, int r, int g, int b)
{
    int x, y, apart = 0;
    for (y = 0; y < TRY_SIDE; y++)
        for (x = 0; x < TRY_SIDE; x++) apart = try_far(t->seen[y][x], r, g, b) > apart ? try_far(t->seen[y][x], r, g, b) : apart;
    return apart;
}

/* The slanted half in one color over the rest in another: 0 when its whole pixels are as they should be and enough of the edge's lie between. */
static int try_edge(const SamplesTrial *t, const int in[3], const int out[3])
{
    int x, y, i, between = 0;
    for (y = 0; y < TRY_SIDE; y++) {
        for (x = 0; x < TRY_SIDE; x++) {
            const uint8_t *seen = t->seen[y][x];
            /* Of the pixel's corners, how far the nearer and the farther are inside the line, in its own measure. */
            const float line = 0.7f * TRY_SIDE, near_ = line - 0.7f * (float)x - (float)y, far_ = near_ - 1.7f;
            if (far_ > 0.1f) {
                if (try_far(seen, in[0], in[1], in[2]) > 1) return 1;
            } else if (near_ < -0.1f) {
                if (try_far(seen, out[0], out[1], out[2]) > 1) return 1;
            } else {
                for (i = 0; i < 3; i++) {
                    if (seen[i] + 1 < (in[i] < out[i] ? in[i] : out[i]) || seen[i] > (in[i] > out[i] ? in[i] : out[i]) + 1) return 1;
                }
                between += try_far(seen, in[0], in[1], in[2]) > 4 && try_far(seen, out[0], out[1], out[2]) > 4;
            }
        }
    }
    return between < TRY_SIDE / 4;
}

static const char *samples_drawn(SamplesTrial *t)
{
    static const int in[3] = {200, 120, 40}, out[3] = {30, 60, 220};
    uint8_t first[TRY_SIDE][TRY_SIDE][4], pixel[4];
    int x, y;
    try_begin(t, out[0], out[1], out[2]);
    try_draw(t, 0, 0.0f, in[0], in[1], in[2]);
    try_end(t);
    if (try_edge(t, in, out)) return "an edge is not smooth, or a whole pixel is wrong";
    memcpy(first, t->seen, sizeof(first));
    /* Another pass, over one corner of it. */
    try_begin(t, -1, 0, 0);
    glEnable(GL_SCISSOR_TEST);
    glScissor(TRY_SIDE - 6, TRY_SIDE - 6, 6, 6);
    try_draw(t, 2, 0.0f, 10, 250, 10);
    glDisable(GL_SCISSOR_TEST);
    try_end(t);
    for (y = 0; y < TRY_SIDE; y++) {
        for (x = 0; x < TRY_SIDE; x++) {
            const int drawn = x >= TRY_SIDE - 6 && y >= TRY_SIDE - 6;
            const uint8_t *was = first[y][x];
            if (drawn ? try_far(t->seen[y][x], 10, 250, 10) > 1 : try_far(t->seen[y][x], was[0], was[1], was[2]) > 1)
                return "a second pass does not keep the first";
        }
    }
    try_begin(t, 0, 0, 0);
    try_draw(t, 0, 0.0f, in[0], in[1], in[2]);
    if (samples_check("seam")) glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    try_draw(t, 1, 0.0f, in[0], in[1], in[2]);
    try_end(t);
    if (try_all(t, in[0], in[1], in[2]) > 2) return "a seam shows between two triangles";
    /* The nearer half first, then all of it farther off. */
    try_begin(t, 0, 0, 0);
    if (!samples_check("depth")) glEnable(GL_DEPTH_TEST);
    try_draw(t, 0, -0.5f, in[0], in[1], in[2]);
    try_draw(t, 2, 0.5f, out[0], out[1], out[2]);
    glDisable(GL_DEPTH_TEST);
    try_end(t);
    if (try_edge(t, in, out)) return "its depth buffer does not hide";
    /* The subtraction, from each sample. */
    try_begin(t, out[0], out[1], out[2]);
    try_draw(t, 0, 0.0f, in[0], in[1], in[2]);
    glEnable(GL_BLEND);
    gl_BlendEquation(GL_FUNC_REVERSE_SUBTRACT);
    glBlendFunc(GL_ONE, GL_ONE);
    try_draw(t, 2, 0.0f, 20, 20, 20);
    gl_BlendEquation(GL_FUNC_ADD);
    glDisable(GL_BLEND);
    try_end(t);
    {
        static const int less_in[3] = {180, 100, 20}, less_out[3] = {10, 40, 200};
        return try_edge(t, less_in, less_out) ? "a subtraction comes out wrong" : NULL;
    }
}

/* The reason the trial failed, or NULL. */
static const char *samples_trial(void)
{
    static SamplesTrial t;
    const char *why = NULL;
    GLint bound = 0;
    memset(&t, 0, sizeof(t));
    while (glGetError() != GL_NO_ERROR) continue;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    t.texture = make_texture(GL_RGBA8, TRY_SIDE, TRY_SIDE, GL_RGBA, GL_UNSIGNED_BYTE);
    glBindTexture(GL_TEXTURE_2D, (GLuint)bound);
    t.plain = make_framebuffer(t.texture);
    t.name = try_link(&t.corners, &t.color);
    t.fbo = make_tiled(t.texture);
    if (t.fbo) {
        gl_GenRenderbuffers(1, &t.depth);
        gl_BindRenderbuffer(GL_RENDERBUFFER, t.depth);
        tile_storage(GL_RENDERBUFFER, tile_samples, GL_DEPTH_COMPONENT24, TRY_SIDE, TRY_SIDE);
        gl_BindRenderbuffer(GL_RENDERBUFFER, 0);
        gl_BindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t.depth);
        if (samples_check("wrong")) { /* as a driver that forgets them */
            gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.texture, 0);
            gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
        }
    }
    if (!t.plain || !t.fbo || !t.name) why = "it could not be made";
    if (!why) why = samples_drawn(&t);
    if (samples_check("error")) glEnable(0xffff);
    if (glGetError() != GL_NO_ERROR) why = "an OpenGL error";
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (t.fbo) gl_DeleteFramebuffers(1, &t.fbo);
    if (t.plain) gl_DeleteFramebuffers(1, &t.plain);
    if (t.depth) gl_DeleteRenderbuffers(1, &t.depth);
    if (t.texture) glDeleteTextures(1, &t.texture);
    if (t.name) gl_DeleteProgram(t.name);
    gl_UseProgram(program);
    return why;
}

/* Before the first framebuffer of so many samples in a context. */
static void samples_try(void)
{
    const unsigned long long began = SoftGpu_Clock ? SoftGpu_Clock() : 0;
    const char *why;
    if (!tile_msaa || !samples || (samples_tried & 1u << samples)) return;
    samples_tried |= 1u << samples;
    why = samples_trial();
    fprintf(stderr, "memories-pc: OpenGL picture: %dx anti-aliasing: the driver was tried in %u us: %s\n", samples,
            SoftGpu_Clock ? (unsigned)(SoftGpu_Clock() - began) : 0u, why ? why : "the samples stay in the tiles");
    if (!why) return;
    fprintf(stderr, "memories-pc: OpenGL picture: anti-aliasing in renderbuffers, which is slower on a phone\n");
    tile_msaa = tile_used = 0;
}

/* A multisampled framebuffer w x h pixels of `samples` samples, whose picture
 * the texture gets, by itself or where it is resolved; 0 if none. */
static GLuint make_multisampled(GLuint texture, int w, int h, GLuint *buffer_out)
{
    GLuint fbo, buffer;
    *buffer_out = 0;
    samples_try();
    if (tile_msaa && (fbo = make_tiled(texture))) return fbo;
    tile_msaa = 0; /* until another context: not tried each time */
    framebuffers_made++;
    gl_GenRenderbuffers(1, &buffer);
    gl_BindRenderbuffer(GL_RENDERBUFFER, buffer);
    while (glGetError() != GL_NO_ERROR) continue;
    gl_RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
    gl_BindRenderbuffer(GL_RENDERBUFFER, 0);
    if (glGetError() != GL_NO_ERROR) { /* out of video memory, say: none */
        fprintf(stderr, "memories-pc: OpenGL picture: no room for %dx anti-aliasing at this resolution\n", samples);
        gl_DeleteRenderbuffers(1, &buffer);
        return 0;
    }
    gl_GenFramebuffers(1, &fbo);
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, buffer);
    if (gl_CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "memories-pc: OpenGL picture: %dx anti-aliasing framebuffer incomplete\n", samples);
        gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl_DeleteFramebuffers(1, &fbo);
        gl_DeleteRenderbuffers(1, &buffer);
        return 0;
    }
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    *buffer_out = buffer;
    return fbo;
}

static void free_multisampled(GLuint *fbo, GLuint *buffer)
{
    if (*fbo) gl_DeleteFramebuffers(1, fbo);
    if (*buffer) gl_DeleteRenderbuffers(1, buffer);
    *fbo = *buffer = 0;
}

/* Pixels x,y,w,h of a multisampled framebuffer into its texture's; with no
 * buffer of its own (tile_msaa) they are there once it is not drawn into. */
static void resolve(GLuint from, GLuint buffer_of, GLuint to, int x, int y, int w, int h)
{
    glDisable(GL_SCISSOR_TEST);
    if (!buffer_of) {
        gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
        return;
    }
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, from);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
    gl_BlitFramebuffer(x, y, x + w, y + h, x, y, x + w, y + h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    stats.resolves++;
    stats.resolve_px += (double)w * h * samples;
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* Words x,y,w,h of the picture into its texture, before they are read. */
static void picture_resolve(int x, int y, int w, int h)
{
    if (picture_ms_fbo) resolve(picture_ms_fbo, picture_ms_buffer, picture_fbo, x * scale, y * scale, w * scale, h * scale);
}

/* Pixels x,y,w,h of the picture into its texture, before something outside
 * a replay reads them (clipped to the picture). */
static void picture_resolve_pixels(int x, int y, int w, int h)
{
    int x1 = x + w, y1 = y + h;
    if (!picture_ms_fbo || !picture_unresolved) return;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > SOFT_GPU_WIDTH * scale) x1 = SOFT_GPU_WIDTH * scale;
    if (y1 > SOFT_GPU_HEIGHT * scale) y1 = SOFT_GPU_HEIGHT * scale;
    if (x1 > x && y1 > y) resolve(picture_ms_fbo, picture_ms_buffer, picture_fbo, x, y, x1 - x, y1 - y);
}

/* All of it: before the texture is read whole, or the multisampled
 * picture is dropped. */
static void picture_resolve_all(void)
{
    if (picture_ms_fbo && picture_unresolved) picture_resolve(0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT);
    picture_unresolved = 0;
}

/* Where the picture is drawn. */
static GLuint picture_draw(void)
{
    return picture_ms_fbo ? picture_ms_fbo : picture_fbo;
}

static void scene_pass_begins(GLuint fbo); /* gl_scene.inc */
static unsigned pass_count;

/* A target's framebuffer bound to be drawn into. With the samples in the
 * tiles the binding of another ends the pass, and that of the same one may,
 * by the extension's letter: it is left out. */
static void target_bind(GLuint fbo)
{
    if (es && samples) { /* asking costs a desktop's driver more than a phone's */
        GLint now = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &now);
        if ((GLuint)now == fbo) {
            if (tile_used) return;
        } else {
            pass_count++;
            stats.passes++;
        }
        gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
        if ((GLuint)now != fbo && tile_used) scene_pass_begins(fbo);
        return;
    }
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
}

/* The scale a start of the picture was refused at (0: none) and why
 * (MEMORIES_REFUSED_*, display.h), for the platform to take
 * (GlPicture_TakeRefusedScale) and fall back from. */
static int refused_scale, refused_why;

static void refuse_scale(int wanted, int why)
{
    refused_scale = wanted;
    refused_why = why;
}

/* MEMORIES_GL_FAIL_8X=1: the 8x targets fail as an out-of-memory driver would
 * (1); =msaa: only the 8x multisampled buffer does (2), so the picture is made
 * without anti-aliasing and a lower scale gets it back. To see the fallback
 * without a weak card (notes/pc-build.md). */
static int fail_8x_asked(void)
{
    static int asked = -1;
    if (asked < 0) {
        const char *env = getenv("MEMORIES_GL_FAIL_8X");
        asked = !env || !*env || !strcmp(env, "0") ? 0 : !strcmp(env, "msaa") ? 2 : 1;
    }
    return asked;
}

/* The lowest scale made to fail (0: none): MEMORIES_GL_FAIL_SCALE=N fails the
 * picture at N and above (4: 4x and 8x, so a refused 8x is followed by a
 * refused 4x), MEMORIES_GL_FAIL_8X=1 is N of 8. */
static int fail_from(void)
{
    static int from = -1;
    if (from < 0) {
        const char *env = getenv("MEMORIES_GL_FAIL_SCALE");
        from = env && *env ? atoi(env) : 0;
        if (from != 2 && from != 4 && from != 8) from = fail_8x_asked() == 1 ? 8 : 0;
    }
    return from;
}

/* The multisampled buffer at the picture's size, or 0 (also past the largest
 * renderbuffer, which make_multisampled would only learn from a GL error). A
 * buffer that does not fit costs the picture its samples, not its scale. */
static GLuint make_multisampled_fitting(GLuint texture, int w, int h, GLuint *buffer_out)
{
    GLint largest = 0;
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &largest);
    if (w > largest || h > largest) {
        fprintf(stderr, "memories-pc: OpenGL picture: %dx%d is beyond the largest renderbuffer (%d); no anti-aliasing\n",
                w, h, largest);
        return 0;
    }
    if (fail_8x_asked() == 2 && w == SOFT_GPU_WIDTH * 8) {
        fprintf(stderr, "memories-pc: OpenGL picture: no room for %dx anti-aliasing at this resolution (MEMORIES_GL_FAIL_8X)\n",
                samples);
        return 0;
    }
    return make_multisampled(texture, w, h, buffer_out);
}

/* The picture's colour targets, freed (what a failed start must not keep:
 * at 8x they are 128 MiB each). */
static void free_picture_targets(void)
{
    if (picture_fbo) gl_DeleteFramebuffers(1, &picture_fbo);
    if (picture_scratch_fbo) gl_DeleteFramebuffers(1, &picture_scratch_fbo);
    if (picture_texture) glDeleteTextures(1, &picture_texture);
    if (picture_scratch) glDeleteTextures(1, &picture_scratch);
    picture_fbo = picture_scratch_fbo = 0;
    picture_texture = picture_scratch = 0;
}

static void models_lapse(void);
static void scene_lapse(void); /* gl_models.inc */
static void plain_smoothed(int smooth); /* below, with plain_programs */

/* No room for a buffer of samples: none, and the programs for a picture without them. */
static void samples_lost(void)
{
    samples = 0;
    plain_smoothed(0);
}

/* The picture and its scratch copy at the scale, made or remade. A refusal
 * leaves no picture (scale 0) and is noted for the platform, which asks for
 * the next scale down (refused_scale); the multisampled buffer alone failing
 * costs samples, never the scale. */
static int make_picture(int wanted)
{
    int w = SOFT_GPU_WIDTH * wanted, h = SOFT_GPU_HEIGHT * wanted;
    GLint largest = 0;
    if (wanted == scale) return 1;
    if (es && wanted > 4) {
        /* A phone's memory: at 8x the picture and its scratch copy are
         * 128 MiB each, before anti-aliasing and widescreen's targets. */
        fprintf(stderr, "memories-pc: OpenGL picture: %dx is beyond OpenGL ES's 4x\n", wanted);
        refuse_scale(wanted, MEMORIES_REFUSED_ES);
        return 0;
    }
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &largest);
    if (w > largest || h > largest) {
        fprintf(stderr, "memories-pc: OpenGL picture: %dx is beyond the largest texture (%d)\n", wanted, largest);
        refuse_scale(wanted, MEMORIES_REFUSED_SIZE);
        return 0;
    }
    wide_free(); /* their textures are at the old scale */
    capture_rect[2] = capture_rect[3] = 0; /* so is the capture's */
    free_multisampled(&picture_ms_fbo, &picture_ms_buffer);
    picture_unresolved = 0; /* drawn again from VRAM (resync) */
    free_picture_targets();
    while (glGetError() != GL_NO_ERROR) continue;
    picture_texture = make_texture(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE);
    picture_scratch = make_texture(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE);
    if (glGetError() != GL_NO_ERROR || (fail_from() && wanted >= fail_from())) { /* out of video memory */
        fprintf(stderr, "memories-pc: OpenGL picture: no room for the %dx picture%s\n", wanted,
                fail_from() && wanted >= fail_from() ? " (MEMORIES_GL_FAIL_*)" : "");
        free_picture_targets();
        scale = 0;
        refuse_scale(wanted, MEMORIES_REFUSED_ROOM);
        return 0;
    }
    picture_fbo = make_framebuffer(picture_texture);
    picture_scratch_fbo = make_framebuffer(picture_scratch);
    if (!picture_fbo || !picture_scratch_fbo) {
        free_picture_targets();
        scale = 0;
        refuse_scale(wanted, MEMORIES_REFUSED_ROOM);
        return 0;
    }
    samples = samples_given; /* what the last scale could not make, this one may */
    if (samples && !(picture_ms_fbo = make_multisampled_fitting(picture_texture, w, h, &picture_ms_buffer)))
        samples_lost(); /* no room: drawn without, until the setting or the scale changes */
    else
        plain_smoothed(samples != 0); /* they were lost at another scale */
    scale = wanted;
    models_lapse();
    scene_lapse();
    samples_scale = wanted; /* made at this scale: set_samples has nothing to redo */
    return 1;
}

int GlPicture_TakeRefusedScale(int *why)
{
    int refused = refused_scale;
    if (why) *why = refused_why;
    refused_scale = refused_why = 0;
    return refused;
}

static void delete_names(void); /* every name the pass holds (below) */
static void forget_names(void);

/* Whether the context's GL_EXTENSIONS names `name`. */
static int has_extension(const char *name)
{
    const char *all = (const char *)glGetString(GL_EXTENSIONS), *at;
    size_t length = strlen(name);
    for (at = all; at && (at = strstr(at, name)); at += length) {
        if ((at == all || at[-1] == ' ') && (at[length] == ' ' || !at[length])) return 1;
    }
    return 0;
}

/* A start that failed half way: what it made deleted, nothing held. */
static int refuse(void)
{
    delete_names();
    forget_names();
    return 0;
}

int GlPicture_Init(void)
{
    const char *version = (const char *)glGetString(GL_VERSION), *choice = getenv("MEMORIES_GL_PICTURE"), *fetch;
    int major = 0;
    if (choice && !strcmp(choice, "0")) return 0;
    /* "OpenGL ES 3.2 ..." on ES, "3.3.0 ..." (no prefix) on desktop GL. */
    es = version && !strncmp(version, "OpenGL ES ", 10);
    if (es) { /* for a phone's log (logcat): what to look up when the shaders fail there */
        const char *renderer = (const char *)glGetString(GL_RENDERER);
        const char *glsl = (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION);
        fprintf(stderr, "memories-pc: OpenGL picture: %s on %s, %s\n", version, renderer ? renderer : "?",
                glsl ? glsl : "no GLSL version");
    }
    if (!version || sscanf(version + (es ? 10 : 0), "%d", &major) != 1 || major < 3) {
        fprintf(stderr, "memories-pc: OpenGL picture: needs %s 3.0, have %s\n", es ? "OpenGL ES" : "OpenGL",
                version ? version : "none");
        return 0;
    }
    if (!load_functions()) return 0;
    /* On ES the context is SDL's renderer's: without a vertex array of the
     * pass's own, unbind_attributes would turn off the attributes SDL's
     * draws use in the one there is (the menu and overlays would vanish). */
    if (es && (!glGenVertexArrays_ || !glBindVertexArray_ || !glDeleteVertexArrays_)) {
        fprintf(stderr, "memories-pc: OpenGL picture: no glGenVertexArrays, which OpenGL ES 3 has\n");
        return 0;
    }
    fetch_allowed = 0;
    fetch = getenv("MEMORIES_GL_FETCH");
    fetch_ext = es && fetch && !strncmp(fetch, "ext", 3) && has_extension("GL_EXT_shader_framebuffer_fetch"); /* `ext-sample` and so on, too */
    way_asked = !fetch ? WAY_NONE : !strcmp(fetch, "0") ? WAY_TWO : strstr(fetch, "sample") ? WAY_SAMPLE : strstr(fetch, "pixel") ? WAY_PIXEL :
                strstr(fetch, "join") ? WAY_JOIN : WAY_NONE;
    if (es && (fetch_ext || has_extension("GL_ARM_shader_framebuffer_fetch"))) {
        fetch_allowed = !fetch || strcmp(fetch, "0");
        if (!fetch_allowed) fprintf(stderr, "memories-pc: OpenGL picture: framebuffer fetch off (MEMORIES_GL_FETCH=0)\n");
    }
    {
        const char *tiles = getenv("MEMORIES_GL_TILE_MSAA");
        tile_texture = (void (APIENTRY *)(GLenum, GLenum, GLenum, GLuint, GLint, GLsizei))SDL_GL_GetProcAddress("glFramebufferTexture2DMultisampleEXT");
        tile_storage = (void (APIENTRY *)(GLenum, GLsizei, GLenum, GLsizei, GLsizei))SDL_GL_GetProcAddress("glRenderbufferStorageMultisampleEXT");
        tile_parameter = (PFNGLGETRENDERBUFFERPARAMETERIVPROC)SDL_GL_GetProcAddress("glGetRenderbufferParameteriv");
        tile_msaa = es && tile_texture && tile_storage && tile_parameter && has_extension("GL_EXT_multisampled_render_to_texture");
        tile_used = 0;
        samples_tried = 0;
        msaa_whole = tiles && !strcmp(tiles, "old");
        tile_drop = tiles && !strcmp(tiles, "drop");
        if (tile_msaa && tiles && (msaa_whole || !strcmp(tiles, "0"))) tile_msaa = 0;
        if (es) fprintf(stderr, "memories-pc: OpenGL picture: anti-aliasing, if on, is in %s%s%s\n", tile_msaa ? "the tiles" : "renderbuffers",
                        tiles ? ", MEMORIES_GL_TILE_MSAA=" : "", tiles ? tiles : "");
    }
    {
        const char *late = getenv("MEMORIES_GL_LATE_FILLS");
        const char *offset = getenv("MEMORIES_GL_OFFSET"); /* 0: by derivatives all the same, to compare */
        plain_offset = es && has_extension("GL_OES_shader_multisample_interpolation") && (!offset || strcmp(offset, "0"));
        const char *copy = getenv("MEMORIES_GL_VRAM_COPY"), *driver = (const char *)glGetString(GL_RENDERER), *early = getenv("MEMORIES_GL_EARLY_COPIES");
        fills_late = !late || strcmp(late, "0");
        vram_steady = !copy || strcmp(copy, "always");
        blank_count = known_move_count = 0;
        draws_queued = 0;
        early_copies = early ? strcmp(early, "0") != 0 : driver && strstr(driver, "zink") != NULL; /* MEMORIES_GL_EARLY_COPIES=0 or 1: to compare */
        fill_count = 0;
    }
    if (!make_program(Settings_Get(SET_XBR) != 0)) return refuse();
    if (fetch_program) fprintf(stderr, "memories-pc: OpenGL picture: framebuffer fetch on (GL_%s_shader_framebuffer_fetch)%s\n", fetch_ext ? "EXT" : "ARM",
                                Settings_Get(SET_MSAA) && !way_asked ? ", but not with anti-aliasing" : "");
    vram_texture = make_texture(GL_R16UI, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_SHORT);
    vram_scratch = make_texture(GL_R16UI, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_SHORT);
    vram_fbo = make_framebuffer(vram_texture);
    vram_scratch_fbo = make_framebuffer(vram_scratch);
    if (!vram_fbo || !vram_scratch_fbo) return refuse();
    gl_GenBuffers(1, &buffer);
    if (glGenVertexArrays_ && glBindVertexArray_) glGenVertexArrays_(1, &vertex_array);
    if (es && !vertex_array) {
        fprintf(stderr, "memories-pc: OpenGL picture: no vertex array\n");
        return refuse();
    }
    if (!arena) arena = malloc(ARENA_WORDS * sizeof(uint32_t)); /* kept from before a lost context */
    if (!arena) return refuse();
    glBindTexture(GL_TEXTURE_2D, 0);
    on = 1;
    SoftGpu_SetRecorder(&recorder); /* records the first resync */
    fprintf(stderr, "memories-pc: OpenGL picture pass on (%s)\n", version);
    return 1;
}

/* --- replay: the primitives ---------------------------------------------- */
typedef struct GlVertex {
    float x, y, u, v;
    uint8_t r, g, b, flags;
    uint16_t page_x, page_y, clut_x, clut_y;
    uint16_t depth, blend, bank, unused;
    float q; /* PGXP: 1 / depth, with flag 32; else 1 */
    uint16_t bounds[4]; /* the primitive's texels: first u, v, last u, v */
} GlVertex;

/* A run of vertices drawn under one scissor and texture window, all of one
 * blending equation. */
typedef struct Run {
    size_t first, count;
    int clip[4], window[4], subtractive, pack; /* pack: the entry (index + 1) sampled, 0 none */
    int wide; /* the widescreen target it is drawn into, -1 the picture */
    int model; /* a model the GPU draws (gl_models.inc): its mesh + 1, 0 not one. Then it has no vertices here: */
    int model_row, model_bank;       /* its pose's row, and the bank it samples */
    unsigned model_stamp;            /* PackedMesh.stamp as it was gathered */
    int model_pack;                  /* and the packs' images on its polygons (`pack` is the picture's program's): 0 none, -1 a sheet
                                      * of them all, else one, the place + 1 in its mesh's list */
    size_t model_first, model_count; /* its part of model_order */
    int fetch; /* drawn with fetch_program (set by fetch_join, read only in a flush it joined) */
    int join;  /* a JOIN_: a layer of a stretch put together (gl_join.inc) */
    int scene; /* a mod's own scene (gl_scene.inc): its mark + 1; `model` is -1 then */
    int depth; /* what it is tested by against that: 0 nothing, SCENE_GROUND, or an entry of its table + 1 */
} Run;
enum { JOIN_NONE, JOIN_NORMAL, JOIN_SUBTRACT };
/* The widescreen target the primitive being read is drawn into, -1 the
 * picture (see "widescreen" below). */
static int wide_now = -1;

static GlVertex *vertices;
static size_t vertex_count, vertex_room;
static Run *runs;
static size_t run_count, run_room;

/* The drawing state, as soft_gpu.c keeps it, across batches and frames. */
static struct DrawState {
    int clip_x1, clip_y1, clip_x2, clip_y2;
    int offset_x, offset_y;
    int page_x, page_y, blend, depth, bank;
    int window_mask_x, window_mask_y, window_x, window_y;
    int clut_x, clut_y;
    int pack; /* the pack entry the primitive being read samples, 0 none */
    int glyph; /* the page word has HD text's mark (hd_text.h) */
    int fade;  /* the polygon being read fades (soft_gpu.h), 0 to 255 */
    int card;  /* it is a big card's own quad drawn at its exact place (Pgxp_CardBegin) */
    int boost; /* HD text drawn in place of a texture pack's image of it: darkened more (below) */
    int burn;  /* the polygon goes with a card burning away: its entry in burn_box (1 to 15), 0 none */
} state;

/* The cards burning away (soft_gpu.h) whose art is in the batch being gathered: the rectangle in the picture's pixels and how far, the shader's per-pixel burn. Cleared as the batch is drawn. */
static float burn_box[16][4], burn_par[16][2];
static int burn_count;

typedef struct Vertex {
    int x, y, r, g, b, u, v;
    int precise;     /* PGXP: fx, fy and q hold where the vertex really is */
    int hidden;      /* ...of a polygon that is not drawn, if all its corners say so */
    int kept;        /* ...and it is the big card's, drawn at its exact place (Pgxp_CardBegin) */
    float fx, fy, q;
    int sized;       /* HD text drawn at the size shown: su, sv are the texel, not u, v */
    float su, sv;
} Vertex;

/* PGXP (pc/compat/pgxp.h): the batch being read, and the precise vertices
 * recorded for it, by word index, in order. */
static const uint32_t *batch_words;
static const PgxpVertex *batch_precise;
static size_t batch_precise_count;
static const PgxpEdge *batch_edges;
static size_t batch_edge_count;
static int positions; /* corners stand at their exact places (`pgxp` 2) */
static size_t batch_precise_next; /* where the last search ended: the next is usually just past it */

/* The precise position of the vertex whose position word is `word`, if the
 * batch has one for it. */
static void find_precise(Vertex *vertex, const uint32_t *word)
{
    size_t low = 0, high = batch_precise_count;
    uint32_t index;
    vertex->precise = vertex->hidden = vertex->kept = 0;
    if (!batch_precise_count || !batch_words || word < batch_words) return;
    index = (uint32_t)(word - batch_words);
    /* The words are read in order, so the vertex sought is mostly the one
     * after the last found: a search over the batch's list only otherwise. */
    if (batch_precise_next <= batch_precise_count &&
        (batch_precise_next == 0 || PGXP_VERTEX_WORD(batch_precise[batch_precise_next - 1]) < index)) {
        low = batch_precise_next;
        while (low < batch_precise_count && PGXP_VERTEX_WORD(batch_precise[low]) < index) low++;
        high = low;
    }
    while (low < high) {
        size_t middle = (low + high) / 2;
        if (PGXP_VERTEX_WORD(batch_precise[middle]) < index) low = middle + 1;
        else high = middle;
    }
    batch_precise_next = low < batch_precise_count && PGXP_VERTEX_WORD(batch_precise[low]) == index ? low + 1 : low;
    if (low < batch_precise_count && PGXP_VERTEX_WORD(batch_precise[low]) == index && batch_precise[low].w != 0) {
        vertex->precise = 1;
        vertex->kept = (batch_precise[low].index & PGXP_VERTEX_KEPT) != 0;
        vertex->fx = batch_precise[low].x + (float)state.offset_x;
        vertex->fy = batch_precise[low].y + (float)state.offset_y;
        vertex->hidden = batch_precise[low].w < 0;
        vertex->q = 1.0f / (vertex->hidden ? -batch_precise[low].w : batch_precise[low].w);
    }
}
/* The texels of the primitive being read (GlVertex's bounds). */
static int bounds_now[4];

/* A subtractive primitive is a run of its own: its two passes (opaque
 * texels, then the semi-transparent ones) must not straddle a later
 * primitive that overlaps it. (With framebuffer fetch it has one pass, and
 * fetch_join joins the runs again.) */
static int scene_now; /* Run.depth of what is read (gl_scene.inc) */
static int scene_hiding; /* and that it is not drawn, a skin is in its place */
static int run_matches(const Run *run, int subtractive)
{
    return !subtractive && run->depth == scene_now && run->clip[0] == state.clip_x1 && run->clip[1] == state.clip_y1 && run->clip[2] == state.clip_x2 &&
           run->clip[3] == state.clip_y2 && run->window[0] == state.window_mask_x &&
           run->window[1] == state.window_mask_y && run->window[2] == state.window_x &&
           run->window[3] == state.window_y && run->subtractive == subtractive && run->pack == state.pack &&
           run->wide == wide_now && !run->model;
}

static GlVertex *push_vertices(size_t n, int subtractive)
{
    GlVertex *out;
    if (scene_hiding) return NULL;
    if (vertex_count + n > vertex_room) {
        size_t room = vertex_room ? vertex_room * 2 : 4096;
        GlVertex *more;
        while (room < vertex_count + n) room *= 2;
        more = realloc(vertices, room * sizeof(*vertices));
        if (!more) return NULL;
        vertices = more;
        vertex_room = room;
    }
    if (!run_count || !run_matches(&runs[run_count - 1], subtractive)) {
        Run *run;
        if (run_count == run_room) {
            size_t room = run_room ? run_room * 2 : 64;
            Run *more = realloc(runs, room * sizeof(*runs));
            if (!more) return NULL;
            runs = more;
            run_room = room;
        }
        run = &runs[run_count++];
        memset(run, 0, sizeof(*run));
        run->first = vertex_count;
        run->clip[0] = state.clip_x1;
        run->clip[1] = state.clip_y1;
        run->clip[2] = state.clip_x2;
        run->clip[3] = state.clip_y2;
        run->window[0] = state.window_mask_x;
        run->window[1] = state.window_mask_y;
        run->window[2] = state.window_x;
        run->window[3] = state.window_y;
        run->subtractive = subtractive;
        run->pack = state.pack;
        run->wide = wide_now;
        run->depth = scene_now;
    }
    runs[run_count - 1].count += n;
    out = vertices + vertex_count;
    vertex_count += n;
    memset(out, 0, n * sizeof(*out));
    return out;
}

/* HD text (flag 16) reads its palette at whatever index its atlas holds
 * under the pixel, 0 to 255 (an 8-bit texture), a neighbouring glyph's or
 * label's too where the pixel's centre lies past its own (the atlas is not
 * clamped to it); word_at wraps it at x 1023. The software GPU settled only
 * the entries the console's own texels index (texture_rects): the row
 * whole, before its draw (flush_runs hands the patch over first). */
static void ink_palette(void)
{
    SoftGpu_Settle(state.clut_x, state.clut_y, 256, 1);
}

static void set_vertex(GlVertex *out, float x, float y, float u, float v, const Vertex *from, int flags)
{
    out->x = x;
    out->y = y;
    out->u = u;
    out->v = v;
    out->r = (uint8_t)from->r;
    out->g = (uint8_t)from->g;
    out->b = (uint8_t)from->b;
    out->flags = (uint8_t)(flags | (state.pack ? 8 : 0));
    out->page_x = (uint16_t)state.page_x;
    out->page_y = (uint16_t)state.page_y;
    out->clut_x = (uint16_t)state.clut_x;
    out->clut_y = (uint16_t)state.clut_y;
    out->depth = (uint16_t)state.depth;
    out->blend = (uint16_t)state.blend;
    out->bank = (uint16_t)state.bank;
    /* The fade in the low byte; bit 8 marks a big card's quad (the shader
     * averages a shrunk pack image only for those). */
    out->unused = (uint16_t)(state.fade | (state.card ? 256 : 0) | (state.boost ? 512 : 0) | (state.burn << 10));
    out->q = (flags & 32) ? from->q : 1.0f;
    out->bounds[0] = (uint16_t)bounds_now[0];
    out->bounds[1] = (uint16_t)bounds_now[1];
    out->bounds[2] = (uint16_t)bounds_now[2];
    out->bounds[3] = (uint16_t)bounds_now[3];
}

static int drawn_multisampled(void); /* the target of the primitive being read (below) */

/* A triangle as the software pass rasterizes it: its edges are tested at
 * the picture pixels' integer corners, GL tests at their centres, so the
 * vertices move by half a pixel. Attributes move with them.
 * With anti-aliasing a pixel is drawn as much as its area is covered, and
 * that move would leave half of every pixel along an edge on a pixel
 * boundary uncovered (a column of what lies beneath between a quad and a
 * rectangle beside it: the duel's stone bar at x 192). There the vertices
 * stay where they are, and the fragment shader takes the attributes half a
 * pixel up and left (flag 64): at the pixel's corner, the same values. */
static void triangle(const Vertex *a, const Vertex *b, const Vertex *c, int flags)
{
    float shift;
    const Vertex *v[3] = {a, b, c};
    int min_x, max_x, min_y, max_y, i;
    GlVertex *out;
    int64_t area = (int64_t)(b->x - a->x) * (c->y - a->y) - (int64_t)(b->y - a->y) * (c->x - a->x);
    /* Flat in whole pixels, a triangle at exact places need not be. */
    if (positions && a->precise && b->precise && c->precise) {
        const float at[3][2] = {{a->fx, a->fy}, {b->fx, b->fy}, {c->fx, c->fy}};
        if (Pgxp_Area(at[0], at[1], at[2]) == 0) return;
    } else if (area == 0) {
        return;
    }
    min_x = a->x < b->x ? (a->x < c->x ? a->x : c->x) : (b->x < c->x ? b->x : c->x);
    max_x = a->x > b->x ? (a->x > c->x ? a->x : c->x) : (b->x > c->x ? b->x : c->x);
    min_y = a->y < b->y ? (a->y < c->y ? a->y : c->y) : (b->y < c->y ? b->y : c->y);
    max_y = a->y > b->y ? (a->y > c->y ? a->y : c->y) : (b->y > c->y ? b->y : c->y);
    if (max_x - min_x > 1023 || max_y - min_y > 511) return;
    out = push_vertices(3, (flags & 2) && state.blend == 2);
    if (!out) return;
    /* PGXP: a textured polygon with all its depths is drawn in perspective
     * (flag 32, set by polygon()); a precise vertex stands where it really is. */
    if (!(a->precise && b->precise && c->precise)) flags &= ~32;
    shift = 0.5f;
    if (drawn_multisampled()) {
        shift = 0.0f;
        flags |= 64;
    }
    if (flags & 16) ink_palette();
    for (i = 0; i < 3; i++) {
        float x = v[i]->precise ? v[i]->fx * (float)scale + shift : (float)(v[i]->x * scale) + shift;
        float y = v[i]->precise ? v[i]->fy * (float)scale + shift : (float)(v[i]->y * scale) + shift;
        set_vertex(&out[i], x, y, v[i]->sized ? v[i]->su : (float)v[i]->u, v[i]->sized ? v[i]->sv : (float)v[i]->v,
                   v[i], flags);
    }
}

/* Which end of the first triangle's texels (u, or v with `axis` 1) the
 * console never draws: the rasterizer stops short of the right and bottom
 * edges, so where the texels grow towards them, the last (1); where they
 * shrink a texel or more a pixel, the first (2), as a mirrored sprite; else
 * neither (0). A flat or degenerate triangle counts as growing. */
static int texel_left_out(const Vertex *v, int axis)
{
    long long dx1 = v[1].x - v[0].x, dy1 = v[1].y - v[0].y, dx2 = v[2].x - v[0].x, dy2 = v[2].y - v[0].y;
    long long dt1 = axis ? v[1].v - v[0].v : v[1].u - v[0].u, dt2 = axis ? v[2].v - v[0].v : v[2].u - v[0].u;
    long long area = dx1 * dy2 - dx2 * dy1;
    long long across = dt1 * dy2 - dt2 * dy1, down = dx1 * dt2 - dx2 * dt1; /* times the area */
    long long slope = across ? across : down;
    if (!area || !slope || (slope > 0) == (area > 0)) return 1;
    return (slope < 0 ? -slope : slope) >= (area < 0 ? -area : area) ? 2 : 0;
}

/* A block of pixels x,y,w,h in picture units with the given corners' texels. */
/* A block of pixels x,y,w,h in picture units, texels u0,v0 to u1,v1 across
 * it. The software pass takes a rectangle's texel at each pixel's corner
 * (i / scale from the first), GL interpolates at the centre: the texels
 * move back by half a pixel so the two agree, which shows where a pack's
 * image is sampled between texels. */
static void block(int x, int y, int w, int h, int u0, int v0, int u1, int v1, const Vertex *color, int flags)
{
    GlVertex *out = push_vertices(6, (flags & 2) && state.blend == 2);
    float x0 = (float)x, y0 = (float)y, x1 = (float)(x + w), y1 = (float)(y + h);
    float half = 0.5f / (float)scale;
    float s0 = (float)u0 - half, t0 = (float)v0 - half, s1 = (float)u1 - half, t1 = (float)v1 - half;
    if (!out) return;
    if (flags & 16) ink_palette();
    bounds_now[0] = u0;
    bounds_now[1] = v0;
    bounds_now[2] = u1 - 1;
    bounds_now[3] = v1 - 1;
    set_vertex(&out[0], x0, y0, s0, t0, color, flags);
    set_vertex(&out[1], x1, y0, s1, t0, color, flags);
    set_vertex(&out[2], x1, y1, s1, t1, color, flags);
    set_vertex(&out[3], x0, y0, s0, t0, color, flags);
    set_vertex(&out[4], x1, y1, s1, t1, color, flags);
    set_vertex(&out[5], x0, y1, s0, t1, color, flags);
}

static void set_color(Vertex *vertex, uint32_t word)
{
    vertex->r = word & 0xff;
    vertex->g = (word >> 8) & 0xff;
    vertex->b = (word >> 16) & 0xff;
}

static void set_position(Vertex *vertex, uint32_t word)
{
    vertex->x = (((int32_t)(word << 21)) >> 21) + state.offset_x;
    vertex->y = (((int32_t)(word << 5)) >> 21) + state.offset_y;
}

static void set_page(uint32_t value, int polygon)
{
    /* Bits 11-14 name a texture bank, and a polygon's bit 10 banks 16-31
     * (soft_gpu.h); one never made is VRAM. */
    int bank = (int)((value >> 11) & 15) | (polygon ? (int)((value >> 10) & 1) << 4 : 0);
    state.bank = bank && SoftGpu_BankPixels(bank) ? bank : 0;
    state.page_x = (value & 0xf) * 64;
    state.page_y = ((value >> 4) & 1) * 256;
    state.blend = (value >> 5) & 3;
    state.depth = (value >> 7) & 3;
    if (state.depth == 3) state.depth = 2;
    state.glyph = (value & HD_TEXT_MARK) != 0;
}

static void name_over_panel(int x, int y, int width, int height, int u0, int v0, int w, int h, const Vertex *color,
                            int flags);

/* The size in device pixels of the plate a quad draws, when it is the whole
 * plate of a card (texels 96 x 14), upright and exact: its top and left
 * edges. 0 for any other. */
static int plate_pixels(const Vertex *v, int *width, int *height)
{
    float x[3], y[3], dx1, dy1, dx2, dy2;
    int i;
    if (!v[0].kept || !v[1].kept || !v[2].kept || !v[3].kept) return 0;
    if (v[1].u - v[0].u != CARD_TITLE_WIDTH - 1 || v[2].v - v[0].v != CARD_TITLE_HEIGHT - 1) return 0;
    for (i = 0; i < 3; i++) {
        x[i] = v[i].fx * (float)scale;
        y[i] = v[i].fy * (float)scale;
    }
    dx1 = x[1] - x[0];
    dy1 = y[1] - y[0];
    dx2 = x[2] - x[0];
    dy2 = y[2] - y[0];
    if (dx1 < 4.0f || dy2 < 3.0f || dy1 > 1.0f || dy1 < -1.0f || dx2 > 1.0f || dx2 < -1.0f) return 0;
    *width = (int)(dx1 + 0.5f);
    *height = (int)(dy2 + 0.5f);
    return 1;
}

static size_t polygon(const uint32_t *words, size_t count)
{
    uint32_t command = words[0] >> 24;
    int quad = command & 8, textured = command & 4, shaded = command & 0x10;
    int vertices_n = quad ? 4 : 3, i;
    int piece[8];   /* a quad's place and texels, before HD text moves them: x0, y0, x1, y1, u0, v0, u1, v1 */
    size_t need = (size_t)vertices_n * (1 + (textured ? 1 : 0)) + (shaded ? (size_t)vertices_n : 1);
    size_t at = 0;
    int flags = (command & 3) | (textured ? 4 : 0);
    Vertex v[4];
    int exact;
    if (count < need) return 0;
    memset(v, 0, sizeof(v));
    for (i = 0; i < vertices_n; i++) {
        if (i == 0 || shaded) {
            set_color(&v[i], words[at++]);
        } else {
            v[i].r = v[0].r;
            v[i].g = v[0].g;
            v[i].b = v[0].b;
        }
        set_position(&v[i], words[at]);
        find_precise(&v[i], words + at);
        at++;
        if (textured) {
            uint32_t word = words[at++];
            v[i].u = word & 0xff;
            v[i].v = (word >> 8) & 0xff;
            if (i == 0) {
                state.clut_x = ((word >> 16) & 0x3f) * 16;
                state.clut_y = (word >> 22) & 0x1ff;
            } else if (i == 1) {
                set_page(word >> 16, 1);
            } else if (i == 2) {
                state.fade = (int)(word >> 16);
            }
        }
    }
    /* Only a primitive sampling a bank can fade: retail never names one. */
    state.fade = textured && state.bank ? SoftGpu_FadeOf((uint32_t)state.fade) : 0;
    piece[0] = piece[2] = v[0].x;
    piece[1] = piece[3] = v[0].y;
    piece[4] = piece[6] = v[0].u;
    piece[5] = piece[7] = v[0].v;
    for (i = 1; i < vertices_n; i++) {
        if (v[i].x < piece[0]) piece[0] = v[i].x;
        if (v[i].y < piece[1]) piece[1] = v[i].y;
        if (v[i].x > piece[2]) piece[2] = v[i].x;
        if (v[i].y > piece[3]) piece[3] = v[i].y;
        if (v[i].u < piece[4]) piece[4] = v[i].u;
        if (v[i].v < piece[5]) piece[5] = v[i].v;
        if (v[i].u > piece[6]) piece[6] = v[i].u;
        if (v[i].v > piece[7]) piece[7] = v[i].v;
    }
    if (textured && state.bank) {   /* a card burning away takes the art on it with it (soft_gpu.h) */
        const int mx = ((int)piece[0] + (int)piece[2]) / 2 - state.offset_x, my = ((int)piece[1] + (int)piece[3]) / 2 - state.offset_y;
        const int extra = SoftGpu_RegionFadeFlat(mx, my);
        const SoftGpuFadeRegion *dissolve = SoftGpu_RegionDissolve(mx, my);
        if (extra > state.fade) state.fade = extra;
        if (dissolve) {   /* a burning card's art: burnt away grain by grain in the shader, over the card's rectangle */
            const float box[4] = {(float)(dissolve->cx0 + state.offset_x) * (float)scale, (float)(dissolve->cy0 + state.offset_y) * (float)scale,
                                  (float)(dissolve->cx1 + state.offset_x) * (float)scale, (float)(dissolve->cy1 + state.offset_y) * (float)scale};
            const float progress = (float)dissolve->amount / 255.0f;
            int k;
            for (k = 1; k <= burn_count; k++)
                if (burn_box[k][0] == box[0] && burn_box[k][1] == box[1] && burn_box[k][2] == box[2] && burn_box[k][3] == box[3] && burn_par[k][0] == progress && burn_par[k][1] == dissolve->seed) break;
            if (k > burn_count && burn_count < 15) {
                burn_count = k;
                memcpy(burn_box[k], box, sizeof(box));
                burn_par[k][0] = progress;
                burn_par[k][1] = dissolve->seed;
            }
            if (k <= burn_count) state.burn = k;
            else if (dissolve->amount > state.fade) state.fade = dissolve->amount;   /* (no room: it fades whole) */
        }
    }
    state.pack = textured ? (state.bank
        ? (scale > 1 ? TexturePack_BankEntryForRegion(state.bank, state.page_x, state.page_y, state.depth, state.clut_x,
                                                      state.clut_y, piece[4], piece[5], piece[6], piece[7]) : 0)
        : TexturePack_EntryFor(state.page_x, state.page_y, state.depth, state.clut_x, state.clut_y, v[0].u, v[0].v)) : 0;
    if (quad && textured && hd_hud && !state.bank &&
        (!state.pack || HdText_CardStat(state.depth, state.page_x, state.page_y, state.clut_x, state.clut_y))) {
        /* A digit or the panel drawn as a quad (a clip-tested field card):
         * a texture pack's image, where one paints it, comes first (but for
         * the big card's own numbers: HdText_CardStat). A card
         * drawn at its exact place (all four corners precise, Pgxp_CardBegin)
         * is a sprite whose texels run u0..u0+w-1 over a quad w wide: the
         * texels it shows are the whole w x h, the last column and row
         * included (a rectangle says so, block()), which the HD picture is
         * asked for first. */
        int u0 = v[0].u, v0 = v[0].v, u1 = v[0].u, v1 = v[0].v, atlas_u, atlas_v;
        int whole = v[0].kept && v[1].kept && v[2].kept && v[3].kept;
        const int over_pack = state.pack != 0;
        for (i = 1; i < 4; i++) {
            if (v[i].u < u0) u0 = v[i].u;
            if (v[i].v < v0) v0 = v[i].v;
            if (v[i].u > u1) u1 = v[i].u;
            if (v[i].v > v1) v1 = v[i].v;
        }
        if (whole && !HdText_Hud(state.depth, state.page_x, state.page_y, state.clut_x, state.clut_y, u0, v0,
                                 u1 - u0 + 1, v1 - v0 + 1, scale, &atlas_u, &atlas_v)) {
            whole = 0;
        }
        if (whole || HdText_Hud(state.depth, state.page_x, state.page_y, state.clut_x, state.clut_y, u0, v0, u1 - u0,
                                v1 - v0, scale, &atlas_u, &atlas_v)) {
            for (i = 0; i < 4; i++) {
                v[i].u = atlas_u + v[i].u - u0 + (whole && v[i].u == u1);
                v[i].v = atlas_v + v[i].v - v0 + (whole && v[i].v == v1);
            }
            state.pack = 0; /* HD text over a pack's image, for the big card's numbers */
            state.boost = over_pack;
            flags |= 16;
        }
    }
    if (!(flags & 16) && quad && textured && state.glyph && hd_text && state.depth == 0) {
        /* A turned or leaning glyph: 16 texels across for the large font. */
        int atlas_u, atlas_v, u0 = v[0].u, v0 = v[0].v;
        if (HdText_Cell(state.bank, state.page_x, state.page_y, v[1].u - u0 > 8, u0, v0, scale, &atlas_u, &atlas_v)) {
            for (i = 0; i < 4; i++) {
                v[i].u = atlas_u + v[i].u - u0;
                v[i].v = atlas_v + v[i].v - v0;
            }
            state.pack = 0;
            flags |= 16;
        }
    } else if (!(flags & 16) && textured && hd_text && state.depth == 0 && !state.bank) {
        /* A card's title plate, whole or a piece of the turning card. */
        int atlas_u, atlas_v, title_u, title_v, title_card, plate_w, plate_h;
        float sized_u, sized_v, step_u, step_v;
        if (quad && plate_pixels(v, &plate_w, &plate_h) &&
            (plate_w < CARD_TITLE_WIDTH * scale * 0.95f || plate_h < CARD_TITLE_HEIGHT * scale * 0.95f) &&
            HdText_TitleSized(state.page_x, state.page_y, v[0].u, v[0].v, scale, plate_w, plate_h, &sized_u, &sized_v,
                              &step_u, &step_v, &title_u, &title_v, &title_card)) {
            /* A plate drawn smaller than its picture: the name set at the
             * size it shows, one atlas pixel to a pixel of the picture,
             * where the nearest texel of the large one skipped strokes. The
             * plate's last column and row end at the picture's edge. */
            if (CardLayout_TitleStyled(title_card)) flags |= 128;
            for (i = 0; i < 4; i++) {
                int du = v[i].u - title_u + (v[i].u - title_u == CARD_TITLE_WIDTH - 1);
                int dv = v[i].v - title_v + (v[i].v - title_v == CARD_TITLE_HEIGHT - 1);
                v[i].sized = 1;
                v[i].su = sized_u + (float)du * step_u;
                v[i].sv = sized_v + (float)dv * step_v;
            }
            state.pack = 0;
            flags |= 16;
        } else if (HdText_TitleCard(state.page_x, state.page_y, v[0].u, v[0].v, scale, &atlas_u, &atlas_v, &title_u,
                                    &title_v, &title_card)) {
            if (CardLayout_TitleStyled(title_card)) flags |= 128;
            /* Drawn at its exact place (Pgxp_CardBegin): the plate's last
             * column and row are shown too, as in the HUD's labels above. */
            {
                int whole = v[0].kept && v[1].kept && v[2].kept && (!quad || v[3].kept);
                for (i = 0; i < vertices_n; i++) {
                    int du = v[i].u - title_u, dv = v[i].v - title_v;
                    v[i].u = atlas_u + du + (whole && du == CARD_TITLE_WIDTH - 1);
                    v[i].v = atlas_v + dv + (whole && dv == CARD_TITLE_HEIGHT - 1);
                }
            }
            state.pack = 0;
            flags |= 16;
        }
    }
    if (!(flags & 16) && quad && textured && field_word && !state.bank) {
        /* The FIELD box's terrain word, when the active field renamed it:
         * checked and drawn even over a texture pack's own FIELD box, the
         * same rule HdText_TitleCard keeps for a card's name. */
        int u0 = v[0].u, v0 = v[0].v, u1 = v[0].u, v1 = v[0].v, atlas_u, atlas_v;
        for (i = 1; i < 4; i++) {
            if (v[i].u < u0) u0 = v[i].u;
            if (v[i].v < v0) v0 = v[i].v;
            if (v[i].u > u1) u1 = v[i].u;
            if (v[i].v > v1) v1 = v[i].v;
        }
        if (HdText_FieldWord(state.depth, state.page_x, state.page_y, state.clut_x, state.clut_y, u0, v0, u1 - u0,
                             v1 - v0, scale, &atlas_u, &atlas_v)) {
            for (i = 0; i < 4; i++) {
                v[i].u = atlas_u + v[i].u - u0;
                v[i].v = atlas_v + v[i].v - v0;
            }
            state.pack = 0;
            flags |= 16;
        }
    }
    bounds_now[0] = bounds_now[2] = v[0].u;
    bounds_now[1] = bounds_now[3] = v[0].v;
    for (i = 1; i < vertices_n; i++) {
        if (v[i].u < bounds_now[0]) bounds_now[0] = v[i].u;
        if (v[i].v < bounds_now[1]) bounds_now[1] = v[i].v;
        if (v[i].u > bounds_now[2]) bounds_now[2] = v[i].u;
        if (v[i].v > bounds_now[3]) bounds_now[3] = v[i].v;
    }
    /* A big card's own quad (Pgxp_CardBegin) is drawn at its exact place and
     * shows its whole texel footprint, the last column and row too, which
     * its inclusive corners stop one short of: the far edges go one texel
     * on, and the console's rule of the texels it leaves out below does
     * not apply (a quad shrunk to a pixel a texel would lose its first). */
    exact = textured && !(flags & 16) && v[0].kept && v[1].kept && v[2].kept && (!quad || v[3].kept);
    if (exact) {
        int hi_u = v[0].u, hi_v = v[0].v;
        for (i = 1; i < vertices_n; i++) {
            if (v[i].u > hi_u) hi_u = v[i].u;
            if (v[i].v > hi_v) hi_v = v[i].v;
        }
        for (i = 0; i < vertices_n; i++) {
            v[i].sized = 1;
            v[i].su = (float)v[i].u + (v[i].u == hi_u && hi_u > bounds_now[0]);
            v[i].sv = (float)v[i].v + (v[i].v == hi_v && hi_v > bounds_now[1]);
        }
    }
    /* The texels the console draws (as block() does for rectangles): past
     * them, an atlas holds the next picture. */
    for (i = 0; i < 2; i++) {
        int rule = !exact && bounds_now[i + 2] > bounds_now[i] ? texel_left_out(v, i) : 0;
        if (rule == 1) bounds_now[i + 2]--;
        if (rule == 2) bounds_now[i]++;
    }
    /* Both halves of a quad or neither, or its diagonal would show. */
    if (textured && v[0].precise && v[1].precise && v[2].precise && (!quad || v[3].precise)) flags |= 32;
    state.card = exact;
    if (!(v[0].hidden && v[1].hidden && v[2].hidden && (!quad || v[3].hidden))) {
        triangle(&v[0], &v[1], &v[2], flags);
        if (quad) triangle(&v[1], &v[2], &v[3], flags);
    }
    state.card = 0;
    state.boost = 0;
    state.fade = 0;
    state.burn = 0;
    /* A piece of the life-point panel drawn at another size (a mod's "ui"). */
    if (quad && textured && !state.bank && HdText_PanelCut())
        name_over_panel(piece[0], piece[1], piece[2] - piece[0], piece[3] - piece[1], piece[4], piece[5],
                        piece[6] - piece[4], piece[7] - piece[5], &v[0], (int)(command & 3) | 4);
    return need;
}

/* The opponent's name over the life-point panel just drawn, and the
 * player's for YOU (hd_text.h): in the panel's color, drawn from the atlas whatever
 * drew the panel. The panel may be drawn whole or in pieces, at any size
 * (a mod's "ui", pc/cards/duel_ui.h): texels u0, v0 on (w x h of them) drawn
 * over x, y to x + width, y + height of the game's pixels. A name's box goes
 * with the piece that has its rows and the column it joins the panel at. */
static void name_over_panel(int x, int y, int width, int height, int u0, int v0, int w, int h, const Vertex *color,
                            int flags)
{
    int atlas_u, atlas_v, bx, by, bw, bh, which;
    if (!opponent_name || state.bank || state.depth != 0 || state.page_x != 704 || state.page_y != 0 ||
        (state.clut_x != 736 && state.clut_x != 752) || state.clut_y != 252 || w < 1 || h < 1 || u0 < 128 ||
        v0 < 128 || u0 + w > 192 || v0 + h > 168) {
        return;
    }
    /* Without a mod's "ui", the whole panel only, as ever. */
    if (!HdText_PanelCut() && (u0 != 128 || v0 != 128 || w != 64 || h != 40)) return;
    for (which = 0; which < 2; which++) {
        if (!HdText_NameBox(scale, which, &atlas_u, &atlas_v, &bx, &by, &bw, &bh)) {
            /* As ever, no player's box without the opponent's; but a mod's
             * label may be for YOU alone. */
            if (!HdText_PanelCut()) return;
            continue;
        }
        /* In the piece: its rows, and where it meets the panel (column 25). */
        if (by < v0 - 128 || by + bh > v0 - 128 + h || bx + bw <= u0 - 128 || bx + bw > u0 - 128 + w) continue;
        state.pack = 0;
        block((x * w + (bx - (u0 - 128)) * width) * scale / w, (y * h + (by - (v0 - 128)) * height) * scale / h,
              bw * width * scale / w, bh * height * scale / h, atlas_u, atlas_v, atlas_u + bw, atlas_v + bh, color,
              flags | 16);
    }
}

static size_t rectangle(const uint32_t *words, size_t count)
{
    static const int sizes[4] = {0, 1, 8, 16};
    uint32_t command = words[0] >> 24;
    int textured = command & 4, kind = (command >> 3) & 3, w, h;
    size_t need = 2 + (textured ? 1u : 0u) + (kind == 0 ? 1u : 0u), at = 2;
    int flags = (command & 3) | (textured ? 4 : 0);
    Vertex base;
    if (count < need) return 0;
    memset(&base, 0, sizeof(base));
    set_color(&base, words[0]);
    set_position(&base, words[1]);
    if (textured) {
        base.u = words[at] & 0xff;
        base.v = (words[at] >> 8) & 0xff;
        state.clut_x = ((words[at] >> 16) & 0x3f) * 16;
        state.clut_y = (words[at] >> 22) & 0x1ff;
        at++;
    }
    w = h = sizes[kind];
    if (kind == 0) {
        w = words[at] & 0x3ff;
        h = (words[at] >> 16) & 0x1ff;
    }
    state.pack = textured ? (state.bank
        ? (scale > 1 ? TexturePack_BankEntryFor(state.bank, state.page_x, state.page_y, state.depth, state.clut_x,
                                                state.clut_y, base.u, base.v) : 0)
        : TexturePack_EntryFor(state.page_x, state.page_y, state.depth, state.clut_x, state.clut_y, base.u, base.v)) : 0;
    if (w && h && textured && hd_hud && !state.bank &&
        (!state.pack || HdText_CardStat(state.depth, state.page_x, state.page_y, state.clut_x, state.clut_y))) {
        /* HD numbers and labels (a texture pack's image comes first, but for
         * the big card's own: HdText_CardStat). */
        int atlas_u, atlas_v;
        const int over_pack = state.pack != 0;
        if (HdText_Hud(state.depth, state.page_x, state.page_y, state.clut_x, state.clut_y, base.u, base.v, w, h, scale,
                       &atlas_u, &atlas_v)) {
            state.pack = 0;
            state.boost = over_pack;
            block(base.x * scale, base.y * scale, w * scale, h * scale, atlas_u, atlas_v, atlas_u + w, atlas_v + h,
                  &base, flags | 16);
            state.boost = 0;
            name_over_panel(base.x, base.y, w, h, base.u, base.v, w, h, &base, flags);
            return need;
        }
    }
    if (w && h && textured && state.glyph && hd_text && state.depth == 0 && (w == 16 ? h == 16 : w == 8 && h == 12)) {
        int atlas_u, atlas_v;
        if (HdText_Cell(state.bank, state.page_x, state.page_y, w == 16, base.u, base.v, scale, &atlas_u, &atlas_v)) {
            state.pack = 0;
            block(base.x * scale, base.y * scale, w * scale, h * scale, atlas_u, atlas_v, atlas_u + w, atlas_v + h,
                  &base, flags | 16);
            return need;
        }
    }
    if (w && h && textured && hd_text && state.depth == 0 && !state.bank) {
        int atlas_u, atlas_v, title_u, title_v, title_card;
        if (HdText_TitleCard(state.page_x, state.page_y, base.u, base.v, scale, &atlas_u, &atlas_v, &title_u, &title_v,
                         &title_card)) {
            if (CardLayout_TitleStyled(title_card)) flags |= 128;
            state.pack = 0;
            block(base.x * scale, base.y * scale, w * scale, h * scale, atlas_u + base.u - title_u,
                  atlas_v + base.v - title_v, atlas_u + base.u - title_u + w, atlas_v + base.v - title_v + h, &base,
                  flags | 16);
            return need;
        }
    }
    if (w && h && textured && field_word && !state.bank) {
        /* The FIELD box's terrain word, when the active field renamed it:
         * checked and drawn even over a texture pack's own FIELD box, the
         * same rule HdText_TitleCard keeps for a card's name. */
        int atlas_u, atlas_v;
        if (HdText_FieldWord(state.depth, state.page_x, state.page_y, state.clut_x, state.clut_y, base.u, base.v, w,
                             h, scale, &atlas_u, &atlas_v)) {
            state.pack = 0;
            block(base.x * scale, base.y * scale, w * scale, h * scale, atlas_u, atlas_v, atlas_u + w, atlas_v + h,
                  &base, flags | 16);
            return need;
        }
    }
    if (w && h) {
        block(base.x * scale, base.y * scale, w * scale, h * scale, base.u, base.v, base.u + w, base.v + h, &base,
              flags);
        if (textured) name_over_panel(base.x, base.y, w, h, base.u, base.v, w, h, &base, flags);
    }
    return need;
}

/* A line in the picture: the console's one-pixel line made scale times
 * thicker, as a quad in words ([0] and [1] one end, [2] and [3] the other,
 * in a polygon's order) that covers each picture pixel once, so a
 * semi-transparent line blends as often as on the console at any scale.
 * Along the major axis it runs from the first word's leading edge to the
 * last word's trailing edge. */
static void line_quad(const Vertex *a, const Vertex *b, Vertex quad[4])
{
    int dx = b->x - a->x, dy = b->y - a->y;
    int x_major = (dx < 0 ? -dx : dx) >= (dy < 0 ? -dy : dy);
    const Vertex *first = (x_major ? dx : dy) < 0 ? b : a, *last = first == a ? b : a;
    quad[0] = quad[1] = *first;
    quad[2] = quad[3] = *last;
    if (x_major) {
        quad[1].y++;
        quad[2].x++;
        quad[3].x++;
        quad[3].y++;
    } else {
        quad[1].x++;
        quad[2].y++;
        quad[3].x++;
        quad[3].y++;
    }
}

/* A line as the software pass draws it (soft_gpu.c, line_quad). */
static void line(const Vertex *a, const Vertex *b, int flags)
{
    int dx = b->x - a->x, dy = b->y - a->y;
    Vertex quad[4];
    if ((dx < 0 ? -dx : dx) > 1023 || (dy < 0 ? -dy : dy) > 511) return;
    state.pack = 0;
    line_quad(a, b, quad);
    triangle(&quad[0], &quad[1], &quad[2], flags);
    triangle(&quad[1], &quad[2], &quad[3], flags);
}

static size_t lines(const uint32_t *words, size_t count)
{
    uint32_t command = words[0] >> 24;
    int shaded = command & 0x10, poly = command & 8, flags = command & 2;
    size_t at = 0;
    Vertex previous, next;
    memset(&previous, 0, sizeof(previous));
    if (count < (shaded ? 4u : 3u)) return 0;
    set_color(&previous, words[at++]);
    set_position(&previous, words[at++]);
    for (;;) {
        if (poly && at < count && (words[at] & 0xf000f000u) == 0x50005000u) return at + 1;
        next = previous;
        if (shaded) {
            if (at >= count) return 0;
            set_color(&next, words[at++]);
        }
        if (at >= count) return 0;
        set_position(&next, words[at++]);
        line(&previous, &next, flags);
        previous = next;
        if (!poly) return at;
        if (at >= count) return 0;
    }
}

static void flush_runs(void);
static void apply_load(int x, int y, int w, int h, const uint16_t *pixels);
static void apply_move(int sx, int sy, int dx, int dy, int w, int h);
static void apply_fill(int x, int y, int w, int h, uint32_t rgb24);

/* Fills not made yet, on OpenGL ES (fills_late): a frame
 * begins with two of its drawing area. Made as they come, each goes to VRAM's
 * texture, the picture and the widescreen target, and each change of target is a
 * pass, which a tile GPU begins and ends by reading and writing the area: six a
 * frame in widescreen. They wait for whatever flushes next: then VRAM's come
 * first, and a target's where the flush draws into it, in the same pass. */
#define FILLS_MOST 8
static struct {
    int x, y, w, h;
    uint16_t word;
    float r, g, b;
} fills[FILLS_MOST];

/* --- replay: widescreen -------------------------------------------------- */

/* Widescreen's targets (soft_gpu.c), drawn here instead of by the software
 * GPU. A full-screen drawing area gets, by the software GPU's rule
 * (SoftGpu_WideMargin), a picture of its own `margin` words wider on each
 * side; every primitive drawn to the area is drawn again into it, shifted
 * right by the margin, with the clip the software GPU gives it there, and
 * transfers into the area are copied into its centre. Up to WIDE_TARGETS,
 * the least recently used one made anew first, as there. A target's texture
 * holds the widened area only: (w + 2 margin) x h words at the scale, row 0
 * the area's top. */
#define WIDE_TARGETS 4
typedef struct GlWide {
    int x1, y1, x2, y2, margin;
    int drawn;         /* primitives since it was last shown */
    unsigned stamp;    /* last use */
    int width, height; /* the texture's pixels */
    GLuint texture, fbo; /* fbo 0: a free slot */
    GLuint ms_fbo, ms_buffer; /* drawn into, with anti-aliasing */
    int unresolved;           /* a replay drew into ms_fbo since it was last resolved */
} GlWide;
static GlWide wide[WIDE_TARGETS];
static unsigned wide_clock;

static int drawn_multisampled(void)
{
    return wide_now >= 0 ? wide[wide_now].ms_fbo != 0 : picture_ms_fbo != 0;
}

static void wide_free(void)
{
    int t;
    for (t = 0; t < WIDE_TARGETS; t++) {
        if (wide[t].fbo) gl_DeleteFramebuffers(1, &wide[t].fbo);
        if (wide[t].texture) glDeleteTextures(1, &wide[t].texture);
        free_multisampled(&wide[t].ms_fbo, &wide[t].ms_buffer);
        memset(&wide[t], 0, sizeof(wide[t]));
    }
}

static void copy_quad_into(GLuint fbo, int origin_x, int origin_y, int op, int x, int y, int w, int h);

/* Picture words x,y,w,h (inside the target's area) into its centre. */
static void wide_copy(const GlWide *wt, int x, int y, int w, int h)
{
    int to_x = x - wt->x1 + wt->margin, to_y = y - wt->y1;
    picture_resolve(x, y, w, h);
    if (wt->ms_fbo) {
        /* Drawn: the picture's texture as the scratch copy, read where the
         * target's pixel came from. */
        gl_ActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, picture_texture);
        gl_ActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, vram_texture);
        gl_UseProgram(program);
        gl_Uniform2i(u_copy_offset, (wt->margin - wt->x1) * scale, -wt->y1 * scale);
        copy_quad_into(wt->ms_fbo, wt->x1 * scale, wt->y1 * scale, 2, (x + wt->margin) * scale, y * scale, w * scale,
                       h * scale);
        gl_ActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, picture_scratch);
        gl_ActiveTexture(GL_TEXTURE0);
        return;
    }
    glDisable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, picture_fbo);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, wt->fbo);
    gl_BlitFramebuffer(x * scale, y * scale, (x + w) * scale, (y + h) * scale, to_x * scale, to_y * scale,
                       (to_x + w) * scale, (to_y + h) * scale, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    stats.blits++;
    stats.blit_px += (double)w * h * scale * scale;
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* Words x (of the target's own), y, w, h of a target in a color. */
static void wide_clear(const GlWide *wt, int x, int y, int w, int h, float r, float g, float b)
{
    target_bind(wt->ms_fbo ? wt->ms_fbo : wt->fbo);
    glEnable(GL_SCISSOR_TEST);
    glClearColor(r, g, b, 0.0f);
    glScissor(x * scale, (y - wt->y1) * scale, w * scale, h * scale);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* The target's sides in rows y to y + h, in a color. */
static void wide_sides(const GlWide *wt, int y, int h, float r, float g, float b)
{
    target_bind(wt->ms_fbo ? wt->ms_fbo : wt->fbo);
    glEnable(GL_SCISSOR_TEST);
    glClearColor(r, g, b, 0.0f);
    glScissor(0, (y - wt->y1) * scale, wt->margin * scale, h * scale);
    glClear(GL_COLOR_BUFFER_BIT);
    glScissor((wt->x2 - wt->x1 + 1 + wt->margin) * scale, (y - wt->y1) * scale, wt->margin * scale, h * scale);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* A transfer into words x,y,w,h, now in the picture, into the centre of
 * every target it overlaps; a fill across a target's whole width fills its
 * sides too (soft_gpu.c, wide_mirror). With anti-aliasing a fill is made in
 * the target as it was in the picture: copied, it took a resolve of the
 * picture and a quad over the target, twice a frame in a duel. */
static void wide_mirror(int x, int y, int w, int h, int fill, float r, float g, float b)
{
    int t;
    for (t = 0; t < WIDE_TARGETS; t++) {
        const GlWide *wt = &wide[t];
        int x1 = x > wt->x1 ? x : wt->x1, x2 = x + w - 1 < wt->x2 ? x + w - 1 : wt->x2;
        int y1 = y > wt->y1 ? y : wt->y1, y2 = y + h - 1 < wt->y2 ? y + h - 1 : wt->y2;
        if (!wt->fbo || x1 > x2 || y1 > y2) continue;
        if (fill && wt->ms_fbo) {
            const int side = x <= wt->x1 && x + w - 1 >= wt->x2 ? wt->margin : 0;
            wide_clear(wt, x1 - wt->x1 + wt->margin - side, y1, x2 - x1 + 1 + 2 * side, y2 - y1 + 1, r, g, b);
            continue;
        }
        wide_copy(wt, x1, y1, x2 - x1 + 1, y2 - y1 + 1);
        if (fill && x <= wt->x1 && x + w - 1 >= wt->x2) wide_sides(wt, y1, y2 - y1 + 1, r, g, b);
    }
}

/* The target for the current drawing area, made on first use from what the
 * picture holds, its sides black; -1 when it gets none. */
static int wide_target(void)
{
    int margin = SoftGpu_WideMargin(state.clip_x1, state.clip_y1, state.clip_x2, state.clip_y2);
    int t, oldest = 0, width, height;
    GlWide *wt;
    if (!margin) return -1;
    for (t = 0; t < WIDE_TARGETS; t++) {
        wt = &wide[t];
        if (wt->fbo && wt->x1 == state.clip_x1 && wt->y1 == state.clip_y1 && wt->x2 == state.clip_x2 &&
            wt->y2 == state.clip_y2) {
            wt->stamp = ++wide_clock;
            return t;
        }
        if (wide[t].stamp < wide[oldest].stamp) oldest = t;
    }
    flush_runs(); /* what is drawn so far, into the picture it starts from */
    wt = &wide[oldest];
    width = (state.clip_x2 - state.clip_x1 + 1 + 2 * margin) * scale;
    height = (state.clip_y2 - state.clip_y1 + 1) * scale;
    if (!wt->fbo || wt->width != width || wt->height != height) {
        free_multisampled(&wt->ms_fbo, &wt->ms_buffer); /* at the old size */
        if (wt->fbo) gl_DeleteFramebuffers(1, &wt->fbo);
        if (wt->texture) glDeleteTextures(1, &wt->texture);
        wt->texture = make_texture(GL_RGBA8, width, height, GL_RGBA, GL_UNSIGNED_BYTE);
        wt->fbo = make_framebuffer(wt->texture);
        if (!wt->fbo) {
            glDeleteTextures(1, &wt->texture);
            memset(wt, 0, sizeof(*wt));
            return -1;
        }
        wt->width = width;
        wt->height = height;
    }
    if (samples && !wt->ms_fbo) wt->ms_fbo = make_multisampled(wt->texture, width, height, &wt->ms_buffer);
    if (samples && !wt->ms_fbo) samples_lost(); /* no room: the picture's is dropped too, below */
    if (!samples && picture_ms_fbo) {
        flush_runs();
        picture_unresolved = 1; /* whatever was drawn in this replay so far */
        picture_resolve_all();
        free_multisampled(&picture_ms_fbo, &picture_ms_buffer);
    }
    wt->x1 = state.clip_x1;
    wt->y1 = state.clip_y1;
    wt->x2 = state.clip_x2;
    wt->y2 = state.clip_y2;
    wt->margin = margin;
    wt->drawn = 0;
    wt->stamp = ++wide_clock;
    target_bind(wt->ms_fbo ? wt->ms_fbo : wt->fbo);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    wide_copy(wt, wt->x1, wt->y1, wt->x2 - wt->x1 + 1, wt->y2 - wt->y1 + 1);
    return oldest;
}

/* The batch, as SoftGpu_Gp0 reads it: the same commands, the same cuts. */
#include "gl_mesh.inc"
static const char *plain_fragment_source; /* below, with plain_programs */
static int plain_wanted(void);
static int plain_smooth; /* they are made with PLAIN_CORNER, and the models' too: with anti-aliasing (plain_smoothed) */
static const char *plain_defines(const char *more);
static const char *plain_extension(const char *more);
#include "gl_models.inc"
#include "gl_scene.inc"

static void commands(const uint32_t *words, size_t count);

/* Words drawn beside the batch's own, with corners of their own; the batch goes on where it was. */
static void commands_apart(const uint32_t *words, size_t count, const PgxpVertex *corner, size_t corners)
{
    const uint32_t *was_words = batch_words;
    const PgxpVertex *was_precise = batch_precise;
    const size_t was_count = batch_precise_count, was_next = batch_precise_next, was_edges = batch_edge_count;
    batch_words = words;
    batch_precise = corner;
    batch_precise_count = corners;
    batch_precise_next = batch_edge_count = 0;
    commands(words, count);
    batch_words = was_words;
    batch_edge_count = was_edges;
    batch_precise = was_precise;
    batch_precise_count = was_count;
    batch_precise_next = was_next;
}

/* One of the parts, `side` across and down, that a quad of the big card has if it is not drawn whole (whole_parts): its words
 * and corners, all of them where the quad has them. */
static void whole_part(const uint32_t *quad, const PgxpVertex from[4], int side, int column, int row, uint32_t part[WHOLE_QUAD_WORDS],
                       PgxpVertex corner[4])
{
    int k, c;
    part[0] = quad[0];
    for (k = 0; k < 4; k++) {
        const int s = column + (k & 1), t = row + (k >> 1);
        const int share[4] = {(side - s) * (side - t), s * (side - t), (side - s) * t, s * t};
        float x = 0, y = 0, w = 0;
        int u = 0, v = 0;
        for (c = 0; c < 4; c++) {
            const float depth = from[c].w * (float)share[c];
            x += from[c].x * depth;
            y += from[c].y * depth;
            w += depth;
            u += (int)(quad[2 + c * 2] & 0xff) * share[c];
            v += (int)(quad[2 + c * 2] >> 8 & 0xff) * share[c];
        }
        corner[k].index = 1 + 2 * (uint32_t)k;
        corner[k].x = x / w;
        corner[k].y = y / w;
        corner[k].w = w / (float)(side * side);
        part[1 + k * 2] = (uint32_t)(uint16_t)(int16_t)floorf(corner[k].x) | (uint32_t)(uint16_t)(int16_t)floorf(corner[k].y) << 16;
        part[2 + k * 2] = (uint32_t)(u / (side * side)) | (uint32_t)(v / (side * side)) << 8 | (quad[2 + k * 2] & 0xffff0000u);
    }
}

/* The texture pack's image under some of a primitive's texels, as polygon() asks for it. */
static int part_entry(const uint32_t *part)
{
    int u0 = 255, v0 = 255, u1 = 0, v1 = 0, k;
    for (k = 0; k < 4; k++) {
        const int u = (int)(part[2 + k * 2] & 0xff), v = (int)(part[2 + k * 2] >> 8 & 0xff);
        if (u < u0) u0 = u;
        if (v < v0) v0 = v;
        if (u > u1) u1 = u;
        if (v > v1) v1 = v;
    }
    return state.bank ? TexturePack_BankEntryForRegion(state.bank, state.page_x, state.page_y, state.depth, state.clut_x,
                                                       state.clut_y, u0, v0, u1, v1)
                      : TexturePack_EntryFor(state.page_x, state.page_y, state.depth, state.clut_x, state.clut_y,
                                             (int)(part[2] & 0xff), (int)(part[2] >> 8 & 0xff));
}

/* A quad of the big card, before its pieces (whole_quad.h). 0: it is drawn whole, as the polygon it is. A polygon has one
 * image of a texture pack, though; where the pieces have several, or some of them one and others none, it is drawn in as
 * many parts as the game made, in perspective like the whole. */
static int whole_parts(const uint32_t *quad, size_t pieces)
{
    uint32_t part[WHOLE_QUAD_WORDS];
    PgxpVertex corner[4], from[4];
    int side = 1, i, entry;
    while ((size_t)(side * side) < pieces) side *= 2;
    for (i = 0; i < 4; i++) {
        Vertex v;
        find_precise(&v, quad + 1 + i * 2);
        if (!v.precise) return 0;
        from[i].index = 0;
        from[i].x = v.fx - (float)state.offset_x;
        from[i].y = v.fy - (float)state.offset_y;
        from[i].w = 1.0f / v.q;
    }
    batch_precise_next = 0; /* they are asked for again */
    state.clut_x = ((quad[2] >> 16) & 0x3f) * 16;
    state.clut_y = (quad[2] >> 22) & 0x1ff;
    set_page(quad[4] >> 16, 1);
    if (!state.bank && !TexturePack_EntryMap()) return 0; /* no pack */
    entry = part_entry(quad);
    for (i = 0; i < side * side; i++) {
        whole_part(quad, from, side, i % side, i / side, part, corner);
        if (part_entry(part) != entry) break;
    }
    if (i == side * side) return 0;
    for (i = 0; i < side * side; i++) {
        whole_part(quad, from, side, i % side, i / side, part, corner);
        commands_apart(part, WHOLE_QUAD_WORDS, corner, 4);
    }
    return 1;
}

static void edge_draw(const PgxpEdge *edge);
static void commands(const uint32_t *words, size_t count)
{
    size_t whole = 0, past = 0; /* a quad's word, and the one after its pieces */
    const size_t edges = words == batch_words ? batch_edge_count : 0; /* none beside a marker's polygons */
    size_t at = 0, edge = 0;
    while (at < count) {
        uint32_t word = words[at], command = word >> 24;
        size_t used = 1;
        for (; edge < edges && batch_edges[edge].before <= at; edge++) edge_draw(&batch_edges[edge]);
        if (command == 0x00 && GlMesh_DataWords(word)) {
            /* A mesh of the port's own (gl_mesh.h): drawn where the table puts it, in the picture and
             * again, shifted, in the widescreen target as a polygon is. */
            size_t data = GlMesh_DataWords(word);
            int t;
            used = count - at >= 1 + data ? 1 + data : 0;
            if (used && scale >= 2) {
                mesh_draw(words + at + 1, data, -1);
                if ((t = wide_target()) >= 0) {
                    int clip_x2 = state.clip_x2, offset_x = state.offset_x, margin = wide[t].margin;
                    state.clip_x2 += 2 * margin;
                    state.offset_x += margin;
                    mesh_draw(words + at + 1, data, t);
                    state.clip_x2 = clip_x2;
                    state.offset_x = offset_x;
                    wide[t].drawn++;
                }
            }
        } else if (command == 0x00 && GpuModel_DataWords(word)) {
            used = count - at >= 1 + GpuModel_DataWords(word) ? 1 + GpuModel_DataWords(word) : 0;
            if (used == 1 + GPU_MODEL_MARK_WORDS && scale >= 2) model_draw(words + at + 1);
        } else if (command == 0x00 && WholeQuad_DataWords(word)) {
            const size_t data = WholeQuad_DataWords(word);
            if (count - at < 1 + data || data < WHOLE_QUAD_WORDS) {
                used = 0;
            } else if (scale < 2 || whole_parts(words + at + 1, data / WHOLE_QUAD_WORDS - 1)) {
                used = 1 + data;
            } else {
                whole = at + 1; /* the next words, a polygon like any other */
                past = at + 1 + data;
            }
        } else if (command == 0x00 && GpuScene_DataWords(word)) {
            used = count - at >= 1 + GPU_SCENE_MARK_WORDS ? 1 + GPU_SCENE_MARK_WORDS : 0;
            if (used && scale >= 2) scene_marker(words + at + 1);
        } else if (command >= 0x20 && command < 0x80) {
            size_t (*draw)(const uint32_t *, size_t) = command < 0x40 ? polygon : command < 0x60 ? lines : rectangle;
            int t;
            used = draw(words + at, count - at);
            if (used && scale >= 2 && (t = wide_target()) >= 0) {
                /* Again into the widescreen target, shifted, clipped as
                 * SoftGpu_Gp0 clips it there: polygons and lines past the
                 * 4:3 edges, sprites to them; full-width flat fills cover
                 * the sides as well. */
                int clip_x1 = state.clip_x1, clip_x2 = state.clip_x2, offset_x = state.offset_x;
                int margin = wide[t].margin;
                uint32_t fill[3];
                int full_width = SoftGpu_WidenFill(words + at, count - at, clip_x1, clip_x2, offset_x, margin, fill);
                if (command < 0x60 || full_width) {
                    state.clip_x2 += 2 * margin;
                } else {
                    state.clip_x1 += margin;
                    state.clip_x2 += margin;
                }
                state.offset_x += margin;
                wide_now = t;
                draw(full_width ? fill : words + at, full_width ? 3 : count - at);
                wide_now = -1;
                state.clip_x1 = clip_x1;
                state.clip_x2 = clip_x2;
                state.offset_x = offset_x;
                wide[t].drawn++;
            }
        } else if (command == 0x02) {
            used = count - at >= 3 ? 3 : 0;
            if (used) {
                apply_fill(words[at + 1] & 0x3f0, (words[at + 1] >> 16) & 0x1ff, ((words[at + 2] & 0x3ff) + 15) & ~15,
                           (words[at + 2] >> 16) & 0x1ff, word);
                part(PART_READ);
            }
        } else if (command >= 0x80 && command < 0xa0) {
            used = count - at >= 4 ? 4 : 0;
            if (used) {
                apply_move(words[at + 1] & 0x3ff, (words[at + 1] >> 16) & 0x1ff, words[at + 2] & 0x3ff,
                           (words[at + 2] >> 16) & 0x1ff, ((words[at + 3] - 1) & 0x3ff) + 1,
                           (((words[at + 3] >> 16) - 1) & 0x1ff) + 1);
                part(PART_READ);
            }
        } else if (command >= 0xa0 && command < 0xc0) {
            if (count - at < 3) {
                used = 0;
            } else {
                int w = (int)((words[at + 2] - 1) & 0x3ff) + 1;
                int h = (int)(((words[at + 2] >> 16) - 1) & 0x1ff) + 1;
                size_t data = ((size_t)w * (size_t)h + 1) / 2;
                used = count - at >= 3 + data ? 3 + data : 0;
                if (used) {
                    apply_load(words[at + 1] & 0x3ff, (words[at + 1] >> 16) & 0x1ff, w, h,
                               (const uint16_t *)(words + at + 3));
                    part(PART_READ);
                }
            }
        } else if (command >= 0xc0 && command < 0xe0) {
            used = count - at >= 3 ? 3 : 0;
        } else if (command == 0xe1) {
            set_page(word, 0);
        } else if (command == 0xe2) {
            state.window_mask_x = word & 0x1f;
            state.window_mask_y = (word >> 5) & 0x1f;
            state.window_x = (word >> 10) & 0x1f;
            state.window_y = (word >> 15) & 0x1f;
        } else if (command == 0xe3) {
            state.clip_x1 = word & 0x3ff;
            state.clip_y1 = (word >> 10) & 0x3ff;
        } else if (command == 0xe4) {
            state.clip_x2 = word & 0x3ff;
            state.clip_y2 = (word >> 10) & 0x3ff;
        } else if (command == 0xe5) {
            state.offset_x = ((int32_t)(word << 21)) >> 21;
            state.offset_y = ((int32_t)(word << 10)) >> 21;
        }
        if (!used) break;
        at = whole && at == whole ? past : at + used;
    }
    for (; edge < edges; edge++) edge_draw(&batch_edges[edge]);
}

/* A polygon of the picture's alone (PgxpEdge): its words as any other's, its
 * corners where they are, and the state as it was for what comes after it. */
static void edge_draw(const PgxpEdge *edge)
{
    const uint32_t *words = edge->packet + 1;
    const size_t count = edge->packet[0] >> 24;
    const uint32_t at = words[0] >> 24 == 0xe2, op = words[at] >> 24;
    const struct DrawState was = state;
    PgxpVertex corner[4];
    uint32_t k;
    if (scale < 2 || op < 0x20 || op > 0x3f) return;
    for (k = 0; k < (op & 8 ? 4u : 3u); k++) {
        corner[k].index = at + 1 + k * (1u + (op & 4 ? 1u : 0u) + (op & 16 ? 1u : 0u));
        corner[k].x = edge->xyw[k][0];
        corner[k].y = edge->xyw[k][1];
        corner[k].w = edge->xyw[k][2];
    }
    commands_apart(words, count, corner, k);
    state = was;
}

static void gp0(const uint32_t *words, size_t count)
{
    mesh_sweep();
    commands(words, count);
}

/* --- replay: GL ---------------------------------------------------------- */
static void bind_attributes(void)
{
    const GlVertex *base = NULL;
    gl_BindBuffer(GL_ARRAY_BUFFER, buffer);
    gl_EnableVertexAttribArray(0);
    gl_EnableVertexAttribArray(1);
    gl_EnableVertexAttribArray(2);
    gl_EnableVertexAttribArray(3);
    gl_EnableVertexAttribArray(4);
    gl_EnableVertexAttribArray(5);
    gl_EnableVertexAttribArray(6);
    gl_VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(GlVertex), &base->x);
    gl_VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GlVertex), &base->u);
    gl_VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(GlVertex), &base->r);
    gl_VertexAttribIPointer(3, 4, GL_UNSIGNED_SHORT, sizeof(GlVertex), &base->page_x);
    gl_VertexAttribIPointer(4, 4, GL_UNSIGNED_SHORT, sizeof(GlVertex), &base->depth);
    gl_VertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, sizeof(GlVertex), &base->q);
    gl_VertexAttribIPointer(6, 4, GL_UNSIGNED_SHORT, sizeof(GlVertex), &base->bounds[0]);
}

/* What the runs sample of each bank (bank_marks), a triangle at a time: every
 * program that reads a bank reads it through texel_word (or the same words,
 * plain_programs), or HD text's palette row, of the triangle's flat
 * attributes. */
static int mark_banks(void)
{
    size_t r, t;
    int top = 0;
    for (r = 0; r < run_count; r++) {
        const Run *run = &runs[r];
        if (run->model && run->model_bank > top) top = run->model_bank;
        for (t = run->first; t < run->first + run->count; t += 3) {
            const GlVertex *v = &vertices[t];
            BankSample s;
            if (!v->bank || !(v->flags & 4)) continue;
            s.page_x = v->page_x;
            s.page_y = v->page_y;
            s.clut_x = v->clut_x;
            s.clut_y = v->clut_y;
            s.depth = v->depth;
            s.first_u = v->bounds[0];
            s.first_v = v->bounds[1];
            s.last_u = v->bounds[2];
            s.last_v = v->bounds[3];
            memcpy(s.window, run->window, sizeof(s.window));
            s.palette_only = (v->flags & 16) != 0;
            /* xBR reads up to a texel past the bounds, and with
             * anti-aliasing anywhere in the page (SoftGpu_SetCopyReach). */
            s.whole_page = tex_xbr_now != 0;
            BankMarks_Add(&bank_marks[v->bank], &s);
            if (v->bank > top) top = v->bank;
        }
    }
    return top;
}

/* The banks this flush samples, uploaded where what it samples changed. */
static void sync_banks(void)
{
    const size_t whole = sizeof(uint16_t) * SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT;
    int bank, top = mark_banks();
    if (banks_texture && top > bank_layers) {
        /* Made again with every layer; the banks go up again as they are sampled. */
        glDeleteTextures(1, &banks_texture);
        banks_texture = 0;
        for (bank = 0; bank < SOFT_GPU_BANKS; bank++) {
            free(bank_copy[bank]);
            bank_copy[bank] = NULL;
        }
        models_banks_forget();
    }
    models_mark_banks();
    for (bank = 1; bank <= top; bank++) {
        const uint16_t *pixels = SoftGpu_BankPixels(bank);
        int box[4] = {0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT}, changed = 1;
        if (!bank_marks[bank].any) continue;
        if (pixels && bank_copy[bank]) {
            changed = BankMarks_Sync(&bank_marks[bank], bank_copy[bank], pixels, box, &stats.bank_compared);
        }
        memset(&bank_marks[bank], 0, sizeof(bank_marks[bank]));
        if (!pixels || !changed) continue;
        if (!banks_texture) {
            bank_layers = top > 15 ? SOFT_GPU_BANKS - 1 : 15;
            glGenTextures(1, &banks_texture);
            gl_ActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D_ARRAY, banks_texture);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            gl_TexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R16UI, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, bank_layers, 0,
                          GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
            gl_ActiveTexture(GL_TEXTURE0);
        }
        /* A layer never uploaded goes up whole (every flush, when there is
         * no memory for its copy). The layer takes the copy's words, so the
         * two hold the same. */
        if (!bank_copy[bank] && (bank_copy[bank] = malloc(whole))) memcpy(bank_copy[bank], pixels, whole);
        if (bank_copy[bank]) pixels = bank_copy[bank];
        gl_ActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, banks_texture);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, SOFT_GPU_WIDTH);
        gl_TexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, box[0], box[1], bank - 1, box[2], box[3], 1, GL_RED_INTEGER,
                         GL_UNSIGNED_SHORT, pixels + (size_t)box[1] * SOFT_GPU_WIDTH + box[0]);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        gl_ActiveTexture(GL_TEXTURE0);
        stats.bank_uploaded += (size_t)box[2] * box[3] * sizeof(uint16_t);
    }
}

static void unbind_attributes(void)
{
    int i;
    for (i = 0; i < 5; i++) gl_DisableVertexAttribArray(i);
    gl_DisableVertexAttribArray(6);
    gl_BindBuffer(GL_ARRAY_BUFFER, 0);
}

/* Words x1..x2, y1..y2 of the picture, or of a widescreen target, whose
 * texture starts at word origin_x, origin_y. */
static void scissor_words(int x1, int y1, int x2, int y2, int origin_x, int origin_y)
{
    int w, h;
    x1 -= origin_x;
    x2 -= origin_x;
    y1 -= origin_y;
    y2 -= origin_y;
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    w = x2 - x1 + 1;
    h = y2 - y1 + 1;
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    glScissor(x1 * scale, y1 * scale, w * scale, h * scale);
}

static GLuint make_map_texture(GLenum internal, GLenum type)
{
    return make_texture(internal, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, GL_RED_INTEGER, type);
}

/* The pack's maps, uploaded again when they changed since; its image
 * textures are dropped when the entries changed, to be made again as
 * needed. */
/* HD text's atlas: made again when it is (another factor), else the rows
 * that changed. */
static void sync_glyphs(void)
{
    int side, first, last;
    unsigned generation;
    const uint8_t *atlas = HdText_Atlas(&side, &first, &last, &generation);
    if (!atlas || !side) return;
    gl_ActiveTexture(GL_TEXTURE6);
    if (!glyphs_texture) glGenTextures(1, &glyphs_texture);
    glBindTexture(GL_TEXTURE_2D, glyphs_texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (generation != glyphs_generation || side != glyphs_side) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8UI, side, side, 0, GL_RED_INTEGER, GL_UNSIGNED_BYTE, atlas);
        glyphs_generation = generation;
        glyphs_side = side;
    } else if (last >= first) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, first, side, last - first + 1, GL_RED_INTEGER, GL_UNSIGNED_BYTE,
                        atlas + (size_t)first * side);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gl_ActiveTexture(GL_TEXTURE0);
}

static void sync_pack(void)
{
    unsigned generation = TexturePack_Generation(), maps = TexturePack_MapGeneration();
    const uint16_t *entry_map = TexturePack_EntryMap();
    const uint32_t *place_map = TexturePack_PlaceMap();
    int i;
    if (generation != pack_generation) {
        pack_generation = generation;
        for (i = 0; i < entry_texture_count; i++) {
            if (entry_textures[i]) glDeleteTextures(1, &entry_textures[i]);
        }
        free(entry_textures);
        entry_textures = NULL;
        entry_texture_count = 0;
        map_generation = maps - 1; /* the maps with them */
    }
    if (TexturePack_BankGeneration() != bank_generation) {
        int kept = 0;
        bank_generation = TexturePack_BankGeneration();
        for (i = 0; i < bank_texture_count; i++) {
            if (!TexturePack_BankKeyLive(bank_textures[i].key)) {
                glDeleteTextures(1, &bank_textures[i].texture);
                continue;
            }
            bank_textures[kept++] = bank_textures[i];
        }
        bank_texture_count = kept;
    }
    if (!entry_map || !place_map) return;
    if (maps == map_generation) return;
    map_generation = maps;
    if (!entry_map_texture) entry_map_texture = make_map_texture(GL_R16UI, GL_UNSIGNED_SHORT);
    if (!place_map_texture) place_map_texture = make_map_texture(GL_R32UI, GL_UNSIGNED_INT);
    gl_ActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, entry_map_texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_SHORT,
                    entry_map);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gl_ActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, place_map_texture);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_INT,
                    place_map);
    gl_ActiveTexture(GL_TEXTURE0);
    stats.map_uploads++;
}

/* An image side as the texture has it: the driver's largest at most. */
static int fitted(int side)
{
    static GLint largest;
    if (!largest) glGetIntegerv(GL_MAX_TEXTURE_SIZE, &largest);
    return largest > 0 && side > largest ? largest : side;
}

/* A pack image larger than the driver's textures, box-filtered down to
 * fit, as the pack itself averages an image onto the texels (texture_pack.c,
 * load_pixels): a texture that big would not be made and would sample
 * black. The shader finds its texels by proportion, so only the sizes it
 * is told change. NULL when out of memory. */
static unsigned char *shrunk(const unsigned char *rgba, int width, int height, int to_width, int to_height)
{
    unsigned char *out = malloc((size_t)to_width * to_height * 4);
    int x, y;
    if (!out) return NULL;
    for (y = 0; y < to_height; y++) {
        int y0 = (int)((long long)y * height / to_height), y1 = (int)((long long)(y + 1) * height / to_height);
        for (x = 0; x < to_width; x++) {
            int x0 = (int)((long long)x * width / to_width), x1 = (int)((long long)(x + 1) * width / to_width);
            unsigned long sum[4] = {0, 0, 0, 0}, n = 0;
            int sx, sy, k;
            for (sy = y0; sy < y1; sy++) {
                for (sx = x0; sx < x1; sx++, n++) {
                    for (k = 0; k < 4; k++) sum[k] += rgba[((size_t)sy * width + sx) * 4 + k];
                }
            }
            for (k = 0; k < 4; k++) out[((size_t)y * to_width + x) * 4 + k] = (unsigned char)(n ? sum[k] / n : 0);
        }
    }
    return out;
}

/* The entry's image on texture unit 5 and its measures in the uniforms;
 * 0 when the image is not there (the run then samples VRAM). */
static int bind_pack_entry(int entry)
{
    const unsigned char *rgba;
    int width, height, crop_left, crop_width, rows, per, texture_width, texture_height;
    if (!TexturePack_EntryImage(entry, &rgba, &width, &height, &crop_left, &crop_width, &rows, &per)) return 0;
    texture_width = fitted(width);
    texture_height = fitted(height);
    if (entry < 0) {
        unsigned key = TexturePack_BankEntryKey(entry);
        int u, v, w, h, sx, sy, sw, sh, level, at = 0;
        while (at < bank_texture_count && bank_textures[at].key != key) at++;
        gl_ActiveTexture(GL_TEXTURE5);
        if (at == bank_texture_count) {
            BankTexture *more = realloc(bank_textures, (size_t)(bank_texture_count + 1) * sizeof(*more));
            unsigned char *smaller = NULL;
            int levels = 1, fits = texture_width == width && texture_height == height;
            if (!more) { gl_ActiveTexture(GL_TEXTURE0); return 0; }
            bank_textures = more;
            if (!fits && !(smaller = shrunk(rgba, width, height, texture_width, texture_height))) {
                gl_ActiveTexture(GL_TEXTURE0);
                return 0;
            }
            bank_textures[at].key = key;
            bank_textures[at].texture = make_texture(GL_RGBA8, texture_width, texture_height, GL_RGBA, GL_UNSIGNED_BYTE);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, texture_width, texture_height, GL_RGBA, GL_UNSIGNED_BYTE,
                            smaller ? smaller : rgba);
            free(smaller);
            /* Its smaller levels, for drawing it smaller than it is; one
             * shrunk to fit the driver is drawn from that alone. */
            if (fits) {
                const unsigned char *pixels;
                int level_w, level_h;
                while (TexturePack_BankEntryLevel(entry, levels, &pixels, &level_w, &level_h)) {
                    glTexImage2D(GL_TEXTURE_2D, levels++, GL_RGBA8, level_w, level_h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                                 pixels);
                }
            }
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
            if (levels > 1) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
            bank_textures[at].levels = levels;
            bank_texture_count++;
        } else glBindTexture(GL_TEXTURE_2D, bank_textures[at].texture);
        gl_ActiveTexture(GL_TEXTURE0);
        if (!TexturePack_BankEntryRect(entry, &u, &v, &w, &h) ||
            !TexturePack_BankEntrySource(entry, &sx, &sy, &sw, &sh)) return 0;
        level = TexturePack_BankEntryLevelFor(entry, scale);
        if (level >= bank_textures[at].levels) level = bank_textures[at].levels - 1;
        sx = sx * texture_width / width;
        sy = sy * texture_height / height;
        sw = (sw * texture_width + width - 1) / width;
        sh = (sh * texture_height + height - 1) / height;
        gl_Uniform4i(u_bank_sprite, u, v, w, h);
        gl_Uniform4i(u_bank_source, sx, sy, sw, sh);
        gl_Uniform1i(u_bank_level, level);
        gl_Uniform4i(u_pack_entry, 0, 0, 0, 0);
        gl_Uniform3i(u_pack_size, texture_width, texture_height, 1);
        return 1;
    }
    if (entry > entry_texture_count) {
        GLuint *more = realloc(entry_textures, (size_t)entry * sizeof(*entry_textures));
        if (!more) return 0;
        memset(more + entry_texture_count, 0, (size_t)(entry - entry_texture_count) * sizeof(*more));
        entry_textures = more;
        entry_texture_count = entry;
    }
    gl_ActiveTexture(GL_TEXTURE5);
    if (!entry_textures[entry - 1]) {
        unsigned char *smaller = NULL;
        if (texture_width != width || texture_height != height) {
            fprintf(stderr, "memories-pc: OpenGL picture: a %dx%d pack image is beyond the largest texture; drawn at %dx%d\n",
                    width, height, texture_width, texture_height);
            smaller = shrunk(rgba, width, height, texture_width, texture_height);
            if (!smaller) {
                gl_ActiveTexture(GL_TEXTURE0);
                return 0;
            }
        }
        entry_textures[entry - 1] = make_texture(GL_RGBA8, texture_width, texture_height, GL_RGBA, GL_UNSIGNED_BYTE);
        glBindTexture(GL_TEXTURE_2D, entry_textures[entry - 1]);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, texture_width, texture_height, GL_RGBA, GL_UNSIGNED_BYTE,
                        smaller ? smaller : rgba);
        free(smaller);
    } else {
        glBindTexture(GL_TEXTURE_2D, entry_textures[entry - 1]);
    }
    gl_ActiveTexture(GL_TEXTURE0);
    gl_Uniform4i(u_bank_sprite, 0, 0, 0, 0);
    gl_Uniform4i(u_bank_source, 0, 0, 0, 0);
    gl_Uniform1i(u_bank_level, 0);
    /* The maps name the head of the entry's readings; this entry's image. */
    gl_Uniform4i(u_pack_entry, TexturePack_EntryHead(entry), crop_left, crop_width, rows);
    gl_Uniform3i(u_pack_size, texture_width, texture_height, per);
    return 1;
}

/* Widescreen draws each primitive into the picture and again into its
 * target, so the runs alternate between the two and every primitive is a
 * run of its own: a framebuffer switch and a draw each. Nothing drawn in a
 * flush reads the picture or a target back (transfers and new targets
 * flush first), so each one's runs can be drawn together, in their own
 * order: the picture's, then each target's, with neighbours in one state
 * joined into one run, as in 4:3. */
static void group_runs(void)
{
    static GlVertex *grouped;
    static Run *grouped_runs;
    static size_t grouped_room, grouped_run_room;
    size_t i, count = 0, used = 0;
    int target;
    for (i = 0; i < run_count && runs[i].wide < 0; i++) {}
    if (i == run_count) return; /* no widescreen target: as drawn */
    if (grouped_room < vertex_count) {
        GlVertex *more = realloc(grouped, vertex_count * sizeof(*grouped));
        if (!more) return;
        grouped = more;
        grouped_room = vertex_count;
    }
    if (grouped_run_room < run_count) {
        Run *more = realloc(grouped_runs, run_count * sizeof(*grouped_runs));
        if (!more) return;
        grouped_runs = more;
        grouped_run_room = run_count;
    }
    for (target = -1; target < WIDE_TARGETS; target++) {
        for (i = 0; i < run_count; i++) {
            const Run *run = &runs[i];
            Run *last = count ? &grouped_runs[count - 1] : NULL;
            if (run->wide != target) continue;
            memcpy(grouped + used, vertices + run->first, run->count * sizeof(*grouped));
            if (last && last->wide == target && !last->model && !run->model && !last->subtractive && !run->subtractive &&
                !memcmp(last->clip, run->clip, sizeof(run->clip)) &&
                !memcmp(last->window, run->window, sizeof(run->window)) && last->pack == run->pack && last->depth == run->depth) {
                last->count += run->count;
            } else {
                grouped_runs[count] = *run;
                grouped_runs[count++].first = used;
            }
            used += run->count;
        }
    }
    {
        /* The grouped lists become the lists, the old ones the next
         * grouping's room. */
        GlVertex *old_vertices = vertices;
        Run *old_runs = runs;
        size_t old_room = vertex_room, old_run_room = run_room;
        vertices = grouped;
        vertex_room = grouped_room;
        grouped = old_vertices;
        grouped_room = old_room;
        runs = grouped_runs;
        run_room = grouped_run_room;
        grouped_runs = old_runs;
        grouped_run_room = old_run_room;
    }
    run_count = count;
}

/* --- fast HD pack drawing ------------------------------------------------
 * Video > Fast HD pack drawing (`hd_fast`, Automatic by default). With a
 * texture pack at Internal 2x and up, nearly all a screen draws can be pack images
 * (the duel field: 2.6 of 2.7 Mpx a frame at 4x), and the program above
 * spends ten cycles a pixel on each: the texel's place in the pack's maps,
 * its entry, the image's pixel. On a Samsung A22 (Mali-G52) that held a
 * duel at 47 fps at 4x; 60 without the pack (30 October 2026).
 *
 * A primitive that samples one entry's image within the words the entry
 * covers needs none of that: its image pixel is a straight line of its
 * texel coordinate, ((page - origin) * texels per word - crop + u) *
 * image width / crop width across, (page - origin + v) * image height /
 * rows down, so lean_program reads the image once from the interpolated
 * texel (1.9 cycles a pixel, all of the GPU's threads in flight). The rest
 * of the program's work on such a primitive is the same at each of its
 * pixels and is done here once per triangle: the half-pixel moves (flag
 * 64, `back`). The texel is clamped and placed in the image with the same
 * sums. What is not the same: a texel coordinate interpolated already
 * moved, instead of moved at each pixel by the derivatives there, rounds
 * differently, so now and then a pixel on a texel's edge takes its
 * neighbour. Hence an option. Everything else (semi-transparent,
 * perspective, HD text, a bank's sprite, an entry over words that are not
 * one rectangle of it) draws as before, in the same order. */
typedef struct LeanHead {
    int x0, y0, x1, y1; /* the words of the head's entries */
    int ox, oy;         /* the word of row 0, word 0 */
    int count, whole;   /* whole: every word of the rectangle, in place */
} LeanHead;
static GLuint lean_program;
static int lean_tried, hd_fast, pack_drawn;
static GLint ul_picture_size, ul_pack_entry, ul_pack_size, ul_pack_origin, ul_pack;
static LeanHead *lean_heads;
static int lean_head_count;
static unsigned lean_maps = ~0u;

static const char *lean_vertex_source =
#ifdef __APPLE__
    "#version 150\n"
#else
    "#version 130\n"
#endif
    "uniform vec2 picture_size;\n"
    "uniform ivec4 pack_entry;\n"
    "uniform ivec3 pack_size;\n"
    "uniform ivec2 pack_origin;\n"
    "in vec2 position;\n"
    "in vec2 texcoord;\n"
    "in vec4 color;\n"
    "in ivec4 texture_page;\n"
    "in ivec4 texture_mode;\n"
    "in ivec4 texture_bounds;\n"
    "noperspective out vec2 uv;\n"
    "noperspective out vec3 rgb;\n"
    "flat out int flags;\n"
    "flat out int fade;\n"
    "flat out ivec4 bounds;\n"
    "flat out ivec2 start;\n"
    "void main() {\n"
    "    gl_Position = vec4(position.x / picture_size.x * 2.0 - 1.0, position.y / picture_size.y * 2.0 - 1.0, 0.0, 1.0);\n"
    "    uv = texcoord;\n"
    "    rgb = color.rgb;\n"
    "    flags = int(color.a);\n"
    "    fade = texture_mode.w & 255;\n"
    "    bounds = texture_bounds;\n"
    "    start = ivec2((texture_page.x - pack_origin.x) * pack_size.z - pack_entry.y, texture_page.y - pack_origin.y);\n"
    "}\n";

/* The program above's pack branch from its texel on: the texel clamped
 * to the primitive's, its place in the image with the same sums, in the
 * same order, then the same color and fade. */
static const char *lean_fragment_source =
#ifdef __APPLE__
    "#version 150\n"
#else
    "#version 130\n"
#endif
    "uniform sampler2D pack;\n"
    "uniform ivec4 pack_entry;\n"
    "uniform ivec3 pack_size;\n"
    "noperspective in vec2 uv;\n"
    "noperspective in vec3 rgb;\n"
    "flat in int flags;\n"
    "flat in int fade;\n"
    "flat in ivec4 bounds;\n"
    "flat in ivec2 start;\n"
    "out vec4 fragment;\n"
    "void main() {\n"
    "    vec3 c = floor(rgb + 1.0 / 256.0);\n"
    "    float ub = uv.x + 1.0 / 256.0, vb = uv.y + 1.0 / 256.0;\n"
    "    int u = clamp(int(floor(ub)), bounds.x, bounds.z), v = clamp(int(floor(vb)), bounds.y, bounds.w);\n"
    "    int px = int(floor((float(start.x + u) + fract(ub)) * float(pack_size.x) / float(pack_entry.z)));\n"
    "    int py = int(floor((float(start.y + v) + fract(vb)) * float(pack_size.y) / float(pack_entry.w)));\n"
    "    vec4 p = texelFetch(pack, ivec2(clamp(px, 0, pack_size.x - 1), clamp(py, 0, pack_size.y - 1)), 0);\n"
    "    if (p.a < 8.0 / 255.0) discard;\n"
    "    vec3 t = floor(p.rgb * 255.0 + 0.5);\n"
    "    if ((flags & 1) != 0) c = t;\n"
    "    else c = floor(t * c / 128.0);\n"
    "    c = clamp(c, 0.0, 255.0) * p.a;\n"
    "    float alpha = 1.0 - p.a;\n"
    "    if (fade != 0) {\n"
    "        float f = float(fade) / 255.0;\n"
    "        c *= 1.0 - f;\n"
    "        alpha = 1.0 - (1.0 - alpha) * (1.0 - f);\n"
    "    }\n"
    "    fragment = vec4(c / 255.0, alpha);\n"
    "}\n";

/* lean_program, made the first time the option is on; 0 when it cannot be
 * (each primitive then draws with the program above). */
static GLuint lean(void)
{
    GLuint vs, fs, made;
    GLint ok = 0;
    if (lean_tried) return lean_program;
    lean_tried = 1;
    vs = compile(GL_VERTEX_SHADER, lean_vertex_source, NULL, NULL);
    fs = vs ? compile(GL_FRAGMENT_SHADER, lean_fragment_source, NULL, NULL) : 0;
    if (!fs) {
        if (vs) gl_DeleteShader(vs);
        return 0;
    }
    made = gl_CreateProgram();
    gl_AttachShader(made, vs);
    gl_AttachShader(made, fs);
    gl_BindAttribLocation(made, 0, "position");
    gl_BindAttribLocation(made, 1, "texcoord");
    gl_BindAttribLocation(made, 2, "color");
    gl_BindAttribLocation(made, 3, "texture_page");
    gl_BindAttribLocation(made, 4, "texture_mode");
    gl_BindAttribLocation(made, 6, "texture_bounds");
    gl_LinkProgram(made);
    gl_DeleteShader(vs);
    gl_DeleteShader(fs);
    gl_GetProgramiv(made, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        gl_GetProgramInfoLog(made, sizeof(log), NULL, log);
        fprintf(stderr, "memories-pc: OpenGL picture: fast HD pack drawing: %s\n", log);
        gl_DeleteProgram(made);
        return 0;
    }
    lean_program = made;
    ul_picture_size = gl_GetUniformLocation(made, "picture_size");
    ul_pack_entry = gl_GetUniformLocation(made, "pack_entry");
    ul_pack_size = gl_GetUniformLocation(made, "pack_size");
    ul_pack_origin = gl_GetUniformLocation(made, "pack_origin");
    ul_pack = gl_GetUniformLocation(made, "pack");
    return made;
}

/* Each head's words, from the pack's maps when they changed: where its
 * rectangle lies and whether every word of it is the head's, at the place
 * its position gives. */
static void lean_read_maps(void)
{
    const uint16_t *entry_map = TexturePack_EntryMap();
    const uint32_t *place_map = TexturePack_PlaceMap();
    int x, y, top = 0, i;
    LeanHead *more;
    lean_maps = TexturePack_MapGeneration();
    lean_head_count = 0;
    if (!entry_map || !place_map) return;
    for (i = 0; i < SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT; i++) {
        if (entry_map[i] > top) top = entry_map[i];
    }
    if (!(more = realloc(lean_heads, (size_t)(top + 1) * sizeof(*more)))) return;
    lean_heads = more;
    memset(lean_heads, 0, (size_t)(top + 1) * sizeof(*lean_heads));
    for (y = 0; y < SOFT_GPU_HEIGHT; y++) {
        for (x = 0; x < SOFT_GPU_WIDTH; x++) {
            int e = entry_map[y * SOFT_GPU_WIDTH + x];
            uint32_t place = place_map[y * SOFT_GPU_WIDTH + x];
            int ox = x - (int)(place & 0xffffu), oy = y - (int)(place >> 16);
            LeanHead *h = &lean_heads[e];
            if (!e) continue;
            if (!h->count++) {
                h->x0 = h->x1 = x;
                h->y0 = h->y1 = y;
                h->ox = ox;
                h->oy = oy;
                h->whole = 1;
                continue;
            }
            if (ox != h->ox || oy != h->oy) h->whole = 0;
            if (x < h->x0) h->x0 = x;
            if (x > h->x1) h->x1 = x;
            if (y > h->y1) h->y1 = y;
        }
    }
    for (i = 1; i <= top; i++) {
        LeanHead *h = &lean_heads[i];
        if (h->count && h->count != (h->x1 - h->x0 + 1) * (h->y1 - h->y0 + 1)) h->whole = 0;
    }
    lean_head_count = top + 1;
}

/* The run's entry, as lean_program takes it: 0 when it cannot. */
typedef struct LeanEntry {
    int head, crop_left, crop_width, rows, per, width, height; /* head 0: none */
} LeanEntry;
static LeanEntry *lean_runs; /* per run of the flush, as kinds_mark found it */
static size_t lean_run_room;

static int lean_entry(const Run *run, LeanEntry *out)
{
    const unsigned char *rgba;
    if (run->pack <= 0 || run->subtractive) return 0;
    if (!TexturePack_EntryImage(run->pack, &rgba, &out->width, &out->height, &out->crop_left, &out->crop_width,
                                &out->rows, &out->per)) return 0;
    out->head = TexturePack_EntryHead(run->pack);
    if (out->per < 1 || out->crop_width < 1 || out->rows < 1 || out->head < 1 || out->head >= lean_head_count) return 0;
    return lean_heads[out->head].whole;
}

/* Whether the triangle at t is lean_program's; if so its texel coordinates
 * take the moves the program above makes per pixel (flag 64: half a pixel
 * back along the screen's diagonal; `back`: where the texels run against
 * the picture, a picture pixel short of the next texel), which for a
 * triangle drawn without perspective are the same at every pixel. */
static int lean_triangle(GlVertex *t, const LeanEntry *e)
{
    const LeanHead *h = &lean_heads[e->head];
    int f = t[0].flags, u0 = t[0].bounds[0], v0 = t[0].bounds[1], u1 = t[0].bounds[2], v1 = t[0].bounds[3];
    int x0 = t[0].page_x + u0 / e->per, x1 = t[0].page_x + u1 / e->per, y0 = t[0].page_y + v0, y1 = t[0].page_y + v1;
    int first = (t[0].page_x - h->ox) * e->per - e->crop_left;
    double dx1 = t[1].x - t[0].x, dy1 = t[1].y - t[0].y, dx2 = t[2].x - t[0].x, dy2 = t[2].y - t[0].y;
    double det = dx1 * dy2 - dx2 * dy1, grad[2][2], move[2];
    int i, k;
    if ((f & (4 | 8)) != (4 | 8) || (f & (2 | 16 | 32))) return 0;
    if (t[0].unused & (15 << 10)) return 0;   /* a card's art burning away: the main program does the grains */
    if ((f & 64) && (t[1].r != t[0].r || t[1].g != t[0].g || t[1].b != t[0].b || t[2].r != t[0].r ||
                     t[2].g != t[0].g || t[2].b != t[0].b)) return 0; /* a color moved by part of a step */
    if (u1 > 255 || v1 > 255 || u0 > u1 || v0 > v1 || x1 >= SOFT_GPU_WIDTH || y1 >= SOFT_GPU_HEIGHT) return 0;
    if (x0 < h->x0 || x1 > h->x1 || y0 < h->y0 || y1 > h->y1) return 0;
    if (first + u0 < 0 || first + u1 >= e->crop_width) return 0;
    if (t[0].page_y + v0 - h->oy < 0 || t[0].page_y + v1 - h->oy >= e->rows) return 0;
    if (det == 0.0) return 0;
    for (k = 0; k < 2; k++) {
        double d1 = k ? t[1].v - t[0].v : t[1].u - t[0].u, d2 = k ? t[2].v - t[0].v : t[2].u - t[0].u;
        grad[k][0] = (d1 * dy2 - d2 * dy1) / det; /* per picture pixel across */
        grad[k][1] = (d2 * dx1 - d1 * dx2) / det; /* and down */
        move[k] = (f & 64) ? -0.5 * (grad[k][0] + grad[k][1]) : 0.0;
        move[k] += ((-grad[k][0] > 0.0 ? (-grad[k][0] * scale < 1.0 ? -grad[k][0] * scale : 1.0) : 0.0) +
                    (-grad[k][1] > 0.0 ? (-grad[k][1] * scale < 1.0 ? -grad[k][1] * scale : 1.0) : 0.0)) *
                   (1.0 - 1.0 / scale);
    }
    for (i = 0; i < 3; i++) {
        t[i].u += (float)move[0];
        t[i].v += (float)move[1];
    }
    return 1;
}

/* --- plain primitives -----------------------------------------------------
 * Most of what the game draws is plain: a texel of 4 or 8 bits through its
 * palette, no texture window, no pack's image, no HD text.
 * `program` finds that out again at each pixel, and the code of the cases it
 * is not (the loops that average HD text and pack images, a burning card)
 * takes every register the GPU gives a thread, so that a phone's runs half
 * the threads it could. plain_programs are what is left for such a
 * primitive, with the same sums in the same order. The picture is the same
 * but for rare roundings of 1 or 2 levels, where a color interpolated across
 * the primitive falls on a whole number. On a Mali-G52 3.0 cycles a pixel with all the threads, against 6.8
 * and the branches with half of them (Arm's offline compiler, malioc).
 *
 * Opaque and semi-transparent (modes 0, 1 and 3), 4 and 8 bits are told
 * apart by flat words, so that a run is cut in few draws. The second program
 * (PLAIN_BANK) is the same for a primitive that samples a texture bank,
 * which can also fade.
 *
 * With anti-aliasing a polygon (flag 64) takes its attributes half a pixel up and
 * left, as in `program`: all of these are then made with PLAIN_CORNER, which
 * does that and holds a color below 0 there. A rectangle, which stands on whole
 * pixels, moves by nothing in them. Without anti-aliasing none has that code.
 *
 * With Precise geometry on, a triangle with its depths (flag 32) has the same
 * two programs again (PLAIN_DEPTH), which divide its texels by 1 / w: 3.2 and
 * 3.5 cycles for 3.0 and 3.2. One without depths has 1 there, which changes
 * nothing, so the plain triangles beside one with depths are drawn with it
 * (kinds_join) instead of the run being cut between them. Off, none of this is
 * made or used. The models the GPU draws have four of their own, model_plain
 * (gl_models.inc).
 *
 * Two more for the subtractive ones (mode 2) of VRAM, most of the pixels of a 3D
 * battle's heaviest seconds. A run of its own in two passes has one that leaves
 * out the texels of the other pass (PLAIN_PASS): 3.0 to 3.3 cycles a pass for the 8.4
 * of `program`, its tests counted. A run of framebuffer fetch (fetch_join) mixes them with
 * plain and untextured ones by the hundred, so it has one program for all three
 * (FRAMEBUFFER_FETCH), and is drawn by it whole or not at all: no more draw calls.
 * Neither is code in the programs above, where every plain pixel would pay for it
 * (0.2 to 0.5 cycles). With Precise geometry on only those with depths are made,
 * and draw the triangles without too. */
enum { DRAW_MAIN, DRAW_LEAN, DRAW_PLAIN, DRAW_BANK, DRAW_DEPTH, DRAW_BANK_DEPTH, /* what draws a triangle */
       DRAW_PASS, DRAW_FETCH, DRAW_PASS_DEPTH, DRAW_FETCH_DEPTH, DRAW_JOIN, DRAW_JOIN_DEPTH, DRAW_KINDS };
#define PLAIN_PROGRAMS (DRAW_KINDS - DRAW_PLAIN)
static GLuint plain_programs[PLAIN_PROGRAMS]; /* DRAW_PLAIN's and on */
static GLint up_picture_size[PLAIN_PROGRAMS], up_texel_back[PLAIN_PROGRAMS], up_pass_semi[PLAIN_PROGRAMS];
static int plain_tried[2], plain_subtractive_tried[2]; /* without depths, and with */
static unsigned char *kind_of; /* per triangle of the flush */
static size_t kind_room;

static const char *plain_vertex_source =
#ifdef __APPLE__
    "#version 150\n"
#else
    "#version 130\n"
#endif
    "uniform vec2 picture_size;\n"
    "in vec2 position;\n"
    "in vec2 texcoord;\n"
    "in vec4 color;\n"
    "in ivec4 texture_page;\n"
    "in ivec4 texture_mode;\n"
    "in ivec4 texture_bounds;\n"
    "noperspective out vec2 uv;\n"
    "noperspective out vec3 rgb;\n"
    "flat out uvec4 what;\n"
    "#ifdef PLAIN_DEPTH\n"
    "in float persp;\n"
    "noperspective out float q;\n"
    "#endif\n"
    "#ifdef PLAIN_CORNER\n"
    "flat out float half_back;\n"
    "#endif\n"
    "void main() {\n"
    "    int flags = int(color.a), bits = texture_mode.x == 0 ? 4 : 8;\n"
    "    gl_Position = vec4(position.x / picture_size.x * 2.0 - 1.0, position.y / picture_size.y * 2.0 - 1.0, 0.0, 1.0);\n"
    "    uv = texcoord;\n"
    "#ifdef PLAIN_DEPTH\n"
    "    uv *= persp;\n"
    "    q = persp;\n"
    "#endif\n"
    "    rgb = color.rgb;\n"
    "#ifdef PLAIN_CORNER\n"
    "    half_back = (flags & 64) != 0 ? 0.5 : 0.0;\n"
    "#endif\n"
    "    what = uvec4(texture_page.x * 16 | texture_page.y << 16, texture_page.z | texture_page.w << 16,\n"
    "                 texture_bounds.x | texture_bounds.y << 8 | texture_bounds.z << 16 | texture_bounds.w << 24,\n"
    "                 bits | (flags & 3) << 5 | ((1 << bits) - 1) << 8 | texture_mode.y << 16 | texture_mode.z << 18 |\n"
    "                 (texture_mode.w & 255) << 24);\n"
    "#if defined(FRAMEBUFFER_FETCH) || defined(PLAIN_JOIN)\n"
    "    if ((flags & 4) == 0) what.w |= 128u;\n"
    "#endif\n"
    "#ifdef PLAIN_JOIN\n" /* VRAM's alone, so the bank's bits are free: which texels of it */
    "    what.w |= uint((texture_mode.w >> 14) & 3) << 18;\n"
    "#endif\n"
    "}\n";

/* what: page x in bits | page y << 16; palette x | y << 16; the texels'
 * bounds, a byte each; then the bits of a texel, 32 raw, 64
 * semi-transparent, 128 untextured (FRAMEBUFFER_FETCH and PLAIN_JOIN only), the texel's mask << 8,
 * blend mode << 16, bank << 18 (PLAIN_JOIN: 1 only the opaque texels, 2 only the semi-transparent), fade << 24. */
static const char *plain_fragment_source =
#ifdef __APPLE__
    "#version 150\n"
#else
    "#version 130\n"
#endif
    "#ifdef PLAIN_BANK\n"
    "uniform usampler2DArray banks;\n"
    "#define WORD(x, y) texelFetch(banks, ivec3(int(x), int(y), int((what.w >> 18) & 31u) - 1), 0).r\n"
    "#else\n"
    "uniform usampler2D vram;\n"
    "#define WORD(x, y) texelFetch(vram, ivec2(int(x), int(y)), 0).r\n"
    "#endif\n"
    "noperspective in vec2 uv;\n"
    "noperspective in vec3 rgb;\n"
    "#ifdef PLAIN_DEPTH\n"
    "noperspective in float q;\n" /* 1 / w; uv is over w, as in `program` */
    "#endif\n"
    "uniform vec2 texel_back;\n" /* `back`: the scale, and (scale - 1) / scale */
    "flat in uvec4 what;\n"
    "#ifdef PLAIN_CORNER\n"
    "#ifdef PLAIN_WINDOW\n"   /* half a pixel up and left; a rectangle 0, which no model has */
    "const float half_back = 0.5;\n"
    "#else\n"
    "flat in float half_back;\n"
    "#endif\n"
    "#ifdef PLAIN_OFFSET\n"
    "#define AT_CORNER(x) interpolateAtOffset(x, vec2(-half_back))\n"
    "#else\n"
    "#define AT_CORNER(x) (x - half_back * (dFdx(x) + dFdy(x)))\n"
    "#endif\n"
    "#else\n"
    "#define AT_CORNER(x) x\n"
    "#endif\n"
    "#ifdef PLAIN_WINDOW\n"   /* a model's polygon (gl_models.inc): mask x, y, offset x, y, a byte each */
    "flat in uint window;\n"
    "#endif\n"
    "#ifdef PLAIN_PASS\n"
    "uniform int pass_semi;\n" /* 0 the opaque texels, 64 the semi-transparent */
    "#endif\n"
    "#ifdef FRAMEBUFFER_FETCH_INOUT\n"
    "inout vec4 fragment;\n"
    "#else\n"
    "out vec4 fragment;\n"
    "#endif\n"
    "void main() {\n"
    "    vec3 c = floor(AT_CORNER(rgb) + 1.0 / 256.0);\n"
    "    vec2 st = AT_CORNER(uv);\n"
    "#ifdef PLAIN_DEPTH\n"
    "    st /= AT_CORNER(q);\n"
    "#endif\n"
    "    st += (min(max(-dFdx(st), 0.0) * texel_back.x, 1.0) + min(max(-dFdy(st), 0.0) * texel_back.x, 1.0)) * texel_back.y;\n"
    "    st += 1.0 / 256.0;\n"
    "    ivec2 at = clamp(ivec2(floor(st)), ivec2(int(what.z & 255u), int((what.z >> 8) & 255u)),\n"
    "                     ivec2(int((what.z >> 16) & 255u), int(what.z >> 24)));\n"
    "#ifdef PLAIN_WINDOW\n"
    "    at = (at & ~ivec2(int(window & 255u), int((window >> 8) & 255u))) | ivec2(int((window >> 16) & 255u), int(window >> 24));\n"
    "#endif\n"
    "#if defined(FRAMEBUFFER_FETCH) || defined(PLAIN_JOIN)\n"
    "    uint word = 32768u;\n" /* an untextured one's: semi-transparent if it is */
    "    if ((what.w & 128u) == 0u) {\n"
    "#else\n"
    "    uint word;\n"
    "    {\n"
    "#endif\n"
    "    uint bit = (what.x & 65535u) + uint(at.x) * (what.w & 31u);\n"
    "    uint w = WORD((bit >> 4) & 1023u, (what.x >> 16) + uint(at.y));\n"
    "    word = WORD(((what.y & 65535u) + ((w >> (bit & 15u)) & ((what.w >> 8) & 255u))) & 1023u, what.y >> 16);\n"
    "    if (word == 0u) discard;\n"
    "#ifdef PLAIN_PASS\n"
    "    if (int(what.w & (word >> 9) & 64u) != pass_semi) discard;\n"
    "#endif\n"
    "#ifdef PLAIN_JOIN\n"
    "    if ((what.w & ((word & 32768u) != 0u ? 262144u : 524288u)) != 0u) discard;\n"
    "#endif\n"
    "    uvec3 k = uvec3(word, word >> 5, word >> 10) & 31u;\n"
    "    vec3 t = vec3((k << 3u) | (k >> 2u));\n"
    "    c = (what.w & 32u) != 0u ? t : floor(t * c / 128.0);\n"
    "    }\n"
    "#ifdef PLAIN_CORNER\n"
    "    c = clamp(c, 0.0, 255.0);\n"
    "#else\n"
    "    c = min(c, 255.0);\n"
    "#endif\n"
    "    float alpha = 0.0;\n"
    "    if ((what.w & (word >> 9) & 64u) != 0u) {\n"
    "        uint blend = (what.w >> 16) & 3u;\n"
    "        alpha = 1.0;\n"
    "        if (blend == 0u) { c *= 0.5; alpha = 0.5; }\n"
    "        else if (blend == 3u) c = floor(c * 0.25);\n"
    "#ifdef FRAMEBUFFER_FETCH\n" /* subtracted here from the pixel under it, as in `program` */
    "        else if (blend == 2u) {\n"
    "            fragment = vec4(max(FRAMEBUFFER_FETCH.rgb - c / 255.0, 0.0), 0.0);\n"
    "            return;\n"
    "        }\n"
    "#endif\n"
    "    }\n"
    "#ifdef PLAIN_BANK\n"
    "    if ((what.w >> 24) != 0u) {\n"
    "        float f = float(what.w >> 24) / 255.0;\n"
    "        c *= 1.0 - f;\n"
    "        alpha = 1.0 - (1.0 - alpha) * (1.0 - f);\n"
    "    }\n"
    "#endif\n"
    "    fragment = vec4(c / 255.0, alpha);\n"
    "}\n";

/* What stands before a plain source besides `more`, for the anti-aliasing there is: until the next call. */
static const char *plain_defines(const char *more)
{
    static char all[256];
    if (!plain_smooth) return more;
    snprintf(all, sizeof(all), "#define PLAIN_CORNER 1\n%s%s", plain_offset ? "#define PLAIN_OFFSET 1\n" : "", more ? more : "");
    return all;
}

static const char *plain_extension(const char *more)
{
    static char all[160];
    if (!plain_smooth || !plain_offset) return more;
    snprintf(all, sizeof(all), "#extension GL_OES_shader_multisample_interpolation : require\n%s", more ? more : "");
    return all;
}

/* The program that draws `kind`, its uniforms found; 0 when it does not build. */
static GLuint plain_link(int kind, const char *define, const char *extension)
{
    static const char *const names[7] = {"position", "texcoord", "color", "texture_page", "texture_mode", "persp", "texture_bounds"};
    const int which = kind - DRAW_PLAIN, bank = kind == DRAW_BANK || kind == DRAW_BANK_DEPTH;
    GLuint vs, fs, made;
    GLint ok = 0;
    int i;
    define = plain_defines(define);
    vs = compile(GL_VERTEX_SHADER, plain_vertex_source, define, NULL);
    fs = vs ? compile(GL_FRAGMENT_SHADER, plain_fragment_source, define, plain_extension(extension)) : 0;
    if (!fs) {
        if (vs) gl_DeleteShader(vs);
        return 0;
    }
    made = gl_CreateProgram();
    gl_AttachShader(made, vs);
    gl_AttachShader(made, fs);
    for (i = 0; i < 7; i++) gl_BindAttribLocation(made, i, names[i]);
    gl_LinkProgram(made);
    gl_DeleteShader(vs);
    gl_DeleteShader(fs);
    gl_GetProgramiv(made, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        gl_GetProgramInfoLog(made, sizeof(log), NULL, log);
        fprintf(stderr, "memories-pc: OpenGL picture: plain primitives: %s\n", log);
        gl_DeleteProgram(made);
        return 0;
    }
    up_picture_size[which] = gl_GetUniformLocation(made, "picture_size");
    up_texel_back[which] = gl_GetUniformLocation(made, "texel_back");
    up_pass_semi[which] = gl_GetUniformLocation(made, "pass_semi");
    gl_UseProgram(made);
    gl_Uniform1i(gl_GetUniformLocation(made, bank ? "banks" : "vram"), bank ? 2 : 0);
    gl_UseProgram(program);
    return made;
}

/* The two plain_programs without depths, or with, made the first time
 * something can use them; 0 when one cannot be (it then draws as before). */
static int plain(int depths)
{
    GLuint *programs = plain_programs + (depths ? DRAW_DEPTH : DRAW_PLAIN) - DRAW_PLAIN;
    if (plain_tried[depths]) return programs[0] != 0;
    plain_tried[depths] = 1;
    programs[0] = plain_link(depths ? DRAW_DEPTH : DRAW_PLAIN, depths ? "#define PLAIN_DEPTH 1\n" : NULL, NULL);
    if (!programs[0] && plain_smooth && plain_offset) { /* the extension is there and does not work: without it */
        plain_offset = 0;
        programs[0] = plain_link(depths ? DRAW_DEPTH : DRAW_PLAIN, depths ? "#define PLAIN_DEPTH 1\n" : NULL, NULL);
    }
    if (programs[0]) {
        programs[1] = plain_link(depths ? DRAW_BANK_DEPTH : DRAW_BANK, depths ? "#define PLAIN_BANK 1\n#define PLAIN_DEPTH 1\n" : "#define PLAIN_BANK 1\n", NULL);
        if (!programs[1]) {
            gl_DeleteProgram(programs[0]);
            programs[0] = 0;
        }
    }
    LOG(LOG_FRAMES, "OpenGL picture: the plain programs%s%s are %s", depths ? " with depths" : "",
        !plain_smooth ? "" : plain_offset ? " for anti-aliasing, by offset," : " for anti-aliasing, by derivatives,", programs[0] ? "made" : "refused");
    return programs[0] != 0;
}

/* The two for subtractive ones, with plain(depths)'s: what one that does not
 * build would have drawn is `program`'s, or fetch_program's. */
static void plain_subtractive(int depths)
{
    GLuint *programs = plain_programs + (depths ? DRAW_PASS_DEPTH : DRAW_PASS) - DRAW_PLAIN;
    if (plain_subtractive_tried[depths]) return;
    plain_subtractive_tried[depths] = 1;
    programs[0] = plain_link(depths ? DRAW_PASS_DEPTH : DRAW_PASS, depths ? "#define PLAIN_PASS 1\n#define PLAIN_DEPTH 1\n" : "#define PLAIN_PASS 1\n", NULL);
    if (subtract_way() == WAY_JOIN)
        plain_programs[(depths ? DRAW_JOIN_DEPTH : DRAW_JOIN) - DRAW_PLAIN] =
            plain_link(depths ? DRAW_JOIN_DEPTH : DRAW_JOIN, depths ? "#define PLAIN_JOIN 1\n#define PLAIN_DEPTH 1\n" : "#define PLAIN_JOIN 1\n", NULL);
    else if (fetch_ext) programs[1] = plain_link(depths ? DRAW_FETCH_DEPTH : DRAW_FETCH, depths ? "#define PLAIN_DEPTH 1\n" FETCH_EXT_DEFINE : FETCH_EXT_DEFINE, FETCH_EXT_LINE);
    else if (fetch_allowed) programs[1] = plain_link(depths ? DRAW_FETCH_DEPTH : DRAW_FETCH, depths ? "#define PLAIN_DEPTH 1\n" FETCH_ARM_DEFINE : FETCH_ARM_DEFINE, FETCH_ARM_LINE);
    LOG(LOG_FRAMES, "OpenGL picture: the plain programs for subtractive ones%s: %s, framebuffer fetch's %s, for two passes put together %s", depths ? " with depths" : "",
        programs[0] ? "made" : "refused", programs[1] ? "made" : fetch_allowed && subtract_way() != WAY_JOIN ? "refused" : "not wanted",
        plain_programs[(depths ? DRAW_JOIN_DEPTH : DRAW_JOIN) - DRAW_PLAIN] ? "made" : subtract_way() == WAY_JOIN ? "refused" : "not wanted");
}

/* Anti-aliasing is turned on or off: the programs are other ones, made as something needs them. The models' are as the next
 * replay ends (models_ready): until then the picture's own draws them. */
static void plain_smoothed(int smooth)
{
    int i;
    if (smooth == plain_smooth) return;
    plain_smooth = smooth;
    for (i = 0; i < PLAIN_PROGRAMS; i++) {
        if (plain_programs[i]) gl_DeleteProgram(plain_programs[i]);
        plain_programs[i] = 0;
    }
    plain_tried[0] = plain_tried[1] = plain_subtractive_tried[0] = plain_subtractive_tried[1] = 0;
    models_plain_drop();
}

/* What draws the triangle at t of a run without a window: DRAW_PLAIN,
 * DRAW_BANK, with `depths` (Precise geometry on: a big card's pieces have
 * theirs without it) the same of one with depths, or DRAW_MAIN. */
static int plain_triangle(const GlVertex *t, int depths)
{
    if ((t->flags & (4 | 8 | 16 | 128)) != 4 || t->depth > 1) return DRAW_MAIN;
    if ((t->flags & 64) && !plain_smooth) return DRAW_MAIN;
    if ((t->flags & 32) && !depths) return DRAW_MAIN;
    if (t->unused & (t->bank ? ~(256 | 255) : ~256)) return DRAW_MAIN; /* burning, or a pack's */
    if (t->bounds[0] > t->bounds[2] || t->bounds[1] > t->bounds[3] || t->bounds[2] > 255 || t->bounds[3] > 255)
        return DRAW_MAIN; /* `what` has a byte for each */
    if (t->flags & 32) return !plain(1) ? DRAW_MAIN : t->bank ? DRAW_BANK_DEPTH : DRAW_DEPTH;
    return t->bank ? DRAW_BANK : DRAW_PLAIN;
}

/* In each stretch of a run's triangles (first to end) of VRAM's plain kinds,
 * or of the banks', with one with depths, all are drawn as it is: one draw. */
static void kinds_join(size_t first, size_t end)
{
    size_t i, j;
    for (i = first; i < end; i = j) {
        const int kind = kind_of[i], bank = kind == DRAW_BANK || kind == DRAW_BANK_DEPTH;
        const int flat = bank ? DRAW_BANK : DRAW_PLAIN, with = bank ? DRAW_BANK_DEPTH : DRAW_DEPTH;
        int deep = 0;
        j = i + 1;
        if (kind < DRAW_PLAIN) continue;
        for (j = i; j < end && (kind_of[j] == flat || kind_of[j] == with); j++) deep |= kind_of[j] == with;
        if (deep) memset(kind_of + i, with, j - i);
    }
}

/* What draws the whole of a subtractive run, or of framebuffer fetch's, that has
 * no window: DRAW_PASS or DRAW_FETCH when every triangle of it can be, else
 * DRAW_MAIN. Only fetch's takes untextured ones, which have no texel to test.
 * *deep: how many have depths. */
static int plain_whole(const Run *run, int depths, unsigned *deep)
{
    const int kind = (run->subtractive ? DRAW_PASS : DRAW_FETCH) + (depths ? DRAW_PASS_DEPTH - DRAW_PASS : 0);
    size_t t;
    if (!plain_programs[kind - DRAW_PLAIN]) return DRAW_MAIN;
    for (t = run->first; t + 2 < run->first + run->count; t += 3) {
        const GlVertex *v = &vertices[t];
        if (!(v->flags & 4)) {
            if (run->subtractive || (v->flags & (8 | 16 | 128)) || ((v->flags & 64) && !plain_smooth) || (v->unused & ~256)) return DRAW_MAIN;
        } else {
            const int one = v->bank ? DRAW_MAIN : plain_triangle(v, depths);
            if (one == DRAW_MAIN) return DRAW_MAIN;
            *deep += one >= DRAW_DEPTH;
        }
    }
    return kind;
}

/* MEMORIES_GL_PLAIN=0: every primitive with `program`, to compare. */
static int plain_wanted(void)
{
    static int wanted = -1;
    if (wanted < 0) {
        const char *env = getenv("MEMORIES_GL_PLAIN");
        wanted = !env || strcmp(env, "0") != 0;
    }
    return wanted;
}

/* Before the vertices go up: what draws each triangle (kind_of). 0 when all
 * are DRAW_MAIN. */
static int kinds_mark(void)
{
    size_t r, t, n = vertex_count / 3, packs = 0;
    int any = 0, fine = !tex_xbr_now && plain_wanted() && plain(0);
    const int depths = Settings_Get(SET_PGXP) != 0;
    /* Now, not in the first 3D scene: no pause there, and a driver that dies of it does while a new install tries 2x (menu.c). */
    if (fine && depths) plain(1);
    if (fine) plain_subtractive(depths);
    if (hd_fast) {
        for (r = 0; r < run_count; r++) packs += runs[r].pack > 0 && !runs[r].subtractive;
        if (packs && !lean()) packs = 0;
    }
    if (!fine && !packs) return 0;
    if (packs && lean_maps != TexturePack_MapGeneration()) lean_read_maps();
    if (n > kind_room) {
        unsigned char *more = realloc(kind_of, n);
        if (!more) return 0;
        kind_of = more;
        kind_room = n;
    }
    if (run_count > lean_run_room) {
        LeanEntry *more = realloc(lean_runs, run_count * sizeof(*more));
        if (!more) return 0;
        lean_runs = more;
        lean_run_room = run_count;
    }
    memset(kind_of, DRAW_MAIN, n);
    for (r = 0; r < run_count; r++) {
        const Run *run = &runs[r];
        const int ground = run->depth < 0; /* its depth is the picture's program's (gl_scene.inc) */
        const int leans = packs && !ground && lean_entry(run, &lean_runs[r]);
        const int whole = run->subtractive || (flush_fetching && run->fetch);
        const int plains = fine && !ground && !whole && !run->window[0] && !run->window[1];
        unsigned deep = 0;
        if (!leans) lean_runs[r].head = 0;
        if (run->join) {
            any = 1;
            memset(kind_of + run->first / 3, depths ? DRAW_JOIN_DEPTH : DRAW_JOIN, run->count / 3);
            for (t = run->first; t + 2 < run->first + run->count; t += 3) stats.deep += vertices[t].flags >> 5 & 1;
            continue;
        }
        if (whole && fine && !ground && !run->model && !run->window[0] && !run->window[1]) {
            const int kind = plain_whole(run, depths, &deep);
            if (kind != DRAW_MAIN) {
                any = 1;
                memset(kind_of + run->first / 3, kind, run->count / 3);
                stats.deep += deep;
                continue;
            }
            deep = 0; /* counted before the one that refused it */
        }
        if (!leans && !plains) continue;
        for (t = run->first; t + 2 < run->first + run->count; t += 3) {
            int kind = leans && lean_triangle(&vertices[t], &lean_runs[r]) ? DRAW_LEAN : DRAW_MAIN;
            if (kind == DRAW_MAIN && plains) kind = plain_triangle(&vertices[t], depths);
            kind_of[t / 3] = (unsigned char)kind;
            any |= kind;
            deep += kind >= DRAW_DEPTH;
        }
        if (deep) kinds_join(run->first / 3, (run->first + run->count) / 3);
        stats.deep += deep;
    }
    return any;
}

/* The program that draws `kind` in use, for the scale there is. */
static void plain_use(int kind)
{
    gl_UseProgram(plain_programs[kind - DRAW_PLAIN]);
    gl_Uniform2f(up_picture_size[kind - DRAW_PLAIN], (float)(SOFT_GPU_WIDTH * scale), (float)(SOFT_GPU_HEIGHT * scale));
    gl_Uniform2f(up_texel_back[kind - DRAW_PLAIN], (float)scale, 1.0f - 1.0f / (float)scale);
}

/* Run r, in order: a draw for each stretch of one kind. Its entry's image
 * is bound (bind_pack_entry) when `bound`; when it could not be (out of
 * memory) its lean triangles are drawn from VRAM, their texels moved by up
 * to about two texels. */
static void kinds_draw(size_t r, int bound)
{
    const Run *run = &runs[r];
    const LeanEntry *e = &lean_runs[r];
    size_t t = run->first, end = run->first + run->count;
    int now = DRAW_MAIN;
    if (t < end) stats.draws--; /* the run's, counted by flush_runs */
    while (t < end) {
        size_t from = t;
        int kind = kind_of[t / 3];
        while (t < end && kind_of[t / 3] == kind) t += 3;
        if (kind == DRAW_LEAN && !bound) kind = DRAW_MAIN;
        if (kind != now) {
            if (kind == DRAW_MAIN) {
                gl_UseProgram(fetch_in_use ? fetch_program : program);
            } else if (kind == DRAW_LEAN) {
                const LeanHead *h = &lean_heads[e->head];
                gl_UseProgram(lean_program);
                gl_Uniform2f(ul_picture_size, (float)(SOFT_GPU_WIDTH * scale), (float)(SOFT_GPU_HEIGHT * scale));
                gl_Uniform4i(ul_pack_entry, e->head, e->crop_left, e->crop_width, e->rows);
                gl_Uniform3i(ul_pack_size, fitted(e->width), fitted(e->height), e->per);
                gl_Uniform2i(ul_pack_origin, h->ox, h->oy);
                gl_Uniform1i(ul_pack, 5);
            } else {
                plain_use(kind);
            }
            now = kind;
        }
        glDrawArrays(GL_TRIANGLES, (GLint)from, (GLsizei)(t - from));
        stats.draws++;
        if (kind >= DRAW_PLAIN) stats.plain += (unsigned)(t - from) / 3;
        if (kind == DRAW_FETCH || kind == DRAW_FETCH_DEPTH) stats.plain_fetched += (unsigned)(t - from) / 3;
    }
    if (now != DRAW_MAIN) gl_UseProgram(fetch_in_use ? fetch_program : program);
}

/* Whether this replay draws the pack's images with lean_program: the
 * setting on (1), or Automatic (2, the default) once the frames fell behind
 * on the GPU's account where a pack was drawn. Every 120 frames the game's
 * own times (Memories_FrameStats, averages over those frames) are looked
 * at: the game's work and the present together past 17.5 ms (it does not
 * hold 60 frames a second), the present the longer of the two (it waits
 * for the GPU; a 3D battle waiting for the CPU does not count), and a pack
 * drawn in half the replays, two windows running, turn it on, for as long
 * as the setting and the internal resolution stay. A window with a present
 * past 40 ms is a screen reading its pack's images, which the present waits
 * for (a duel's first seconds at 2x: 12 ms a frame, 199 at most), and
 * counts for nothing. A Samsung A22 with the HD pack at 4x: game 9.7 ms,
 * present 10.7; at 2x, past the reads, 8.0 and 5.4, left as it is. A
 * machine that keeps up never sees it, and turning it off again would mean
 * falling behind again to find out, so it stays. */
static int fast_auto, fast_mode = -1, fast_scale;
static unsigned fast_window, fast_pack_frames, fast_behind; /* fast_window: FrameStats' windows seen */

static int fast_wanted(void)
{
    int mode = Settings_Get(SET_HD_FAST);
    const FrameStats *stats = Memories_FrameStats();
    if (mode != fast_mode || scale != fast_scale) {
        fast_mode = mode;
        fast_scale = scale;
        fast_auto = 0;
        fast_behind = 0;
        fast_window = stats->windows;
        fast_pack_frames = 0;
    }
    fast_pack_frames += pack_drawn != 0;
    pack_drawn = 0;
    if (stats->windows != fast_window) { /* a window just counted: its times, and the replays since the last */
        int behind = fast_pack_frames >= 60 && scale >= 2 && stats->game_us + stats->present_us > 17500 &&
                     stats->present_us > stats->game_us;
        if (mode == 2 && !fast_auto && stats->present_max_us <= 40000) fast_behind = behind ? fast_behind + 1 : 0;
        if (fast_behind >= 2 && !fast_auto) {
            fast_auto = 1;
            fprintf(stderr, "memories-pc: fast HD pack drawing turned on: game %u us, present %u us a frame at %dx\n",
                    stats->game_us, stats->present_us, scale);
        }
        fast_window = stats->windows;
        fast_pack_frames = 0;
    }
    return mode == 1 || (mode == 2 && fast_auto);
}

/* Runs a and b, b right after a: one state, b's vertices following a's. */
static int fetch_joinable(const Run *a, const Run *b)
{
    return !a->model && !b->model && a->depth == b->depth && a->wide == b->wide && a->pack == b->pack && a->first + a->count == b->first &&
           !memcmp(a->clip, b->clip, sizeof(b->clip)) && !memcmp(a->window, b->window, sizeof(b->window));
}

#include "gl_join.inc"

/* The way it is now. */
static int subtract_way(void)
{
    if (way_asked == WAY_TWO || way_asked == WAY_JOIN) return way_asked;
    if (samples && es && (!way_asked || !fetch_program || (way_asked == WAY_SAMPLE && !plain_offset))) return WAY_JOIN;
    if (!fetch_program) return WAY_TWO;
    return samples ? way_asked : WAY_PIXEL;
}

/* Subtractive runs a flush needs for fetch_join: below that the two passes
 * cost the CPU less than fetch_program costs the GPU. Measured on the A22 at
 * 4x: the campaign map has 64 to 94 subtractive runs in every flush and fell
 * from 46.7 to 43.8 frames a second with fetch_program for them (35.3 with it
 * for the whole flush); the attack effect has about 460 in its flush.
 * Counted per target (the picture, each widescreen target): in widescreen a
 * primitive is drawn into the picture and again into its target, which would
 * double a flush's count (a 3D battle's flushes went from at most about 540
 * to about 1,070) and take the map past the line. */
#define FETCH_MIN_RUNS 128

/* A flush with at least FETCH_MIN_RUNS subtractive runs for one target,
 * drawn with fetch_program's help when there is one. With anti-aliasing only
 * when asked to: the shader gets one color for a pixel whose samples
 * differ, and what it writes goes to all of them. On a Galaxy A22 (Mali-G52)
 * a monster under smoke got dark lines along its triangles' edges and a jagged
 * outline. WAY_SAMPLE runs it once a sample, which is right and costs that many
 * times the pixels; only the plain program can, which takes its attributes at the
 * pixel's corner whichever sample it is run for. In each stretch of joinable runs, the runs from its first subtractive one to its last are
 * joined into one, drawn with fetch_program (`fetch`); the runs before and
 * after them stay as they are, drawn with `program`, so the picture's other
 * pixels are shaded as before. None is left subtractive but a model the GPU
 * draws, which has a program and a blend of its own (model_run_draw). 0: the
 * flush is drawn as without the extension. */
static int fetch_join(void)
{
    size_t i, j, k, count = 0, subtractive[WIDE_TARGETS + 1] = {0}, most = 0;
    const int way = subtract_way(), depths = Settings_Get(SET_PGXP) != 0;
    if (!fetch_program || (way != WAY_PIXEL && way != WAY_SAMPLE)) return 0;
    if (way == WAY_SAMPLE && (tex_xbr_now || !plain_wanted() || !plain_programs[(depths ? DRAW_FETCH_DEPTH : DRAW_FETCH) - DRAW_PLAIN])) return 0;
    for (i = 0; i < run_count; i++) {
        if (runs[i].subtractive && !runs[i].model && ++subtractive[runs[i].wide + 1] > most) most = subtractive[runs[i].wide + 1];
    }
    if (most < FETCH_MIN_RUNS) return 0;
    for (i = 0; i < run_count; i = j) {
        size_t first_sub = run_count, last_sub = 0;
        if (runs[i].model || (way == WAY_SAMPLE && !run_plain(&runs[i], depths))) { /* model_run_draw's, subtractive or not; or the picture's program's */
            runs[count] = runs[i];
            runs[count++].fetch = 0;
            j = i + 1;
            continue;
        }
        for (j = i + 1; j < run_count && fetch_joinable(&runs[j - 1], &runs[j]) && (way != WAY_SAMPLE || run_plain(&runs[j], depths)); j++) {}
        for (k = i; k < j; k++) {
            if (!runs[k].subtractive) continue;
            if (first_sub == run_count) first_sub = k;
            last_sub = k;
        }
        for (k = i; k < j; k++) {
            if (first_sub < k && k <= last_sub) {
                runs[count - 1].count += runs[k].count;
                continue;
            }
            runs[count] = runs[k];
            runs[count].fetch = k == first_sub;
            runs[count++].subtractive = 0;
        }
    }
    run_count = count;
    return 1;
}

/* fetch_program in use (on) or `program` (off): fetch_program with what the
 * replay set in `program` set in it too, and the flush's uniforms swapped
 * in, or back. */
static void fetch_use(int on)
{
    int i;
    if (on == fetch_in_use) return;
    fetch_in_use = on;
    if (!on) {
        fetch_swap();
        gl_UseProgram(program);
        return;
    }
    gl_UseProgram(fetch_program);
    gl_Uniform1i(uf_op, 0);
    gl_Uniform1i(uf_scale, scale);
    gl_Uniform2f(uf_picture_size, (float)(SOFT_GPU_WIDTH * scale), (float)(SOFT_GPU_HEIGHT * scale));
    gl_Uniform1i(uf_tex_xbr, tex_xbr_now);
    gl_Uniform4i(uf_capture, capture_rect[0], capture_rect[1], capture_rect[2], capture_rect[3]);
    for (i = 0; i < 8; i++) gl_Uniform1i(uf_units[i], i);
    fetch_swap();
}

/* A target bound for a list's primitives. Going on with a list half drawn is
 * counted, and that in another pass: with the samples in the tiles, what lies
 * under an edge there shows through where the next polygon meets it. In the
 * same pass a driver may end it all the same, if a texture that it samples was
 * changed since, say: `drop` has it end (tile_drop). */
static void target_begin(int target)
{
    static struct {
        unsigned list, pass;
    } drawn[WIDE_TARGETS + 1];
    const GLuint fbo = target_draw(target);
    target_bind(fbo);
    if (!scene_in_batch || !es || !samples) return;
    if (drawn[target + 1].list == list_count) {
        stats.halves++;
        if (drawn[target + 1].pass != pass_count) stats.parted++;
        else if (tile_used && tile_drop) scene_pass_begins(fbo);
    }
    drawn[target + 1].list = list_count;
    drawn[target + 1].pass = pass_count;
}

static int rects_meet(int x, int y, int w, int h, int x2, int y2, int w2, int h2)
{
    return x < x2 + w2 && x2 < x + w && y < y2 + h2 && y2 < y + h;
}

/* Words x,y,w,h of VRAM's texture are written: no longer one word there. */
static void blank_written(int x, int y, int w, int h)
{
    int i, kept = 0;
    if (JOIN_FAULT(7)) return;
    for (i = 0; i < blank_count; i++) {
        if (rects_meet(x, y, w, h, blanks[i].x, blanks[i].y, blanks[i].w, blanks[i].h)) continue;
        blanks[kept++] = blanks[i];
    }
    blank_count = kept;
}

/* A fill of VRAM's texture, unless it has it. The framebuffer bound, and the scissor test, are anything after it. */
static void vram_fill(int x, int y, int w, int h, uint16_t word)
{
    const GLuint value[4] = {word, 0, 0, 0};
    int i;
    for (i = 0; i < blank_count && vram_steady; i++) {
        if (blanks[i].word != word || x < blanks[i].x || y < blanks[i].y || x + w > blanks[i].x + blanks[i].w || y + h > blanks[i].y + blanks[i].h) continue;
        stats.vram_fills_left++;
        return;
    }
    texture_written();
    gl_BindFramebuffer(GL_FRAMEBUFFER, vram_fbo);
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, w, h);
    gl_ClearBufferuiv(GL_COLOR, 0, value);
    mirror_fill(x, y, w, h, word);
    stats.vram_fills++;
    blank_written(x, y, w, h);
    if (blank_count == BLANKS) memmove(&blanks[0], &blanks[1], sizeof(blanks[0]) * --blank_count);
    blanks[blank_count].x = x;
    blanks[blank_count].y = y;
    blanks[blank_count].w = w;
    blanks[blank_count].h = h;
    blanks[blank_count++].word = word;
}

/* Words x,y,w,h are written, in VRAM's texture or in the picture. */
static void known_written(int x, int y, int w, int h)
{
    int i, kept = 0;
    for (i = 0; i < known_move_count; i++) {
        if (rects_meet(x, y, w, h, known_moves[i].sx, known_moves[i].sy, known_moves[i].w, known_moves[i].h) ||
            rects_meet(x, y, w, h, known_moves[i].dx, known_moves[i].dy, known_moves[i].w, known_moves[i].h)) continue;
        known_moves[kept++] = known_moves[i];
    }
    known_move_count = kept;
}

/* And where the runs gathered draw. */
static void known_drawn(void)
{
    size_t i;
    if (JOIN_FAULT(8)) return;
    for (i = 0; i < run_count && known_move_count; i++) {
        const int *clip = runs[i].clip;
        if (runs[i].wide < 0) known_written(clip[0], clip[1], clip[2] - clip[0] + 1, clip[3] - clip[1] + 1);
    }
}

static int move_known(int sx, int sy, int dx, int dy, int w, int h)
{
    int i;
    for (i = 0; i < known_move_count; i++) {
        if (known_moves[i].sx == sx && known_moves[i].sy == sy && known_moves[i].dx == dx && known_moves[i].dy == dy &&
            known_moves[i].w == w && known_moves[i].h == h) return 1;
    }
    return 0;
}

static void move_made(int sx, int sy, int dx, int dy, int w, int h)
{
    int t;
    known_written(dx, dy, w, h);
    if (!vram_steady || rects_meet(sx, sy, w, h, dx, dy, w, h)) return;
    for (t = 0; t < WIDE_TARGETS; t++) {
        if (wide[t].fbo && rects_meet(dx, dy, w, h, wide[t].x1, wide[t].y1, wide[t].x2 - wide[t].x1 + 1, wide[t].y2 - wide[t].y1 + 1)) return;
    }
    if (known_move_count == KNOWN_MOVES) known_moves[0] = known_moves[--known_move_count];
    known_moves[known_move_count].sx = sx;
    known_moves[known_move_count].sy = sy;
    known_moves[known_move_count].dx = dx;
    known_moves[known_move_count].dy = dy;
    known_moves[known_move_count].w = w;
    known_moves[known_move_count++].h = h;
}

/* The late fills' words of VRAM's texture. */
static void fills_vram(void)
{
    int i;
    const unsigned made = stats.vram_fills;
    if (JOIN_FAULT(5)) return;
    for (i = 0; i < fill_count; i++) vram_fill(fills[i].x, fills[i].y, fills[i].w, fills[i].h, fills[i].word);
    if (stats.vram_fills == made) return; /* nothing was bound */
    glDisable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* Where fill i falls in a target, in its own pixels (wide_mirror's rule); 0 nowhere. */
static int fill_rect(int i, int target, int at[4])
{
    int x1 = fills[i].x, y1 = fills[i].y, x2 = x1 + fills[i].w - 1, y2 = y1 + fills[i].h - 1;
    if (target >= 0) {
        const GlWide *wt = &wide[target];
        const int side = x1 <= wt->x1 && x2 >= wt->x2 ? wt->margin : 0;
        if (!wt->fbo) return 0;
        x1 = (x1 > wt->x1 ? x1 : wt->x1) - wt->x1 + wt->margin - side;
        x2 = (x2 < wt->x2 ? x2 : wt->x2) - wt->x1 + wt->margin + side;
        y1 = (y1 > wt->y1 ? y1 : wt->y1) - wt->y1;
        y2 = (y2 < wt->y2 ? y2 : wt->y2) - wt->y1;
        if (x1 > x2 || y1 > y2) return 0;
    }
    at[0] = x1 * scale;
    at[1] = y1 * scale;
    at[2] = (x2 - x1 + 1) * scale;
    at[3] = (y2 - y1 + 1) * scale;
    return 1;
}

/* The late fills of a target that is bound, or is as the first is made; the scissor test is on after it. */
static void fills_target(int target, int bound)
{
    int i, j, at[4], over[4];
    for (i = 0; i < fill_count; i++) {
        if (!fill_rect(i, target, at)) continue;
        for (j = i + 1; j < fill_count; j++) { /* one that a later one covers would not be seen */
            if (fill_rect(j, target, over) && over[0] <= at[0] && over[1] <= at[1] && over[0] + over[2] >= at[0] + at[2] &&
                over[1] + over[3] >= at[1] + at[3]) break;
        }
        if (j < fill_count) continue;
        if (!bound++) target_bind(target_draw(target));
        /* The whole of a target without the scissor test: a tile GPU then does not read what was there. */
        if (target >= 0 && !at[0] && !at[1] && at[2] == wide[target].width && at[3] == wide[target].height) glDisable(GL_SCISSOR_TEST);
        else glEnable(GL_SCISSOR_TEST);
        glScissor(at[0], at[1], at[2], at[3]);
        glClearColor(fills[i].r, fills[i].g, fills[i].b, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glEnable(GL_SCISSOR_TEST);
}

/* The primitives gathered so far, in order, into the picture. */
static void flush_runs(void)
{
    size_t i;
    int origin_x = 0, origin_y = 0, kinds, bound, t;
    unsigned filled = 0; /* the targets that have the late fills, a bit each */
    const int was = part(PART_FILL);
    if (fill_count) fills_vram();
    part(PART_STATE);
    /* A host lookup made since the last flush (HdText_Hud, ...) may have
     * settled held work the last upload missed: its patch, before these
     * primitives draw, and before the transfer or the end of the replay
     * that flushes them reads the copy, even when they drew nothing (a
     * degenerate or oversized polygon looked up and dropped). upload_vram. */
    if (scale >= 2) SoftGpu_CopyPatches();
    if (!run_count || scale < 2) {
        vertex_count = 0;
        run_count = 0;
        models_flushed();
        scene_flushed();
        burn_count = 0;
        part(PART_FILL);
        for (t = -1; fill_count && t < WIDE_TARGETS; t++) fills_target(t, 0);
        if (fill_count) glDisable(GL_SCISSOR_TEST);
        fill_count = 0;
        part(was);
        return;
    }
    known_drawn();
    group_runs();
    flush_fetching = !join_runs() && fetch_join(); /* before kinds_mark, which takes the runs by index */
    for (i = 0; i < run_count && !pack_drawn; i++) pack_drawn = runs[i].pack > 0;
    stats.flushes++;
    sync_banks();
    sync_pack();
    if (hd_text || hd_hud || field_word || opponent_name) sync_glyphs();
    gl_ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    gl_UseProgram(program);
    gl_Uniform1i(u_op, 0);
    if (burn_count && u_burn_box >= 0) {
        gl_Uniform4fv(u_burn_box, 16, &burn_box[0][0]);
        gl_Uniform2fv(u_burn_par, 16, &burn_par[0][0]);
    }
    if (burn_count && flush_fetching && uf_burn_box >= 0) { /* the other program's own copy */
        gl_UseProgram(fetch_program);
        gl_Uniform4fv(uf_burn_box, 16, &burn_box[0][0]);
        gl_Uniform2fv(uf_burn_par, 16, &burn_par[0][0]);
        gl_UseProgram(program);
    }
    fetch_flushes += flush_fetching;
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_SRC_ALPHA);
    part(PART_VERTICES);
    models_upload();
    scene_bones_up(scene_marks, scene_mark_count, 0);
    kinds = kinds_mark(); /* before the vertices go up: it moves the lean ones' texels */
    bind_attributes();
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(vertex_count * sizeof(GlVertex)), vertices, GL_STREAM_DRAW);
    part(PART_DRAW);
    draws_queued = 1;
    stats.draws += (unsigned)run_count;
    stats.triangles += (unsigned)vertex_count / 3;
    for (i = 0; i < run_count; i++) {
        const Run *run = &runs[i];
        int tested;
        if (!run->join || (i && run->wide != runs[i - 1].wide)) join_done();
        if (i == 0 || run->wide != runs[i - 1].wide) {
            if (i) scene_unbound(runs[i - 1].wide);
            /* The picture, or a widescreen target: the whole picture's
             * coordinates, moved so the target's area lands on its texture. */
            if (run->wide < 0) {
                target_begin(-1);
                glViewport(0, 0, SOFT_GPU_WIDTH * scale, SOFT_GPU_HEIGHT * scale);
                origin_x = origin_y = 0;
            } else {
                target_begin(run->wide);
                origin_x = wide[run->wide].x1;
                origin_y = wide[run->wide].y1;
                glViewport(-origin_x * scale, -origin_y * scale, SOFT_GPU_WIDTH * scale, SOFT_GPU_HEIGHT * scale);
            }
            if (fill_count) fills_target(run->wide, 1);
            filled |= 1u << (run->wide + 1);
            scene_go_on(i, origin_x, origin_y);
            scene_bound(i, origin_x, origin_y);
        }
        if (flush_fetching) fetch_use(run->fetch); /* before the run's uniforms: they are its program's */
        if (run->join && join_in_use && !memcmp(run->clip, runs[i - 1].clip, sizeof(run->clip))) {
            join_draw(run);
            continue;
        }
        scissor_words(run->clip[0], run->clip[1], run->clip[2], run->clip[3], origin_x, origin_y);
        if (run->join) {
            join_draw(run);
            continue;
        }
        if (run->scene) {
            scene_run_draw(run);
            continue;
        }
        if (run->model) {
            model_run_draw(run);
            continue;
        }
        tested = scene_test(run);
        gl_Uniform4i(u_window, run->window[0] * 8, run->window[1] * 8, (run->window[2] & run->window[0]) * 8,
                    (run->window[3] & run->window[1]) * 8);
        bound = run->pack && bind_pack_entry(run->pack);
        if (!bound) {
            gl_Uniform4i(u_pack_entry, 0, 0, 0, 0);
            gl_Uniform4i(u_bank_sprite, 0, 0, 0, 0);
            gl_Uniform4i(u_bank_source, 0, 0, 0, 0);
        }
        if (!run->subtractive) {
            const int each = flush_fetching && run->fetch && samples && !fetch_ext && way_asked == WAY_SAMPLE;
            gl_Uniform1i(u_pass, 0);
            if (each) glEnable(GL_FETCH_PER_SAMPLE_ARM); /* EXT's always is */
            if (kinds) kinds_draw(i, bound);
            else glDrawArrays(GL_TRIANGLES, (GLint)run->first, (GLsizei)run->count);
            if (each) glDisable(GL_FETCH_PER_SAMPLE_ARM);
        } else {
            /* Its opaque texels, then its semi-transparent ones subtracted. */
            const int kind = kinds ? kind_of[run->first / 3] : DRAW_MAIN; /* DRAW_PASS, or that with depths: all of it (plain_whole) */
            if (kind != DRAW_MAIN) {
                plain_use(kind);
                gl_Uniform1i(up_pass_semi[kind - DRAW_PLAIN], 0);
                stats.plain += (unsigned)run->count / 3;
                stats.plain_subtracted += (unsigned)run->count / 3;
            } else {
                gl_Uniform1i(u_pass, 1);
            }
            glDrawArrays(GL_TRIANGLES, (GLint)run->first, (GLsizei)run->count);
            if (kind != DRAW_MAIN) gl_Uniform1i(up_pass_semi[kind - DRAW_PLAIN], 64);
            else gl_Uniform1i(u_pass, 2);
            gl_BlendEquation(GL_FUNC_REVERSE_SUBTRACT);
            glBlendFunc(GL_ONE, GL_ONE);
            glDrawArrays(GL_TRIANGLES, (GLint)run->first, (GLsizei)run->count);
            gl_BlendEquation(GL_FUNC_ADD);
            glBlendFunc(GL_ONE, GL_SRC_ALPHA);
            if (kind != DRAW_MAIN) gl_UseProgram(program);
        }
        if (tested) scene_tested(run);
    }
    join_done();
    scene_unbound(runs[run_count - 1].wide);
    for (t = -1; fill_count && t < WIDE_TARGETS; t++) {
        if (!(filled & 1u << (t + 1)) && !JOIN_FAULT(6)) fills_target(t, 0);
    }
    fill_count = 0;
    part(PART_STATE);
    fetch_use(0); /* `program` and its uniforms back */
    flush_fetching = 0;
    unbind_attributes();
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    vertex_count = 0;
    run_count = 0;
    models_flushed();
    scene_flushed();
    burn_count = 0;
    part(was);
}

/* A quad over picture pixels x,y,w,h drawn with the program's op 1 or 2
 * into a framebuffer whose pixel 0,0 is picture pixel origin_x, origin_y. */
static void copy_quad_into(GLuint fbo, int origin_x, int origin_y, int op, int x, int y, int w, int h)
{
    GlVertex quad[6];
    float x0 = (float)x, y0 = (float)y, x1 = (float)(x + w), y1 = (float)(y + h);
    memset(quad, 0, sizeof(quad));
    quad[0].x = x0; quad[0].y = y0;
    quad[1].x = x1; quad[1].y = y0;
    quad[2].x = x1; quad[2].y = y1;
    quad[3].x = x0; quad[3].y = y0;
    quad[4].x = x1; quad[4].y = y1;
    quad[5].x = x0; quad[5].y = y1;
    target_bind(fbo);
    glViewport(-origin_x, -origin_y, SOFT_GPU_WIDTH * scale, SOFT_GPU_HEIGHT * scale);
    gl_UseProgram(program);
    gl_Uniform1i(u_op, op);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    bind_attributes();
    gl_BufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    draws_queued = 1;
    stats.quads++;
    stats.quad_px += (double)w * h * (samples ? samples : 1);
    unbind_attributes();
}

/* The same into the picture. */
static void copy_quad(int op, int x, int y, int w, int h)
{
    copy_quad_into(picture_draw(), 0, 0, op, x, y, w, h);
}

/* Words x,y,w,h of VRAM into the picture (VRAM's texture already holds them). */
static void picture_from_words(int x, int y, int w, int h)
{
    gl_ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    copy_quad(1, x * scale, y * scale, w * scale, h * scale);
}

static void clip_rect(int *x, int *y, int *w, int *h)
{
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > SOFT_GPU_WIDTH) *w = SOFT_GPU_WIDTH - *x;
    if (*y + *h > SOFT_GPU_HEIGHT) *h = SOFT_GPU_HEIGHT - *y;
}

/* The part of a load the picture has room for (an upload past the edge wraps
 * on the console; here it is cut). 0 when none of it is left. */
static int load_clip(int *x, int *y, int *w, int *h)
{
    *x &= SOFT_GPU_WIDTH - 1;
    *y &= SOFT_GPU_HEIGHT - 1;
    clip_rect(x, y, w, h);
    return *w > 0 && *h > 0;
}

/* Its words into VRAM's texture; w is the row length of pixels. */
static void load_upload(int x, int y, int w, int cw, int ch, const uint16_t *pixels)
{
    capture_touch(x, y, cw, ch);
    texture_written();
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, w);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, cw, ch, GL_RED_INTEGER, GL_UNSIGNED_SHORT, pixels);
    mirror_put(x, y, cw, ch, w, pixels);
    blank_written(x, y, cw, ch);
    known_written(x, y, cw, ch);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

/* Its words from VRAM's texture into the picture and the widescreen targets. */
static void load_copy(int x, int y, int cw, int ch)
{
    picture_from_words(x, y, cw, ch);
    wide_mirror(x, y, cw, ch, 0, 0, 0, 0);
}

static void apply_load(int x, int y, int w, int h, const uint16_t *pixels)
{
    int cw = w, ch = h;
    flush_runs();
    if (scale < 2) return;
    part(PART_LOAD);
    if (!load_clip(&x, &y, &cw, &ch)) return;
    load_upload(x, y, w, cw, ch, pixels);
    load_copy(x, y, cw, ch);
}

/* The words one OP_LOAD takes in a record. */
static size_t load_words(const uint32_t *op)
{
    return 5 + ((size_t)op[3] * op[4] + 1) / 2;
}

/* A run of loads in a record, from the one at taken[at] (a 3D battle sends
 * some 235 of them, its models and palettes, as it starts, up to 68 in one
 * replay): every upload into VRAM's texture first, then each one's copy into
 * the picture, in the record's order. One at a time, each upload changed the
 * texture the copy queued just before it still reads. Measured on a Samsung
 * A22 (Mali, OpenGL ES): the worst frame at the start of a battle was 106 to
 * 153 ms at 2x and 102 to 172 ms at 4x (three runs of two battles each), and
 * in two passes 38 to 43 ms at 2x and 58 to 69 ms at 4x. With timers around
 * the uploads (one run at 2x) an upload took 1.5 to 2 ms there, and 0.3 ms in
 * two passes; a desktop GPU takes 8 us. The likely cause is the driver
 * waiting for the queued copy, or copying the texture; it was not looked at.
 * The picture is the same: a copy reads only its own word of VRAM's texture
 * (nothing around it), so where two loads overlap the later one's words are in
 * the picture either way, and each copy and its widescreen mirror still follow
 * the one before it. Returns the words the run takes: it ends at a record that
 * is not a load, or a load cut short by the end of the record, which the caller
 * stops on as it always did. */
static size_t apply_loads(const uint32_t *taken, size_t at, size_t count)
{
    size_t end = at, k;
    flush_runs();
    while (end + 5 <= count && taken[end] == OP_LOAD && end + load_words(taken + end) <= count)
        end += load_words(taken + end);
    if (scale < 2) return end - at;
    part(PART_LOAD);
    for (k = at; k < end; k += load_words(taken + k)) {
        const uint32_t *op = taken + k;
        int x = (int)op[1], y = (int)op[2], cw = (int)op[3], ch = (int)op[4];
        if (load_clip(&x, &y, &cw, &ch)) load_upload(x, y, (int)op[3], cw, ch, (const uint16_t *)(op + 5));
    }
    for (k = at; k < end; k += load_words(taken + k)) {
        const uint32_t *op = taken + k;
        int x = (int)op[1], y = (int)op[2], cw = (int)op[3], ch = (int)op[4];
        if (load_clip(&x, &y, &cw, &ch)) load_copy(x, y, cw, ch);
    }
    return end - at;
}

static void apply_fill(int x, int y, int w, int h, uint32_t rgb24)
{
    /* The color VRAM gets: 15 bits, expanded as the picture expands them. */
    uint32_t r = (rgb24 >> 3) & 0x1f, g = (rgb24 >> 11) & 0x1f, b = (rgb24 >> 19) & 0x1f;
    uint16_t word = (uint16_t)(r | (g << 5) | (b << 10));
    const int late = fills_late && es && scale >= 2;
    if (!late || run_count || fill_count == FILLS_MOST) flush_runs();
    else SoftGpu_CopyPatches(); /* before the fill, as a flush has them */
    if (scale < 2) return;
    part(PART_FILL);
    x &= SOFT_GPU_WIDTH - 1;
    y &= SOFT_GPU_HEIGHT - 1;
    clip_rect(&x, &y, &w, &h);
    if (w <= 0 || h <= 0) return;
    capture_touch(x, y, w, h);
    known_written(x, y, w, h);
    if (late) {
        fills[fill_count].x = x;
        fills[fill_count].y = y;
        fills[fill_count].w = w;
        fills[fill_count].h = h;
        fills[fill_count].word = word;
        fills[fill_count].r = (float)((r << 3) | (r >> 2)) / 255.0f;
        fills[fill_count].g = (float)((g << 3) | (g >> 2)) / 255.0f;
        fills[fill_count++].b = (float)((b << 3) | (b >> 2)) / 255.0f;
        return;
    }
    vram_fill(x, y, w, h, word);
    target_bind(picture_draw());
    glEnable(GL_SCISSOR_TEST);
    glScissor(x * scale, y * scale, w * scale, h * scale);
    glClearColor((float)((r << 3) | (r >> 2)) / 255.0f, (float)((g << 3) | (g >> 2)) / 255.0f,
                 (float)((b << 3) | (b >> 2)) / 255.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    wide_mirror(x, y, w, h, 1, (float)((r << 3) | (r >> 2)) / 255.0f, (float)((g << 3) | (g >> 2)) / 255.0f,
                (float)((b << 3) | (b >> 2)) / 255.0f);
}

/* Through the scratch copies, as a texture cannot be copied onto itself. */
static void apply_move(int sx, int sy, int dx, int dy, int w, int h)
{
    int sw = w, sh = h, dw = w, dh = h;
    sx &= SOFT_GPU_WIDTH - 1;
    sy &= SOFT_GPU_HEIGHT - 1;
    dx &= SOFT_GPU_WIDTH - 1;
    dy &= SOFT_GPU_HEIGHT - 1;
    /* Onto itself (the game does so every frame): VRAM, the picture and the
     * widescreen targets are as they were, so what was gathered waits for a
     * reason to be drawn, and a late fill for what is drawn over it; and
     * resolving the anti-aliased picture for it would hold the CPU until the
     * GPU caught up. */
    if (sx == dx && sy == dy) return;
    clip_rect(&sx, &sy, &sw, &sh);
    clip_rect(&dx, &dy, &dw, &dh);
    w = sw < dw ? sw : dw;
    h = sh < dh ? sh : dh;
    if (scale >= 2 && w > 0 && h > 0 && known_move_count &&
        !(capture_rect[2] && rects_meet(dx, dy, w, h, capture_rect[0], capture_rect[1], capture_rect[2], capture_rect[3]))) { /* it ends that */
        SoftGpu_CopyPatches(); /* as a flush has them: one may write there */
        known_drawn();
        if (move_known(sx, sy, dx, dy, w, h)) {
            stats.moves_left++;
            return;
        }
    }
    flush_runs();
    if (scale < 2) return;
    part(PART_MOVE);
    if (w <= 0 || h <= 0) return;
    capture_touch(dx, dy, w, h);
    texture_written();
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, vram_fbo);
    glBindTexture(GL_TEXTURE_2D, vram_scratch);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, sx, sy, w, h);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, vram_scratch_fbo);
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, dx, dy, 0, 0, w, h);
    mirror_move(sx, sy, dx, dy, w, h);
    blank_written(dx, dy, w, h);
    picture_resolve(sx, sy, w, h);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, picture_fbo);
    glBindTexture(GL_TEXTURE_2D, picture_scratch);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, sx * scale, sy * scale, w * scale, h * scale);
    stats.copies++;
    stats.copy_px += (double)w * h * scale * scale;
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, vram_texture); /* unit 0 samples VRAM again */
    gl_UseProgram(program);
    gl_Uniform2i(u_copy_offset, dx * scale, dy * scale);
    copy_quad(2, dx * scale, dy * scale, w * scale, h * scale);
    wide_mirror(dx, dy, w, h, 0, 0, 0, 0);
    move_made(sx, sy, dx, dy, w, h);
}

static void capture_uniform(void)
{
    gl_UseProgram(program);
    gl_Uniform4i(u_capture, capture_rect[0], capture_rect[1], capture_rect[2], capture_rect[3]);
}

/* A load, copy or fill reaching the capture's rect ends it (the runs drawn
 * before it are flushed already). */
static void capture_touch(int x, int y, int w, int h)
{
    if (!capture_rect[2] || x >= capture_rect[0] + capture_rect[2] || x + w <= capture_rect[0] ||
        y >= capture_rect[1] + capture_rect[3] || y + h <= capture_rect[1]) {
        return;
    }
    capture_rect[2] = capture_rect[3] = 0;
    if (program) capture_uniform();
}

/* The scaled picture at sx,sy into the capture texture, for the texels the
 * game has just loaded at dx,dy (SoftGpu_Capture). */
static void apply_capture(int sx, int sy, int dx, int dy, int w, int h)
{
    int sw = w, sh = h, dw = w, dh = h;
    flush_runs();
    if (scale < 2) return;
    sx &= SOFT_GPU_WIDTH - 1;
    sy &= SOFT_GPU_HEIGHT - 1;
    dx &= SOFT_GPU_WIDTH - 1;
    dy &= SOFT_GPU_HEIGHT - 1;
    clip_rect(&sx, &sy, &sw, &sh);
    clip_rect(&dx, &dy, &dw, &dh);
    w = sw < dw ? sw : dw;
    h = sh < dh ? sh : dh;
    if (w <= 0 || h <= 0) return;
    if (!capture_texture || capture_w != w * scale || capture_h != h * scale) {
        if (capture_texture) glDeleteTextures(1, &capture_texture);
        capture_texture = make_texture(GL_RGBA8, w * scale, h * scale, GL_RGBA, GL_UNSIGNED_BYTE);
        capture_w = w * scale;
        capture_h = h * scale;
    }
    texture_written();
    picture_resolve(sx, sy, w, h);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, picture_fbo);
    gl_ActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_2D, capture_texture);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, sx * scale, sy * scale, w * scale, h * scale);
    stats.copies++;
    stats.copy_px += (double)w * h * scale * scale;
    gl_ActiveTexture(GL_TEXTURE0);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, vram_texture); /* unit 0 samples VRAM again */
    capture_rect[0] = dx;
    capture_rect[1] = dy;
    capture_rect[2] = w;
    capture_rect[3] = h;
    capture_uniform();
}

/* MEMORIES_GL_VRAM_CHECK=1, in a game with test hooks: the texture read back wherever it is not uploaded, and compared. */
static void vram_checked(const uint16_t *words)
{
#ifdef MEMORIES_TEST_HOOKS
    static int asked = -1;
    static unsigned looked, wrong;
    static GLuint got[SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT * 4];
    size_t i, differ = 0, first = 0;
    if (asked < 0) asked = getenv("MEMORIES_GL_VRAM_CHECK") != NULL;
    if (!asked) return;
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, vram_fbo);
    glReadPixels(0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, GL_RGBA_INTEGER, GL_UNSIGNED_INT, got);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    for (i = 0; i < (size_t)SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT; i++) {
        if (got[i * 4] != words[i] && !differ++) first = i;
    }
    wrong += differ != 0;
    if (differ) fprintf(stderr, "memories-pc: VRAM check: %u words of the texture are not VRAM's, first at %u,%u\n", (unsigned)differ, (unsigned)(first % SOFT_GPU_WIDTH), (unsigned)(first / SOFT_GPU_WIDTH));
    if (++looked % 120 == 0) fprintf(stderr, "memories-pc: VRAM check: %u replays without an upload, %u wrong\n", looked, wrong);
#else
    (void)words;
#endif
}

/* VRAM as the software GPU has it, whole, into its texture. Not settled
 * (soft_gpu.h, SoftGpu_VramRaw): the replay draws the drawing areas'
 * picture itself, and settling here would raster both areas at every
 * replay. So the copy misses what the deferred raster holds now, and
 * SoftGpu_CopyTaken notes which: when such an area is settled, its words as
 * they would have been now come back as a patch, which the next replay
 * applies before anything in its record reads the copy (apply_patch). The
 * tick is held off from the read to the note: a settle in between would
 * leave the area half old here and no patch for it. A resync settles
 * first.
 *
 * `whole` 0: the replay's end, where the texture mostly has these words
 * already, from the record's own loads, moves and fills: then only the note is
 * taken. Not where VRAM has more than the record gave it (SoftGpu_CopyApart),
 * nor when a tick has recorded something since this replay's record was taken:
 * VRAM has it, and the texture not yet. The upload gives it that, and the next
 * replay makes the same record again on top, in which a move may find words
 * that were written after it: so that one uploads too (`again`). A phone's driver pays for the upload
 * more than the megabyte: the frame just drawn still reads the texture, so it
 * makes another. */
static void upload_vram(int whole)
{
    static int again;
    sigset_t previous;
    tick_off(&previous);
    if (!whole && !again && vram_steady && !arena_used && !SoftGpu_CopyApart()) {
        vram_checked(SoftGpu_VramRaw());
        mirror_keep(SoftGpu_VramRaw());
        SoftGpu_CopyTaken(&recorder);
        tick_on(&previous);
        return;
    }
    again = arena_used != 0;
    texture_written();
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, GL_RED_INTEGER, GL_UNSIGNED_SHORT,
                    SoftGpu_VramRaw());
    mirror_take(SoftGpu_VramRaw());
    SoftGpu_CopyTaken(&recorder);
    tick_on(&previous);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    blank_count = known_move_count = 0;
    stats.vram_uploads++;
}

/* A patch (soft_gpu.h, SoftGpu_CopyPatches): words x,y,w,h of VRAM's
 * texture as the last upload_vram should have taken them, had the deferred
 * raster not held them back. Only VRAM's texture: the picture was drawn from
 * the primitives as they came. Without a picture (a lost context, before the
 * first resync) there is no copy: the resync to come makes it whole. */
static void apply_patch(int x, int y, int w, int h, const uint16_t *words)
{
    if (scale < 2 || !vram_texture) return;
    texture_written();
    gl_ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, w);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RED_INTEGER, GL_UNSIGNED_SHORT, words);
    mirror_put(x, y, w, h, w, words);
    blank_written(x, y, w, h);
    known_written(x, y, w, h);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    stats.patches++;
}

static int resynced; /* in this replay */

/* The state words, then VRAM whole into its texture and the picture. At a
 * scale of 1 there is no picture: the state words still count. */
static void resync(int wanted, const uint32_t words[6])
{
    SoftGpu_Settle(0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT); /* read whole, as it is now */
    vertex_count = 0;
    run_count = 0;
    fill_count = 0;
    models_flushed();
    capture_rect[2] = capture_rect[3] = 0; /* VRAM may be anything now */
    if (program) capture_uniform();
    if (wanted < 2) {
        wide_free();
        scale = 0;
        gp0(words, 6);
        return;
    }
    /* The targets are drawn again from the next primitive on (the picture
     * alone is rebuilt from VRAM): their sides are black until then. */
    wide_free();
    if (!make_picture(wanted)) return;
    gl_Uniform1i(u_scale, scale);
    gl_Uniform2f(u_picture_size, (float)(SOFT_GPU_WIDTH * scale), (float)(SOFT_GPU_HEIGHT * scale));
    gp0(words, 6);
    upload_vram(1);
    resynced = 1;
    picture_from_words(0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT);
}

/* The anti-aliasing wanted (0, 2, 4 or 8 samples, as the driver allows):
 * made or dropped between replays. The picture carries on from its texture;
 * the widescreen targets are made again from the next primitive. */
static int samples_asked = -1, samples_clamped_to = -1;

static void set_samples(int wanted)
{
    GLint most = 0;
    int given;
    wanted = wanted >= 8 ? 8 : wanted >= 4 ? 4 : wanted >= 2 ? 2 : 0;
    if (wanted == samples_asked && scale == samples_scale) return; /* as last time: made, or not to be had */
    samples_asked = wanted;
    samples_scale = scale;
    glGetIntegerv(GL_MAX_SAMPLES, &most);
    if (es && most > 4) most = 4; /* what every ES 3 GPU has, and a phone's tile GPU does cheaply */
    given = wanted;
    while (given > most) given /= 2;
    if (given < 2) given = 0;
    if (given != wanted && given != samples_clamped_to) {
        fprintf(stderr, "memories-pc: OpenGL picture: %dx anti-aliasing asked, the driver gives %dx\n", wanted, given);
        samples_clamped_to = given;
    }
    wide_free();
    picture_resolve_all(); /* the picture carries on from its texture */
    free_multisampled(&picture_ms_fbo, &picture_ms_buffer);
    samples = samples_given = given;
    plain_smoothed(given != 0); /* made anew as something needs them */
    scene_lapsed = 0; /* the player chose another: what had no room may have it now */
    scene_lapse();
    if (!samples || scale < 2) return;
    picture_ms_fbo = make_multisampled_fitting(picture_texture, SOFT_GPU_WIDTH * scale, SOFT_GPU_HEIGHT * scale, &picture_ms_buffer);
    if (!picture_ms_fbo) {
        samples_lost(); /* no room: drawn without, until the setting or the scale changes */
        return;
    }
    if (!picture_ms_buffer) return; /* drawn into the texture, which has the picture */
    /* What the picture shows now, drawn in. */
    gl_ActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, picture_texture);
    gl_ActiveTexture(GL_TEXTURE0);
    gl_UseProgram(program);
    gl_Uniform2i(u_copy_offset, 0, 0);
    copy_quad(2, 0, 0, SOFT_GPU_WIDTH * scale, SOFT_GPU_HEIGHT * scale);
    gl_ActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, picture_scratch);
    gl_ActiveTexture(GL_TEXTURE0);
}

#ifdef MEMORIES_TEST_HOOKS
#include "gl_join_fuzz.inc"

/* MEMORIES_GL_PICTURE_HASHES=1: the whole picture's hash after each replay, in the log. VRAM is not looked at: that would settle what is held, and
 * what is settled goes up to the texture. */
static void picture_hashed(void)
{
    static int asked = -1;
    static unsigned number;
    static uint32_t *got;
    unsigned long long hash = 1469598103934665603ull;
    const size_t size = (size_t)(SOFT_GPU_WIDTH * scale) * (size_t)(SOFT_GPU_HEIGHT * scale);
    size_t i;
    if (asked < 0) asked = getenv("MEMORIES_GL_PICTURE_HASHES") != NULL;
    if (!asked || scale < 2 || !(got = realloc(got, size * 4))) return;
    picture_resolve_all();
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, picture_fbo);
    glReadPixels(0, 0, SOFT_GPU_WIDTH * scale, SOFT_GPU_HEIGHT * scale, GL_RGBA, GL_UNSIGNED_BYTE, got);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    for (i = 0; i < size; i++) hash = (hash ^ got[i]) * 1099511628211ull;
    fprintf(stderr, "memories-pc: picture %u: %016llx\n", number++, hash);
}
#endif

int GlPicture_Replay(void)
{
    static uint32_t *taken;
    sigset_t previous;
    size_t count, at;
    int overflow, wanted_resync;
    unsigned long long cpu = 0;
    struct timespec t0;
    if (!on) return 0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    parts.on = Log_Enabled(LOG_FRAMES);
    parts.now = PART_START;
    if (parts.on) {
        parts.since = (unsigned long long)t0.tv_sec * 1000000000ull + (unsigned long long)t0.tv_nsec;
        cpu = thread_ns();
    }
    /* Take the record: what a tick appends from now on is the next one's. */
    tick_off(&previous);
    count = arena_used;
    if (count > ARENA_WORDS) count = ARENA_WORDS;
    overflow = arena_overflow;
    wanted_resync = want_resync;
    if (!taken) taken = malloc(ARENA_WORDS * sizeof(uint32_t));
    if (taken) { /* the other arena for what comes, this one to read */
        uint32_t *full = arena;
        arena = taken;
        taken = full;
    }
    arena_used = 0;
    arena_overflow = 0;
    want_resync = 0;
    tick_on(&previous);
    if (!taken) return 0;
    if (!count && !overflow && !wanted_resync && scale < 2) return 0; /* 1x: nothing recorded, nothing to draw */
    if (vertex_array) glBindVertexArray_(vertex_array);
    gl_ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    gl_ActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, picture_scratch);
    gl_ActiveTexture(GL_TEXTURE0);
    {
        /* Texture xBR turned on or off: the program with its code, or
         * without (TEXTURE_XBR_SOURCE). Tried once a change: a program that
         * does not link leaves the one there was. */
        static int xbr_asked = -1;
        int xbr = Settings_Get(SET_XBR) != 0;
        if (xbr != xbr_asked && (xbr_asked = xbr) != program_xbr) {
            GLuint old = program;
            if (make_program(xbr)) {
                gl_DeleteProgram(old);
                gl_UseProgram(program);
                if (scale >= 2) {
                    gl_Uniform1i(u_scale, scale);
                    gl_Uniform2f(u_picture_size, (float)(SOFT_GPU_WIDTH * scale), (float)(SOFT_GPU_HEIGHT * scale));
                }
            }
        }
    }
    gl_UseProgram(program);
    gl_Uniform1i(u_vram, 0);
    gl_Uniform1i(u_scratch, 1);
    gl_Uniform1i(u_banks, 2);
    gl_Uniform1i(u_entry_map, 3);
    gl_Uniform1i(u_place_map, 4);
    gl_Uniform1i(u_pack, 5);
    gl_Uniform1i(u_glyphs, 6);
    gl_Uniform1i(u_captured, 7);
    gl_ActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_2D, capture_texture);
    gl_ActiveTexture(GL_TEXTURE0);
    capture_uniform();
    gl_Uniform1i(u_tex_xbr, tex_xbr_now = Settings_Get(SET_XBR));
    hd_text = HdText_Enabled();
    hd_fast = fast_wanted();
    set_samples(Settings_Get(SET_MSAA));
    hd_hud = HdText_HudEnabled();
    field_word = HdText_FieldWordEnabled();
    opponent_name = HdText_NameEnabled();
    /* How far past a primitive's texels texture xBR reads VRAM's texture
     * (texture_xbr): its centre texel `e` is not clamped to `bounds`, and the
     * neighbours only to the span of bounds and e, so the reach is how far e
     * leaves bounds. Without anti-aliasing a fragment's centre lies in the
     * primitive, so its coordinates lie within the vertices' (bounds, give
     * or take the console's left-out last texel); `back` moves them on by
     * less than 2 (1 - 1 / scale, twice at most) and the 1/256 does not take
     * floor() further: e is at most one texel past the last u and v, never
     * before the first. With anti-aliasing the centre of a pixel a sample of
     * it covers can lie outside the primitive and the corner step goes half
     * a pixel more, both as many texels as a pixel spans, without bound:
     * anywhere in the page, which texel_word wraps. The software GPU settles
     * that much past what it settles of each primitive (soft_gpu.h). Before
     * the patches: a change settles what was held under the old reach. */
    SoftGpu_SetCopyReach(!Settings_Get(SET_XBR) ? 0 : samples ? SOFT_GPU_REACH_PAGE : 1);
    /* What the last upload missed of the deferred raster's held work and has
     * been settled since, into VRAM's texture before anything here reads it
     * (upload_vram). */
    SoftGpu_CopyPatches();
    resynced = 0;
    if (overflow || wanted_resync) {
        /* Too much for the arena: from VRAM as it is now, with the state
         * as it is now; the record is superseded. */
        uint32_t words[6];
        SoftGpu_StateWords(words);
        resync(SoftGpu_Scale(), words);
        count = 0;
    }
#ifdef MEMORIES_TEST_HOOKS
    join_fuzz();
#endif
    part(PART_READ);
    batch_precise_count = batch_edge_count = 0; /* a list left from a record cut short */
    positions = Settings_Get(SET_PGXP) >= 2;
    for (at = 0; at + 1 < count;) {
        const uint32_t *op = taken + at;
        size_t used = 1;
        part(PART_READ);
        switch (op[0]) {
        case OP_PRECISE:
            used = 2 + (size_t)op[1] * PGXP_WORDS;
            if (at + used > count) { at = count; break; }
            batch_precise = (const PgxpVertex *)(op + 2);
            batch_precise_count = op[1];
            batch_precise_next = 0;
            break;
        case OP_EDGES:
            used = 2 + (size_t)op[1] * EDGE_WORDS;
            if (at + used > count) { at = count; break; }
            batch_edges = (const PgxpEdge *)(op + 2);
            batch_edge_count = positions ? op[1] : 0;
            break;
        case OP_GP0:
            used = 2 + op[1];
            if (at + used > count) { at = count; break; }
            batch_words = op + 2;
            scene_batch(1);
            gp0(op + 2, op[1]);
            scene_batch(0);
            batch_words = NULL;
            batch_precise_count = batch_edge_count = 0;
            if (scale < 2) vertex_count = run_count = 0; /* the state words still count */
            break;
        case OP_LOAD:
            used = load_words(op);
            if (at + used > count) { at = count; break; }
            used = apply_loads(taken, at, count); /* this one and the loads right after it */
            break;
        case OP_MOVE:
            used = 7;
            apply_move((int)op[1], (int)op[2], (int)op[3], (int)op[4], (int)op[5], (int)op[6]);
            break;
        case OP_FILL:
            used = 6;
            apply_fill((int)op[1], (int)op[2], (int)op[3], (int)op[4], op[5]);
            break;
        case OP_CAPTURE:
            used = 7;
            apply_capture((int)op[1], (int)op[2], (int)op[3], (int)op[4], (int)op[5], (int)op[6]);
            break;
        case OP_RESYNC:
            used = 8;
            flush_runs();
            resync((int)op[1], op + 2);
            break;
        default:
            at = count; /* not a record: stop */
            continue;
        }
        if (op[0] != OP_PRECISE && op[0] != OP_EDGES) batch_precise_count = batch_edge_count = 0; /* only for the batch right after them */
        at += used;
    }
    if (scale >= 2) {
        int t;
        flush_runs();
        part(PART_VRAM);
        upload_vram(resynced); /* what follows a resync in the record was in VRAM as it was read: it may not come out as VRAM */
        part(PART_END);
        /* Resolved where they are read (picture_unresolved). */
        if (picture_ms_fbo) picture_unresolved = 1;
        for (t = 0; t < WIDE_TARGETS; t++) {
            if (wide[t].ms_fbo) wide[t].unresolved = 1;
        }
    }
    part(PART_END);
    /* Whether the next frames' models can be markers; those of this record are drawn. Made with the first picture, model or
     * none: a phone links the programs for a second, once after each install, and that is not to come in the middle of a duel. */
    GpuModel_SetPicture(scale >= 2 && Settings_Get(SET_GPU_MODELS) && models_ready_between());
    GpuModel_Replayed();
    models_sweep();
    scene_replayed();
#ifdef MEMORIES_TEST_HOOKS
    picture_hashed();
#endif
    if (!SoftGpu_Widescreen() && wide[0].fbo + wide[1].fbo + wide[2].fbo + wide[3].fbo) wide_free();
    /* Release the game program and targets before the window draws its quad.
     * The buffer too: SDL's OpenGL ES renderer draws from its own memory, and
     * with one bound its pointers would be taken as places in that buffer. The
     * models' trial leaves one after the last flush (model_kept). */
    gl_UseProgram(0);
    gl_BindBuffer(GL_ARRAY_BUFFER, 0);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl_ActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    gl_ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    if (vertex_array) glBindVertexArray_(0);
    part(PART_START); /* counts the end's */
    if (parts.on) {
        parts.cpu += thread_ns() - cpu;
        parts.replays++;
    }
    {
        static unsigned replays, total_us;
        struct timespec t1;
        clock_gettime(CLOCK_MONOTONIC, &t1);
        total_us += (unsigned)((t1.tv_sec - t0.tv_sec) * 1000000 + (t1.tv_nsec - t0.tv_nsec) / 1000);
        if (++replays == 120) {
            if (fetch_program) LOG(LOG_FRAMES, "OpenGL picture: %u flushes drawn with framebuffer fetch", fetch_flushes);
            fetch_flushes = 0;
            LOG(LOG_FRAMES, "OpenGL picture: %u us per replay at %dx", total_us / 120, scale);
            LOG(LOG_FRAMES,
                "OpenGL picture per replay at %dx, %dx MSAA: %.1f resolves (%.1f Msamples), %.1f blits (%.1f Mpx), "
                "%.1f copies (%.1f Mpx), %.1f copy quads (%.1f Msamples), %.1f draw calls, "
                "%.1f triangles, %.1f of them plain (%.1f with depths, %.1f subtractive, %.1f in framebuffer fetch's runs)",
                scale, samples, stats.resolves / 120.0, stats.resolve_px / 120e6, stats.blits / 120.0,
                stats.blit_px / 120e6, stats.copies / 120.0, stats.copy_px / 120e6, stats.quads / 120.0,
                stats.quad_px / 120e6, stats.draws / 120.0, stats.triangles / 120.0, stats.plain / 120.0, stats.deep / 120.0,
                stats.plain_subtracted / 120.0, stats.plain_fetched / 120.0);
            if (stats.join_draws) {
                LOG(LOG_FRAMES, "OpenGL picture: subtractive triangles put together per replay: %.1f (%.1f with opaque texels), with what lies between in %.1f draws",
                    stats.join_triangles / 120.0, stats.join_opaque / 120.0, stats.join_draws / 120.0);
            }
            if (es && samples) {
                LOG(LOG_FRAMES, "OpenGL picture's anti-aliasing per replay, in %s: %.2f passes; a list half drawn gone on with %.2f times, %.2f of them in another pass",
                    picture_ms_fbo && !picture_ms_buffer ? "the tiles" : "renderbuffers", stats.passes / 120.0,
                    stats.halves / 120.0, stats.parted / 120.0);
            }
            /* VRAM is 1024 x 512 16-bit words; the maps 16 and 32 bits a word. */
            LOG(LOG_FRAMES,
                "OpenGL picture uploads per replay: VRAM %.2f MB, texture pack maps %.2f MB (%u in 120), "
                "%u deferred raster patches in 120; texture banks compared %.3f MB, uploaded %.3f MB, in %.1f flushes",
                stats.vram_uploads * (SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT * 2.0) / 120e6,
                stats.map_uploads * (SOFT_GPU_WIDTH * SOFT_GPU_HEIGHT * 6.0) / 120e6, stats.map_uploads,
                stats.patches, stats.bank_compared / 120e6, stats.bank_uploaded / 120e6, stats.flushes / 120.0);
            models_log();
            scene_log();
            if (parts.on) {
                char line[320];
                int i, at_line = 0;
                for (i = 0; i < PARTS; i++) at_line += snprintf(line + at_line, sizeof(line) - (size_t)at_line, "%s%s %u", i ? ", " : "", part_names[i], (unsigned)(parts.ns[i] / 1000 / parts.replays));
                LOG(LOG_FRAMES, "OpenGL picture's parts, us per replay: %s; %u of the thread's own time; VRAM uploaded %u times in 120, %u fills made in its texture, %u left out; %u moves left out",
                    line, (unsigned)(parts.cpu / 1000 / parts.replays), stats.vram_uploads, stats.vram_fills, stats.vram_fills_left, stats.moves_left);
                memset(parts.ns, 0, sizeof(parts.ns));
                parts.cpu = 0;
                parts.replays = 0;
            }
            memset(&stats, 0, sizeof(stats));
            replays = total_us = 0;
        }
    }
    return scale >= 2;
}

unsigned GlPicture_Texture(int *picture_w, int *picture_h)
{
    if (picture_w) *picture_w = SOFT_GPU_WIDTH * scale;
    if (picture_h) *picture_h = SOFT_GPU_HEIGHT * scale;
    if (scale < 2) return 0;
    picture_resolve_all();
    return picture_texture;
}

/* The shown area in a texture of its own (see gl_picture.h). */
static GLuint shown_texture, shown_fbo;
static int shown_w, shown_h;

unsigned GlPicture_ShownTexture(int x, int y, int w, int h)
{
    /* An area past the picture's edge would leave the blit's clipped rows
     * stale; the caller then samples the whole picture, as before. */
    if (scale < 2 || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > SOFT_GPU_WIDTH * scale ||
        y + h > SOFT_GPU_HEIGHT * scale) {
        return 0;
    }
    if (w != shown_w || h != shown_h) {
        if (shown_fbo) gl_DeleteFramebuffers(1, &shown_fbo);
        if (shown_texture) glDeleteTextures(1, &shown_texture);
        shown_texture = make_texture(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE);
        shown_fbo = make_framebuffer(shown_texture);
        shown_w = shown_fbo ? w : 0;
        shown_h = shown_fbo ? h : 0;
        if (!shown_fbo) return 0;
    }
    picture_resolve_pixels(x, y, w, h);
    glDisable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, picture_fbo);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, shown_fbo);
    gl_BlitFramebuffer(x, y, x + w, y + h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    stats.blits++;
    stats.blit_px += (double)w * h;
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    return shown_texture;
}

int GlPicture_Scale(void) { return on ? scale : 0; }

int GlPicture_SamplesWay(void)
{
    if (!on || !tile_msaa || (samples_given && !samples && scale >= 2)) return -1;
    return samples && picture_ms_fbo && scale >= 2;
}

/* A target's multisampled picture into its texture, before it is read. */
static void wide_resolve(GlWide *wt)
{
    if (wt->ms_fbo && wt->unresolved) resolve(wt->ms_fbo, wt->ms_buffer, wt->fbo, 0, 0, wt->width, wt->height);
    wt->unresolved = 0;
}

static GlWide *wide_for(int x, int y, int w, int h)
{
    int t;
    if (!on || scale < 2) return NULL;
    for (t = 0; t < WIDE_TARGETS; t++) {
        GlWide *wt = &wide[t];
        if (wt->fbo && wt->x1 == x && wt->y1 == y && wt->x2 - wt->x1 + 1 == w && wt->y2 - wt->y1 + 1 >= h) return wt;
    }
    return NULL;
}

unsigned GlPicture_WideTexture(int x, int y, int w, int h, int *picture_w, int *picture_h)
{
    GlWide *wt = wide_for(x, y, w, h);
    if (!wt) return 0;
    if (!wt->drawn) { /* nothing drew them since: stale (SoftGpu_WideFrame) */
        wide_sides(wt, y, h, 0, 0, 0);
        wt->unresolved = 1;
    }
    wide_resolve(wt);
    wt->drawn = 0;
    *picture_w = wt->width;
    *picture_h = wt->height;
    return wt->texture;
}

int GlPicture_ReadWide(int x, int y, int w, int h, int wide_w, int want_scale, uint32_t *out)
{
    GlWide *wt = wide_for(x, y, w, h);
    int i, j, width, height;
    uint8_t *rgba;
    if (!wt || scale != want_scale || wt->width != wide_w * scale) return 0;
    width = wt->width;
    height = h * scale;
    rgba = malloc((size_t)width * (size_t)height * 4);
    if (!rgba) return 0;
    wide_resolve(wt);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, wt->fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, (y - wt->y1) * scale, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    for (j = 0; j < height; j++) {
        for (i = 0; i < width; i++) {
            const uint8_t *p = rgba + ((size_t)j * width + i) * 4;
            out[(size_t)j * width + i] = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        }
    }
    free(rgba);
    return 1;
}

int GlPicture_ModelsRefused(void) { return models_refused; }
int GlPicture_Behind(void) { return on && (arena_used > ARENA_WORDS / 2 || GpuModel_Behind()); }

int GlPicture_Read(int x, int y, int w, int h, uint32_t *out)
{
    int i, j;
    uint8_t *rgba;
    if (!on || scale < 2 || w <= 0 || h <= 0) return 0;
    rgba = malloc((size_t)w * (size_t)h * 4);
    if (!rgba) return 0;
    picture_resolve_pixels(x, y, w, h);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, picture_fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    for (j = 0; j < h; j++) {
        for (i = 0; i < w; i++) {
            const uint8_t *p = rgba + ((size_t)j * w + i) * 4;
            out[(size_t)j * w + i] = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        }
    }
    free(rgba);
    return 1;
}

int GlPicture_ReadShown(unsigned wide_texture, int x, int y, int w, int h, uint32_t *out)
{
    GLuint read = 0;
    int from_w = 0, from_h = 0, t, i, j, x0, y0, x1, y1;
    uint8_t *rgba;
    if (!on || scale < 2 || w <= 0 || h <= 0 || !out) return 0;
    if (!wide_texture) {
        read = picture_fbo;
        from_w = SOFT_GPU_WIDTH * scale;
        from_h = SOFT_GPU_HEIGHT * scale;
        picture_resolve_pixels(x, y, w, h);
    }
    for (t = 0; !read && t < WIDE_TARGETS; t++) {
        if (wide[t].fbo && wide[t].texture == wide_texture) {
            wide_resolve(&wide[t]);
            read = wide[t].fbo;
            from_w = wide[t].width;
            from_h = wide[t].height;
        }
    }
    if (!read) return 0;
    /* What lies inside the texture; past its edges the presenter's clamp to
     * edge shows the edge pixels, so the picture saved has them too. */
    x0 = x < 0 ? 0 : x;
    y0 = y < 0 ? 0 : y;
    x1 = x + w < from_w ? x + w : from_w;
    y1 = y + h < from_h ? y + h : from_h;
    if (x1 <= x0 || y1 <= y0) return 0;
    rgba = malloc((size_t)(x1 - x0) * (size_t)(y1 - y0) * 4);
    if (!rgba) return 0;
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, read);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(x0, y0, x1 - x0, y1 - y0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    for (j = 0; j < h; j++) {
        int sy = y + j < y0 ? y0 : y + j >= y1 ? y1 - 1 : y + j;
        for (i = 0; i < w; i++) {
            int sx = x + i < x0 ? x0 : x + i >= x1 ? x1 - 1 : x + i;
            const uint8_t *p = rgba + ((size_t)(sy - y0) * (size_t)(x1 - x0) + (size_t)(sx - x0)) * 4;
            out[(size_t)j * (size_t)w + (size_t)i] = ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
        }
    }
    free(rgba);
    return 1;
}

/* The presenter's own texture (OpenGL ES, sdl.c): see gl_picture.h. */
static GLuint copy_fbo;

int GlPicture_CopyInto(unsigned from, int x, int y, int w, int h, unsigned to)
{
    GLuint read = 0;
    int from_w = 0, from_h = 0, t, ok;
    if (!on || scale < 2 || !to || w <= 0 || h <= 0) return 0;
    if (!from || from == picture_texture) {
        if (msaa_whole) picture_resolve_all();
        read = picture_fbo;
        from_w = SOFT_GPU_WIDTH * scale;
        from_h = SOFT_GPU_HEIGHT * scale;
        picture_resolve_pixels(x, y, w, h);
    }
    for (t = 0; !read && t < WIDE_TARGETS; t++) {
        if (wide[t].fbo && wide[t].texture == from) {
            wide_resolve(&wide[t]);
            read = wide[t].fbo;
            from_w = wide[t].width;
            from_h = wide[t].height;
        }
    }
    if (!read) return 0;
    if (!copy_fbo) gl_GenFramebuffers(1, &copy_fbo);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, copy_fbo);
    gl_FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, to, 0);
    ok = gl_CheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok) {
        /* What lies inside the source, and past its edges the edge pixels
         * stretched, as the desktop presenter's clamp to edge samples an
         * area that runs past the picture: three bands across by three
         * down, each from the inside part or the pixel row or column at its
         * edge. */
        int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
        int x1 = x + w < from_w ? x + w : from_w, y1 = y + h < from_h ? y + h : from_h;
        glDisable(GL_SCISSOR_TEST);
        gl_BindFramebuffer(GL_READ_FRAMEBUFFER, read);
        if (x1 > x0 && y1 > y0) {
            const int sx[3][2] = {{x0, x0 + 1}, {x0, x1}, {x1 - 1, x1}}, sy[3][2] = {{y0, y0 + 1}, {y0, y1}, {y1 - 1, y1}};
            const int dx[3][2] = {{0, x0 - x}, {x0 - x, x1 - x}, {x1 - x, w}};
            const int dy[3][2] = {{0, y0 - y}, {y0 - y, y1 - y}, {y1 - y, h}};
            int i, j;
            for (j = 0; j < 3; j++) {
                for (i = 0; i < 3; i++) {
                    if (dx[i][1] <= dx[i][0] || dy[j][1] <= dy[j][0]) continue;
                    gl_BlitFramebuffer(sx[i][0], sy[j][0], sx[i][1], sy[j][1], dx[i][0], dy[j][0], dx[i][1], dy[j][1],
                                       GL_COLOR_BUFFER_BIT, GL_NEAREST);
                }
            }
        }
    } else {
        static int told;
        if (!told++) fprintf(stderr, "memories-pc: OpenGL picture: the presenter's texture cannot be drawn into\n");
    }
    /* Not kept attached: the presenter deletes its texture when the size
     * changes, which would leave this framebuffer holding it. */
    gl_FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    return ok;
}

/* Every name the pass holds, deleted in the current context (its own). */
static void delete_names(void)
{
    int i;
    if (program) {
        gl_UseProgram(0);
        gl_DeleteProgram(program);
    }
    if (lean_program) gl_DeleteProgram(lean_program);
    for (i = 0; i < PLAIN_PROGRAMS; i++) {
        if (plain_programs[i]) gl_DeleteProgram(plain_programs[i]);
    }
    mesh_delete();
    models_delete();
    scene_delete();
    if (fetch_program) gl_DeleteProgram(fetch_program);
    if (buffer) gl_DeleteBuffers(1, &buffer);
    if (vertex_array && glDeleteVertexArrays_) glDeleteVertexArrays_(1, &vertex_array);
    if (vram_fbo) gl_DeleteFramebuffers(1, &vram_fbo);
    if (vram_scratch_fbo) gl_DeleteFramebuffers(1, &vram_scratch_fbo);
    if (vram_texture) glDeleteTextures(1, &vram_texture);
    if (vram_scratch) glDeleteTextures(1, &vram_scratch);
    if (picture_fbo) gl_DeleteFramebuffers(1, &picture_fbo);
    if (picture_scratch_fbo) gl_DeleteFramebuffers(1, &picture_scratch_fbo);
    if (picture_texture) glDeleteTextures(1, &picture_texture);
    if (picture_scratch) glDeleteTextures(1, &picture_scratch);
    free_multisampled(&picture_ms_fbo, &picture_ms_buffer);
    wide_free();
    if (banks_texture) glDeleteTextures(1, &banks_texture);
    if (entry_map_texture) glDeleteTextures(1, &entry_map_texture);
    if (place_map_texture) glDeleteTextures(1, &place_map_texture);
    for (i = 0; i < entry_texture_count; i++) {
        if (entry_textures[i]) glDeleteTextures(1, &entry_textures[i]);
    }
    if (capture_texture) glDeleteTextures(1, &capture_texture);
    if (glyphs_texture) glDeleteTextures(1, &glyphs_texture);
    if (shown_fbo) gl_DeleteFramebuffers(1, &shown_fbo);
    if (shown_texture) glDeleteTextures(1, &shown_texture);
    if (copy_fbo) gl_DeleteFramebuffers(1, &copy_fbo);
}

/* Every name the pass holds forgotten (deleted or not), and what was made
 * from them. The record (the arena) is kept: a recorder call already under
 * way when the recorder is taken out may still reserve room in it, and a
 * start after a lost context uses it again. */
static void forget_names(void)
{
    int bank;
    on = 0;
    program = buffer = vertex_array = 0;
    mesh_forget();
    models_forget();
    scene_forget();
    lean_program = 0;
    memset(plain_programs, 0, sizeof(plain_programs));
    fetch_program = 0; /* made again with `program` (make_program) */
    flush_fetching = fetch_in_use = 0;
    lean_tried = plain_tried[0] = plain_tried[1] = plain_subtractive_tried[0] = plain_subtractive_tried[1] = 0; /* made again in the new context, when wanted */
    lean_maps = ~0u;
    vram_texture = vram_scratch = vram_fbo = vram_scratch_fbo = 0;
    picture_texture = picture_scratch = picture_fbo = picture_scratch_fbo = 0;
    picture_ms_fbo = picture_ms_buffer = 0;
    scale = samples = samples_scale = 0; /* made again at the next resync */
    samples_asked = samples_clamped_to = -1;
    banks_texture = 0;
    for (bank = 0; bank < SOFT_GPU_BANKS; bank++) { /* uploaded again when next sampled */
        free(bank_copy[bank]);
        bank_copy[bank] = NULL;
    }
    entry_map_texture = place_map_texture = 0;
    free(entry_textures);
    entry_textures = NULL;
    entry_texture_count = 0;
    free(bank_textures);
    bank_textures = NULL;
    bank_texture_count = 0;
    bank_generation = ~0u;
    pack_generation = map_generation = ~0u;
    capture_texture = 0;
    capture_w = capture_h = 0;
    memset(capture_rect, 0, sizeof(capture_rect));
    glyphs_texture = 0;
    glyphs_side = 0;
    glyphs_generation = ~0u;
    memset(wide, 0, sizeof(wide));
    shown_texture = shown_fbo = 0;
    shown_w = shown_h = 0;
    copy_fbo = 0;
    vertex_count = run_count = 0;
    want_resync = 1; /* VRAM whole into the new picture, at the next replay after Init */
}

void GlPicture_Lost(void) { forget_names(); } /* they went with the lost context */

void GlPicture_Stop(void)
{
    on = 0;
    SoftGpu_SetRecorder(NULL); /* the software GPU draws its own picture again, from VRAM */
    delete_names(); /* the picture, its scratch copy and anti-aliasing: hundreds of MiB at 4x */
    forget_names();
}
