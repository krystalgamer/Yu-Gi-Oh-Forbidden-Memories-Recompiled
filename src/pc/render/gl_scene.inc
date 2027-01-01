/* The OpenGL side of a mod's own scenes (gpu_scene.h, notes/gpu-scenes.md), included by gl_picture.c after gl_models.inc.
 *
 * A scene's vertices, indices and images go up once. Its marker becomes a run of its own among the picture's, so the scene, the
 * cards and the monsters are one render pass. The depth buffer belongs to that pass: made with the first scene, given up as a
 * flush binds the target (a tile GPU then has nothing to load), cleared where the scene is drawn, and given up again at its end
 * (nothing to store).
 *
 * The scene writes it. What the game draws among its 3D after it is only tested against it, and keeps the table's order among
 * itself: a model the GPU draws by its corners' depths, the shadows by the ground's, and everything else by its entry's, which
 * is one depth for a run and so needs no shader of its own (glDepthRange). */
#define SCENE_NEAR 32.0f
#define SCENE_FAR 65536.0f
#define SCENE_LINE_A ((SCENE_FAR + SCENE_NEAR) / (SCENE_FAR - SCENE_NEAR)) /* the depth is a + b / z */
#define SCENE_LINE_B (-2.0f * SCENE_FAR * SCENE_NEAR / (SCENE_FAR - SCENE_NEAR))
#define SCENE_NEARER 12.0f  /* what is tested counts as so much nearer: feet and cards are not to sink into the ground */
#define SCENE_LIFT 8.0f     /* and the shadows lie so much over it */
#define SCENE_ENTRY 16.0f   /* the distance that an entry of the 3D scene's table is... */
#define SCENE_LAYERS 0x400u /* ...but not from here on: the game's flat pictures are at 0x800 or so (display_object_system.c), as the cards seen from
                             * above and the cursor. They are the game's to be seen, and lie over the scene */
#define SCENE_MARKS 16      /* drawn in one flush: past them it is flushed */
/* The largest depth buffer, in MB. It is as large as the picture, which is all of VRAM: at 4x 32 MB, times the samples of
 * anti-aliasing, and at 8x 128. A phone may end a game that takes too much, and give no error first. */
#define SCENE_DEPTH_MOST (es ? 64 : 512)
#define SCENE_GROUND (-1)   /* Run.depth: the ground's; above 0 an entry's, + 1 */
#define SCENE_BONES_ACROSS 512 /* of a skin's in a row of their texture, three texels each */
#define SCENE_BONES_DOWN ((GLB_BONES_MOST + SCENE_BONES_ACROSS - 1) / SCENE_BONES_ACROSS)
#define SCENE_BONES_UNIT (POSE_UNIT + 1)

#include "pc/models/skins.h"
static int fitted(int side); /* gl_picture.c */
static unsigned char *shrunk(const unsigned char *rgba, int width, int height, int to_width, int to_height);

typedef struct GlScene {
    unsigned generation;
    int failed;
    GLuint buffers[4], array; /* places, looks, indices, a skin's bones */
    GLenum index_type;
    GLuint textures[GLB_IMAGES_MOST];
} GlScene;
typedef struct SceneProgram {
    GLuint name;
    GLint rows, view, depth_line, turned, ground, color, horizon, look, bone_row;
} SceneProgram;
typedef struct SceneMark {
    GpuScenePose pose;
    float middle[2], reach;
    int offset_x, offset_y;
} SceneMark;
static GlScene gl_scenes[GPU_SCENE_ALL];
/* 1: for GLB_MASK, as a shader that may drop a pixel costs a tile GPU its early test; 2: for a skin, whose corners its bones place. */
static SceneProgram scene_programs[4];
static GLuint scene_bones;
static GLuint scene_sky, scene_white;
static GLint scene_sky_rows, scene_sky_view, scene_sky_colors, scene_sky_fade;
static struct {
    GLuint fbo, depth;
    int w, h, made; /* framebuffers_made then: a name may be another framebuffer's by now */
    int live;       /* it has the depths of a scene of this list... */
    int clip[4];    /* ...and was cleared for them here, in words */
    int backdrop;   /* what is in it is a backdrop's, which hides nothing */
    int lost;       /* the pass they were drawn in is over, with the samples in the tiles: to be drawn again before anything is tested */
} scene_depths[WIDE_TARGETS + 1]; /* the picture's, then each widescreen target's */
static SceneMark scene_marks[SCENE_MARKS];
static int scene_mark_count;
static SceneMark scene_laid[SCENE_MARKS]; /* the list's from flushes before this one, whose depths are in the buffers (scene_go_on) */
static int scene_laid_count, scene_kept;  /* scene_kept: the first mark is one of those */
static unsigned list_count;
static int scene_on;                /* a scene was drawn in the list being read, and what follows may be hidden by it */
static int scene_now, scene_ground; /* what the runs being read are tested by (Run.depth), and the mark whose ground it is */
static int scene_in_batch;          /* a list is being read: a flush now is in the middle of it */
static struct {
    int on, whole;                  /* the field is being left out; and it all can be, so far */
    size_t vertices, runs, last, orders;
    unsigned flushes;
} scene_left;
/* As models_refused: an OpenGL error may be a moment's lack of memory. */
static int scene_refused, scene_lapsed;
static unsigned scene_looks;
static struct {
    unsigned drawn, triangles, calls, tested, apart, again, skins, bones;
} scene_stats;
static PFNGLINVALIDATEFRAMEBUFFERPROC scene_invalidate;
static PFNGLRENDERBUFFERSTORAGEPROC scene_storage;
static void (APIENTRY *scene_range_f)(GLfloat, GLfloat); /* OpenGL ES's, and the desktop's: neither library has the other */
static void (APIENTRY *scene_range_d)(GLdouble, GLdouble);

static const char *scene_vertex_source = MODEL_VERSION
    "uniform vec4 rows[3];\n"   /* the file's units to the eye */
    "uniform vec4 view;\n"      /* H, the middle of the picture in words, how lit it is */
    "uniform vec4 depth_line;\n" /* 2 / the picture's words, and the depth's line */
    "uniform vec4 turned;\n"    /* the cosine and sine of its yaw */
    "uniform vec4 ground;\n"    /* its middle and 1 / its reach */
    "uniform vec4 color;\n"
    "in vec3 position;\n"
    "in vec4 facing;\n"
    "in vec2 texcoord;\n"
    "in vec4 tone;\n"
    "#ifdef SKIN\n"
    "uniform sampler2D bones;\n"
    "uniform int bone_row;\n"
    "in ivec4 bone;\n"
    "in vec4 share;\n"
    "vec4 bone_at(int i, int k) { return texelFetch(bones, ivec2((bone[i] & (BONES_ACROSS - 1)) * 3 + k, bone_row + bone[i] / BONES_ACROSS), 0); }\n"
    "#endif\n"
    "out vec2 uv;\n"
    "out vec2 along;\n"
    "out vec4 tint;\n"
    "out vec2 shade;\n"
    "void main() {\n"
    "#ifdef SKIN\n"
    "    vec4 m0 = bone_at(0, 0) * share.x, m1 = bone_at(0, 1) * share.x, m2 = bone_at(0, 2) * share.x;\n"
    "    for (int i = 1; i < 4; i++) {\n"
    "        if (share[i] <= 0.0) continue;\n"
    "        m0 += bone_at(i, 0) * share[i];\n"
    "        m1 += bone_at(i, 1) * share[i];\n"
    "        m2 += bone_at(i, 2) * share[i];\n"
    "    }\n"
    "    vec4 own = vec4(position, 1.0);\n"
    "    vec4 v = vec4(dot(m0, own), dot(m1, own), dot(m2, own), 1.0);\n"
    "    vec3 normal = normalize(vec3(dot(m0.xyz, facing.xyz), dot(m1.xyz, facing.xyz), dot(m2.xyz, facing.xyz)) + vec3(0.0, -1e-9, 0.0));\n"
    "#else\n"
    "    vec4 v = vec4(position, 1.0);\n"
    "    vec3 normal = facing.xyz;\n"
    "#endif\n"
    "    vec3 p = vec3(dot(rows[0], v), dot(rows[1], v), dot(rows[2], v));\n"
    "    vec3 n = vec3(turned.x * normal.x + turned.y * normal.z, normal.y, turned.x * normal.z - turned.y * normal.x);\n"
    "    float light = dot(n, vec3(0.41, -0.82, -0.40));\n" /* from above, and a little from the player and the right */
    "    shade = mix(vec2(1.0), 0.42 + 0.68 * max(vec2(light, -light), 0.0), view.w);\n"
    "    uv = texcoord;\n"
    "    along = (v.xz - ground.xy) * ground.z;\n"
    "    tint = tone * color;\n"
    "    gl_Position = vec4(p.xy * view.x * depth_line.xy + (view.yz * depth_line.xy - 1.0) * p.z, depth_line.z * p.z + depth_line.w, p.z);\n"
    "}\n";
static const char *scene_fragment_source = MODEL_VERSION
    "uniform sampler2D image;\n"
    "uniform vec4 horizon;\n" /* and how much of the reach fades into it */
    "uniform vec4 look;\n"    /* how much of it there is, whether its own alpha counts, the cutoff, how much of what is behind goes */
    "in vec2 uv;\n"
    "in vec2 along;\n"
    "in vec4 tint;\n"
    "in vec2 shade;\n"
    "out vec4 fragment;\n"
    "void main() {\n"
    "    vec4 c = texture(image, uv) * tint;\n"
    "#ifdef MASK\n"
    "    if (c.a < look.z) discard;\n"
    "#endif\n"
    "    vec3 rgb = min(c.rgb * (gl_FrontFacing ? shade.x : shade.y), 1.0);\n"
    "    rgb = mix(rgb, horizon.rgb, horizon.a > 0.0 ? clamp((length(along) - 1.0 + horizon.a) / horizon.a, 0.0, 1.0) : 0.0);\n"
    "    float alpha = look.x * mix(1.0, c.a, look.y);\n"
    "    fragment = vec4(rgb * alpha, 1.0 - alpha * look.w);\n" /* the picture's blend: one, source alpha */
    "}\n";
/* What is behind it: by how far up each pixel looks. */
static const char *scene_sky_vertex_source = MODEL_VERSION
    "uniform vec4 view;\n"
    "uniform vec4 rows[3];\n"
    "uniform vec4 depth_line;\n"
    "out vec3 ray;\n"
    "void main() {\n"
    "    vec2 at = vec2(float(gl_VertexID & 1) * 4.0 - 1.0, float(gl_VertexID >> 1) * 4.0 - 1.0);\n"
    "    vec3 eye = vec3((at + 1.0) / depth_line.xy - view.yz, view.x);\n"
    "    ray = vec3(rows[0].x * eye.x + rows[1].x * eye.y + rows[2].x * eye.z, rows[0].y * eye.x + rows[1].y * eye.y + rows[2].y * eye.z,\n"
    "               rows[0].z * eye.x + rows[1].z * eye.y + rows[2].z * eye.z);\n"
    "    gl_Position = vec4(at, 0.0, 1.0);\n"
    "}\n";
static const char *scene_sky_fragment_source = MODEL_VERSION
    "uniform vec4 colors[2];\n"
    "uniform float fade;\n"
    "in vec3 ray;\n"
    "out vec4 fragment;\n"
    "void main() {\n"
    "    vec3 rgb = mix(colors[1].rgb, colors[0].rgb, smoothstep(0.0, 0.6, -normalize(ray).y));\n"
    "    fragment = vec4(min(rgb, 1.0) * fade, 1.0 - fade);\n"
    "}\n";

static void scene_refuse(const char *why)
{
    if (scene_refused) return;
    scene_refused = 1;
    fprintf(stderr, "memories-pc: OpenGL picture: mods' .glb scenes are not shown for now: %s (%s)\n", why, (const char *)glGetString(GL_RENDERER));
}

/* Another context or scale: other memory. */
static void scene_lapse(void)
{
    int i;
    if (!scene_refused || scene_lapsed == MODELS_CHANCES) return;
    scene_lapsed++;
    scene_refused = 0;
    for (i = 0; i < GPU_SCENE_ALL; i++) gl_scenes[i].failed = 0;
    for (i = GPU_SCENE_SLOTS; i < GPU_SCENE_ALL; i++) gl_scenes[i].generation = 0, GpuScene_SkinFailed(i, 0); /* put there again */
}

static GLuint scene_link(const char *vertex, const char *fragment, const char *defines, int attributes)
{
    static const char *const names[6] = {"position", "facing", "texcoord", "tone", "bone", "share"};
    const GLuint vs = compile(GL_VERTEX_SHADER, vertex, defines, NULL), fs = vs ? compile(GL_FRAGMENT_SHADER, fragment, defines, NULL) : 0;
    GLuint made;
    GLint ok = 0;
    int i;
    if (!fs) {
        if (vs) gl_DeleteShader(vs);
        return 0;
    }
    made = gl_CreateProgram();
    gl_AttachShader(made, vs);
    gl_AttachShader(made, fs);
    for (i = 0; i < attributes; i++) gl_BindAttribLocation(made, (GLuint)i, names[i]);
    gl_LinkProgram(made);
    gl_DeleteShader(vs);
    gl_DeleteShader(fs);
    gl_GetProgramiv(made, GL_LINK_STATUS, &ok);
    if (ok) return made;
    gl_DeleteProgram(made);
    return 0;
}

static void scene_programs_drop(void)
{
    int i;
    for (i = 0; i < 4; i++) if (scene_programs[i].name) gl_DeleteProgram(scene_programs[i].name);
    if (scene_sky) gl_DeleteProgram(scene_sky);
    if (scene_white) glDeleteTextures(1, &scene_white);
    if (scene_bones) glDeleteTextures(1, &scene_bones);
    memset(scene_programs, 0, sizeof(scene_programs));
    scene_sky = scene_white = scene_bones = 0;
}

static int scene_programs_ready(void)
{
    static const unsigned char white[4] = {255, 255, 255, 255};
    static const float line[4] = {2.0f / SOFT_GPU_WIDTH, 2.0f / SOFT_GPU_HEIGHT, SCENE_LINE_A, SCENE_LINE_B};
    char defines[4][96] = {""};
    int i;
    if (scene_sky) return 1;
    if (!scene_storage) {
        scene_storage = (PFNGLRENDERBUFFERSTORAGEPROC)SDL_GL_GetProcAddress("glRenderbufferStorage");
        scene_invalidate = (PFNGLINVALIDATEFRAMEBUFFERPROC)SDL_GL_GetProcAddress("glInvalidateFramebuffer"); /* a hint: OpenGL has it from 4.3 */
        if (es) scene_range_f = (void (APIENTRY *)(GLfloat, GLfloat))SDL_GL_GetProcAddress("glDepthRangef");
        else scene_range_d = (void (APIENTRY *)(GLdouble, GLdouble))SDL_GL_GetProcAddress("glDepthRange");
        if (!scene_storage || !(es ? scene_range_f != NULL : scene_range_d != NULL)) {
            scene_storage = NULL;
            return 0;
        }
    }
    snprintf(defines[1], sizeof(defines[1]), "#define MASK 1\n");
    snprintf(defines[2], sizeof(defines[2]), "#define SKIN 1\n#define BONES_ACROSS %d\n", SCENE_BONES_ACROSS);
    snprintf(defines[3], sizeof(defines[3]), "#define MASK 1\n%s", defines[2]);
    for (i = 0; i < 4; i++) {
        SceneProgram *p = &scene_programs[i];
        if (!(p->name = scene_link(scene_vertex_source, scene_fragment_source, i ? defines[i] : NULL, i < 2 ? 4 : 6))) return 0;
        p->rows = gl_GetUniformLocation(p->name, "rows");
        p->view = gl_GetUniformLocation(p->name, "view");
        p->depth_line = gl_GetUniformLocation(p->name, "depth_line");
        p->turned = gl_GetUniformLocation(p->name, "turned");
        p->ground = gl_GetUniformLocation(p->name, "ground");
        p->color = gl_GetUniformLocation(p->name, "color");
        p->horizon = gl_GetUniformLocation(p->name, "horizon");
        p->look = gl_GetUniformLocation(p->name, "look");
        gl_UseProgram(p->name);
        gl_Uniform1i(gl_GetUniformLocation(p->name, "image"), 0);
        p->bone_row = gl_GetUniformLocation(p->name, "bone_row");
        if (i >= 2) gl_Uniform1i(gl_GetUniformLocation(p->name, "bones"), SCENE_BONES_UNIT);
        gl_Uniform4fv(p->depth_line, 1, line);
    }
    glGenTextures(1, &scene_white);
    glBindTexture(GL_TEXTURE_2D, scene_white);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    if (!(scene_sky = scene_link(scene_sky_vertex_source, scene_sky_fragment_source, NULL, 0))) return 0;
    scene_sky_rows = gl_GetUniformLocation(scene_sky, "rows");
    scene_sky_view = gl_GetUniformLocation(scene_sky, "view");
    scene_sky_colors = gl_GetUniformLocation(scene_sky, "colors");
    scene_sky_fade = gl_GetUniformLocation(scene_sky, "fade");
    gl_UseProgram(scene_sky);
    gl_Uniform4fv(gl_GetUniformLocation(scene_sky, "depth_line"), 1, line);
    return 1;
}

static void scene_drop(GlScene *g)
{
    if (g->array) glDeleteVertexArrays_(1, &g->array);
    if (g->buffers[0]) gl_DeleteBuffers(4, g->buffers);
    glDeleteTextures(GLB_IMAGES_MOST, g->textures); /* 0 is passed over */
    memset(g, 0, sizeof(*g));
}

/* A scene into the GPU's memory, once. */
static int scene_upload(GlScene *g, const GlbScene *s, unsigned generation)
{
    const unsigned long long began = SoftGpu_Clock ? SoftGpu_Clock() : 0;
    int i;
    scene_drop(g);
    g->generation = generation;
    models_quiet();
    glGenVertexArrays_(1, &g->array);
    glBindVertexArray_(g->array);
    gl_GenBuffers(4, g->buffers);
    /* The places in a buffer of their own: a tile GPU's first look at a triangle reads nothing else. */
    gl_BindBuffer(GL_ARRAY_BUFFER, g->buffers[0]);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)s->vertex_count * sizeof(*s->places)), s->places, GL_STATIC_DRAW);
    gl_VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, NULL);
    gl_BindBuffer(GL_ARRAY_BUFFER, g->buffers[1]);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)s->vertex_count * sizeof(*s->looks)), s->looks, GL_STATIC_DRAW);
    gl_VertexAttribPointer(1, 4, GL_BYTE, GL_TRUE, sizeof(GlbLook), (const void *)offsetof(GlbLook, normal));
    gl_VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(GlbLook), (const void *)offsetof(GlbLook, uv));
    gl_VertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GlbLook), (const void *)offsetof(GlbLook, color));
    if (s->holds) {
        gl_BindBuffer(GL_ARRAY_BUFFER, g->buffers[3]);
        gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)s->vertex_count * sizeof(*s->holds)), s->holds, GL_STATIC_DRAW);
        gl_VertexAttribIPointer(4, 4, GL_UNSIGNED_SHORT, sizeof(GlbHold), (const void *)offsetof(GlbHold, bone));
        gl_VertexAttribPointer(5, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GlbHold), (const void *)offsetof(GlbHold, share));
    }
    for (i = 0; i < (s->holds ? 6 : 4); i++) gl_EnableVertexAttribArray((GLuint)i);
    gl_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, g->buffers[2]); /* the vertex array's */
    g->index_type = s->vertex_count > 0xffff ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
    if (g->index_type == GL_UNSIGNED_INT) {
        gl_BufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)s->index_count * 4), s->indices, GL_STATIC_DRAW);
    } else {
        uint16_t *halves = malloc((size_t)s->index_count * 2);
        for (i = 0; halves && i < s->index_count; i++) halves[i] = (uint16_t)s->indices[i];
        if (halves) gl_BufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)s->index_count * 2), halves, GL_STATIC_DRAW);
        g->failed = !halves;
        free(halves);
    }
    glBindVertexArray_(vertex_array);
    gl_BindBuffer(GL_ARRAY_BUFFER, 0);
    if (s->image_count) glGenTextures(s->image_count, g->textures);
    for (i = 0; i < s->image_count; i++) {
        const int w = fitted(s->images[i].w), h = fitted(s->images[i].h); /* a driver may take no more than 2048 */
        unsigned char *smaller = w != s->images[i].w || h != s->images[i].h ? shrunk(s->images[i].rgba, s->images[i].w, s->images[i].h, w, h) : NULL;
        glBindTexture(GL_TEXTURE_2D, g->textures[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, smaller ? smaller : s->images[i].rgba);
        free(smaller);
        gl_GenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
    }
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    g->failed |= glGetError() != GL_NO_ERROR;
    LOG(LOG_FRAMES, "mods' scenes: %d triangles and %d images uploaded in %u us%s", s->index_count / 3, s->image_count,
        SoftGpu_Clock ? (unsigned)(SoftGpu_Clock() - began) : 0u, g->failed ? ": FAILED" : "");
    return !g->failed;
}

static GLuint target_draw(int target)
{
    return target < 0 ? picture_draw() : wide[target].ms_fbo ? wide[target].ms_fbo : wide[target].fbo;
}

static void scene_depth_drop(int at)
{
    if (scene_depths[at].depth) gl_DeleteRenderbuffers(1, &scene_depths[at].depth);
    memset(&scene_depths[at], 0, sizeof(scene_depths[at]));
}

/* A depth buffer on a target's framebuffer. */
static int scene_depth(int target)
{
    const int at = target + 1, tiled = target < 0 ? picture_ms_fbo && !picture_ms_buffer : wide[target].ms_fbo && !wide[target].ms_buffer;
    const int smooth = tiled ? tile_samples : (target < 0 ? picture_ms_fbo : wide[target].ms_fbo) ? samples : 0; /* in the tiles as the picture's: the two go together */
    const int w = target < 0 ? SOFT_GPU_WIDTH * scale : wide[target].width, h = target < 0 ? SOFT_GPU_HEIGHT * scale : wide[target].height;
    const GLuint fbo = target_draw(target);
    const int megabytes = (int)((size_t)w * (size_t)h / 1024 * (size_t)(smooth ? smooth : 1) * 4 / 1024);
    /* In the tiles the picture has no buffer of samples, which was as large: the depth may have that room, too. */
    const int most = tiled ? 2 * SCENE_DEPTH_MOST : SCENE_DEPTH_MOST;
    int halved = megabytes > most; /* 16 bits: half a unit at a card's distance, which is enough for what stands on the field */
    int ok = 0;
    if (scene_depths[at].depth && scene_depths[at].fbo == fbo && scene_depths[at].w == w && scene_depths[at].h == h &&
        scene_depths[at].made == framebuffers_made) return 1;
    scene_depth_drop(at);
    if (halved && megabytes / 2 > most) {
        LOG(LOG_FRAMES, "mods' scenes: a depth buffer would take %d MB, and %d is the most here", megabytes / 2, most);
        return 0;
    }
    models_quiet();
    gl_GenRenderbuffers(1, &scene_depths[at].depth);
    for (;; halved = 1) {
        const GLenum kind = halved ? GL_DEPTH_COMPONENT16 : GL_DEPTH_COMPONENT24;
        gl_BindRenderbuffer(GL_RENDERBUFFER, scene_depths[at].depth);
        if (tiled) tile_storage(GL_RENDERBUFFER, smooth, kind, w, h);
        else if (smooth) gl_RenderbufferStorageMultisample(GL_RENDERBUFFER, smooth, kind, w, h);
        else scene_storage(GL_RENDERBUFFER, kind, w, h);
        gl_BindRenderbuffer(GL_RENDERBUFFER, 0);
        ok = glGetError() == GL_NO_ERROR;
        if (samples_check("depth-room") && tiled && !halved) ok = 0;
        gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
        if (ok) {
            gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, scene_depths[at].depth);
            ok = gl_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        }
        if (!ok) gl_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, 0);
        gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
        LOG(LOG_FRAMES, "mods' scenes: a depth buffer of %dx%d, %d samples, %d bits, %d MB: %s", w, h, smooth, halved ? 16 : 24,
            halved ? megabytes / 2 : megabytes, ok ? "made" : "NO ROOM");
        if (ok || halved || !tiled) break; /* in the tiles it may have asked for more than there is: half of it, then */
    }
    if (!ok) {
        scene_depth_drop(at);
        return 0;
    }
    scene_depths[at].fbo = fbo;
    scene_depths[at].w = w;
    scene_depths[at].h = h;
    scene_depths[at].made = framebuffers_made;
    return 1;
}

/* Everything a pose takes, made: whether it is going to be drawn. */
static int scene_ready(const GpuScenePose *p, int target)
{
    unsigned generation;
    const GlbScene *s = p ? GpuScene_Get(p->slot, &generation, NULL, NULL) : NULL;
    GlScene *g;
    if (!s || scale < 2 || scene_refused || !vertex_array || !Settings_Get(SET_GPU_MODELS)) return 0;
    if (!scene_programs_ready()) {
        gl_UseProgram(program);
        scene_programs_drop();
        glBindTexture(GL_TEXTURE_2D, vram_texture);
        scene_refuse("the shaders did not build");
        return 0;
    }
    gl_UseProgram(program);
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    g = &gl_scenes[p->slot];
    if (g->generation != generation && !scene_upload(g, s, generation)) {
        if (!p->skin) scene_refuse("one could not be put in the graphics memory");
        else {
            scene_drop(g); /* what there is of it: the others can have it, and this one's body is seen */
            g->generation = generation;
            g->failed = 1;
            GpuScene_SkinFailed(p->slot, 1);
        }
    }
    else if (!g->failed && (!scene_depth(-1) || (target >= 0 && !scene_depth(target)))) scene_refuse("no room for the depth buffer at this internal resolution and anti-aliasing");
    return !g->failed && !scene_refused;
}

/* --- the list being read ---------------------------------------------------------------------------------------------------- */

/* What was gathered of the game's field since the marker before it is not drawn: a scene stands there. Not when a flush has come
 * between: then it is under the scene. */
static void scene_leave_out(void)
{
    if (!scene_left.on) return;
    scene_left.on = 0;
    if (scene_left.flushes != stats.flushes) return;
    vertex_count = scene_left.vertices;
    run_count = scene_left.runs;
    model_order_count = scene_left.orders;
    if (run_count) runs[run_count - 1].count = scene_left.last;
}

static void scene_run(int target)
{
    Run *run;
    const size_t before = run_count;
    model_run(0, 0, 0, 0, 0, 0, target);
    if (run_count == before) return;
    run = &runs[run_count - 1];
    run->model = -1; /* no run of the picture's is joined with it */
    run->scene = scene_mark_count;
    run->depth = 0;
}

static void scene_draw(const uint32_t *data)
{
    const int target = wide_target(); /* first: a new one is made from what the picture holds before the scene */
    const GpuScenePose *p = GpuScene_Pose(data);
    unsigned generation;
    SceneMark *m;
    if (!p || !scene_ready(p, target)) return;
    if (p->skin && p->behind) {
        scene_hiding = 1;
        return;
    }
    if (scene_mark_count == SCENE_MARKS) flush_runs();
    m = &scene_marks[scene_mark_count++];
    m->pose = *p;
    GpuScene_Get(p->slot, &generation, m->middle, &m->reach);
    m->offset_x = state.offset_x;
    m->offset_y = state.offset_y;
    scene_run(-1);
    if (target >= 0) {
        state.clip_x2 += 2 * wide[target].margin;
        scene_run(target);
        state.clip_x2 -= 2 * wide[target].margin;
        wide[target].drawn++;
    }
    if (p->skin) {
        scene_hiding = 1;
        return;
    }
    if (!p->behind && !p->apart) { /* those two leave another's depths as they are */
        scene_on = 1;
        scene_now = SCENE_GROUND;
        scene_ground = scene_mark_count - 1;
    }
}

/* The bones of some marks' skins into their texture, two rows and more a mark, from `row` on. */
static void scene_bones_up(const SceneMark *marks, int count, int row)
{
    int i, first;
    for (i = 0; i < count; i++) {
        const GpuScenePose *p = &marks[i].pose;
        if (!p->skin) continue;
        gl_ActiveTexture(GL_TEXTURE0 + SCENE_BONES_UNIT);
        if (!scene_bones) scene_bones = make_texture(GL_RGBA32F, SCENE_BONES_ACROSS * 3, 2 * SCENE_MARKS * SCENE_BONES_DOWN, GL_RGBA, GL_FLOAT);
        glBindTexture(GL_TEXTURE_2D, scene_bones);
        for (first = 0; first < p->bone_count; first += SCENE_BONES_ACROSS) {
            const int across = p->bone_count - first < SCENE_BONES_ACROSS ? p->bone_count - first : SCENE_BONES_ACROSS;
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, (row + i) * SCENE_BONES_DOWN + first / SCENE_BONES_ACROSS, across * 3, 1, GL_RGBA, GL_FLOAT, p->bones[first]);
        }
        scene_stats.bones += (unsigned)p->bone_count;
        gl_ActiveTexture(GL_TEXTURE0);
    }
}

/* A marker's data words. */
static void scene_marker(const uint32_t *data)
{
    const uint32_t value = GPU_SCENE_VALUE(data[0]);
    switch (GPU_SCENE_KIND(data[0])) {
    case GPU_SCENE_LEAVE: {
        const uint32_t draws[2] = {(uint32_t)GPU_SCENE_DRAW << 16 | value, data[1]};
        const GpuScenePose *p = GpuScene_Pose(draws);
        if (!p || p->fade < 1.0f || !scene_ready(p, wide_target())) break; /* the field stays under one that is not all there */
        scene_left.on = 1;
        scene_left.vertices = vertex_count;
        scene_left.runs = run_count;
        scene_left.last = run_count ? runs[run_count - 1].count : 0;
        scene_left.orders = model_order_count;
        scene_left.flushes = stats.flushes;
        break;
    }
    case GPU_SCENE_LEFT: scene_leave_out(); break;
    case GPU_SCENE_DRAW: scene_draw(data); break;
    case GPU_SCENE_SKIN: scene_draw(data); break;
    case GPU_SCENE_SKINNED: scene_hiding = 0; break;
    case GPU_SCENE_DEPTH: if (scene_on) scene_now = value < SCENE_LAYERS ? (int)value + 1 : 0; break;
    case GPU_SCENE_END:
        scene_now = scene_on = 0;
        scene_left.on = 0;
        break;
    default: break;
    }
}

/* A list begins, or it is read. */
static void scene_batch(int reading)
{
    int i;
    if (reading && scene_mark_count) flush_runs(); /* another frame's, whose depths are not this one's */
    scene_in_batch = reading;
    scene_now = scene_on = scene_left.on = scene_hiding = 0;
    if (reading) list_count++, scene_laid_count = 0;
    if (reading) for (i = 0; i <= WIDE_TARGETS; i++) scene_depths[i].live = 0;
}

/* --- a flush ------------------------------------------------------------------------------------------------------------------ */

static const GLenum scene_depth_only[1] = {GL_DEPTH_ATTACHMENT};

/* The target of the flush's next runs is bound: its depth is made ready as the pass begins, if a scene is among them. Only
 * where scenes are drawn, and nothing is tested elsewhere: all that the scene's table has is drawn in one drawing area, which is
 * the scene's too. The target is all of VRAM, most of which a frame does not touch, and a clear of it whole has a tile
 * GPU go through all of it, the picture's pixels, too (on a Galaxy A22 with 60,000 triangles 26.9 ms a frame against 20.8). */
static void scene_bound(size_t from, int origin_x, int origin_y)
{
    const int target = runs[from].wide;
    int *clip = scene_depths[target + 1].clip, wanted[4] = {SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT, -1, -1}, k;
    size_t i;
    if (!scene_mark_count) return;
    for (i = from; i < run_count && runs[i].wide == target; i++) {
        if (!runs[i].scene) continue;
        for (k = 0; k < 2; k++) {
            wanted[k] = runs[i].clip[k] < wanted[k] ? runs[i].clip[k] : wanted[k];
            wanted[k + 2] = runs[i].clip[k + 2] > wanted[k + 2] ? runs[i].clip[k + 2] : wanted[k + 2];
        }
    }
    if (wanted[2] < 0) return; /* no scene here */
    if (scene_depths[target + 1].live && wanted[0] >= clip[0] && wanted[1] >= clip[1] && wanted[2] <= clip[2] && wanted[3] <= clip[3]) return;
    memcpy(clip, wanted, sizeof(wanted));
    scene_depths[target + 1].backdrop = 0;
    if (scene_invalidate) scene_invalidate(GL_FRAMEBUFFER, 1, scene_depth_only);
    scissor_words(clip[0], clip[1], clip[2], clip[3], origin_x, origin_y);
    glClear(GL_DEPTH_BUFFER_BIT);
    scene_depths[target + 1].live = 1;
    scene_depths[target + 1].lost = 0;
}

/* That target's part of the flush is over. In the middle of a list the depths are still wanted. */
static void scene_unbound(int target)
{
    if (!scene_depths[target + 1].live || scene_in_batch) return;
    scene_depths[target + 1].live = 0;
    if (scene_invalidate) scene_invalidate(GL_FRAMEBUFFER, 1, scene_depth_only);
}

static void scene_range(float from, float to)
{
    if (es) scene_range_f(from, to);
    else scene_range_d(from, to);
}

/* The camera's middle in words, in a target. */
static void scene_middle(const SceneMark *m, int target, float out[2])
{
    out[0] = m->pose.ofx + (float)(m->offset_x + (target < 0 ? 0 : wide[target].margin));
    out[1] = m->pose.ofy + (float)m->offset_y;
}

/* A run that is tested, its program in use, before and after it is drawn. */
static int scene_test(const Run *run)
{
    if (!run->depth) return 0;
    if (!scene_depths[run->wide + 1].live) {
        scene_stats.apart++;
        return 0;
    }
    scene_stats.tested++;
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    if (run->depth > 0) {
        const float z = (float)(run->depth - 1) * SCENE_ENTRY - SCENE_NEARER;
        const float depth = z > SCENE_NEAR ? 0.5f + 0.5f * (SCENE_LINE_A + SCENE_LINE_B / z) : 0.0f;
        scene_range(depth, depth);
    } else {
        /* The ground, y 0 of the field, over the screen: 1 / z is a plane there, and so is the depth. */
        const SceneMark *m = &scene_marks[scene_ground];
        const GpuScenePose *p = &m->pose;
        const float n[3] = {p->camera[0][1], p->camera[1][1], p->camera[2][1]};
        const float far_off = n[0] * p->camera[0][3] + n[1] * p->camera[1][3] + n[2] * p->camera[2][3] - SCENE_LIFT * (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        float middle[2], plane[4] = {0, 0, 0, 0};
        scene_middle(m, run->wide, middle);
        if (far_off > 1.0f || far_off < -1.0f) {
            plane[0] = SCENE_LINE_B * n[0] / (far_off * p->h * (float)scale);
            plane[1] = SCENE_LINE_B * n[1] / (far_off * p->h * (float)scale);
            plane[2] = SCENE_LINE_A + SCENE_LINE_B * (n[2] - (n[0] * middle[0] + n[1] * middle[1]) / p->h) / far_off;
        }
        gl_Uniform4fv(u_ground, 1, plane);
    }
    return 1;
}

static void scene_tested(const Run *run)
{
    static const float none[4] = {0, 0, 0, 0};
    if (run->depth > 0) scene_range(0.0f, 1.0f);
    else gl_Uniform4fv(u_ground, 1, none);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
}

/* The same for a model the GPU draws, whose corners have their own: its program is in use, `where` its uniform. */
static int scene_test_model(const Run *run, GLint where, int *has)
{
    static const float none[4] = {0, 0, 0, 0}, line[4] = {SCENE_LINE_A, SCENE_LINE_B, SCENE_NEARER, 0};
    const int tested = run->depth && scene_depths[run->wide + 1].live;
    if (tested != *has) gl_Uniform4fv(where, 1, tested ? line : none);
    *has = tested;
    if (!tested) {
        scene_stats.apart += run->depth != 0;
        return 0;
    }
    scene_stats.tested++;
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    return 1;
}

static void scene_parts(const GlbScene *s, const GlScene *g, const SceneMark *m, int bone_row, const float rows[3][4], const float view[4], int from, int to, int colors)
{
    const GpuScenePose *p = &m->pose;
    int order[GLB_MATERIALS_MOST + 1], count = 0, i, k, set[4] = {0, 0, 0, 0}, *sorted = order, many = to - from;
    float *far_off = malloc((size_t)(many + 1) * sizeof(*far_off));
    if (many > (int)(sizeof(order) / sizeof(order[0]))) sorted = malloc((size_t)many * sizeof(*sorted));
    for (i = from; far_off && sorted && i < to; i++) {
        const float *at = s->parts[i].centre;
        const int blends = s->materials[s->parts[i].material].alpha == GLB_BLEND;
        far_off[i - from] = (rows[2][0] * at[0] + rows[2][1] * at[1] + rows[2][2] * at[2]) * (blends ? -1.0f : 1.0f);
        if (many > 512) { /* so many that blend: as they lie in the file */
            sorted[count++] = i;
            continue;
        }
        /* Those that hide others nearest first, those that blend farthest first. */
        for (k = count++; k > 0 && far_off[sorted[k - 1] - from] > far_off[i - from]; k--) sorted[k] = sorted[k - 1];
        sorted[k] = i;
    }
    for (i = 0; i < count; i++) {
        static const GLint wraps[3] = {GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE};
        const GlbPart *part = &s->parts[sorted[i]];
        const GlbMaterial *material = &s->materials[part->material];
        const int blend = material->alpha == GLB_BLEND, mask = (material->alpha == GLB_MASK) | (p->skin ? 2 : 0);
        const SceneProgram *of = &scene_programs[mask];
        const float given = p->blend == 3 ? 0.0f : 1.0f;
        const float color[4] = {material->color[0] * p->color[0] * given, material->color[1] * p->color[1] * given, material->color[2] * p->color[2] * given, material->color[3]};
        /* A tint that blends: half of each; added to what is behind, all or a quarter of it; or, as good as it can be, taken away. */
        const float whole = p->blend == 1 ? 0.5f : p->blend == 4 ? 0.25f : 1.0f, behind = p->blend == 2 || p->blend == 4 ? 0.0f : 1.0f;
        const float look[4] = {p->fade * whole, blend ? 1.0f : 0.0f, material->cutoff, behind}, lit[4] = {view[0], view[1], view[2], p->light && !material->unlit ? 1.0f : 0.0f};
        gl_UseProgram(of->name);
        if (!set[mask]) {
            const float ground[4] = {m->middle[0], m->middle[1], m->reach > 0 ? 1.0f / m->reach : 0, 0}, turned[4] = {p->turned[0], p->turned[1], 0, 0};
            const float horizon[4] = {p->horizon[0], p->horizon[1], p->horizon[2], p->edge};
            set[mask] = 1;
            gl_Uniform4fv(of->rows, 3, &rows[0][0]);
            gl_Uniform4fv(of->ground, 1, ground);
            gl_Uniform4fv(of->turned, 1, turned);
            gl_Uniform4fv(of->horizon, 1, horizon);
            if (p->skin) gl_Uniform1i(of->bone_row, bone_row);
        }
        gl_Uniform4fv(of->view, 1, lit);
        gl_Uniform4fv(of->color, 1, color);
        gl_Uniform4fv(of->look, 1, look);
        glBindTexture(GL_TEXTURE_2D, material->image >= 0 ? g->textures[material->image] : scene_white);
        if (material->image >= 0) { /* one image may be repeated by one material and not by another */
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wraps[material->wrap[0]]);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wraps[material->wrap[1]]);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, material->nearest ? GL_NEAREST : GL_LINEAR);
        }
        if (material->two_sided) glDisable(GL_CULL_FACE);
        else glEnable(GL_CULL_FACE);
        if (blend || p->fade < 1.0f || p->blend) glEnable(GL_BLEND);
        else glDisable(GL_BLEND);
        glDrawElements(GL_TRIANGLES, part->count, g->index_type, (const void *)((size_t)part->first * (g->index_type == GL_UNSIGNED_INT ? 4 : 2)));
        scene_stats.calls++;
        if (colors) scene_stats.triangles += (unsigned)part->count / 3;
    }
    if (sorted != order) free(sorted);
    free(far_off);
}

/* A mark's camera in a target: the middle of its picture into `view`, and from the scene's units to the eye. */
static void scene_camera(const SceneMark *m, int target, float rows[3][4], float view[4])
{
    const GpuScenePose *p = &m->pose;
    const int smooth = target < 0 ? picture_ms_fbo != 0 : wide[target].ms_fbo != 0;
    const float shift = smooth ? 0.0f : 0.5f / (float)scale; /* the picture's polygons are moved half a pixel, too (triangle) */
    int i, k;
    view[0] = p->h;
    scene_middle(m, target, view + 1);
    view[1] += shift;
    view[2] += shift;
    view[3] = 0;
    for (i = 0; i < 3; i++)
        for (k = 0; k < 4; k++)
            rows[i][k] = p->camera[i][0] * p->place[0][k] + p->camera[i][1] * p->place[1][k] + p->camera[i][2] * p->place[2][k] + (k == 3 ? p->camera[i][3] : 0);
}

/* The parts that do not blend come first: how many. */
static int scene_opaque(const GlbScene *s)
{
    int count = 0;
    while (count < s->part_count && s->materials[s->parts[count].material].alpha != GLB_BLEND) count++;
    return count;
}

/* The depths alone of some marks' scenes, but those that hide nothing. */
static void scene_lay(const SceneMark *marks, int count, int target, int row)
{
    unsigned generation;
    int i;
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    for (i = 0; i < count; i++) {
        const SceneMark *m = &marks[i];
        const GlbScene *s = m->pose.behind || m->pose.apart ? NULL : GpuScene_Get(m->pose.slot, &generation, NULL, NULL);
        float rows[3][4], view[4];
        if (!s || generation != m->pose.generation) continue;
        scene_camera(m, target, rows, view);
        glBindVertexArray_(gl_scenes[m->pose.slot].array);
        scene_parts(s, &gl_scenes[m->pose.slot], m, (row + i) * SCENE_BONES_DOWN, (const float (*)[4])rows, view, 0, scene_opaque(s), 0);
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

/* A scene of another camera has had the depth buffer: the depths of those before it in the list, once more, if something is still
 * to be tested by them. */
static void scene_depths_again(const Run *run)
{
    const Run *next = run + 1;
    while (next < runs + run_count && next->wide == run->wide && !next->depth) next++;
    glClear(GL_DEPTH_BUFFER_BIT);
    if (next == runs + run_count || next->wide != run->wide) return;
    scene_lay(scene_marks, run->scene - 1, run->wide, 0);
}

/* After a scene's own drawing: the picture's state again. */
static void scene_put_back(void)
{
    glDisable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glFrontFace(GL_CCW);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBindVertexArray_(vertex_array);
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    gl_UseProgram(program);
}

/* A pass begins on a framebuffer whose samples live in the tiles: what depths it had are no longer to be relied on. */
static void scene_pass_begins(GLuint fbo)
{
    const int cut = tile_drop && glIsEnabled(GL_SCISSOR_TEST);
    int i;
    if (tile_drop) { /* a read has the samples resolved, all of them */
        uint8_t pixel[4];
        glDisable(GL_SCISSOR_TEST);
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    }
    for (i = 0; i <= WIDE_TARGETS; i++) {
        if (!scene_depths[i].live || scene_depths[i].fbo != fbo) continue;
        scene_depths[i].lost = 1;
        if (tile_drop) glClear(GL_DEPTH_BUFFER_BIT);
    }
    if (cut) glEnable(GL_SCISSOR_TEST);
}

/* The depths of the scenes that this list has drawn, once more in a target that is bound. */
static void scene_again(int target, int origin_x, int origin_y)
{
    const int *clip = scene_depths[target + 1].clip;
    scene_depths[target + 1].lost = 0;
    glEnable(GL_SCISSOR_TEST);
    scissor_words(clip[0], clip[1], clip[2], clip[3], origin_x, origin_y);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glFrontFace(GL_CW);
    scene_bones_up(scene_laid, scene_laid_count, SCENE_MARKS);
    scene_lay(scene_laid, scene_laid_count, target, SCENE_MARKS);
    scene_put_back();
    scene_stats.again++;
}

/* In the middle of a list whose scenes an earlier flush drew: if the pass is another by now and something of this one is tested by
 * them, their depths are drawn again. For one of the port's meshes, and for a flush whose runs from `from` on are the target's. */
static void scene_go_on_mesh(int target, int origin_x, int origin_y)
{
    if (scene_now > 0 && scene_depths[target + 1].lost && scene_depths[target + 1].live) scene_again(target, origin_x, origin_y);
}

static void scene_go_on(size_t from, int origin_x, int origin_y)
{
    const int target = runs[from].wide;
    size_t i;
    if (!scene_depths[target + 1].lost || !scene_depths[target + 1].live) return;
    for (i = from; i < run_count && runs[i].wide == target; i++) {
        if (!runs[i].scene && !runs[i].depth) continue;
        scene_again(target, origin_x, origin_y);
        return;
    }
}

/* A scene's run, its target and scissor set, `program` in use before and after. */
static void scene_run_draw(const Run *run)
{
    const SceneMark *m = &scene_marks[run->scene - 1];
    const GpuScenePose *p = &m->pose;
    unsigned generation;
    const GlbScene *s = GpuScene_Get(p->slot, &generation, NULL, NULL);
    const GlScene *g = &gl_scenes[p->slot];
    float rows[3][4], view[4];
    const int look = !(++scene_looks % MODEL_LOOK); /* for an error of its own, now and then */
    const int bone_row = (run->scene - 1) * SCENE_BONES_DOWN;
    int opaque;
    if (!s || g->generation != p->generation || generation != p->generation || !scene_depths[run->wide + 1].live) return;
    if (look) models_quiet();
    scene_camera(m, run->wide, rows, view);
    opaque = scene_opaque(s);
    if (p->has_sky) {
        const float colors[2][4] = {{p->sky[0], p->sky[1], p->sky[2], 0}, {p->horizon[0], p->horizon[1], p->horizon[2], 0}};
        gl_UseProgram(scene_sky);
        gl_Uniform4fv(scene_sky_rows, 3, &p->camera[0][0]);
        gl_Uniform4fv(scene_sky_view, 1, view);
        gl_Uniform4fv(scene_sky_colors, 2, &colors[0][0]);
        gl_Uniform1f(scene_sky_fade, p->fade);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    /* Inside the scissor: another camera's depths are no measure for it, and a backdrop's hide nothing. */
    if (p->apart || scene_depths[run->wide + 1].backdrop) glClear(GL_DEPTH_BUFFER_BIT);
    scene_depths[run->wide + 1].backdrop = p->behind;
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glFrontFace(GL_CW); /* the picture is upside down to OpenGL */
    glBindVertexArray_(g->array);
    if (p->fade < 1.0f || p->blend) { /* its nearest surfaces first, that only they are seen through */
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        scene_parts(s, g, m, bone_row, (const float (*)[4])rows, view, 0, opaque, 0);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    scene_parts(s, g, m, bone_row, (const float (*)[4])rows, view, 0, opaque, 1);
    glDepthMask(GL_FALSE);
    scene_parts(s, g, m, bone_row, (const float (*)[4])rows, view, opaque, s->part_count, 1);
    glDepthMask(GL_TRUE);
    if (p->apart) scene_depths_again(run);
    scene_put_back();
    if (look && glGetError() != GL_NO_ERROR) scene_refuse("an OpenGL error in play");
    if (run->wide < 0) scene_stats.drawn++, scene_stats.skins += (unsigned)p->skin;
}

static void scene_flushed(void)
{
    int i;
    for (i = scene_kept; i < scene_mark_count; i++) {
        if (scene_marks[i].pose.behind) scene_laid_count = 0; /* the scene after a backdrop clears the depths */
        else if (!scene_marks[i].pose.apart && scene_laid_count < SCENE_MARKS) scene_laid[scene_laid_count++] = scene_marks[i];
    }
    scene_kept = scene_mark_count = scene_now == SCENE_GROUND ? 1 : 0;
    if (scene_mark_count) { /* the shadows after a flush in the middle: their ground is still that mark's */
        if (scene_ground) scene_marks[0] = scene_marks[scene_ground];
        scene_ground = 0;
    }
}

/* --- once a replay ------------------------------------------------------------------------------------------------------------ */

static int skins_tried; /* in this context */

/* A triangle held by the second of two bones, drawn with a skin's programs into a picture of 16 x 16: whether a driver does what
 * the shader asks, and so that a phone has them whole before the first monster comes. What is wrong, or NULL. */
static const char *skins_try(void)
{
    static float places[3][3] = {{-2000, -2000, 0}, {6000, -2000, 0}, {-2000, 6000, 0}};
    static const float bones[2][3][4] = {{{0}}, {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 100}}}, eye[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    static const float view[4] = {100, SOFT_GPU_WIDTH / 2, SOFT_GPU_HEIGHT / 2, 0}, none[4] = {0}, ones[4] = {1, 1, 1, 1}, whole[4] = {1, 0, 0, 1}, straight[4] = {1, 0, 0, 0};
    static const uint8_t want[3] = {200, 100, 50};
    GlbLook looks[3] = {{{0, -127, 0, 0}, {0, 0}, {200, 100, 50, 255}}};
    GlbHold holds[3] = {{{1, 0, 0, 0}, {255, 0, 0, 0}}};
    uint32_t indices[3] = {0, 1, 2};
    GlbScene s = {.vertex_count = 3, .index_count = 3, .places = places, .looks = looks, .indices = indices, .holds = holds};
    GlScene g = {0};
    GLuint target, fbo;
    uint8_t pixel[4] = {0};
    const char *why = NULL;
    int i, k;
    looks[1] = looks[2] = looks[0];
    holds[1] = holds[2] = holds[0];
    models_quiet();
    if (!scene_upload(&g, &s, 1)) {
        scene_drop(&g);
        return NULL; /* no memory now: it is not the driver's sums */
    }
    gl_ActiveTexture(GL_TEXTURE0 + SCENE_BONES_UNIT);
    if (!scene_bones) scene_bones = make_texture(GL_RGBA32F, SCENE_BONES_ACROSS * 3, 2 * SCENE_MARKS * SCENE_BONES_DOWN, GL_RGBA, GL_FLOAT);
    glBindTexture(GL_TEXTURE_2D, scene_bones);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 6, 1, GL_RGBA, GL_FLOAT, bones);
    gl_ActiveTexture(GL_TEXTURE0);
    target = make_texture(GL_RGBA8, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE);
    fbo = make_framebuffer(target);
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, 16, 16);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glBindTexture(GL_TEXTURE_2D, scene_white);
    glBindVertexArray_(g.array);
    for (i = 2; i < 4 && !why; i++) {
        const SceneProgram *p = &scene_programs[i];
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        gl_UseProgram(p->name);
        gl_Uniform4fv(p->rows, 3, &eye[0][0]);
        gl_Uniform4fv(p->ground, 1, none);
        gl_Uniform4fv(p->turned, 1, straight);
        gl_Uniform4fv(p->horizon, 1, none);
        gl_Uniform4fv(p->view, 1, view);
        gl_Uniform4fv(p->color, 1, ones);
        gl_Uniform4fv(p->look, 1, whole);
        gl_Uniform1i(p->bone_row, 0);
        glDrawElements(GL_TRIANGLES, 3, g.index_type, NULL);
        glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
        for (k = 0; k < 3; k++) if (abs((int)pixel[k] - want[k]) > 2) why = "a corner is not where its bone has it";
    }
    if (why) fprintf(stderr, "memories-pc: OpenGL picture: monsters (.glb): the sample's pixel is %02x%02x%02x, not c86432\n", pixel[0], pixel[1], pixel[2]);
    glBindVertexArray_(vertex_array);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl_DeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &target);
    scene_drop(&g);
    glBindTexture(GL_TEXTURE_2D, vram_texture);
    gl_UseProgram(program);
    if (glGetError() != GL_NO_ERROR && !why) why = "an OpenGL error";
    return why;
}

/* What monsters are drawn with, made before one is: the programs with the first picture, if a mod has one, as a phone may take
 * a quarter of a second for them; and each monster's corners, images and the depth buffer once its file is read, which is as the
 * battle loads it. One a replay. */
static void skins_ahead(void)
{
    unsigned generation;
    int i;
    if (scale < 2 || scene_refused || !vertex_array || !Settings_Get(SET_GPU_MODELS) || !Skins_Any()) return;
    if (!skins_tried) {
        const unsigned long long began = SoftGpu_Clock ? SoftGpu_Clock() : 0;
        const char *why;
        skins_tried = 1;
        if (!scene_programs_ready()) {
            scene_programs_drop();
            scene_refuse("the shaders did not build");
        } else if ((why = skins_try()) != NULL) {
            fprintf(stderr, "memories-pc: OpenGL picture: monsters (.glb) are refused: %s (%s)\n", why, (const char *)glGetString(GL_RENDERER));
            GpuScene_RefuseSkins();
        } else {
            fprintf(stderr, "memories-pc: OpenGL picture: monsters (.glb): made and tried in %u us\n", SoftGpu_Clock ? (unsigned)(SoftGpu_Clock() - began) : 0u);
        }
        gl_UseProgram(program);
        glBindTexture(GL_TEXTURE_2D, vram_texture);
        return;
    }
    for (i = GPU_SCENE_SLOTS; i < GPU_SCENE_ALL; i++) {
        GpuScenePose p = {.slot = i, .skin = 1};
        if (!GpuScene_Get(i, &generation, NULL, NULL) || gl_scenes[i].generation == generation) continue;
        scene_ready(&p, -1);
        return;
    }
}

static void scene_replayed(void)
{
    int i, any = 0;
    unsigned generation;
    for (i = 0; i < GPU_SCENE_ALL; i++) {
        any |= GpuScene_Get(i, &generation, NULL, NULL) != NULL;
        if (gl_scenes[i].generation && gl_scenes[i].generation != generation) scene_drop(&gl_scenes[i]);
    }
    skins_ahead();
    for (i = 0; !any && i <= WIDE_TARGETS; i++) scene_depth_drop(i);
    GpuScene_SetPicture(scale < 2 ? GPU_SCENE_LOW : !Settings_Get(SET_GPU_MODELS) ? GPU_SCENE_OFF
                        : scene_refused || !vertex_array ? GPU_SCENE_REFUSED : GPU_SCENE_SHOWN);
}

static void scene_log(void)
{
    if (!scene_stats.drawn) return;
    if (scene_stats.skins) {
        const unsigned placed = Skins_Placed(0);
        LOG(LOG_FRAMES, "mods' monsters (.glb): %u placed, %.1f us each", placed, (double)Skins_Placed(1) / (placed ? placed : 1));
    }
    LOG(LOG_FRAMES, "mods' scenes over 120 replays: %u drawn (%u monsters, %u bones), %u triangles and %.1f calls each; of what is drawn after them %u runs tested, %u apart; depths drawn again %u times",
        scene_stats.drawn, scene_stats.skins, scene_stats.bones, scene_stats.triangles / scene_stats.drawn, (double)scene_stats.calls / scene_stats.drawn, scene_stats.tested, scene_stats.apart, scene_stats.again);
    memset(&scene_stats, 0, sizeof(scene_stats));
}

static void scene_forget(void)
{
    memset(gl_scenes, 0, sizeof(gl_scenes));
    memset(scene_programs, 0, sizeof(scene_programs));
    memset(scene_depths, 0, sizeof(scene_depths));
    scene_sky = scene_white = scene_bones = 0;
    scene_mark_count = scene_now = scene_on = scene_kept = scene_laid_count = scene_hiding = skins_tried = 0;
    scene_lapse();
    GpuScene_SetPicture(GPU_SCENE_SOFTWARE);
}

static void scene_delete(void)
{
    int i;
    for (i = 0; i < GPU_SCENE_ALL; i++) scene_drop(&gl_scenes[i]);
    for (i = 0; i <= WIDE_TARGETS; i++) scene_depth_drop(i);
    scene_programs_drop();
}
