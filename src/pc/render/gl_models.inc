/* The OpenGL side of the models the GPU draws (gpu_model.h), included by
 * gl_picture.c. A marker met in the replay becomes a run of its own among the
 * runs, drawn from the mesh's vertices, which stay in the GPU's memory, in the
 * order the pose gives its polygons: the table's, so what blends, fades or
 * subtracts does it over what lies under, as the polygons would. No depth buffer
 * and no picture of its own: the picture's pass is never left for a model, which
 * is what a tile GPU wants.
 *
 * The vertex shader is the GTE: RTPS and NCCS, or the fog drivers' NCDS, in the same whole numbers (32
 * bits, products split where the console's adder has 44), so a corner stands on
 * the pixel the drivers would have put it on and has the colour they would have
 * given it. Which polygons are drawn the pose says already. A vertex holds the
 * corners of its whole polygon, which can belong to several parts: which end of
 * its texels the console leaves out hangs on all of them (texel_left_out).
 *
 * The fragment shader is the picture's own (fragment_source with MODEL): what
 * no model's polygon can be is left out of it, and nothing else. Without
 * xBR it is plain_fragment_source instead (model_plain, without
 * depths and with, from a bank and from VRAM): the same but for rare roundings
 * of 1 or 2 levels, for half the cycles.
 *
 * Of a model that texture packs' images lie on, each polygon is drawn with the image a pack has for
 * its first texel, as polygons are (TexturePack_EntryFor), by model_packed: the picture's own with the
 * pack's branch (MODEL_PACK). Which image that is each of its corners says (PackedMesh.slot), and a
 * texture of numbers what the picture's program has in uniforms. A mesh's images are put side by
 * side in one texture, its sheet, so that all of a stretch is one draw, where the polygons are one each
 * time the image changes; the pixels read are the same. Images too large for a sheet are drawn from their own textures, a run for
 * each change, in the order there is. */
#define MODEL_ROWS 64           /* models drawn in one flush: past them it is flushed */
#define POSE_VIEW (GPU_MODEL_PARTS * 4) /* the texel of a row where the view begins: five */
#define POSE_WIDTH (POSE_VIEW + 5)
#define MODEL_LOOK 120          /* flushes with models from one look for an OpenGL error to the next */
#define POSE_UNIT 8             /* past the units the picture's program has */
#define PACKS_UNIT (POSE_UNIT + 2) /* what each image of a mesh is (gl_scene.inc has the one between) */
#define PACKS_MOST 2048         /* images on one mesh, less one: 0 is none. A monster of the disc's has up to some 300 */
#define PACKS_ACROSS 512        /* of them in a row of the texture of numbers, three texels each: OpenGL ES 3.0 promises 2048 */
#define PACKS_ROWS (PACKS_MOST / PACKS_ACROSS)
#define PACKS_TEXT_(x) #x
#define PACKS_TEXT(x) PACKS_TEXT_(x)
#define SHEET_SIDE (es ? 4096 : 8192)
#define SHEETS_MOST ((size_t)(es ? 64 : 256) << 20) /* bytes of all sheets together; a phone's graphics memory is the game's too */

typedef struct ModelVertex {
    int16_t corner[4][4], normal[4];
    uint8_t uv[8];
    uint16_t words[4]; /* palette, its solid copy, page, own corner | kind << 8 */
    uint8_t window[4]; /* mask x, y, offset x, y, as the E2 word has them */
} ModelVertex;
typedef struct GlModelMesh {
    unsigned generation;
    GLuint buffer, array;
    GLuint kept_buffer;  /* a word a vertex: the light kept for its corner (GpuModelPose.kept), */
    unsigned kept_stamp; /* of this set, 0 none yet */
    uint16_t *first;   /* each polygon's first vertex */
    int deep;          /* some texels are of 16 bits, which plain_fragment_source does not read */
    struct PackedMesh *packed; /* with images of a pack's, once it had one */
} GlModelMesh;
typedef struct PackedMesh {
    unsigned generation;       /* TexturePack_Generation: other entries, and it is made anew */
    int count;                 /* its images, from place 1 on: */
    int entry[PACKS_MOST];     /* the pack's numbers for them, */
    int at[PACKS_MOST][2];     /* and where each is in the sheet */
    uint16_t *slot;            /* each polygon's place, as it was last drawn */
    GLuint buffer;             /* the same for each corner */
    GLuint sheet;
    int w, h, x, y, row;       /* the sheet's size, and where the next image goes: in a row so high */
    size_t area;               /* of the images in it */
    unsigned replay;           /* `pack_replays` as it was last asked for, */
    uint32_t pose;             /* and the pose it was for */
    int apart;                 /* they do not fit in one */
    int listed;                /* its attribute is read from the buffer */
    int some;                  /* of the polygons asked for last some have an image: else the plain program will do */
    size_t runs;               /* model runs of this flush drawn with it, for a slot that changes since */
    unsigned flushes;
    unsigned stamp;            /* another each time that a run gathered before would be drawn with other images */
} PackedMesh;
static size_t sheets_bytes;        /* all sheets */
static unsigned pack_replays, pack_stamps;
static int packs_check;            /* MEMORIES_GPU_MODELS_CHECK: PACKS_APART, PACKS_AGAIN */
enum { PACKS_APART = 1, PACKS_AGAIN };
typedef struct ModelRow {
    uint32_t pose;
    int offset_x, offset_y, slot;
} ModelRow;
typedef struct ModelProgram {
    GLuint name;
    int xbr;
    GLint picture_size, scale, shift, corner, pass, tex_xbr, row, aside, pose, vram, banks, texel_back, scene_depth;
    GLint packs_row;
    int tested; /* scene_depth is set (gl_scene.inc) */
} ModelProgram;
static GlModelMesh gl_meshes[GPU_MODEL_MESHES];
static ModelRow model_rows[MODEL_ROWS];
static uint32_t model_texels[MODEL_ROWS][POSE_WIDTH][4];
static int model_row_count;
/* MODELS_NOT_HERE: for the rest of the session, this driver did not draw the
 * sample as it should (models_try). MODELS_NOT_NOW: an error came of drawing
 * models, a moment's lack of memory it may be: until there is another context or
 * scale (models_lapse), MODELS_CHANCES times. */
enum { MODELS_NOT_NOW = 1, MODELS_NOT_HERE, MODELS_CHANCES = 3 };
static int models_refused, models_lapsed;
static int models_tried[2];     /* in this context, as models_unlinked */
static int models_unlinked[2];  /* no program in this context, without xBR and with */
static uint16_t *model_order;   /* the flush's triangles, as numbers of their meshes' vertices */
static size_t model_order_count, model_order_room;
static GLuint model_pose_texture, model_order_buffer;
static ModelProgram model_program, model_plain[4], model_check; /* model_plain: 1 with depths (Precise geometry) | 2 from VRAM */
static int model_plain_tried[2]; /* in this context: it is there, or was refused */
static ModelProgram model_packed; /* with a pack's image (models_packed) */
static int model_packed_tried;    /* as model_plain_tried: 1 without xBR, 2 with */
static int model_packed_wanted;   /* a model with one came: it is made as the next replay begins */
static GLuint model_packs_texture; /* a row a mesh, three texels an image: pack_entry, pack_size, where it is in the sheet */
static void (APIENTRY *model_slot_of_all)(GLuint, GLint, GLint, GLint, GLint); /* glVertexAttribI4i */
static unsigned model_flushes;
static int check_forgotten;
static unsigned model_bank_stamps[SOFT_GPU_BANKS]; /* SoftGpu_BankStamp as each layer took its bank whole */
static struct {
    unsigned drawn, polygons, triangles, checked, wrong_place, wrong_light, wrong_texels;
    unsigned draws, plain, deep; /* draws, those of model_plain, and of these the ones with depths */
    unsigned kept;               /* sets of kept lights put in the GPU's memory */
    unsigned vram;               /* draws of the game's own models, whose textures are VRAM's */
    unsigned packed;             /* and of these the ones with a pack's image */
    unsigned turned, grown, stale; /* flushes as a polygon's image changed, and as a mesh had another; runs drawn with others than they were gathered with */
} model_stats;

#ifdef __APPLE__
#define MODEL_VERSION "#version 150\n"
#else
#define MODEL_VERSION "#version 130\n"
#endif

static const char *model_vertex_source = MODEL_VERSION
    "uniform usampler2D pose;\n"
    "uniform int row;\n"
    "uniform int aside;\n"      /* a widescreen target's margin */
    "uniform int scale;\n"
    "uniform float shift;\n"    /* triangle()'s, and flag 64 */
    "uniform int corner;\n"
    "uniform vec2 picture_size;\n"
    "uniform vec4 scene_depth;\n" /* the depth's line in 1 / z and how much nearer, against a mod's scene; else 0 */
    "in ivec4 corner0;\n"
    "in ivec4 corner1;\n"
    "in ivec4 corner2;\n"
    "in ivec4 corner3;\n"
    "in ivec4 normal0;\n"
    "in ivec4 uv01;\n"
    "in ivec4 uv23;\n"
    "in ivec4 words;\n"
    "in ivec4 window_word;\n"
    "in ivec4 kept;\n" /* the corner's light, when the pose says it is kept */
    "noperspective out float q;\n"
    "noperspective out vec2 ppos;\n"
    "noperspective out vec2 uv;\n"
    "noperspective out vec3 rgb;\n"
    "#ifdef PLAIN\n"
    "flat out uvec4 what;\n"
    "flat out uint window;\n"
    "int flags;\n"
    "ivec4 page, mode, bounds;\n"
    "#else\n"
    "flat out int flags;\n"
    "flat out ivec4 page;\n"
    "flat out ivec4 mode;\n"
    "flat out ivec4 bounds;\n"
    "flat out ivec4 window;\n"
    "#endif\n"
    "#ifdef MODEL_PACK\n"
    "uniform isampler2D packs;\n"
    "uniform int packs_row;\n"
    "in int pack_slot;\n"
    "flat out ivec4 pack_entry;\n"
    "flat out ivec3 pack_size;\n"
    "flat out ivec2 pack_at;\n"
    "#endif\n"
    "#ifdef CHECK\n"
    "uniform vec2 check_size;\n"
    "uniform int check_place;\n"
    "flat out uvec4 checked;\n"
    "#endif\n"
    "int half_low(uint w) { return int(w << 16) >> 16; }\n"
    "int half_high(uint w) { return int(w) >> 16; }\n"
    "uvec4 pose_at(int part, int i) { return texelFetch(pose, ivec2(part * 4 + i, row), 0); }\n"
    /* t + (m . v) / 4096, rounded down: the products are up to 30 bits, their sum is not. */
    "int line(ivec3 m, ivec3 v, int t) {\n"
    "    ivec3 p = m * v, hi = p >> 12, lo = p & 4095;\n"
    "    return t + hi.x + hi.y + hi.z + ((lo.x + lo.y + lo.z) >> 12);\n"
    "}\n"
    /* (q * m + o) / 65536, rounded down: q has 17 bits and m 16. */
    "int scaled(int q, int m, int o) {\n"
    "    return ((q >> 8) * m + (o >> 8) + (((q & 255) * m + (o & 255)) >> 8)) >> 8;\n"
    "}\n"
    "int divide(int h, int z) {\n"
    "    if (h >= z * 2) return 131071;\n"
    "    int s = 0, d = z;\n"
    "    if (d < 256) { d <<= 8; s += 8; }\n"
    "    if (d < 4096) { d <<= 4; s += 4; }\n"
    "    if (d < 16384) { d <<= 2; s += 2; }\n"
    "    if (d < 32768) { d <<= 1; s += 1; }\n"
    "    int n = h << s, i = (d - 32704) >> 7;\n"
    "    int u = int(texelFetch(pose, ivec2(i, TABLE_ROW), 0).r);\n"
    "    d = (33554560 - d * u) >> 8;\n"
    "    d = (128 + d * u) >> 8;\n"
    "    n = (n * (d >> 8) + ((n * (d & 255) + 32768) >> 8)) >> 8;\n"
    "    return min(n, 131071);\n"
    "}\n"
    /* Pgxp_Exactly (pc/compat/pgxp.h): where it is to the side and ahead, in 1/16, to 1/256 of a pixel. */
    "int sixteenths(ivec3 m, ivec3 v, int t) {\n"
    "    ivec3 p = m * v, hi = p >> 12, lo = p & 4095;\n"
    "    return ((t + hi.x + hi.y + hi.z) << 4) + ((lo.x + lo.y + lo.z) >> 8);\n"
    "}\n"
    "int exactly(int side, int ahead, uint h, int offset) {\n"
    "    uint n = uint(abs(side)), d = uint(max(ahead, 1));\n"
    "    for (; h > 2047u; h >>= 1) d >>= 1;\n"
    "    n *= h;\n"
    "    d = max(d, 1u);\n"
    "    n = ((n / d) << 8) + ((n % d) << 8) / d;\n"
    "    return (side < 0 ? -int(n) : int(n)) + (offset >> 8);\n"
    "}\n"
    "ivec2 place(ivec4 v, uvec4 view) {\n"
    "    uvec4 a = pose_at(v.w, 0), b = pose_at(v.w, 1);\n"
    "    int ahead = sixteenths(ivec3(half_low(a.w), half_high(a.w), half_low(b.x)), v.xyz, int(b.w));\n"
    "    return ivec2(exactly(sixteenths(ivec3(half_low(a.x), half_high(a.x), half_low(a.y)), v.xyz, int(b.y)), ahead, view.x, int(view.y)),\n"
    "                 exactly(sixteenths(ivec3(half_high(a.y), half_low(a.z), half_high(a.z)), v.xyz, int(b.z)), ahead, view.x, int(view.z)));\n"
    "}\n"
    "int quotient;\n" /* project's last, for the depth cue */
    /* IR0: (q * a + b) / 4096, rounded down, from 0 to 4096. */
    "int cue(int q, int a, int b) { return clamp(((q >> 8) * a + (b >> 8) + (((q & 255) * a + (b & 255)) >> 8)) >> 4, 0, 4096); }\n"
    /* RTPS: where the corner stands, in whole pixels of the console; and its depth, as PGXP has it. */
    "ivec2 project(ivec4 v, uvec4 view, out float depth) {\n"
    "    uvec4 a = pose_at(v.w, 0), b = pose_at(v.w, 1);\n"
    "    ivec3 r2 = ivec3(half_low(a.w), half_high(a.w), half_low(b.x));\n"
    "    int x = line(ivec3(half_low(a.x), half_high(a.x), half_low(a.y)), v.xyz, int(b.y));\n"
    "    int y = line(ivec3(half_high(a.y), half_low(a.z), half_high(a.z)), v.xyz, int(b.z));\n"
    "    int z = line(r2, v.xyz, int(b.w));\n"
    "    int n = divide(int(view.x), clamp(z, 0, 65535));\n"
    "    quotient = n;\n"
    "    ivec2 at = ivec2(scaled(n, clamp(x, -32768, 32767), int(view.y)), scaled(n, clamp(y, -32768, 32767), int(view.z)));\n"
    /* As the CPU has it (Pgxp_Place), rounded the once: in whole numbers, which are under 2^28 for what is drawn. Floats lose
     * bits of the products, and a floor's texel here and there is another. */
    "    depth = max(float((int(b.w) << 12) + r2.x * v.x + r2.y * v.y + r2.z * v.z) / 4096.0, 1.0);\n"
    "    return clamp(at, -1024, 1023);\n"
    "}\n"
    /* NCCS; and with fog, NCDS: from there to the far colour, `fade` of 4096. */
    "ivec3 light(ivec4 n, uvec4 view1, uvec4 view2, uint tint, bool fog, int fade, ivec3 far_color) {\n"
    "    uvec4 a = pose_at(n.w, 2);\n"
    "    int l22 = half_low(pose_at(n.w, 3).x);\n"
    "    ivec3 ir = clamp(ivec3(line(ivec3(half_low(a.x), half_high(a.x), half_low(a.y)), n.xyz, 0),\n"
    "                           line(ivec3(half_high(a.y), half_low(a.z), half_high(a.z)), n.xyz, 0),\n"
    "                           line(ivec3(half_low(a.w), half_high(a.w), l22), n.xyz, 0)), 0, 32767);\n"
    "    ivec3 c = clamp(ivec3(line(ivec3(half_low(view1.x), half_high(view1.x), half_low(view1.y)), ir, int(view2.y)),\n"
    "                          line(ivec3(half_high(view1.y), half_low(view1.z), half_high(view1.z)), ir, int(view2.z)),\n"
    "                          line(ivec3(half_low(view1.w), half_high(view1.w), half_low(view2.x)), ir, int(view2.w))), 0, 32767);\n"
    "    c *= ivec3(int(tint & 255u), int((tint >> 8) & 255u), int((tint >> 16) & 255u));\n"
    "    if (!fog) return min(c >> 12, 255);\n"
    "    c <<= 4;\n"
    "    return clamp(((clamp((far_color * 4096 - c) >> 12, -32768, 32767) * fade + c) >> 12) >> 4, 0, 255);\n"
    "}\n"
    /* Which end of the texels the console leaves out (gl_picture.c, texel_left_out). */
    "int left_out(ivec2 d1, ivec2 d2, int t1, int t2) {\n"
    "    int area = d1.x * d2.y - d2.x * d1.y;\n"
    "    int across = t1 * d2.y - t2 * d1.y, down = d1.x * t2 - d2.x * t1, slope = across != 0 ? across : down;\n"
    "    if (area == 0 || slope == 0 || (slope > 0) == (area > 0)) return 1;\n"
    "    return abs(slope) >= abs(area) ? 2 : 0;\n"
    "}\n"
    "void main() {\n"
    "    uvec4 view = texelFetch(pose, ivec2(POSE_VIEW, row), 0), view1 = texelFetch(pose, ivec2(POSE_VIEW + 1, row), 0);\n"
    "    uvec4 view2 = texelFetch(pose, ivec2(POSE_VIEW + 2, row), 0), look = texelFetch(pose, ivec2(POSE_VIEW + 3, row), 0);\n"
    "    uvec4 fog = texelFetch(pose, ivec2(POSE_VIEW + 4, row), 0);\n"
    "    int kind = words.w >> 8, own = words.w & 255;\n"
    "    bool quad = (kind & 1) != 0;\n"
    "    float d0, d1, d2, depth;\n"
    "    ivec2 s0 = project(corner0, view, d0);\n"
    "    int q0 = quotient;\n"
    "    ivec2 s1 = project(corner1, view, d1);\n"
    "    int q1 = quotient;\n"
    "    ivec2 s2 = project(corner2, view, d2), at;\n"
    "    if (own == 0) { at = s0; depth = d0; quotient = q0; }\n"
    "    else if (own == 1) { at = s1; depth = d1; quotient = q1; }\n"
    "    else if (own == 2) { at = s2; depth = d2; }\n"
    "    else at = project(corner3, view, depth);\n"
    "    ivec2 t0 = uv01.xy, t1 = uv01.zw, t2 = uv23.xy, t3 = quad ? uv23.zw : uv23.xy;\n"
    "    bounds = ivec4(min(min(t0, t1), min(t2, t3)), max(max(t0, t1), max(t2, t3)));\n"
    "    if (bounds.z > bounds.x) {\n"
    "        int rule = left_out(s1 - s0, s2 - s0, t1.x - t0.x, t2.x - t0.x);\n"
    "        if (rule == 1) bounds.z--;\n"
    "        if (rule == 2) bounds.x++;\n"
    "    }\n"
    "    if (bounds.w > bounds.y) {\n"
    "        int rule = left_out(s1 - s0, s2 - s0, t1.y - t0.y, t2.y - t0.y);\n"
    "        if (rule == 1) bounds.w--;\n"
    "        if (rule == 2) bounds.y++;\n"
    "    }\n"
    /* The tint (GpuModel_Page, GpuModel_Blends): look.y has 1 it blends, 2 it says how, 4 the solid palettes, 8 depths, 16 exact places, 32 kept lights. */
    "    int tpage = words.z, clut = (look.y & 4u) != 0u ? words.y : words.x, bits = int(look.z);\n"
    "    if ((kind & 16) == 0) tpage |= bits;\n"
    "    else if ((look.y & 2u) != 0u) tpage = (tpage & ~96) | bits;\n"
    "    bool semi = (kind & 16) != 0 || (look.y & 1u) != 0u, precise = (look.y & 8u) != 0u;\n"
    "    int deep = (tpage >> 7) & 3;\n"
    "    ivec2 t = own == 0 ? t0 : own == 1 ? t1 : own == 2 ? t2 : t3;\n"
    "    ivec2 offset = ivec2(half_low(view.w) + aside, half_high(view.w));\n"
    "    at += offset;\n"
    "    vec2 position = vec2(at * scale) + shift;\n"
    "    if ((look.y & 16u) != 0u)\n"
    "        position = vec2(place(own == 0 ? corner0 : own == 1 ? corner1 : own == 2 ? corner2 : corner3, view) + offset * 256) *\n"
    "                   (float(scale) / 256.0) + shift;\n"
    "    q = precise ? 1.0 / depth : 1.0;\n"
    "    uv = precise ? vec2(t) * q : vec2(t);\n"
    "    ppos = position;\n"
    "    rgb = (look.y & 32u) != 0u ? vec3(kept.xyz) : vec3(light(normal0, view1, view2, look.x, (kind & 64) != 0,\n"
    "        cue(quotient, half_low(look.w), int(fog.x)), ivec3(fog.yzw)));\n"
    "    flags = 4 | (semi ? 2 : 0) | (precise ? 32 : 0) | (corner != 0 ? 64 : 0);\n"
    "#ifdef MODEL_PACK\n"
    "    pack_entry = ivec4(0);\n"
    "    pack_size = ivec3(1);\n"
    "    pack_at = ivec2(0);\n"
    "    if (pack_slot > 0) {\n"
    "        flags |= 8;\n"
    "        ivec2 told = ivec2(pack_slot % " PACKS_TEXT(PACKS_ACROSS) " * 3, packs_row + pack_slot / " PACKS_TEXT(PACKS_ACROSS) ");\n"
    "        pack_entry = texelFetch(packs, told, 0);\n"
    "        pack_size = texelFetch(packs, told + ivec2(1, 0), 0).xyz;\n"
    "        pack_at = texelFetch(packs, told + ivec2(2, 0), 0).xy;\n"
    "    }\n"
    "#endif\n"
    "    page = ivec4((tpage & 15) * 64, ((tpage >> 4) & 1) * 256, (clut & 63) * 16, (clut >> 6) & 511);\n"
    "    mode = ivec4(deep == 3 ? 2 : deep, (tpage >> 5) & 3, int(look.y >> 8) & 255, int(look.y >> 16) & 255);\n"
    "#ifdef PLAIN\n"
    "    int texel_bits = 4 << mode.x;\n"
    "    what = uvec4(page.x * 16 | page.y << 16, page.z | page.w << 16, bounds.x | bounds.y << 8 | bounds.z << 16 | bounds.w << 24,\n"
    "                 texel_bits | (flags & 3) << 5 | ((1 << texel_bits) - 1) << 8 | mode.y << 16 | mode.z << 18 | mode.w << 24);\n"
    "    window = uint(window_word.x * 8 | window_word.y << 11 | (window_word.z & window_word.x) << 19 | (window_word.w & window_word.y) << 27);\n"
    "#else\n"
    "    window = ivec4(window_word.xy * 8, (window_word.zw & window_word.xy) * 8);\n"
    "#endif\n"
    "    gl_Position = vec4(position.x / picture_size.x * 2.0 - 1.0, position.y / picture_size.y * 2.0 - 1.0,\n"
    "                       scene_depth.y != 0.0 ? clamp(scene_depth.x + scene_depth.y / max(depth - scene_depth.z, 1.0), -1.0, 1.0) : 0.0, 1.0);\n"
    "#ifdef CHECK\n"
    "    ivec3 lit = ivec3(rgb + 0.5);\n"
    "    checked = uvec4(uint(at.x & 65535) | uint(at.y & 65535) << 16, uint(lit.x | lit.y << 8 | lit.z << 16),\n"
    "                    uint(bounds.x | bounds.y << 8 | bounds.z << 16) | uint(bounds.w) << 24, uint(tpage) | uint(clut) << 16);\n"
    "    if (check_place != 0) checked = uvec4(place(own == 0 ? corner0 : own == 1 ? corner1 : own == 2 ? corner2 : corner3, view), 0, 0);\n"
    "    gl_PointSize = 1.0;\n"
    "    gl_Position = vec4((vec2(gl_VertexID & 1023, gl_VertexID >> 10) + 0.5) / check_size * 2.0 - 1.0, 0.0, 1.0);\n"
    "#endif\n"
    "}\n";

static const char *model_check_source = MODEL_VERSION
    "flat in uvec4 checked;\n"
    "out uvec4 fragment;\n"
    "void main() { fragment = checked; }\n";

static int model_link(ModelProgram *p, const char *fragment, const char *vertex_defines, const char *defines)
{
    static const char *const others[6] = {"scratch", "entry_map", "place_map", "pack", "glyphs", "captured"}; /* 1, 3 to 7 */
    static const char *const names[11] = {"corner0", "corner1", "corner2", "corner3", "normal0", "uv01", "uv23", "words", "window_word", "kept", "pack_slot"};
    char view[96];
    GLuint vs, fs, made;
    GLint ok = 0;
    int i;
    snprintf(view, sizeof(view), "#define POSE_VIEW %d\n#define TABLE_ROW %d\n%s", POSE_VIEW, MODEL_ROWS, vertex_defines);
    vs = compile(GL_VERTEX_SHADER, model_vertex_source, view, NULL);
    fs = vs ? compile(GL_FRAGMENT_SHADER, fragment, defines, fragment == plain_fragment_source ? plain_extension(NULL) : NULL) : 0;
    if (!fs) {
        if (vs) gl_DeleteShader(vs);
        return 0;
    }
    made = gl_CreateProgram();
    gl_AttachShader(made, vs);
    gl_AttachShader(made, fs);
    for (i = 0; i < 11; i++) gl_BindAttribLocation(made, (GLuint)i, names[i]);
    gl_LinkProgram(made);
    gl_DeleteShader(vs);
    gl_DeleteShader(fs);
    gl_GetProgramiv(made, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        gl_GetProgramInfoLog(made, sizeof(log), NULL, log);
        fprintf(stderr, "memories-pc: OpenGL picture: models: %s\n", log);
        gl_DeleteProgram(made);
        return 0;
    }
    p->name = made;
    p->picture_size = gl_GetUniformLocation(made, "picture_size");
    p->scale = gl_GetUniformLocation(made, "scale");
    p->shift = gl_GetUniformLocation(made, "shift");
    p->corner = gl_GetUniformLocation(made, "corner");
    p->pass = gl_GetUniformLocation(made, "pass");
    p->tex_xbr = gl_GetUniformLocation(made, "tex_xbr");
    p->row = gl_GetUniformLocation(made, "row");
    p->aside = gl_GetUniformLocation(made, "aside");
    p->pose = gl_GetUniformLocation(made, "pose");
    p->vram = gl_GetUniformLocation(made, "vram");
    p->banks = gl_GetUniformLocation(made, "banks");
    p->texel_back = gl_GetUniformLocation(made, "texel_back");
    p->scene_depth = gl_GetUniformLocation(made, "scene_depth");
    p->packs_row = gl_GetUniformLocation(made, "packs_row");
    /* The samplers no model needs, each on the unit it has in the picture's program: left on 0, where VRAM is, one that a
     * driver keeps would be of another type than it, which no draw may have. */
    gl_UseProgram(made);
    for (i = 0; i < 6; i++) gl_Uniform1i(gl_GetUniformLocation(made, others[i]), i ? i + 2 : 1);
    gl_Uniform1i(gl_GetUniformLocation(made, "packs"), PACKS_UNIT);
    gl_UseProgram(program);
    return 1;
}

static void sheet_drop(PackedMesh *k)
{
    if (!k->sheet) return;
    glDeleteTextures(1, &k->sheet);
    sheets_bytes -= (size_t)k->w * (size_t)k->h * 4;
    k->sheet = 0;
}

static void model_unpack(GlModelMesh *g)
{
    PackedMesh *k = g->packed;
    if (!k) return;
    if (k->listed) { /* the next one begins without it */
        glBindVertexArray_(g->array);
        gl_DisableVertexAttribArray(10);
        glBindVertexArray_(vertex_array);
    }
    if (k->buffer) gl_DeleteBuffers(1, &k->buffer);
    sheet_drop(k);
    free(k->slot);
    free(k);
    g->packed = NULL;
}

static void model_drop(GlModelMesh *g)
{
    model_unpack(g);
    if (g->buffer) gl_DeleteBuffers(1, &g->buffer);
    if (g->kept_buffer) gl_DeleteBuffers(1, &g->kept_buffer);
    if (g->array) glDeleteVertexArrays_(1, &g->array);
    free(g->first);
    memset(g, 0, sizeof(*g));
}

static int models_ready(void);
static int models_packed(void);
static int bind_pack_entry(int entry); /* gl_picture.c, these two */
static int fitted(int side);
static void models_refuse(int how, const char *why)
{
    if (models_refused) return;
    models_refused = how;
    fprintf(stderr, "memories-pc: OpenGL picture: 3D models on the GPU off for %s, their polygons are drawn as with the setting off: "
            "%s (%s)\n", how == MODELS_NOT_HERE ? "this session" : "now", why, (const char *)glGetString(GL_RENDERER));
}

/* Another context or scale: other memory. */
static void models_lapse(void)
{
    if (models_refused != MODELS_NOT_NOW || models_lapsed == MODELS_CHANCES) return;
    models_lapsed++;
    models_refused = models_tried[0] = models_tried[1] = 0;
}

/* No error left from before. Some drivers without a context give one for ever. */
static void models_quiet(void)
{
    int i;
    for (i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) continue;
}

/* The mesh's vertices in the GPU's memory, put there when it is first drawn. */
static GlModelMesh *model_mesh(GlModelMesh *g, const GpuModelMesh *m)
{
    ModelVertex *out;
    int i, k, own, count = 0;
    if (g->generation == m->generation) return g->buffer ? g : NULL;
    model_drop(g);
    g->generation = m->generation;
    for (i = 0; i < m->polygon_count; i++) count += m->polygons[i].kind & GPU_MODEL_QUAD ? 4 : 3;
    if (count > 0x10000) return NULL; /* its triangles are 16-bit numbers */
    out = calloc((size_t)count, sizeof(*out));
    g->first = malloc((size_t)m->polygon_count * sizeof(*g->first));
    if (!out || !g->first) {
        free(out);
        return NULL;
    }
    for (i = 0, count = 0; i < m->polygon_count; i++) {
        const GpuModelPolygon *p = &m->polygons[i];
        const int corners = p->kind & GPU_MODEL_QUAD ? 4 : 3;
        g->first[i] = (uint16_t)count;
        g->deep |= (p->page >> 7 & 3) > 1;
        for (own = 0; own < corners; own++) {
            ModelVertex *v = &out[count++];
            const GpuModelVector *n = &m->normals[p->normal[own]];
            for (k = 0; k < 4; k++) {
                const int c = k < corners ? k : 2;
                const GpuModelVector *at = &m->vertices[p->vertex[c]];
                v->corner[k][0] = at->x;
                v->corner[k][1] = at->y;
                v->corner[k][2] = at->z;
                v->corner[k][3] = (int16_t)at->part;
                v->uv[k * 2] = (uint8_t)p->uv[c];
                v->uv[k * 2 + 1] = (uint8_t)(p->uv[c] >> 8);
            }
            v->normal[0] = n->x;
            v->normal[1] = n->y;
            v->normal[2] = n->z;
            v->normal[3] = (int16_t)n->part;
            v->words[0] = p->clut;
            v->words[1] = (uint16_t)GpuModel_SolidClut(p->clut);
            v->words[2] = p->page;
            v->words[3] = (uint16_t)(own | p->kind << 8);
            for (k = 0; k < 4; k++) v->window[k] = (uint8_t)(p->window >> (k * 5) & 0x1f);
        }
    }
    gl_GenBuffers(1, &g->buffer);
    gl_GenBuffers(1, &g->kept_buffer);
    glGenVertexArrays_(1, &g->array);
    models_quiet();
    glBindVertexArray_(g->array);
    gl_BindBuffer(GL_ARRAY_BUFFER, g->buffer);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)count * sizeof(*out)), out, GL_STATIC_DRAW);
    for (i = 0; i < 9; i++) gl_EnableVertexAttribArray((GLuint)i);
    for (i = 0; i < 4; i++)
        gl_VertexAttribIPointer((GLuint)i, 4, GL_SHORT, sizeof(*out), (const void *)(offsetof(ModelVertex, corner) + (size_t)i * 8));
    gl_VertexAttribIPointer(4, 4, GL_SHORT, sizeof(*out), (const void *)offsetof(ModelVertex, normal));
    gl_VertexAttribIPointer(5, 4, GL_UNSIGNED_BYTE, sizeof(*out), (const void *)offsetof(ModelVertex, uv));
    gl_VertexAttribIPointer(6, 4, GL_UNSIGNED_BYTE, sizeof(*out), (const void *)(offsetof(ModelVertex, uv) + 4));
    gl_VertexAttribIPointer(7, 4, GL_UNSIGNED_SHORT, sizeof(*out), (const void *)offsetof(ModelVertex, words));
    gl_VertexAttribIPointer(8, 4, GL_UNSIGNED_BYTE, sizeof(*out), (const void *)offsetof(ModelVertex, window));
    /* None is kept yet; no program's input is without an array. */
    memset(out, 0, (size_t)count * sizeof(uint32_t));
    gl_BindBuffer(GL_ARRAY_BUFFER, g->kept_buffer);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)count * sizeof(uint32_t)), out, GL_STREAM_DRAW);
    gl_EnableVertexAttribArray(9);
    gl_VertexAttribIPointer(9, 4, GL_UNSIGNED_BYTE, sizeof(uint32_t), (const void *)0);
    gl_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, model_order_buffer); /* the array keeps it; its words are each flush's */
    glBindVertexArray_(vertex_array);
    gl_BindBuffer(GL_ARRAY_BUFFER, 0);
    free(out);
    if (glGetError() != GL_NO_ERROR) { /* no room in video memory, say */
        model_drop(g);
        models_refuse(MODELS_NOT_NOW, "a model could not be put in its memory");
        return NULL;
    }
    LOG(LOG_FRAMES, "OpenGL picture: a model of %d polygons is drawn by the GPU, its textures in %s", m->polygon_count,
        m->vram ? "VRAM" : "a bank"); /* its first time */
    return g;
}

/* The lights a pose keeps, a word a vertex, when they are not those there already: they change as the game lights the
 * model anew, once in a battle or so. */
static void model_kept(GlModelMesh *g, const GpuModelPose *p)
{
    static uint32_t *words;
    static int room;
    const GpuModelMesh *m = p->mesh;
    int i, k, count = 0;
    if (!p->kept || g->kept_stamp == p->lights_stamp) return;
    for (i = 0; i < m->polygon_count; i++) count += m->polygons[i].kind & GPU_MODEL_QUAD ? 4 : 3;
    if (count > room) {
        uint32_t *more = realloc(words, (size_t)count * sizeof(*more));
        if (!more) return;
        words = more;
        room = count;
    }
    for (i = 0, count = 0; i < m->polygon_count; i++)
        for (k = 0; k < (m->polygons[i].kind & GPU_MODEL_QUAD ? 4 : 3); k++) words[count++] = p->lights[m->polygons[i].normal[k]];
    gl_BindBuffer(GL_ARRAY_BUFFER, g->kept_buffer);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)count * sizeof(*words)), words, GL_STREAM_DRAW);
    gl_BindBuffer(GL_ARRAY_BUFFER, buffer); /* the runs' vertices, as flush_runs has it */
    g->kept_stamp = p->lights_stamp;
    model_stats.kept++;
}

/* A pose as the vertex shader reads it, drawn with the drawing offset given. */
static void pose_texels(const GpuModelPose *p, int offset_x, int offset_y, uint32_t (*texels)[4])
{
    int i;
    for (i = 0; i < p->mesh->parts; i++) memcpy(texels[i * 4], p->part[i], sizeof(p->part[i]));
    texels[POSE_VIEW][0] = p->h & 0xffffu;
    texels[POSE_VIEW][1] = p->ofx;
    texels[POSE_VIEW][2] = p->ofy;
    texels[POSE_VIEW][3] = (uint16_t)offset_x | (uint32_t)(uint16_t)offset_y << 16;
    memcpy(texels[POSE_VIEW + 1], p->color, 5 * sizeof(uint32_t));
    memcpy(&texels[POSE_VIEW + 2][1], p->back, 3 * sizeof(uint32_t));
    texels[POSE_VIEW + 3][0] = p->rgb;
    texels[POSE_VIEW + 3][1] = (p->semi ? 1u : 0u) | (p->active ? 2u : 0u) | (p->solid ? 4u : 0u) |
                               (Settings_Get(SET_PGXP) ? 8u : 0u) | (p->exact ? 16u : 0u) | (p->kept ? 32u : 0u) | (uint32_t)p->bank << 8 | (uint32_t)p->fade << 16;
    texels[POSE_VIEW + 3][2] = p->page_bits;
    texels[POSE_VIEW + 3][3] = p->dqa & 0xffffu;
    texels[POSE_VIEW + 4][0] = p->dqb;
    memcpy(&texels[POSE_VIEW + 4][1], p->far_color, 3 * sizeof(uint32_t));
}

/* The pose's row of this flush, made if it has none: -1 when they are all taken. */
static int model_row(const GpuModelPose *p)
{
    ModelRow *r;
    int i;
    for (i = model_row_count - 1; i >= 0; i--) {
        r = &model_rows[i];
        if (r->pose == p->number && r->offset_x == state.offset_x && r->offset_y == state.offset_y) return i;
    }
    if (model_row_count == MODEL_ROWS) return -1;
    r = &model_rows[model_row_count];
    r->pose = p->number;
    r->offset_x = state.offset_x;
    r->offset_y = state.offset_y;
    pose_texels(p, state.offset_x, state.offset_y, model_texels[model_row_count]);
    return model_row_count++;
}

static int scene_on; /* gl_scene.inc */
static void model_run(int row, int slot, int bank, int pack, size_t first, size_t count, int subtractive, int target)
{
    Run *run;
    if (run_count == run_room) {
        size_t room = run_room ? run_room * 2 : 64;
        Run *more = realloc(runs, room * sizeof(*runs));
        if (!more) return;
        runs = more;
        run_room = room;
    }
    run = &runs[run_count++];
    memset(run, 0, sizeof(*run));
    run->first = vertex_count; /* it has none of the picture's */
    run->clip[0] = state.clip_x1;
    run->clip[1] = state.clip_y1;
    run->clip[2] = state.clip_x2;
    run->clip[3] = state.clip_y2;
    run->subtractive = subtractive;
    run->wide = target;
    run->model = slot + 1;
    run->model_row = row;
    run->model_bank = bank;
    run->model_pack = pack;
    run->model_stamp = gl_meshes[slot].packed ? gl_meshes[slot].packed->stamp : 0;
    run->model_first = first;
    run->model_count = count;
    run->depth = scene_on;
}

static void gp0(const uint32_t *words, size_t count);

/* A polygon's triangles into the flush's order. */
static void model_polygon(const GlModelMesh *g, uint16_t which)
{
    const uint16_t v = g->first[which & 0x3fff];
    uint16_t *to = model_order + model_order_count;
    if (which & 0x4000) {
        *to++ = v;
        *to++ = (uint16_t)(v + 1);
        *to++ = (uint16_t)(v + 2);
    }
    if (which & 0x8000) {
        *to++ = (uint16_t)(v + 1);
        *to++ = (uint16_t)(v + 2);
        *to++ = (uint16_t)(v + 3);
    }
    model_order_count = (size_t)(to - model_order);
}

/* The triangles from `first` on: a run, or one in the picture and one in the widescreen target. */
static void model_runs(const GpuModelPose *p, int row, int slot, int pack, size_t first, int subtractive, int t)
{
    if (model_order_count == first) return;
    model_run(row, slot, p->bank, pack, first, model_order_count - first, subtractive, -1);
    if (t < 0) return;
    state.clip_x2 += 2 * wide[t].margin;
    model_run(row, slot, p->bank, pack, first, model_order_count - first, subtractive, t);
    state.clip_x2 -= 2 * wide[t].margin;
}

/* --- packs' images --- */

/* One image into the sheet at its place, the pack's in memory as bind_pack_entry has it. */
static void sheet_put(const PackedMesh *k, int slot)
{
    const unsigned char *rgba;
    int w, h, left, width, rows, per;
    if (!TexturePack_EntryImage(k->entry[slot], &rgba, &w, &h, &left, &width, &rows, &per)) return;
    glTexSubImage2D(GL_TEXTURE_2D, 0, k->at[slot][0], k->at[slot][1], w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

/* A place for an image of the list in a sheet of `w` x `h`, in rows from the top. */
static int sheet_place(PackedMesh *k, int slot, int image_w, int image_h, int w, int h)
{
    if (image_w > w) return 0;
    if (k->x + image_w > w) {
        k->y += k->row;
        k->x = k->row = 0;
    }
    if (k->y + image_h > h) return 0;
    k->at[slot][0] = k->x;
    k->at[slot][1] = k->y;
    k->x += image_w;
    if (image_h > k->row) k->row = image_h;
    return 1;
}

static int (*sheet_sizes)[2]; /* of each image, while a sheet is laid out */
static int sheet_taller(const void *a, const void *b)
{
    const int i = *(const int *)a, j = *(const int *)b;
    return sheet_sizes[i][1] != sheet_sizes[j][1] ? sheet_sizes[j][1] - sheet_sizes[i][1] : i - j;
}

/* Whether all sheets may have `bytes` more: those of models that were not drawn of late go for it, the longest unused first. */
static int sheets_room(size_t bytes)
{
    static size_t most;
    if (!most) {
        const char *env = getenv("MEMORIES_GPU_MODELS_SHEETS_KB"); /* for the tests */
        most = env && atoi(env) > 0 ? (size_t)atoi(env) << 10 : SHEETS_MOST;
    }
    while (sheets_bytes + bytes > most) {
        GlModelMesh *oldest = NULL;
        int i;
        for (i = 0; i < GPU_MODEL_MESHES; i++) {
            const PackedMesh *k = gl_meshes[i].packed;
            if (k && k->sheet && pack_replays - k->replay > 1 && (!oldest || pack_replays - k->replay > pack_replays - oldest->packed->replay)) oldest = &gl_meshes[i];
        }
        if (!oldest) return 0;
        model_unpack(oldest); /* no run of this replay's is of it */
    }
    return 1;
}

/* All images of the list into a sheet no larger than they need, the tallest first, or, as it is not the first, with room for a
 * few more. 0: none can be had. */
static int sheet_made(PackedMesh *k)
{
    static int sizes[PACKS_MOST][2], order[PACKS_MOST];
    const int most = fitted(SHEET_SIDE), had = k->sheet != 0;
    const unsigned char *rgba;
    size_t area = 0;
    int i, w = 0, h = 0, widest = 1, left, width, rows, per, from, to, one;
    sheet_drop(k);
    for (i = 1; i <= k->count; i++) {
        sizes[i][0] = sizes[i][1] = 0; /* one that cannot be had has no texel that asks for it */
        order[i] = i;
        if (!TexturePack_EntryImage(k->entry[i], &rgba, &sizes[i][0], &sizes[i][1], &left, &width, &rows, &per)) continue;
        area += (size_t)sizes[i][0] * (size_t)sizes[i][1];
        if (sizes[i][0] > widest) widest = sizes[i][0];
    }
    sheet_sizes = sizes;
    qsort(order + 1, (size_t)k->count, sizeof(*order), sheet_taller);
    /* Of some forty widths about the square's the one that leaves the least empty; then once more, to stay. */
    for (to = 64; (size_t)to * (size_t)to < area; to += 64) continue;
    from = to / 2 > widest ? to / 2 : widest;
    for (one = from; one <= most && (one <= to * 2 || !w); one += to > 1280 ? to / 32 & ~7 : 32) {
        k->x = k->y = k->row = 0;
        for (i = 1; i <= k->count; i++) if (!sheet_place(k, order[i], sizes[order[i]][0], sizes[order[i]][1], one, most)) break;
        if (i <= k->count || (w && (size_t)one * (size_t)(k->y + k->row) >= (size_t)w * (size_t)h)) continue;
        w = one;
        h = k->y + k->row;
    }
    if (!w) return 0;
    k->x = k->y = k->row = 0;
    for (i = 1; i <= k->count; i++) sheet_place(k, order[i], sizes[order[i]][0], sizes[order[i]][1], w, h);
    if (had) h += h / 4;
    h = (h + 31) & ~31;
    if (h > most) h = most;
    if (!sheets_room((size_t)w * (size_t)h * 4)) return 0;
    models_quiet();
    gl_ActiveTexture(GL_TEXTURE5);
    k->sheet = make_texture(GL_RGBA8, w, h, GL_RGBA, GL_UNSIGNED_BYTE);
    for (i = 1; i <= k->count; i++) sheet_put(k, i);
    gl_ActiveTexture(GL_TEXTURE0);
    k->w = w;
    k->h = h;
    sheets_bytes += (size_t)w * (size_t)h * 4;
    if (glGetError() != GL_NO_ERROR) { /* no memory for it */
        sheet_drop(k);
        return 0;
    }
    k->area = area;
    return 1;
}

/* The images of the list from place `from` on into the sheet: where it has room, or another one with all of them. Else they are drawn
 * apart (MEMORIES_GPU_MODELS_CHECK=apart: always). */
static void sheet_add(PackedMesh *k, int from)
{
    const unsigned char *rgba;
    int slot, w, h, left, width, rows, per;
    if (packs_check == PACKS_APART) k->apart = 1;
    if (k->apart) return;
    for (slot = from; k->sheet && slot <= k->count; slot++)
        if (TexturePack_EntryImage(k->entry[slot], &rgba, &w, &h, &left, &width, &rows, &per) && (k->area += (size_t)w * (size_t)h, !sheet_place(k, slot, w, h, k->w, k->h))) break;
    if (k->sheet && slot > k->count) {
        gl_ActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, k->sheet);
        for (slot = from; slot <= k->count; slot++) sheet_put(k, slot);
        gl_ActiveTexture(GL_TEXTURE0);
    } else if (!sheet_made(k)) {
        k->apart = 1;
        LOG(LOG_FRAMES, "OpenGL picture: a model's %d images of a texture pack do not fit in one, with %u KB of others: drawn one by one", k->count, (unsigned)(sheets_bytes >> 10));
        return;
    }
    LOG(LOG_FRAMES, "OpenGL picture: a model's %d images of a texture pack are in one of %d x %d, %u%% full; %u KB of them in all", k->count, k->w, k->h,
        (unsigned)((uint64_t)k->area * 100 / ((uint64_t)k->w * (uint64_t)k->h)), (unsigned)(sheets_bytes >> 10));
}

/* What the shader is told of each image of a mesh: again when there is another. */
static void packs_told(const PackedMesh *k, int mesh)
{
    static int32_t told[PACKS_MOST * 3][4];
    const int rows_told = k->count / PACKS_ACROSS + 1;
    int slot;
    memset(told, 0, (size_t)rows_told * PACKS_ACROSS * 3 * sizeof(*told));
    for (slot = 1; slot <= k->count; slot++) {
        const unsigned char *rgba;
        int32_t(*to)[4] = &told[slot * 3];
        int w, h, left, width, rows, per;
        if (!TexturePack_EntryImage(k->entry[slot], &rgba, &w, &h, &left, &width, &rows, &per)) continue;
        to[0][0] = TexturePack_EntryHead(k->entry[slot]);
        to[0][1] = left;
        to[0][2] = width;
        to[0][3] = rows;
        to[1][0] = k->apart ? fitted(w) : w; /* its own texture may be smaller than it (bind_pack_entry) */
        to[1][1] = k->apart ? fitted(h) : h;
        to[1][2] = per;
        to[2][0] = k->apart ? 0 : k->at[slot][0];
        to[2][1] = k->apart ? 0 : k->at[slot][1];
    }
    gl_ActiveTexture(GL_TEXTURE0 + PACKS_UNIT);
    if (!model_packs_texture) model_packs_texture = make_texture(GL_RGBA32I, PACKS_ACROSS * 3, GPU_MODEL_MESHES * PACKS_ROWS, GL_RGBA_INTEGER, GL_INT);
    glBindTexture(GL_TEXTURE_2D, model_packs_texture);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, mesh * PACKS_ROWS, PACKS_ACROSS * 3, rows_told, GL_RGBA_INTEGER, GL_INT, told);
    gl_ActiveTexture(GL_TEXTURE0);
}

/* The most images a mesh may have; fewer with MEMORIES_GPU_MODELS_PACKS, for the tests. */
static int packs_most(void)
{
    static int most;
    if (!most) {
        const char *env = getenv("MEMORIES_GPU_MODELS_PACKS");
        most = env && atoi(env) > 0 && atoi(env) < PACKS_MOST ? atoi(env) : PACKS_MOST - 1;
    }
    return most;
}

static int model_entry(const GpuModelPose *p, int polygon)
{
    const GpuModelTexel at = GpuModel_FirstTexel(p, &p->mesh->polygons[polygon]);
    const int entry = TexturePack_EntryFor(at.page_x, at.page_y, at.depth, at.clut_x, at.clut_y, at.u, at.v);
    return entry > 0 ? entry : 0;
}

/* Whether a mesh's images are no more than that, asked before it is first posed (GpuModel_SetPackFits): past it the drivers make its
 * polygons, with all that Precise geometry gives them. */
static int packs_fit(const GpuModelPose *p)
{
    static uint8_t seen[0x10001 / 8 + 1];
    int i, count = 0;
    memset(seen, 0, sizeof(seen));
    for (i = 0; i < p->mesh->polygon_count; i++) {
        const int entry = model_entry(p, i);
        if (!entry || entry > 0x10000 || seen[entry >> 3] >> (entry & 7) & 1) continue;
        seen[entry >> 3] |= (uint8_t)(1 << (entry & 7));
        count++;
    }
    if (count <= packs_most()) return 1;
    LOG(LOG_FRAMES, "OpenGL picture: a model has %d images of a texture pack, and %d are the most: its polygons are the CPU's", count, packs_most());
    return 0;
}

static uint16_t *model_asked; /* the polygons of the stretch being drawn, and the images they have */
static size_t model_asked_room;

/* Its images are let go whole, as half of a change may have been made, and it is the drivers' from its next pose on (GpuModel_Begin). */
static int model_pack_fails(GlModelMesh *g, const GpuModelPose *p)
{
    if (g->packed) {
        if (run_count) flush_runs();
        model_unpack(g);
    }
    GpuModel_PackRefused(p);
    LOG(LOG_FRAMES, "OpenGL picture: a model has more than %d images of a texture pack by now, or there is no memory: its polygons are the CPU's", packs_most());
    return 0;
}

/* Runs gathered with what a mesh's images were are drawn before it changes. */
static void model_pack_flush(PackedMesh *k, unsigned *count)
{
    if (k->runs && k->flushes == stats.flushes && run_count) {
        ++*count;
        flush_runs();
    }
    k->runs = 0;
}

/* Which images the polygons `which` of a pose have now, as polygon() asks for each. 0: too many, or no memory; then its polygons are the
 * picture's own. A flush first when what was gathered was to be drawn with others. */
static int model_pack(GlModelMesh *g, const GpuModelPose *p, int mesh, const uint16_t *which, size_t count)
{
    PackedMesh *k = g->packed;
    size_t i;
    int found, changed = 0, listed, slot, again;
    if (k && k->generation != TexturePack_Generation()) {
        if (run_count) flush_runs();
        model_unpack(g);
        k = NULL;
    }
    if (!k) {
        if (!(k = g->packed = calloc(1, sizeof(*k)))) return model_pack_fails(g, p);
        k->generation = TexturePack_Generation();
        k->stamp = ++pack_stamps;
        if (!(k->slot = calloc((size_t)p->mesh->polygon_count, sizeof(*k->slot)))) return model_pack_fails(g, p);
        changed = 1;
    }
    k->replay = pack_replays;
    again = packs_check == PACKS_AGAIN && k->runs && k->flushes == stats.flushes; /* in one replay as if the first polygon had another image, in the next as if the last image were new */
    listed = again && k->count && pack_replays & 1 ? k->count - 1 : k->count;
    for (i = 0; i < count; i++) {
        const int polygon = which[i] & 0x3fff, entry = model_entry(p, polygon);
        int was = k->slot[polygon];
        if (again && !i && !(pack_replays & 1)) was = -1;
        found = was < 0 ? 0 : was;
        if (!entry) found = 0;
        else if (!found || k->entry[found] != entry) {
            for (found = 1; found <= k->count && k->entry[found] != entry; found++) continue;
            if (found > k->count) {
                if (k->count == packs_most()) return model_pack_fails(g, p);
                k->entry[++k->count] = entry;
            }
        }
        if (found != was) {
            model_pack_flush(k, &model_stats.turned); /* what was drawn with it in this flush had the other */
            k->stamp = ++pack_stamps;
            k->slot[polygon] = (uint16_t)found;
            changed = 1;
        }
    }
    if (k->count > listed) {
        model_pack_flush(k, &model_stats.grown); /* they may move in the sheet */
        k->stamp = ++pack_stamps;
        sheet_add(k, listed + 1);
        packs_told(k, mesh);
        glBindTexture(GL_TEXTURE_2D, vram_texture);
    }
    if (changed) {
        static uint16_t *corners;
        static size_t room;
        size_t to = 0;
        if (room < (size_t)p->mesh->polygon_count * 4) {
            uint16_t *more = realloc(corners, (size_t)p->mesh->polygon_count * 4 * sizeof(*more));
            if (!more) return model_pack_fails(g, p);
            corners = more;
            room = (size_t)p->mesh->polygon_count * 4;
        }
        for (slot = 0; slot < p->mesh->polygon_count; slot++)
            for (found = p->mesh->polygons[slot].kind & GPU_MODEL_QUAD ? 4 : 3; found; found--) corners[to++] = k->slot[slot];
        if (!k->buffer) {
            gl_GenBuffers(1, &k->buffer);
            glBindVertexArray_(g->array);
            gl_BindBuffer(GL_ARRAY_BUFFER, k->buffer);
            gl_VertexAttribIPointer(10, 1, GL_UNSIGNED_SHORT, 0, NULL);
            glBindVertexArray_(vertex_array);
        }
        gl_BindBuffer(GL_ARRAY_BUFFER, k->buffer);
        gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(to * sizeof(*corners)), corners, GL_STREAM_DRAW);
        gl_BindBuffer(GL_ARRAY_BUFFER, buffer);
    }
    k->runs++;
    k->flushes = stats.flushes;
    return 1;
}

/* Whether those polygons have the images they were last drawn with. */
static int model_pack_same(const GlModelMesh *g, const GpuModelPose *p, const uint16_t *which, size_t count)
{
    const PackedMesh *k = g->packed;
    size_t i;
    if (!k || k->generation != TexturePack_Generation()) return 0;
    for (i = 0; i < count; i++) {
        const int slot = k->slot[which[i] & 0x3fff], entry = model_entry(p, which[i] & 0x3fff);
        if (slot ? k->entry[slot] != entry : entry != 0) return 0;
    }
    return 1;
}

/* The images of all that a marker draws: its stretch and the edges that go with it. For the first stretch of a pose in a replay, and when
 * one is another than it was, those of all the mesh are asked for, also of what does not face us: its next stretch and its next pose then
 * find them there. A change under a draw that waits ends the drawing of a list in its middle, and with the samples in a phone's tiles
 * the edges drawn so far lose theirs there. */
static int model_pack_all(GlModelMesh *g, const GpuModelPose *p, int mesh, const uint32_t *data, int alone, int edge, int last_edge)
{
    const int begins = !g->packed || g->packed->replay != pack_replays || g->packed->pose != p->number;
    size_t count = 0, i;
    const size_t most = (size_t)p->mesh->polygon_count, room = (size_t)(alone ? 0 : data[2]) + (size_t)p->edge_count + most;
    if (room > model_asked_room) {
        uint16_t *more = realloc(model_asked, room * 2 * sizeof(*more));
        if (!more) return model_pack_fails(g, p);
        model_asked = more;
        model_asked_room = room * 2;
    }
    if (!alone) {
        memcpy(model_asked, p->order + data[1], data[2] * sizeof(*model_asked));
        count = data[2];
        edge = GpuModel_FirstEdge(p, data[1]);
        last_edge = data[1] + data[2] == (uint32_t)p->count ? p->edge_count : GpuModel_FirstEdge(p, data[1] + data[2]);
    }
    for (; edge < last_edge; edge++) model_asked[count++] = p->edges[edge].polygon;
    if (packs_check == PACKS_AGAIN || (!begins && model_pack_same(g, p, model_asked, count))) {
        if (!model_pack(g, p, mesh, model_asked, count)) return 0;
    } else {
        for (i = 0; i < most; i++) model_asked[count + i] = (uint16_t)i;
        if (!model_pack(g, p, mesh, model_asked + count, most)) return 0;
    }
    g->packed->pose = p->number;
    g->packed->some = 0;
    for (i = 0; i < count; i++) g->packed->some |= g->packed->slot[model_asked[i] & 0x3fff];
    return 1;
}

/* The marker whose data words are at `data`, into the picture and the
 * widescreen target. */
static void model_draw(const uint32_t *data)
{
    int edge = 0, last_edge = 0;
    const GpuModelPose *alone = GpuModel_EdgesAlone(data, &edge, &last_edge), *p = alone ? alone : GpuModel_Pose(data);
    const uint32_t *list;
    GlModelMesh *g = NULL;
    uint32_t clut = 0, page = 0, i;
    size_t first, from, room;
    int slot, row, t, painted, subtractive, pack = 0;
    if (!p || scene_hiding) return;
    slot = GpuModel_Slot(p);
    subtractive = p->semi && p->page_bits == 0x40u;
    painted = GpuModel_Painted(p);
    /* A window the game left set is every polygon's until one of the model's own takes it away; and cards that began to
     * burn since the pose was made take its polygons one by one. A pack's texel may be there where the console has none,
     * which does not blend: under a tint that subtracts, each polygon's take turns with the others'. */
    if (!models_ready() || (painted && (subtractive || !models_packed())) || SoftGpu_FadeRegions() || state.window_mask_x || state.window_mask_y ||
        !(g = model_mesh(&gl_meshes[slot], p->mesh)) || (painted && !model_pack_all(g, p, slot, data, alone != NULL, edge, last_edge))) {
        size_t total = GpuModel_Expand(data, GPU_MODEL_ROOM_PICTURE, &list);
        const uint32_t *kept = batch_words;
        if (alone) return;
        batch_words = NULL; /* no precise vertices for these */
        gp0(list, total);
        batch_words = kept;
        return;
    }
    t = wide_target(); /* first: a new one is made from what the picture holds before the model */
    if ((row = model_row(p)) < 0) {
        flush_runs();
        row = model_row(p);
    }
    first = from = model_order_count;
    if (painted) pack = g->packed->some && !g->packed->apart ? -1 : 0;
    if (first + (data[2] + (uint32_t)p->edge_count) * 6 > model_order_room) {
        uint16_t *more;
        for (room = model_order_room ? model_order_room : 16384; room < first + (data[2] + (uint32_t)p->edge_count) * 6;) room *= 2;
        if (!(more = realloc(model_order, room * sizeof(*more)))) return;
        model_order = more;
        model_order_room = room;
    }
#define DRAW_ONE(which) do { \
        const uint16_t one = (which); \
        const int has = painted && g->packed->apart ? g->packed->slot[one & 0x3fff] : pack; \
        if (has != pack) { \
            model_runs(p, row, slot, pack, from, subtractive, t); \
            from = model_order_count; \
            pack = has; \
        } \
        model_polygon(g, one); \
    } while (0)
    for (; alone && edge < last_edge; edge++) DRAW_ONE(p->edges[edge].polygon);
    edge = GpuModel_FirstEdge(p, data[1]);
    last_edge = data[1] + data[2] == (uint32_t)p->count ? p->edge_count : GpuModel_FirstEdge(p, data[1] + data[2]);
    for (i = data[1]; !alone && i <= data[1] + data[2]; i++) {
        for (; edge < last_edge && (uint32_t)p->edges[edge].before <= i; edge++)
            if (!p->edges[edge].alone) DRAW_ONE(p->edges[edge].polygon);
        if (i < data[1] + data[2]) DRAW_ONE(p->order[i]);
    }
#undef DRAW_ONE
    model_runs(p, row, slot, pack, from, subtractive, t);
    if (t >= 0) wide[t].drawn++;
    if (alone) return; /* the game knows of none: what is set stays */
    model_stats.drawn++;
    model_stats.polygons += data[2];
    model_stats.triangles += (unsigned)(model_order_count - first) / 3;
    GpuModel_Leaves(data, &clut, &page); /* and no window, as none was set */
    state.clut_x = (int)(clut & 0x3f) * 16;
    state.clut_y = (int)(clut >> 6 & 0x1ff);
    set_page(page, 1);
    state.fade = 0;
}

/* A models' program in use, for a picture of w x h pixels, `at_scale` a word. */
static void model_program_set(const ModelProgram *p, int at_scale, int w, int h)
{
    gl_UseProgram(p->name);
    gl_Uniform1i(p->pose, POSE_UNIT);
    gl_Uniform1i(p->vram, 0);
    gl_Uniform1i(p->banks, 2);
    gl_Uniform1i(p->scale, at_scale);
    gl_Uniform2f(p->picture_size, (float)w, (float)h);
    gl_Uniform1i(p->tex_xbr, tex_xbr_now);
    gl_Uniform2f(p->texel_back, (float)at_scale, 1.0f - 1.0f / (float)at_scale);
}

/* What the vertex shader made of every polygon of a pose, against the CPU's
 * numbers: the polygons that differ, in place, light and texels. 0: not looked at. */
static int model_compare(const GlModelMesh *g, const GpuModelPose *p, int row, int offset_x, int offset_y,
                         const GpuModelPoint *points, const uint32_t *lights, unsigned wrong[3])
{
    static GLuint texture, fbo;
    static uint32_t *got;
    static int rows;
    int i, k, need, count = 0;
    wrong[0] = wrong[1] = wrong[2] = 0;
    for (i = 0; i < p->mesh->polygon_count; i++) count += p->mesh->polygons[i].kind & GPU_MODEL_QUAD ? 4 : 3;
    need = (count + 1023) >> 10;
    if (check_forgotten) texture = fbo = 0, rows = check_forgotten = 0; /* another context's */
    if (!fbo || need > rows) {
        if (fbo) gl_DeleteFramebuffers(1, &fbo);
        if (texture) glDeleteTextures(1, &texture);
        rows = need;
        gl_ActiveTexture(GL_TEXTURE0 + POSE_UNIT + 1);
        texture = make_texture(GL_RGBA32UI, 1024, rows, GL_RGBA_INTEGER, GL_UNSIGNED_INT);
        glBindTexture(GL_TEXTURE_2D, 0);
        gl_ActiveTexture(GL_TEXTURE0);
        fbo = make_framebuffer(texture);
        got = realloc(got, (size_t)rows * 1024 * 16);
        if (!fbo || !got) return 0;
    }
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, 1024, rows);
    gl_UseProgram(model_check.name);
    gl_Uniform1i(model_check.pose, POSE_UNIT);
    gl_Uniform1i(model_check.scale, 1);
    gl_Uniform2f(model_check.picture_size, 1.0f, 1.0f);
    gl_Uniform2f(gl_GetUniformLocation(model_check.name, "check_size"), 1024.0f, (float)rows);
    gl_Uniform1i(model_check.row, row);
    gl_Uniform1i(model_check.aside, 0);
    if (!es) glEnable(0x8642); /* GL_PROGRAM_POINT_SIZE */
    glBindVertexArray_(g->array);
    glDrawArrays(GL_POINTS, 0, count);
    glBindVertexArray_(vertex_array);
    if (!es) glDisable(0x8642);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, 1024, need, GL_RGBA_INTEGER, GL_UNSIGNED_INT, got);
    for (i = 0; i < p->count; i++) {
        const GpuModelPolygon *polygon = &p->mesh->polygons[p->order[i] & 0x3fff];
        const int corners = polygon->kind & GPU_MODEL_QUAD ? 4 : 3, first = g->first[p->order[i] & 0x3fff];
        const uint32_t clut = p->solid ? GpuModel_SolidClut(polygon->clut) : polygon->clut;
        int place = 0, light = 0, texels = 0, lo_u = 255, lo_v = 255, hi_u = 0, hi_v = 0, axis;
        Vertex v[4];
        memset(v, 0, sizeof(v));
        for (k = 0; k < corners; k++) {
            v[k].x = points[polygon->vertex[k]].x;
            v[k].y = points[polygon->vertex[k]].y;
            v[k].u = polygon->uv[k] & 255;
            v[k].v = polygon->uv[k] >> 8;
            lo_u = v[k].u < lo_u ? v[k].u : lo_u;
            hi_u = v[k].u > hi_u ? v[k].u : hi_u;
            lo_v = v[k].v < lo_v ? v[k].v : lo_v;
            hi_v = v[k].v > hi_v ? v[k].v : hi_v;
        }
        for (axis = 0; axis < 2; axis++) {
            int *lo = axis ? &lo_v : &lo_u, *hi = axis ? &hi_v : &hi_u, rule = *hi > *lo ? texel_left_out(v, axis) : 0;
            if (rule == 1) --*hi;
            if (rule == 2) ++*lo;
        }
        for (k = 0; k < corners; k++) {
            const uint32_t *at = got + (size_t)(first + k) * 4;
            place |= at[0] != ((uint16_t)(v[k].x + offset_x) | (uint32_t)(uint16_t)(v[k].y + offset_y) << 16);
            light |= at[1] != (GpuModel_Light(p, polygon, k, points, lights) & 0xffffffu);
            texels |= at[2] != ((uint32_t)lo_u | (uint32_t)lo_v << 8 | (uint32_t)hi_u << 16 | (uint32_t)hi_v << 24);
            texels |= at[3] != (GpuModel_Page(p, polygon) | clut << 16);
        }
        wrong[0] += (unsigned)place;
        wrong[1] += (unsigned)light;
        wrong[2] += (unsigned)texels;
    }
    /* And where they exactly are (Pgxp_Exactly), whether it is asked for or not. */
    gl_Uniform1i(gl_GetUniformLocation(model_check.name, "check_place"), 1);
    glBindVertexArray_(g->array);
    if (!es) glEnable(0x8642);
    glDrawArrays(GL_POINTS, 0, count);
    if (!es) glDisable(0x8642);
    glBindVertexArray_(vertex_array);
    gl_Uniform1i(gl_GetUniformLocation(model_check.name, "check_place"), 0);
    glReadPixels(0, 0, 1024, need, GL_RGBA_INTEGER, GL_UNSIGNED_INT, got);
    gl_UseProgram(program);
    for (i = 0; i < p->count; i++) {
        const GpuModelPolygon *polygon = &p->mesh->polygons[p->order[i] & 0x3fff];
        const int corners = polygon->kind & GPU_MODEL_QUAD ? 4 : 3, first = g->first[p->order[i] & 0x3fff];
        int place = 0;
        for (k = 0; k < corners; k++) {
            const uint32_t *at = got + (size_t)(first + k) * 4;
            int32_t exact[2];
            if (points[polygon->vertex[k]].error) continue;
            GpuModel_Exactly(p, polygon->vertex[k], exact);
            place |= at[0] != (uint32_t)exact[0] || at[1] != (uint32_t)exact[1];
        }
        wrong[0] += (unsigned)place;
    }
    return 1;
}

/* A row of the flush, looked at (MEMORIES_GPU_MODELS_CHECK=shader). */
static void model_check_row(int row)
{
    const uint32_t one[3] = {model_rows[row].pose, 0, 1};
    const GpuModelPose *p = GpuModel_Pose(one);
    const uint32_t whole[3] = {model_rows[row].pose, 0, p ? (uint32_t)p->count : 0};
    const GpuModelPoint *points;
    const uint32_t *lights, *list;
    unsigned wrong[3];
    if (!p) return;
    model_kept(&gl_meshes[GpuModel_Slot(p)], p);
    GpuModel_Expand(whole, GPU_MODEL_ROOM_PICTURE, &list);
    GpuModel_Made(GPU_MODEL_ROOM_PICTURE, &points, &lights);
    if (!model_compare(&gl_meshes[GpuModel_Slot(p)], p, row, model_rows[row].offset_x, model_rows[row].offset_y, points, lights, wrong)) return;
    model_stats.checked += (unsigned)p->count;
    model_stats.wrong_place += wrong[0];
    model_stats.wrong_light += wrong[1];
    model_stats.wrong_texels += wrong[2];
}

/* The sample's first triangle drawn by `p` into the 16 x 16 target bound,
 * from a bank of the one colour `texel` lit by `light`: whether the pixel in
 * its middle is another than the console's. Its texels are of 4 bits, which
 * both programs read; any of the bank's points into the palette, inside it. */
static int model_try_pixel(const ModelProgram *p, const GlModelMesh *g, int texel, uint32_t light)
{
    static const char *const names[4] = {"plain", "plain, with depths,", "plain, from VRAM,", "plain, from VRAM with depths,"};
    const char *name = p == &model_program ? "picture's" : p == &model_packed ? "pack's" : names[p - model_plain];
    uint8_t pixel[4] = {0};
    int want[3], i, wrong = 0;
    model_program_set(p, 1, 16, 16);
    gl_Uniform1i(p->row, 0);
    gl_Uniform1i(p->aside, 0);
    gl_Uniform1f(p->shift, 0.5f);
    gl_Uniform1i(p->corner, 0);
    gl_Uniform1i(p->pass, 0);
    glBindVertexArray_(g->array);
    glDrawArrays(GL_TRIANGLES, 0, 3); /* its first polygon */
    glBindVertexArray_(vertex_array);
    glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    gl_UseProgram(program);
    for (i = 0; i < 3; i++) {
        const int c = texel >> (i * 5) & 31, made = (c << 3 | c >> 2) * (int)(light >> (i * 8) & 255u) / 128;
        want[i] = made > 255 ? 255 : made;
        wrong |= pixel[i] < want[i] - 1 || pixel[i] > want[i] + 1;
    }
    if (wrong)
        fprintf(stderr, "memories-pc: OpenGL picture: models: the sample's pixel is %02x%02x%02x with the %s program, not %02x%02x%02x\n",
                pixel[2], pixel[1], pixel[0], name, want[2], want[1], want[0]);
    return wrong;
}

/* The sample's pose as it samples `bank`, 0 for VRAM, into the row it is drawn by. */
static void try_pose(uint32_t (*texels)[4], int bank)
{
    texels[POSE_VIEW + 3][1] = (texels[POSE_VIEW + 3][1] & ~0xff00u) | (uint32_t)bank << 8;
    gl_ActiveTexture(GL_TEXTURE0 + POSE_UNIT);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, POSE_WIDTH, 1, GL_RGBA_INTEGER, GL_UNSIGNED_INT, texels);
    gl_ActiveTexture(GL_TEXTURE0);
}

/* Whether the driver does what the shaders ask: the vertex shader's numbers of a
 * sample mesh read back, and a triangle of it drawn from a bank of one colour, and
 * from a VRAM of it, by each of the real programs, model_program and model_plain's
 * two. Once a
 * context and program, with the first picture at 2x or more: a list of
 * drivers would only have those someone has seen go wrong, and nothing else would
 * tell of one that does. MEMORIES_GPU_MODELS_CHECK=refuse: it does not; =memory: no room, the first time. */
static const char *models_try(int depths, int *how)
{
    enum { SIDE = 16, TEXEL = 0x2d6b };
    static uint32_t texels[POSE_WIDTH][4];
    static uint16_t bank[SIDE * SIDE];
    const char *env = getenv("MEMORIES_GPU_MODELS_CHECK"), *why = NULL;
    const GpuModelPoint *points;
    const uint32_t *lights;
    const GpuModelPose *p = GpuModel_Sample(&points, &lights);
    GlModelMesh g = {0};
    GLuint layer = 0, page = 0, target = 0, fbo = 0;
    unsigned wrong[3], generation = ~0u;
    int i, vram;
    ((GpuModelMesh *)p->mesh)->generation = generation; /* any but an empty place's */
    *how = MODELS_NOT_NOW;
    models_quiet();
    if (!model_mesh(&g, p->mesh)) return "its memory";
    pose_texels(p, 0, 0, texels);
    texels[POSE_VIEW + 3][1] &= ~8u; /* without the depths */
    gl_ActiveTexture(GL_TEXTURE0 + POSE_UNIT);
    glBindTexture(GL_TEXTURE_2D, model_pose_texture);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, POSE_WIDTH, 1, GL_RGBA_INTEGER, GL_UNSIGNED_INT, texels);
    gl_ActiveTexture(GL_TEXTURE0);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    if (!model_compare(&g, p, 0, 0, 0, points, lights, wrong)) why = "no room to try it";
    else if (env && !strcmp(env, "memory") && !models_lapsed) why = "no room to try it (a test)";
    else if (wrong[0] || wrong[1] || wrong[2] || (env && !strcmp(env, "refuse"))) {
        why = "the vertex shader's sums are not the console's";
        *how = MODELS_NOT_HERE;
    }
    if (!why) { /* and with lights that are kept: others than its own */
        static uint32_t kept[8];
        GpuModelPose with = *p;
        for (i = 0; i < 8; i++) kept[i] = lights[7 - i] ^ (0x3c102030u + (uint32_t)i);
        with.kept = 1;
        with.lights = kept;
        with.lights_stamp = 1;
        model_kept(&g, &with);
        model_stats.kept = 0; /* none of a model's */
        texels[POSE_VIEW + 3][1] |= 32u;
        try_pose(texels, p->bank);
        if (!model_compare(&g, &with, 0, 0, 0, points, kept, wrong)) why = "no room to try it";
        else if (wrong[0] || wrong[1] || wrong[2]) {
            why = "the lights that are kept do not come out as they are";
            *how = MODELS_NOT_HERE;
        }
        texels[POSE_VIEW + 3][1] &= ~32u;
        gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    if (!why) {
        for (i = 0; i < SIDE * SIDE; i++) bank[i] = TEXEL;
        glGenTextures(1, &layer);
        gl_ActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, layer);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
        gl_TexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R16UI, SIDE, SIDE, 1, 0, GL_RED_INTEGER, GL_UNSIGNED_SHORT, bank);
        gl_ActiveTexture(GL_TEXTURE0); /* VRAM's unit: models_ready puts it back */
        page = make_texture(GL_R16UI, SIDE, SIDE, GL_RED_INTEGER, GL_UNSIGNED_SHORT);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SIDE, SIDE, GL_RED_INTEGER, GL_UNSIGNED_SHORT, bank);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        gl_ActiveTexture(GL_TEXTURE0 + POSE_UNIT + 1);
        target = make_texture(GL_RGBA8, SIDE, SIDE, GL_RGBA, GL_UNSIGNED_BYTE);
        glBindTexture(GL_TEXTURE_2D, 0);
        gl_ActiveTexture(GL_TEXTURE0);
        fbo = make_framebuffer(target);
        gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, SIDE, SIDE);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        for (vram = 0; vram < 2 && !why; vram++) {
            try_pose(texels, vram ? 0 : p->bank);
            glClear(GL_COLOR_BUFFER_BIT);
            if (model_try_pixel(&model_program, &g, TEXEL, lights[0])) {
                why = "a triangle does not come out as it should";
                *how = MODELS_NOT_HERE;
            }
        }
    }
    if (glGetError() != GL_NO_ERROR) { /* what was wrong may come of it */
        why = "an OpenGL error";
        *how = MODELS_NOT_NOW;
    }
    /* The plain program draws nearly every model: it is tried too, and
     * without it the one above draws them all. */
    for (vram = 0; vram < 2 && !why; vram++) {
        ModelProgram *plain_one = &model_plain[depths | vram * 2];
        if (!plain_one->name) continue;
        /* As it draws: with them. The bank is of one color, so what
         * shows is lost light or no pixel, not a wrong division. */
        if (depths) texels[POSE_VIEW + 3][1] |= 8u;
        try_pose(texels, vram ? 0 : p->bank);
        glClear(GL_COLOR_BUFFER_BIT);
        if (model_try_pixel(plain_one, &g, TEXEL, lights[0]) | (glGetError() != GL_NO_ERROR)) {
            fprintf(stderr, "memories-pc: OpenGL picture: models: the plain program (model_plain) is refused, the picture's own draws them\n");
            gl_DeleteProgram(plain_one->name);
            memset(plain_one, 0, sizeof(*plain_one));
        }
    }
    /* And the pack's, of an image of another colour over all of that VRAM. */
    if (!why && model_packed.name) {
        enum { PACK_TEXEL = 0x5a94 };
        static uint16_t entries[SIDE * SIDE];
        static uint32_t places[SIDE * SIDE];
        const uint8_t image[4] = {(PACK_TEXEL & 31) << 3 | (PACK_TEXEL & 31) >> 2, (PACK_TEXEL >> 5 & 31) << 3 | (PACK_TEXEL >> 5 & 31) >> 2,
                                  (PACK_TEXEL >> 10 & 31) << 3 | (PACK_TEXEL >> 10 & 31) >> 2, 255};
        GLuint of_pack[4];
        /* The second of a sheet of two, the first image of a list. */
        static const int32_t told[2][3][4] = {{{0}}, {{1, 0, SIDE * 4, SIDE}, {1, 1, 4, 0}, {1, 0, 0, 0}}};
        for (i = 0; i < SIDE * SIDE; i++) {
            entries[i] = 1;
            places[i] = (uint32_t)(i / SIDE) << 16 | (uint32_t)(i % SIDE);
        }
        gl_ActiveTexture(GL_TEXTURE3);
        of_pack[0] = make_texture(GL_R16UI, SIDE, SIDE, GL_RED_INTEGER, GL_UNSIGNED_SHORT);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SIDE, SIDE, GL_RED_INTEGER, GL_UNSIGNED_SHORT, entries);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        gl_ActiveTexture(GL_TEXTURE4);
        of_pack[1] = make_texture(GL_R32UI, SIDE, SIDE, GL_RED_INTEGER, GL_UNSIGNED_INT);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SIDE, SIDE, GL_RED_INTEGER, GL_UNSIGNED_INT, places);
        gl_ActiveTexture(GL_TEXTURE5);
        of_pack[2] = make_texture(GL_RGBA8, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 1, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, image);
        gl_ActiveTexture(GL_TEXTURE0 + PACKS_UNIT);
        of_pack[3] = make_texture(GL_RGBA32I, 6, 1, GL_RGBA_INTEGER, GL_INT);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 6, 1, GL_RGBA_INTEGER, GL_INT, told);
        gl_ActiveTexture(GL_TEXTURE0);
        texels[POSE_VIEW + 3][1] &= ~8u;
        try_pose(texels, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        gl_UseProgram(model_packed.name);
        gl_Uniform1i(model_packed.packs_row, 0);
        model_slot_of_all(10, 1, 0, 0, 0);
        if (model_try_pixel(&model_packed, &g, PACK_TEXEL, lights[0]) | (glGetError() != GL_NO_ERROR)) {
            fprintf(stderr, "memories-pc: OpenGL picture: models: the pack's program is refused, models with a pack's image are polygons\n");
            gl_DeleteProgram(model_packed.name);
            memset(&model_packed, 0, sizeof(model_packed));
        }
        glDeleteTextures(4, of_pack);
        gl_ActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, entry_map_texture);
        gl_ActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, place_map_texture);
        gl_ActiveTexture(GL_TEXTURE0);
    }
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (fbo) gl_DeleteFramebuffers(1, &fbo);
    if (target) glDeleteTextures(1, &target);
    if (layer) glDeleteTextures(1, &layer);
    if (page) glDeleteTextures(1, &page);
    gl_ActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D_ARRAY, banks_texture);
    gl_ActiveTexture(GL_TEXTURE0);
    model_drop(&g);
    return why;
}

/* What drawing a model takes, made; 0: every model's polygons are drawn. */
static int models_ready(void)
{
    static uint32_t table[POSE_WIDTH][4];
    const int xbr = Settings_Get(SET_XBR) != 0, depths = Settings_Get(SET_PGXP) != 0;
    ModelProgram made = {0};
    GLint units = 0, vertex_units = 0;
    const char *why_check;
    int i;
    if (models_refused || models_unlinked[xbr]) return 0;
    GpuModel_SetPackMap(TexturePack_EntryMap, TexturePack_MapGeneration);
    GpuModel_SetPackFits(packs_fit);
    packs_check = !(why_check = getenv("MEMORIES_GPU_MODELS_CHECK")) ? 0 : !strcmp(why_check, "apart") ? PACKS_APART : !strcmp(why_check, "again") ? PACKS_AGAIN : 0;
    if (plain_wanted() && !model_plain_tried[depths]) models_tried[xbr] = 0; /* with its program too */
    if (model_program.name && model_program.xbr == xbr && models_tried[xbr]) return 1;
    if (!vertex_array) return 0;
    if (!model_pose_texture) {
        models_quiet();
        glGetIntegerv(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, &vertex_units);
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &units);
        if (vertex_units < 1 || units <= PACKS_UNIT) {
            models_refuse(MODELS_NOT_HERE, "too few texture units");
            return 0;
        }
        gl_ActiveTexture(GL_TEXTURE0 + POSE_UNIT);
        model_pose_texture = make_texture(GL_RGBA32UI, POSE_WIDTH, MODEL_ROWS + 1, GL_RGBA_INTEGER, GL_UNSIGNED_INT);
        for (i = 0; i <= 0x100; i++) table[i][0] = GpuModel_Reciprocal(i); /* the GTE's division table */
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, MODEL_ROWS, POSE_WIDTH, 1, GL_RGBA_INTEGER, GL_UNSIGNED_INT, table);
        glBindTexture(GL_TEXTURE_2D, 0);
        gl_ActiveTexture(GL_TEXTURE0);
        gl_GenBuffers(1, &model_order_buffer);
        if (glGetError() != GL_NO_ERROR) {
            glDeleteTextures(1, &model_pose_texture);
            gl_DeleteBuffers(1, &model_order_buffer);
            model_pose_texture = model_order_buffer = 0;
            models_refuse(MODELS_NOT_NOW, "no room for the poses");
            return 0;
        }
    }
    /* The program there is stays until the other links: xBR turned off again has it. */
    if (!model_link(&made, fragment_source, "", xbr ? "#define MODEL 1\n#define TEXTURE_XBR 1\n" : "#define MODEL 1\n") ||
        (!models_tried[xbr] && !model_check.name && !model_link(&model_check, model_check_source, "#define CHECK 1\n", NULL))) {
        if (made.name) gl_DeleteProgram(made.name);
        models_unlinked[xbr] = 1;
        return 0;
    }
    if (model_program.name) gl_DeleteProgram(model_program.name);
    if (plain_wanted() && !model_plain_tried[depths]) {
        static const char *const defines[4] = {"#define PLAIN_BANK 1\n#define PLAIN_WINDOW 1\n",
                                               "#define PLAIN_BANK 1\n#define PLAIN_WINDOW 1\n#define PLAIN_DEPTH 1\n",
                                               "#define PLAIN_WINDOW 1\n", "#define PLAIN_WINDOW 1\n#define PLAIN_DEPTH 1\n"};
        model_plain_tried[depths] = 1;
        for (i = depths; i < 4; i += 2)
            if (!model_link(&model_plain[i], plain_fragment_source, "#define PLAIN 1\n", plain_defines(defines[i])))
                memset(&model_plain[i], 0, sizeof(model_plain[i])); /* the other draws them all */
    }
    if (model_packed_wanted && model_packed_tried != 1 + xbr) {
        model_packed_tried = 1 + xbr;
        if (!model_slot_of_all) model_slot_of_all = (void (APIENTRY *)(GLuint, GLint, GLint, GLint, GLint))SDL_GL_GetProcAddress("glVertexAttribI4i");
        if (model_packed.name) gl_DeleteProgram(model_packed.name);
        if (!model_slot_of_all || !model_link(&model_packed, fragment_source, "#define MODEL_PACK 1\n",
                                              xbr ? "#define MODEL 1\n#define MODEL_PACK 1\n#define TEXTURE_XBR 1\n" : "#define MODEL 1\n#define MODEL_PACK 1\n"))
            memset(&model_packed, 0, sizeof(model_packed));
    }
    model_program = made;
    model_program.xbr = xbr;
    if (!models_tried[xbr]) {
        int how;
        const unsigned long long began = SoftGpu_Clock ? SoftGpu_Clock() : 0;
        const char *why = models_try(depths, &how);
        models_tried[xbr] = 1;
        if (why) models_refuse(how, why);
        else fprintf(stderr, "memories-pc: OpenGL picture: 3D models on the GPU: the driver was tried in %u us\n",
                     SoftGpu_Clock ? (unsigned)(SoftGpu_Clock() - began) : 0u);
        if (!GpuModel_CheckShader()) {
            gl_DeleteProgram(model_check.name);
            memset(&model_check, 0, sizeof(model_check));
        }
        glBindTexture(GL_TEXTURE_2D, vram_texture); /* unit 0's, as the replay has it */
    }
    return !models_refused;
}

/* The same between two replays, where a program can still be made: the pack's, once there are images to replace any. */
static int models_ready_between(void)
{
    const int packs = TexturePack_EntryMap() != NULL;
    int i;
    pack_replays++;
    model_packed_wanted |= packs;
    for (i = 0; i < GPU_MODEL_MESHES; i++) /* of a pack that is off now, or another */
        if (gl_meshes[i].packed && (!packs || gl_meshes[i].packed->generation != TexturePack_Generation())) model_unpack(&gl_meshes[i]);
    if (model_packed_wanted && model_packed_tried != 1 + (Settings_Get(SET_XBR) != 0)) models_tried[Settings_Get(SET_XBR) != 0] = 0;
    {
        const int ready = models_ready();
        GpuModel_SetPacked(ready && model_packed.name);
        return ready;
    }
}

/* Before and after a step of drawing the flush's models, in one flush of
 * MODEL_LOOK: whether an error came of it. A driver that goes wrong in play is
 * not to leave the field empty; what a pack's image between two runs did is not
 * the models'. */
static void models_look(int after)
{
    if (model_flushes % MODEL_LOOK) return;
    if (!after) models_quiet();
    else if (glGetError() != GL_NO_ERROR) models_refuse(MODELS_NOT_NOW, "an OpenGL error in play");
}

/* Before a flush's runs: its poses and its triangles go up, once. */
static void models_upload(void)
{
    int i;
    if (!model_row_count) return;
    model_flushes++;
    models_look(0);
    gl_ActiveTexture(GL_TEXTURE0 + POSE_UNIT);
    glBindTexture(GL_TEXTURE_2D, model_pose_texture);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, POSE_WIDTH, model_row_count, GL_RGBA_INTEGER, GL_UNSIGNED_INT, model_texels);
    gl_ActiveTexture(GL_TEXTURE0);
    if (model_check.name) {
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        for (i = 0; i < model_row_count; i++) model_check_row(i);
        glEnable(GL_SCISSOR_TEST);
        glEnable(GL_BLEND);
    }
    /* By the array target: an element buffer's binding is a vertex array's. */
    gl_BindBuffer(GL_ARRAY_BUFFER, model_order_buffer);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(model_order_count * sizeof(*model_order)), model_order, GL_STREAM_DRAW);
    gl_BindBuffer(GL_ARRAY_BUFFER, 0);
    model_program_set(&model_program, scale, SOFT_GPU_WIDTH * scale, SOFT_GPU_HEIGHT * scale);
    for (i = 0; i < 4; i++) {
        if (model_plain[i].name) model_program_set(&model_plain[i], scale, SOFT_GPU_WIDTH * scale, SOFT_GPU_HEIGHT * scale);
    }
    if (model_packed.name) model_program_set(&model_packed, scale, SOFT_GPU_WIDTH * scale, SOFT_GPU_HEIGHT * scale);
    gl_UseProgram(program);
    models_look(1);
}

static int scene_test_model(const Run *run, GLint where, int *has); /* gl_scene.inc */

/* The program that draws a model with a pack's image. 0: there is none, and such a model is polygons, the drivers' own
 * (GpuModel_SetPacked) but for one posed before that was known. */
static int models_packed(void)
{
    model_packed_wanted = 1;
    return model_packed.name != 0;
}

/* The images in the program in use: a mesh's sheet, or one alone. */
static void model_bind_pack(const ModelProgram *p, const GlModelMesh *g, int mesh, int pack)
{
    PackedMesh *k = g->packed;
    gl_Uniform1i(p->packs_row, mesh * PACKS_ROWS);
    gl_ActiveTexture(GL_TEXTURE0 + PACKS_UNIT);
    glBindTexture(GL_TEXTURE_2D, model_packs_texture);
    if (pack < 0) {
        gl_ActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, k->sheet);
    } else {
        /* Its texture; the measures it writes are the picture's program's, and this has none of them. */
        const GLint was[5] = {u_pack_entry, u_pack_size, u_bank_sprite, u_bank_source, u_bank_level};
        u_pack_entry = u_pack_size = u_bank_sprite = u_bank_source = u_bank_level = -1;
        bind_pack_entry(k->entry[pack]);
        u_pack_entry = was[0];
        u_pack_size = was[1];
        u_bank_sprite = was[2];
        u_bank_source = was[3];
        u_bank_level = was[4];
        model_slot_of_all(10, pack, 0, 0, 0);
    }
    gl_ActiveTexture(GL_TEXTURE0);
    if (k->listed != (pack < 0)) {
        k->listed = pack < 0;
        glBindVertexArray_(g->array);
        if (k->listed) gl_EnableVertexAttribArray(10);
        else gl_DisableVertexAttribArray(10);
        glBindVertexArray_(vertex_array);
    }
}

/* A model's run, its target and scissor set, `program` in use before and after. */
static void model_run_draw(const Run *run)
{
    const int smooth = run->wide < 0 ? picture_ms_fbo != 0 : wide[run->wide].ms_fbo != 0;
    const int depths = model_texels[run->model_row][POSE_VIEW + 3][1] >> 3 & 1; /* its pose has them (pose_texels) */
    int tested;
    models_look(0);
    ModelProgram *p = &model_plain[depths | (run->model_bank ? 0 : 2)];
    if (!p->name || smooth != plain_smooth || run->subtractive || tex_xbr_now || gl_meshes[run->model - 1].deep) p = &model_program;
    if (run->model_pack) p = &model_packed;
    model_stats.draws++;
    model_stats.plain += p != &model_program && p != &model_packed;
    model_stats.deep += p != &model_program && p != &model_packed && depths;
    model_stats.packed += p == &model_packed;
    model_stats.stale += run->model_pack && run->model_stamp != gl_meshes[run->model - 1].packed->stamp;
    model_stats.vram += !run->model_bank;
    gl_UseProgram(p->name);
    if (run->model_pack) model_bind_pack(p, &gl_meshes[run->model - 1], run->model - 1, run->model_pack);
    gl_Uniform1i(p->row, run->model_row);
    gl_Uniform1i(p->aside, run->wide < 0 ? 0 : wide[run->wide].margin);
    gl_Uniform1f(p->shift, smooth ? 0.0f : 0.5f);
    gl_Uniform1i(p->corner, smooth);
    gl_Uniform1i(p->pass, run->subtractive ? 2 : 0);
    if (run->subtractive) { /* every texel of it blends (gpu_model.c, GpuModel_Unit) */
        gl_BlendEquation(GL_FUNC_REVERSE_SUBTRACT);
        glBlendFunc(GL_ONE, GL_ONE);
    }
    {
        const uint32_t one[3] = {model_rows[run->model_row].pose, 0, 1};
        const GpuModelPose *pose = GpuModel_Pose(one);
        if (pose) model_kept(&gl_meshes[run->model - 1], pose);
    }
    tested = scene_test_model(run, p->scene_depth, &p->tested);
    glBindVertexArray_(gl_meshes[run->model - 1].array);
    glDrawElements(GL_TRIANGLES, (GLsizei)run->model_count, GL_UNSIGNED_SHORT, (const void *)(run->model_first * sizeof(uint16_t)));
    glBindVertexArray_(vertex_array);
    if (tested) {
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
    }
    if (run->subtractive) {
        gl_BlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_SRC_ALPHA);
    }
    gl_UseProgram(program);
    models_look(1);
}

/* After a replay: the vertices of the meshes that are gone. */
static void models_sweep(void)
{
    int i;
    for (i = 0; i < GPU_MODEL_MESHES; i++)
        if (gl_meshes[i].generation && gl_meshes[i].generation != GpuModel_Generation(i)) model_drop(&gl_meshes[i]);
}

static void models_flushed(void)
{
    model_row_count = 0;
    model_order_count = 0;
}

/* The banks' layers are gone, or one's copy is. */
static void models_banks_forget(void) { memset(model_bank_stamps, 0, sizeof(model_bank_stamps)); }

/* What the flush's models sample: their banks whole, looked at (sync_banks) only
 * when the service has written them since. */
static void models_mark_banks(void)
{
    size_t r;
    for (r = 0; r < run_count; r++) {
        const int bank = runs[r].model ? runs[r].model_bank : 0;
        if (!bank || SoftGpu_BankStamp(bank) == model_bank_stamps[bank]) continue;
        model_bank_stamps[bank] = SoftGpu_BankStamp(bank);
        memset(bank_marks[bank].rows, 0xff, sizeof(bank_marks[bank].rows));
        bank_marks[bank].any = 1;
    }
}

static void models_log(void)
{
    if (!model_stats.drawn) return;
    LOG(LOG_FRAMES, "OpenGL picture: models on the GPU over 120 replays: %u drawn (%u polygons, %u triangles), "
        "%u draws, %u of them plain (%u with depths), %u from VRAM, %u with a pack's image; %u sets of kept lights; %u and %u flushes for its images, %u draws stale", model_stats.drawn, model_stats.polygons, model_stats.triangles,
        model_stats.draws, model_stats.plain, model_stats.deep, model_stats.vram, model_stats.packed, model_stats.kept,
        model_stats.turned, model_stats.grown, model_stats.stale);
    if (model_stats.checked)
        LOG(LOG_FRAMES, "models on the GPU, the shader against the CPU: %u polygons, wrong: %u place, %u light, %u texels",
            model_stats.checked, model_stats.wrong_place, model_stats.wrong_light, model_stats.wrong_texels);
    memset(&model_stats, 0, sizeof(model_stats));
}

/* The plain ones are to be other programs (plain_smoothed): made as the next replay ends. */
static void models_plain_drop(void)
{
    int i;
    for (i = 0; i < 4; i++) {
        if (model_plain[i].name) gl_DeleteProgram(model_plain[i].name);
    }
    model_plain_tried[0] = model_plain_tried[1] = 0;
    memset(model_plain, 0, sizeof(model_plain));
}

static void models_forget(void)
{
    int i;
    for (i = 0; i < GPU_MODEL_MESHES; i++) {
        free(gl_meshes[i].first);
        if (gl_meshes[i].packed) free(gl_meshes[i].packed->slot);
        free(gl_meshes[i].packed);
    }
    memset(gl_meshes, 0, sizeof(gl_meshes));
    memset(&model_program, 0, sizeof(model_program));
    memset(model_plain, 0, sizeof(model_plain));
    model_plain_tried[0] = model_plain_tried[1] = 0;
    memset(&model_packed, 0, sizeof(model_packed));
    model_packed_tried = 0;
    model_packs_texture = 0;
    sheets_bytes = 0;
    memset(&model_check, 0, sizeof(model_check));
    model_pose_texture = model_order_buffer = 0;
    models_tried[0] = models_tried[1] = models_unlinked[0] = models_unlinked[1] = 0; /* another context, another try */
    models_lapse();
    check_forgotten = 1;
    models_flushed();
    models_banks_forget();
    GpuModel_SetPicture(0);
}

static void models_delete(void)
{
    int i;
    for (i = 0; i < GPU_MODEL_MESHES; i++) model_drop(&gl_meshes[i]);
    if (model_program.name) gl_DeleteProgram(model_program.name);
    for (i = 0; i < 4; i++) {
        if (model_plain[i].name) gl_DeleteProgram(model_plain[i].name);
    }
    if (model_packed.name) gl_DeleteProgram(model_packed.name);
    if (model_check.name) gl_DeleteProgram(model_check.name);
    if (model_pose_texture) glDeleteTextures(1, &model_pose_texture);
    if (model_packs_texture) glDeleteTextures(1, &model_packs_texture);
    if (model_order_buffer) gl_DeleteBuffers(1, &model_order_buffer);
}
