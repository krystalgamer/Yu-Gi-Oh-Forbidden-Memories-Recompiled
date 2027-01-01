/* A mod's own scenes: who has which, a frame's poses and its markers (gpu_scene.h). */
#include "pc/compat/fs.h"
#include "gpu_scene.h"
#include "pc/compat/gte.h"
#include "pc/models/model_service.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif
#ifdef MEMORIES_NATIVE_MODELS /* arm64: the addresses are the guest's, this unit is the host's (build_arm64.py) */
#include "pc/guest/translated_runtime.h"
#define AT(address, size) ((uint8_t *)GuestRuntime_ResolveData((void *)(uintptr_t)(address), (size)))
#else
#define AT(address, size) ((uint8_t *)(uintptr_t)(address))
#endif

#define FIRST 81               /* the first handle: after the pictures' (model_service.h) */
#define MEGABYTES_MOST (sizeof(void *) > 4 ? 1024 : 384) /* of all the mods' scenes together, in the game's memory; as much again in the graphics', and never more than GpuScene_MemoryMost */
#define LINK_MASK 0xffffffu
#define PACKET_BYTES 16u       /* a marker's: the tag, the command, its two words */
#define EACH_FRAME 8
#define POSES 128              /* of the last frames: a picture is at most a few behind */
#define WIDE 600.0f            /* the field with its cards reaches some 300 units from its middle */

_Static_assert(GPU_SCENE_SLOTS == MODEL_SERVICE_SCENES, "a handle for every slot");

static struct {
    GlbScene *scene;
    int owner;
    unsigned generation;
    int failed;             /* a skin: the driver had no memory for it */
    float middle[2], reach; /* of its ground: x and z, and how far it goes from there */
} slots[GPU_SCENE_ALL]; /* the scenes', then the skins', which are nobody's here (pc/models/skins.c has them) */
static unsigned generations;
static GpuScenePose poses[POSES];
static int next_pose;
/* What this frame has so far. */
static struct {
    uint32_t frame;
    int count, leaves, tests;
    uint32_t tag[EACH_FRAME];
    int behind[EACH_FRAME];
} now;
static int picture = GPU_SCENE_SOFTWARE;
#define SKIN_POSES 384         /* a dozen a frame of 32 frames */
#define SKINS_MOST 64          /* a frame: SKINS_EACH_FRAME */
static GpuScenePose skin_poses[SKIN_POSES];
static int next_skin_pose;
static struct {
    uint32_t frame;
    int count;
} wrapped;

/* --- keeping -------------------------------------------------------------- */

/* A system ends a game that asks for too much instead of refusing it, a phone's above all. */
size_t GpuScene_MemoryMost(size_t most)
{
    const char *named = getenv("MEMORIES_MODEL_MEMORY_KB"); /* for the tests: as if the machine had this much */
    unsigned long long all = 0;
#ifdef _WIN32
    MEMORYSTATUSEX status;
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) all = status.ullTotalPhys;
#elif defined(_SC_PHYS_PAGES)
    const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && size > 0) all = (unsigned long long)pages * (unsigned long long)size;
#endif
    if (named && atoi(named) > 0) all = (unsigned long long)atoi(named) << 10;
#ifdef __ANDROID__
    all /= 2;
#endif
    all /= 6;
    return all && all < most ? (size_t)all : most;
}

static int slot_of(int owner, int handle)
{
    const int slot = handle - FIRST;
    return slot >= 0 && slot < GPU_SCENE_SLOTS && slots[slot].scene && slots[slot].owner == owner ? slot : -1;
}

static void say_why(char *why, int why_size, const char *text)
{
    if (why && why_size > 0) snprintf((char *)AT(why, (size_t)why_size), (size_t)why_size, "%s", text);
}

int ModelService_LoadScene(int owner, const void *bytes, uint32_t size, char *why, int why_size)
{
    char text[400] = "";
    size_t all = 0, most;
    int i, slot = -1, own = 0;
    GlbScene *scene;
    for (i = 0; i < GPU_SCENE_SLOTS; i++) {
        if (!slots[i].scene) slot = slot < 0 ? i : slot;
        else own += slots[i].owner == owner, all += slots[i].scene->bytes;
    }
    if (owner < 0 || !bytes || slot < 0 || own >= MODEL_SERVICE_SCENES_EACH) {
        say_why(why, why_size, owner < 0 ? "no such owner (ModelService_Owner)" : !bytes ? "no file was given"
                               : slot < 0 ? "no room: the mods have 16 .glb files loaded already" : "no room: a mod has 8 .glb files at once");
        return 0;
    }
    if (!(scene = Glb_Read(AT(bytes, size), size, text, sizeof(text)))) { /* a mod's memory may be the guest's */
        say_why(why, why_size, text);
        return 0;
    }
    most = GpuScene_MemoryMost((size_t)MEGABYTES_MOST << 20);
    if (scene->bytes > most || all > most - scene->bytes) {
        Glb_Free(scene);
        snprintf(text, sizeof(text), "no room: the mods' .glb files take more than %u MB together", (unsigned)(most >> 20));
        say_why(why, why_size, text);
        return 0;
    }
    slots[slot].scene = scene;
    slots[slot].owner = owner;
    slots[slot].generation = ++generations;
    slots[slot].middle[0] = (scene->low[0] + scene->high[0]) / 2;
    slots[slot].middle[1] = (scene->low[2] + scene->high[2]) / 2;
    slots[slot].reach = fmaxf(scene->high[0] - scene->low[0], scene->high[2] - scene->low[2]) / 2;
    fprintf(stderr, "memories-pc: a mod's scene: %d triangles, %d vertices, %d parts, %d images, %u KB; %.1f x %.1f metres, %.1f high%s%s\n",
            scene->index_count / 3, scene->vertex_count, scene->part_count, scene->image_count, (unsigned)(scene->bytes >> 10),
            (scene->high[0] - scene->low[0]) / GLB_UNITS, (scene->high[2] - scene->low[2]) / GLB_UNITS, (scene->high[1] - scene->low[1]) / GLB_UNITS,
            scene->left_out[0] ? "; left out: " : "", scene->left_out);
    say_why(why, why_size, scene->left_out);
    return FIRST + slot;
}

int GpuScene_Free(int owner, int handle)
{
    const int slot = slot_of(owner, handle);
    if (slot < 0) return 0;
    Glb_Free(slots[slot].scene);
    memset(&slots[slot], 0, sizeof(slots[slot]));
    return 1;
}

void GpuScene_FreeOwner(int owner)
{
    int i;
    for (i = 0; i < GPU_SCENE_SLOTS; i++) GpuScene_Free(owner, FIRST + i);
}

const GlbScene *GpuScene_Get(int slot, unsigned *generation, float middle[2], float *reach)
{
    const GlbScene *scene = slots[slot].scene;
    *generation = scene ? slots[slot].generation : 0;
    if (middle) memcpy(middle, slots[slot].middle, sizeof(slots[slot].middle));
    if (reach) *reach = slots[slot].reach;
    return scene;
}

void GpuScene_SetPicture(int what) { picture = what; }

static const char *const reasons[] = {
    "the picture is not drawn with OpenGL", "Internal resolution is 1x", "Video > 3D models on the GPU is off",
    "it could not be drawn at this resolution, or by this graphics driver (the log says why)", ""};
int ModelService_SceneShown(char *why, int why_size)
{
    say_why(why, why_size, reasons[picture]);
    return picture == GPU_SCENE_SHOWN;
}

/* --- a frame -------------------------------------------------------------- */

static void new_frame(uint32_t frame)
{
    if (now.frame == frame) return;
    memset(&now, 0, sizeof(now));
    now.frame = frame;
}

static void color(float out[3], int rgb)
{
    out[0] = (float)(rgb >> 16 & 255) / 255;
    out[1] = (float)(rgb >> 8 & 255) / 255;
    out[2] = (float)(rgb & 255) / 255;
}

static float limited(int value, int least, int most) { return (float)(value < least ? least : value > most ? most : value); }

int GpuScene_Place(int owner, int handle, uint32_t frame, const void *at, uint32_t light_red, uint32_t light_green, uint32_t light_blue,
                   int appearing, uint32_t tag)
{
    const int slot = slot_of(owner, handle);
    const uint32_t light[3] = {light_red, light_green, light_blue};
    const uint8_t *from = AT(at, sizeof(ScenePose));
    float scale, angle;
    GpuScenePose *p;
    ScenePose pose;
    int i;
    frame &= LINK_MASK;
    new_frame(frame);
    if (slot < 0 || !from || now.count == EACH_FRAME) return 0;
    memcpy(&pose, from, sizeof(pose));
    p = &poses[next_pose];
    next_pose = (next_pose + 1) % POSES;
    memset(p, 0, sizeof(*p));
    p->frame = frame;
    p->index = now.count + 1;
    p->slot = slot;
    p->generation = slots[slot].generation;
    for (i = 0; i < 9; i++) p->camera[i / 3][i % 3] = (float)(int16_t)(Memories_GteReadControl((unsigned)i / 2) >> (i & 1) * 16) / MODEL_ONE;
    for (i = 0; i < 3; i++) p->camera[i][3] = (float)(int32_t)Memories_GteReadControl(5u + (unsigned)i);
    p->ofx = (float)(int32_t)Memories_GteReadControl(24) / 65536;
    p->ofy = (float)(int32_t)Memories_GteReadControl(25) / 65536;
    p->h = (float)(Memories_GteReadControl(26) & 0xffffu);
    scale = limited(pose.scale, 0, 0xFFFF) / MODEL_ONE;
    angle = (float)(pose.yaw & (MODEL_ONE - 1)) * 6.2831853f / MODEL_ONE;
    p->turned[0] = cosf(angle); /* a model's yaw turns it the same way (Model_SetSlotRootTransform) */
    p->turned[1] = sinf(angle);
    p->place[0][0] = p->place[2][2] = p->turned[0] * scale;
    p->place[0][2] = p->turned[1] * scale;
    p->place[2][0] = -p->turned[1] * scale;
    p->place[1][1] = scale * limited(pose.height, 0, 0x7FFF) / MODEL_ONE;
    p->place[0][3] = (float)pose.x;
    p->place[1][3] = (float)pose.y;
    p->place[2][3] = (float)pose.z;
    for (i = 0; i < 3; i++) p->color[i] = (float)(pose.tint >> (16 - i * 8) & 255u) / 128 * limited((int)light[i], 0, 1024) / 256;
    p->fade = (255 - limited(pose.fade, 0, 255)) / 255 * (255 - limited(appearing, 0, 255)) / 255;
    p->has_sky = pose.sky >= 0 || pose.horizon >= 0;
    if (p->has_sky) {
        color(p->sky, pose.sky >= 0 ? pose.sky : pose.horizon);
        color(p->horizon, pose.horizon >= 0 ? pose.horizon : pose.sky);
        for (i = 0; i < 3; i++) p->sky[i] *= limited((int)light[i], 0, 1024) / 256, p->horizon[i] *= limited((int)light[i], 0, 1024) / 256;
    }
    p->edge = limited(pose.edge, 0, 100) / 100;
    if (pose.edge < 0 && !pose.over && slots[slot].reach * scale > WIDE && slots[slot].scene->high[1] - slots[slot].scene->low[1] < slots[slot].reach / 2)
        p->edge = 0.25f;
    p->light = pose.light != 0;
    p->apart = pose.view != MODEL_VIEW_FIELD;
    p->over = pose.over != 0 || p->apart;
    p->behind = pose.behind != 0 && !p->apart;
    if (p->apart || pose.depth >= 0 || pose.table != MODEL_TABLE_SCENE) p->has_sky = 0; /* it would cover what is farther than the scene */
    if (!p->over && !now.leaves) now.leaves = now.count + 1;
    now.tests |= !p->behind && !p->apart;
    now.behind[now.count] = p->behind;
    now.tag[now.count++] = tag;
    return 1;
}

static uint32_t word_at(const uint8_t *p) { uint32_t word; memcpy(&word, p, sizeof(word)); return word; }
static void put_word(uint8_t *p, uint32_t word) { memcpy(p, &word, sizeof(word)); } /* the hosts are little-endian too */

/* A marker before all that is in an entry by now. */
static int put(uint32_t *cursor, uint32_t *room, uint32_t tag_at, uint32_t kind, uint32_t value)
{
    uint8_t *tag = AT(tag_at, 4), *to;
    if (*room < PACKET_BYTES || !(to = AT(*cursor, PACKET_BYTES)) || !tag) return 0;
    put_word(to, (word_at(tag) & LINK_MASK) | (PACKET_BYTES / 4 - 1) << 24);
    put_word(to + 4, GPU_SCENE_MARK);
    put_word(to + 8, kind << 16 | value);
    put_word(to + 12, now.frame);
    put_word(tag, (word_at(tag) & ~LINK_MASK) | (*cursor & LINK_MASK));
    *cursor += PACKET_BYTES;
    *room -= PACKET_BYTES;
    return 1;
}

uint32_t GpuScene_Finish(uint32_t cursor, uint32_t room, uint32_t frame, uint32_t field, uint32_t scene, uint32_t count, uint32_t face)
{
    const uint32_t from = cursor;
    const uint8_t *tags = AT(scene, (size_t)count * 4);
    uint32_t left, entry;
    int i;
    new_frame(frame & LINK_MASK);
    if (!now.count || !tags || room < (EACH_FRAME + 3) * PACKET_BYTES) return 0;
    /* The end first, so that there always is one. */
    put(&cursor, &room, face, GPU_SCENE_END, 0);
    if (now.leaves) put(&cursor, &room, field, GPU_SCENE_LEAVE, (uint32_t)now.leaves - 1);
    left = room - (uint32_t)(now.count + 1) * PACKET_BYTES;
    if (now.tests) {
        /* What else is in the scene's table has its entry for a depth: cards are sorted at a sixteenth of their distance, and so
         * is a model's whole run (model_service.c, sort). The farthest entry is not among them: the shadows, which lie on the
         * ground, and the picture knows that of what follows a scene. */
        for (entry = count - 1; entry-- > 0 && left >= PACKET_BYTES;) {
            const uint32_t empty = entry ? (scene + entry * 4 - 4) & LINK_MASK : LINK_MASK;
            if ((word_at(tags + entry * 4) & LINK_MASK) != empty) put(&cursor, &left, scene + entry * 4, GPU_SCENE_DEPTH, entry);
        }
    }
    room = (uint32_t)(now.count + 1) * PACKET_BYTES;
    /* The last put is the first drawn: the backdrops, then the others, each in the order they were asked for. */
    for (i = now.count - 1; i >= 0; i--) if (!now.behind[i]) put(&cursor, &room, now.tag[i], GPU_SCENE_DRAW, (uint32_t)i);
    for (i = now.count - 1; i >= 0; i--) if (now.behind[i]) put(&cursor, &room, now.tag[i], GPU_SCENE_DRAW, (uint32_t)i);
    /* The field ends where the 3D scene's table begins, wherever the scene that stands for it is drawn. */
    if (now.leaves) put(&cursor, &room, scene + (count - 1) * 4, GPU_SCENE_LEFT, 0);
    now.count = now.leaves = now.tests = 0;
    return cursor - from;
}

/* --- skins ---------------------------------------------------------------- */

int GpuScene_SkinRoom(void)
{
    int i;
    for (i = GPU_SCENE_SLOTS; i < GPU_SCENE_ALL; i++) if (!slots[i].scene) return 1;
    return 0;
}

int GpuScene_KeepSkin(const GlbScene *scene)
{
    int i;
    for (i = GPU_SCENE_SLOTS; i < GPU_SCENE_ALL && slots[i].scene; i++) continue;
    if (i == GPU_SCENE_ALL) return -1;
    slots[i].scene = (GlbScene *)scene; /* only read */
    slots[i].owner = -1;
    slots[i].generation = ++generations;
    slots[i].middle[0] = slots[i].middle[1] = slots[i].reach = 0;
    return i;
}

static int skins_refused;
void GpuScene_RefuseSkins(void) { skins_refused = 1; }
const char *GpuScene_SkinsRefused(void) { return skins_refused ? "this graphics driver does not draw it as it should" : NULL; }
const char *GpuScene_SkinsNotShown(void)
{
    return picture != GPU_SCENE_SHOWN ? reasons[picture] : GpuScene_SkinsRefused();
}
void GpuScene_SkinFailed(int slot, int failed)
{
    if (failed && !slots[slot].failed) fprintf(stderr, "memories-pc: a model's .glb is not shown, its body stands in: the graphics memory has no room for it\n");
    slots[slot].failed = failed;
}
int GpuScene_SkinHasFailed(int slot) { return slot >= 0 && slot < GPU_SCENE_ALL && slots[slot].failed; }

void GpuScene_DropSkin(int slot)
{
    if (slot >= GPU_SCENE_SLOTS && slot < GPU_SCENE_ALL) memset(&slots[slot], 0, sizeof(slots[slot]));
}

GpuScenePose *GpuScene_SkinPose(uint32_t frame, int index, int slot, int bone_count, float (**bones)[3][4])
{
    GpuScenePose *p = &skin_poses[next_skin_pose];
    float (*kept)[3][4] = p->bones;
    int room = p->bone_room;
    if (bone_count > room) {
        if (!(kept = realloc(kept, (size_t)bone_count * sizeof(*kept)))) return NULL;
        room = bone_count;
    }
    next_skin_pose = (next_skin_pose + 1) % SKIN_POSES;
    memset(p, 0, sizeof(*p));
    p->bones = *bones = kept;
    p->bone_room = room;
    p->bone_count = bone_count;
    p->frame = frame & LINK_MASK;
    p->index = index + 1;
    p->slot = slot;
    p->generation = slots[slot].generation;
    p->skin = p->over = 1;
    return p;
}

int GpuScene_Wrap(uint32_t cursor, uint32_t first, uint32_t last, uint32_t frame)
{
    uint8_t *to = AT(cursor, GPU_SCENE_WRAP), *end = AT(last, 4);
    int i;
    frame &= LINK_MASK;
    if (wrapped.frame != frame) {
        wrapped.frame = frame;
        wrapped.count = 0;
    }
    if (wrapped.count == SKINS_MOST || !to || !end) {
        static int said;
        if (!said) fprintf(stderr, "memories-pc: a model's .glb is not shown, its body stands in: more than %d in one frame\n", SKINS_MOST);
        said = 1;
        return -1;
    }
    for (i = 0; i < 2; i++) {
        put_word(to + i * PACKET_BYTES, (i ? word_at(end) & LINK_MASK : first & LINK_MASK) | (PACKET_BYTES / 4 - 1) << 24);
        put_word(to + i * PACKET_BYTES + 4, GPU_SCENE_MARK);
        put_word(to + i * PACKET_BYTES + 8, (uint32_t)(i ? GPU_SCENE_SKINNED : GPU_SCENE_SKIN) << 16 | (uint32_t)wrapped.count);
        put_word(to + i * PACKET_BYTES + 12, frame);
    }
    put_word(end, (word_at(end) & ~LINK_MASK) | ((cursor + PACKET_BYTES) & LINK_MASK));
    return wrapped.count++;
}

const GpuScenePose *GpuScene_Pose(const uint32_t data[GPU_SCENE_MARK_WORDS])
{
    const int index = (int)GPU_SCENE_VALUE(data[0]) + 1;
    int i, at;
    if (GPU_SCENE_KIND(data[0]) == GPU_SCENE_SKIN) {
        for (i = 1; i <= SKIN_POSES; i++) {
            const GpuScenePose *p = &skin_poses[(next_skin_pose + SKIN_POSES - i) % SKIN_POSES];
            if (p->index == index && p->frame == data[1]) return slots[p->slot].scene && slots[p->slot].generation == p->generation ? p : NULL;
        }
        return NULL;
    }
    for (i = 1; i <= POSES; i++) { /* the newest first: a loaded state's frame may be here twice */
        at = (next_pose + POSES - i) % POSES;
        if (poses[at].index == index && poses[at].frame == data[1])
            return slots[poses[at].slot].generation == poses[at].generation ? &poses[at] : NULL;
    }
    return NULL;
}
