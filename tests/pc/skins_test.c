/* src/pc/models/skins.c with the reader of its files and the markers of render/gpu_scene.c: which clip and when, where it stands,
 * what is kept, and what happens when it cannot be. The model is a post made here, of two bones. A 32-bit program: a marker's
 * addresses are its own. */
#include "pc/models/skins.h"
#include "pc/render/gpu_scene.h"
#include <math.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "scratch.h"

static int failures;
#define CHECK(what) do { if (!(what)) { printf("%d: %s\n", __LINE__, #what); failures++; } } while (0)

/* --- stand-ins: the GTE's projection, and libpng, which no file here needs --- */
uint32_t Memories_GteReadControl(unsigned index) { return index == 24 ? 160u << 16 : index == 25 ? 108u << 16 : index == 26 ? 512 : 0; }
int png_image_begin_read_from_memory(png_imagep image, png_const_voidp memory, size_t size) { (void)image; (void)memory; (void)size; return 0; }
int png_image_finish_read(png_imagep image, png_const_colorp background, void *buffer, png_int_32 stride, void *map) { (void)image; (void)background; (void)buffer; (void)stride; (void)map; return 0; }
void png_image_free(png_imagep image) { (void)image; }

/* --- the post: from 0 to 2 metres up, its upper half on the second bone; clips of one second in which that bends over to +x --- */
#define CLIPS "Idle\0Post|Attack_01\0Defeat\0attacker\0"
static char path[SCRATCH_MAX + 16];
static uint8_t file[8192];

static void put(uint8_t *at, uint32_t word) { memcpy(at, &word, 4); }

static size_t post(const char *clips, float high)
{
    static const uint8_t joints[12] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0};
    static const float shares[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, times[2] = {0, 1};
    const float places[9] = {-0.5f, 0, 0, 0.5f, 0, 0, 0, high, 0};
    const float binds[32] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -high / 2, 0, 1};
    const float turns[8] = {0, 0, 0, 1, 0, 0, -0.70710678f, 0.70710678f};
    char *text = (char *)file + 20;
    size_t used, at;
    int first = 1;
    memset(file, 0, sizeof(file));
    used = (size_t)sprintf(text, "{\"asset\":{\"version\":\"2.0\"},\"scenes\":[{\"nodes\":[0,1]}],\"nodes\":[{\"mesh\":0,\"skin\":0},{\"children\":[2]},{\"translation\":[0,%g,0]}],"
                                 "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2}}]}],\"skins\":[{\"joints\":[1,2],\"inverseBindMatrices\":3}],"
                                 "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},{\"bufferView\":0,\"byteOffset\":36,\"componentType\":5121,\"count\":3,\"type\":\"VEC4\"},"
                                 "{\"bufferView\":0,\"byteOffset\":48,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"},{\"bufferView\":0,\"byteOffset\":96,\"componentType\":5126,\"count\":2,\"type\":\"MAT4\"},"
                                 "{\"bufferView\":0,\"byteOffset\":224,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\"},{\"bufferView\":0,\"byteOffset\":232,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"}],"
                                 "\"bufferViews\":[{\"buffer\":0,\"byteLength\":264}],\"buffers\":[{\"byteLength\":264}],\"animations\":[", high / 2);
    for (; *clips; clips += strlen(clips) + 1, first = 0)
        used += (size_t)sprintf(text + used, "%s{\"name\":\"%s\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":2,\"path\":\"rotation\"}}],\"samplers\":[{\"input\":4,\"output\":5}]}", first ? "" : ",", clips);
    used += (size_t)sprintf(text + used, "]}");
    while (used % 4) text[used++] = ' ';
    put(file, 0x46546C67u);
    put(file + 4, 2);
    put(file + 12, (uint32_t)used);
    put(file + 16, 0x4E4F534Au);
    at = 20 + used;
    put(file + at, 264);
    put(file + at + 4, 0x004E4942u);
    at += 8;
    memcpy(file + at, places, 36);
    memcpy(file + at + 36, joints, 12);
    memcpy(file + at + 48, shares, 48);
    memcpy(file + at + 96, binds, 128);
    memcpy(file + at + 224, times, 8);
    memcpy(file + at + 232, turns, 32);
    put(file + 8, (uint32_t)(at + 264));
    return at + 264;
}

static void save(size_t size)
{
    FILE *out = fopen(path, "wb");
    CHECK(out && fwrite(file, 1, size, out) == size);
    if (out) fclose(out);
}

/* --- a frame --- */
static uint32_t packets[64];
static uint32_t frame = 100;
static int next_index;
static uint32_t link_of(const void *at) { return (uint32_t)(uintptr_t)at & 0xffffffu; }

/* A body at rest: 480 high, from what it stands on at y 14 up, its middle 250 along z from its origin, which is at 7, 0, 9. */
static void fit(int model, int broad)
{
    const SkinRest rest = {{-broad, -466, 250 - broad / 2}, {broad / 2, 14, 250 + broad / 2}, {0, -200, 250}};
    Skins_Fit(model, &rest);
}
static SkinBody body_of(int model)
{
    SkinBody b;
    int i;
    memset(&b, 0, sizeof(b));
    b.model = model;
    b.row = 1;
    b.length = 1600;
    b.frame = frame;
    for (i = 0; i < 3; i++) b.camera[i][i] = b.root[i][i] = 4096, b.light[i] = 256;
    b.camera_at[2] = 2000;
    b.root_at[0] = 7, b.root_at[2] = 9;
    b.middle[0] = 7, b.middle[1] = -200, b.middle[2] = 259;
    b.fade = 255;
    return b;
}

/* The body's run between its markers, and the pose that the picture finds by the first. */
static const GpuScenePose *shown(const SkinBody *b)
{
    int index;
    packets[0] = 1u << 24 | link_of(&packets[4]);
    packets[4] = 1u << 24 | 0x123456u;
    index = GpuScene_Wrap((uint32_t)(uintptr_t)&packets[16], link_of(&packets[0]), (uint32_t)(uintptr_t)&packets[4], b->frame);
    CHECK(index == next_index);
    next_index++;
    CHECK(packets[16] == (3u << 24 | link_of(&packets[0])) && packets[4] == (1u << 24 | link_of(&packets[20])) && packets[20] == (3u << 24 | 0x123456u));
    CHECK(packets[17] == GPU_SCENE_MARK && GPU_SCENE_KIND(packets[18]) == GPU_SCENE_SKIN && packets[19] == b->frame);
    CHECK(packets[21] == GPU_SCENE_MARK && GPU_SCENE_KIND(packets[22]) == GPU_SCENE_SKINNED && !(packets[18] >> 24) && !(packets[22] >> 24));
    if (!Skins_Fitted(b->model)) fit(b->model, 180);
    Skins_Place(b, index);
    return GpuScene_Pose(&packets[18]);
}
static const GpuScenePose *next_frame(SkinBody *b)
{
    b->frame = b->clock = ++frame;
    next_index = 0;
    return shown(b);
}

/* Where a corner of it is in the world. */
static void corner(const GpuScenePose *p, int i, float out[3])
{
    unsigned generation;
    const GlbScene *s = GpuScene_Get(p->slot, &generation, NULL, NULL);
    const float (*bone)[4] = (const float (*)[4])p->bones[s->holds[i].bone[0]], *own = s->places[i];
    float at[3];
    int k;
    for (k = 0; k < 3; k++) at[k] = bone[k][0] * own[0] + bone[k][1] * own[1] + bone[k][2] * own[2] + bone[k][3];
    for (k = 0; k < 3; k++) out[k] = p->place[k][0] * at[0] + p->place[k][1] * at[1] + p->place[k][2] * at[2] + p->place[k][3];
}
static int corner_at(const GpuScenePose *p, int i, float x, float y, float z)
{
    float at[3];
    if (!p) return 0;
    corner(p, i, at);
    if (fabsf(at[0] - x) < 1.5f && fabsf(at[1] - y) < 1.5f && fabsf(at[2] - z) < 1.5f) return 1;
    printf("corner %d is at %.1f %.1f %.1f\n", i, at[0], at[1], at[2]);
    return 0;
}

static const SkinWish plain = {100, 0, 1, 0};
#define NONE "\n\n\n\n\n\n\n\n\n"

static void declared(void)
{
    char why[200];
    uint32_t triangles = 9;
    save(post(CLIPS, 2));
    CHECK(!Skins_Any() && !Skins_Declare(6, 9, "/nowhere.glb", &plain, NONE, why, sizeof(why)) && !Skins_Any());
    CHECK(!Skins_Has(3) && Skins_Declare(3, 1, path, &plain, NONE, why, sizeof(why)) == 1 && !why[0] && Skins_Has(3) && !Skins_Has(2) && !Skins_Has(4) && !Skins_Has(-1));
    CHECK(Skins_Declare(5, 1, path, &plain, NONE, why, sizeof(why)) == 1 && Skins_Of(1, &triangles, why, sizeof(why)) == 2 && triangles == 2 && !why[0]);
    CHECK(Skins_Of(0, &triangles, why, sizeof(why)) == 0 && triangles == 0);
    CHECK(!Skins_Declare(6, 1, "/nowhere.glb", &plain, NONE, why, sizeof(why)) && strstr(why, "cannot be read"));
    file[0] = 'x';
    save(400);
    CHECK(!Skins_Declare(6, 9, path, &plain, NONE, why, sizeof(why)) && strstr(why, "no .glb file"));
    /* It has a skin all the same, by which the game sorts its body: as on a machine that can read the file. But nothing is made ready for it. */
    CHECK(Skins_Has(6) && Skins_Fitted(6) && Skins_Of(9, &triangles, why, sizeof(why)) == 1 && triangles == 0 && strstr(why, "no .glb file"));
    Skins_Want(6, frame);
    {
        SkinBody b = body_of(6);
        CHECK(!next_frame(&b));
    }
    Skins_Move(3, 2), Skins_Move(5, 3);
    CHECK(Skins_Any());
    Skins_Move(3, 5), Skins_Move(2, 3);
    save(post(CLIPS, 2));
    Skins_Move(5, 4);
    CHECK(!Skins_Has(5) && Skins_Has(4));
    Skins_Move(4, -1);
    CHECK(Skins_Any() && !Skins_Has(4) && Skins_Of(1, &triangles, why, sizeof(why)) == 1);
}

static void stands(void)
{
    SkinBody b = body_of(3);
    const GpuScenePose *p;
    float tall = 480, first[3], then[3];
    int i;
    CHECK(!Skins_Fitted(3));
    Skins_Want(3, frame);
    p = next_frame(&b);
    CHECK(p && p->skin && p->bone_count == 2 && p->h == 512 && p->ofx == 160 && p->ofy == 108 && p->fade == 1 && p->blend == 0 && p->light && p->camera[2][3] == 2000);
    /* At rest it bends as the clip goes: from upright in a second by the game's frames, a sixtieth each. */
    b.frame = frame = 60 * 7 - 1;
    p = next_frame(&b);
    CHECK(corner_at(p, 0, 7 - tall / 4, -10 + tall * 0.05f, 259) || corner_at(p, 0, 7 + tall / 4, -10 + tall * 0.05f, 259));
    CHECK(corner_at(p, 2, 7, -10 + tall * 0.05f - tall, 259));
    /* Half way through: 45 degrees over, to the file's +x, which is the game's too. */
    b.frame = frame = 60 * 7 + 29;
    p = next_frame(&b);
    CHECK(corner_at(p, 2, 7 + tall / 2 * 0.70711f, -10 + tall * 0.05f - tall / 2 * 1.70711f, 259));
    /* The breath of the body at rest does not move it. */
    corner(p, 0, first);
    b.middle[0] += 40;
    for (i = 0; i < 20; i++) p = next_frame(&b);
    corner(p, 0, then);
    CHECK(fabsf(first[0] - then[0]) < 0.01f);
    /* Turned about, twice as large and twice as wide: all in the body's own space. */
    b = body_of(3);
    for (i = 0; i < 3; i++) b.root[i][i] = i == 1 ? 8192 : -8192;
    b.middle[0] = 7, b.middle[1] = -400, b.middle[2] = 9 - 500;
    b.frame = frame = 60 * 9 - 1;
    b.who = 1;
    p = next_frame(&b);
    CHECK(corner_at(p, 2, 7, -20 + tall * 0.1f - tall * 2, 9 - 500) && p->turned[0] < -0.99f);
}

/* One that is broader than the body is as broad as that, and no less than half as high. */
static void broad(void)
{
    SkinBody b = body_of(7);
    const GpuScenePose *p;
    char why[200];
    float at[3];
    save(post(CLIPS, 0.4f)); /* a metre broad, 0.4 high: 960 across to be as high as the body */
    CHECK(Skins_Declare(7, 6, path, &plain, NONE, why, sizeof(why)) == 1 && Skins_Declare(8, 6, path, &plain, NONE, why, sizeof(why)) == 1);
    b.who = 5;
    fit(7, 360);
    b.frame = frame = 60 * 30 - 1;
    p = next_frame(&b);
    if (p) corner(p, 0, at);
    CHECK(p && fabsf(fabsf(at[0] - 7) - 360) < 1.5f && corner_at(p, 2, 7, -10 + 480 * 0.05f - 360 * 0.8f, 259));
    b.model = 8;
    fit(8, 156);
    b.frame = frame = 60 * 31 - 1;
    p = next_frame(&b);
    CHECK(corner_at(p, 2, 7, -10 + 480 * 0.05f - 240, 259));
    save(post(CLIPS, 2));
}

static void moves(void)
{
    SkinBody b = body_of(3);
    const GpuScenePose *p;
    float tall = 480, ground = -10 + 480 * 0.05f;
    int i;
    b.who = 2;
    b.frame = frame = 60 * 11 - 1;
    p = next_frame(&b);
    CHECK(corner_at(p, 2, 7, ground - tall, 259));
    /* The first star's attack, half through its row: the clip is as far, but the bones take six frames to go over to it. */
    b.row = 3;
    b.position = b.length / 2;
    p = next_frame(&b);
    CHECK(!corner_at(p, 2, 7 + tall / 2 * 0.70711f, ground - tall / 2 * 1.70711f, 259));
    for (i = 0; i < 6; i++) p = next_frame(&b);
    CHECK(corner_at(p, 2, 7 + tall / 2 * 0.70711f, ground - tall / 2 * 1.70711f, 259));
    b.position = b.length;
    p = next_frame(&b);
    CHECK(corner_at(p, 2, 7 + tall / 2, ground - tall / 2, 259));
    /* It goes where the row carries the body. */
    b.middle[2] = 0;
    for (i = 0; i < 30; i++) p = next_frame(&b);
    CHECK(corner_at(p, 2, 7 + tall / 2, ground - tall / 2, 0));
    /* A row with no clip has the rest's; a length of none is no division. */
    b.row = 7;
    b.length = 0;
    for (i = 0; i < 60; i++) p = next_frame(&b);
    CHECK(p != NULL);
    b.row = 6;
    for (i = 0; i < 10; i++) p = next_frame(&b);
    CHECK(corner_at(p, 2, 7, ground - tall, 0));
    /* With a picture that shows none nothing is made; and it goes on as it is when it does again. */
    GpuScene_SetPicture(GPU_SCENE_LOW);
    CHECK(!next_frame(&b));
    GpuScene_SetPicture(GPU_SCENE_SHOWN);
    CHECK(corner_at(next_frame(&b), 2, 7, ground - tall, 0) && !GpuScene_SkinsNotShown());
    /* A fade, a light, a tint that is added. */
    b.fade = 51, b.light[1] = 128, b.blend = 2;
    p = next_frame(&b);
    CHECK(p && fabsf(p->fade - 0.2f) < 0.001f && p->color[0] == 1 && p->color[1] == 0.5f && p->blend == 2 && !p->behind);
}

static void wishes(void)
{
    static const SkinWish odd = {50, 90, 0, 1};
    SkinBody b = body_of(4);
    const GpuScenePose *p;
    char why[200];
    int i;
    CHECK(Skins_Declare(4, 2, path, &odd, "Defeat\n\nattacker\n\n\n\n\n\n\n", why, sizeof(why)) == 1);
    b.who = 3;
    b.frame = frame = 60 * 20 - 1;
    p = next_frame(&b);
    CHECK(corner_at(p, 2, 7, -10 + 480 * 0.05f - 240, 259) && !p->light);
    CHECK(corner_at(p, 0, 7, -10 + 480 * 0.05f, 259 + 60)); /* what was to the left is behind */
    b.row = 3;
    b.middle[2] = 0;
    for (i = 0; i < 30; i++) p = next_frame(&b);
    CHECK(corner_at(p, 2, 7, -10 + 480 * 0.05f - 240, 259)); /* it stays where it stood */
}

/* The rest goes by the game's count of VBlanks: a frame that is late is as much further, and none jumps; and the same count, after a
 * state or a replay's jump, is the same pose. */
static void clocked(void)
{
    static const int steps[] = {1, 1, 2, 1, 1, 3, 1, 2, 2, 1, 1, 1};
    SkinBody b = body_of(3);
    const GpuScenePose *p;
    float at[3], was = 0;
    uint32_t clock = 60 * 777 + 3, begun = clock;
    int i, k;
    b.who = 6;
    for (k = 0; k < 2; k++, clock = begun) {
        for (i = 0; i < 12; i++) {
            const float turn = (float)(clock % 60) / 60 * 1.5707963f;
            b.frame = ++frame, b.clock = clock, next_index = 0;
            if (!(p = shown(&b))) break;
            corner(p, 2, at);
            CHECK(fabsf(at[0] - 7 - 240 * sinf(turn)) < 2.5f && (!i || at[0] > was)); /* the turn between two keys is a sphere's: near it */
            was = at[0];
            clock += (uint32_t)steps[i];
        }
        CHECK(i == 12);
        b.frame = frame += 5000;
    }
}

/* Parts drawn once more for an effect, in another row than the body is in: they are left out, and the crossing between two clips goes on. */
static void once_more(void)
{
    SkinBody b = body_of(3), again;
    const GpuScenePose *p;
    float at[3];
    int i;
    b.who = 7;
    b.row = 3, b.position = b.length;
    for (i = 0; i < 9; i++) next_frame(&b);
    b.row = 1;
    for (i = 0; i < 8; i++) {
        b.clock = 60 * 50;
        b.frame = ++frame, next_index = 0;
        p = shown(&b);
        again = b;
        again.unseen = 1, again.row = 3;
        CHECK((p = shown(&again)) != NULL && p->behind);
    }
    b.frame = ++frame, next_index = 0;
    p = shown(&b);
    CHECK(p && !p->behind);
    if (p) corner(p, 2, at);
    CHECK(p && fabsf(at[0] - 7) < 1.5f);
}

static void named(void)
{
    char why[200];
    SkinBody b = body_of(8);
    const GpuScenePose *p;
    int i;
    save(post("Repouso \\u00e9\0Other\0Appear\0Hit\\u00e9\0", 2));
    CHECK(Skins_Declare(8, 8, path, &plain, "Repouso \xC3\xA9\n\n\n\n\n\n\n\n\n", why, sizeof(why)) == 1);
    b.who = 8;
    b.clock = 30, b.frame = ++frame, next_index = 0;
    p = shown(&b);
    CHECK(corner_at(p, 2, 7 + 240 * 0.70711f, 14 - 240 * 1.70711f, 259)); /* it moves: the clip was found */
    b.row = 2, b.position = b.length;
    for (i = 0; i < 8; i++) p = next_frame(&b);
    CHECK(corner_at(p, 2, 7 + 240, 14 - 240, 259)); /* as it appears */
    b.row = 5; /* a word that goes on is another word */
    for (i = 0; i < 8; i++) b.clock = 0, b.frame = ++frame, next_index = 0, p = shown(&b);
    CHECK(corner_at(p, 2, 7, 14 - 480, 259));
    save(post(CLIPS, 2));
}

/* No room by its size alone: the file is not read for it, and nobody has to go for one that would not fit. */
static void no_room(void)
{
    char why[200], away[sizeof(path) + 8];
    uint32_t triangles;
    SkinBody a = body_of(60), b = body_of(61);
    CHECK(Skins_Declare(60, 7, path, &plain, NONE, why, sizeof(why)) == 1 && Skins_Declare(61, 11, path, &plain, NONE, why, sizeof(why)) == 1);
    a.who = 9, b.who = 10;
    CHECK(next_frame(&a) != NULL);
    frame += 1000;
    setenv("MEMORIES_MODEL_MEMORY_KB", "1", 1);
    snprintf(away, sizeof(away), "%s.away", path);
    CHECK(!rename(path, away));
    Skins_Want(61, frame);
    CHECK(!next_frame(&b) && Skins_Of(11, &triangles, why, sizeof(why)) == 1 && strstr(why, "no memory left for it beside"));
    unsetenv("MEMORIES_MODEL_MEMORY_KB");
    CHECK(next_frame(&a) != NULL); /* it is still there */
    CHECK(!next_frame(&b)); /* not asked for in every frame */
    CHECK(!rename(away, path));
    Skins_Want(61, frame);
    CHECK(next_frame(&b) != NULL && Skins_Of(11, &triangles, why, sizeof(why)) == 1 && !why[0]);
}

/* What it keeps and what it does without. */
static void kept(void)
{
    char why[200];
    uint32_t triangles;
    SkinBody b;
    const GpuScenePose *p;
    unsigned generation;
    uint32_t data[2];
    int i, many = GPU_SCENE_SKINS + 6, seen = 0;
    for (i = 10; i < 10 + many; i++) CHECK(Skins_Declare(i, 3, path, &plain, NONE, why, sizeof(why)) == 1);
    /* One after the other: those drawn longest ago make room. */
    for (i = 10; i < 10 + many; i++) {
        b = body_of(i);
        seen += next_frame(&b) != NULL;
    }
    CHECK(seen == many && Skins_Of(3, &triangles, why, sizeof(why)) == many && !why[0]);
    b = body_of(10); /* the first has gone, and comes back */
    p = next_frame(&b);
    CHECK(p && GpuScene_Get(p->slot, &generation, NULL, NULL));
    /* A marker of a skin that was let go since finds nothing. */
    memcpy(data, &packets[18], sizeof(data));
    CHECK(GpuScene_Pose(data) == p);
    i = p->slot;
    Skins_Move(10, -1);
    CHECK(!GpuScene_Pose(data));
    b = body_of(11); /* nor the one that has its place now */
    p = next_frame(&b);
    CHECK(p && p->slot == i && !GpuScene_Pose(data));
    /* All in one frame: the last do not fit, their bodies are shown, and why is told. */
    b.frame = ++frame;
    next_index = 0;
    for (i = 11, seen = 0; i < 10 + many; i++) {
        b.model = i;
        seen += shown(&b) != NULL;
    }
    CHECK(seen == GPU_SCENE_SKINS && Skins_Of(3, &triangles, why, sizeof(why)) == many - 1 && strstr(why, "no memory left"));
    b.model = 9 + many; /* wanted again later, as its model is loaded, there is room */
    CHECK(!next_frame(&b) && !next_frame(&b) && !next_frame(&b));
    Skins_Want(9 + many, frame);
    CHECK(next_frame(&b) && Skins_Of(3, &triangles, why, sizeof(why)) == many - 1);
    /* No more markers in a frame than there are places for. */
    for (; next_index < SKINS_EACH_FRAME;) shown(&b);
    CHECK(GpuScene_Wrap((uint32_t)(uintptr_t)&packets[16], link_of(&packets[0]), (uint32_t)(uintptr_t)&packets[4], b.frame) == -1);
    /* The picture had no room for one. */
    b = body_of(11);
    p = next_frame(&b);
    CHECK(p != NULL);
    if (p) GpuScene_SkinFailed(p->slot, 1);
    CHECK(Skins_Of(3, &triangles, why, sizeof(why)) && why[0]);
    /* Its file is another now, or gone: it is not looked for in every frame. */
    CHECK(Skins_Declare(90, 4, path, &plain, NONE, why, sizeof(why)) == 1 && Skins_Declare(91, 5, path, &plain, NONE, why, sizeof(why)) == 1);
    save(300);
    b = body_of(90);
    CHECK(!next_frame(&b) && Skins_Of(4, &triangles, why, sizeof(why)) == 1 && strstr(why, "cut short"));
    unlink(path);
    b.model = 91;
    CHECK(!next_frame(&b) && Skins_Of(5, &triangles, why, sizeof(why)) == 1 && strstr(why, "cannot be read"));
    GpuScene_RefuseSkins(); /* the driver does not draw them as it should: none, and that is the reason */
    b = body_of(11);
    CHECK(!next_frame(&b) && strstr(GpuScene_SkinsNotShown(), "driver") && Skins_Of(3, &triangles, why, sizeof(why)) && strstr(why, "driver"));
    b.model = 92; /* one that has none, places that are none */
    CHECK(!next_frame(&b));
    b.model = 11, b.who = 99;
    CHECK(!next_frame(&b));
}

int main(void)
{
    char folder[SCRATCH_MAX];
    if (!scratch_dir(folder, sizeof(folder), "memories-skins")) return 1;
    snprintf(path, sizeof(path), "%s/post.glb", folder);
    GpuScene_SetPicture(GPU_SCENE_SHOWN);
    declared();
    stands();
    broad();
    moves();
    clocked();
    once_more();
    named();
    wishes();
    no_room();
    kept();
    unlink(path);
    printf("skins: %d failures\n", failures);
    return failures != 0;
}
