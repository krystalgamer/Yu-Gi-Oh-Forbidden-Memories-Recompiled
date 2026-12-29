/* src/pc/render/gpu_scene.c: who has which scene, and the markers a frame gets. A 32-bit program: the addresses are its own. The
 * reader of the files is a stand-in here (glb_test.c has the real one). */
#include "pc/models/model_service.h"
#include "pc/render/gpu_scene.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(what) do { if (!(what)) { printf("%d: %s\n", __LINE__, #what); failures++; } } while (0)

/* --- stand-ins --- */
static uint32_t control[32];
uint32_t Memories_GteReadControl(unsigned index) { return control[index]; }
static int living;
static size_t weight = 1000;
GlbScene *Glb_Read(const void *bytes, size_t size, char *why, size_t why_size)
{
    GlbScene *s;
    (void)size;
    if (*(const char *)bytes != 'g') {
        snprintf(why, why_size, "it is no .glb file");
        return NULL;
    }
    s = calloc(1, sizeof(*s));
    s->bytes = weight;
    s->low[0] = -1000, s->high[0] = 1000, s->low[1] = -100, s->high[1] = 20, s->low[2] = -800, s->high[2] = 1200;
    strcpy(s->left_out, "its animations");
    living++;
    return s;
}
void Glb_Free(GlbScene *scene) { living -= scene != NULL, free(scene); }

/* --- a frame's tables --- */
#define LINK 0xffffffu
/* All under one top byte, as the game's packets are: a link has only the 24 bits below it (linked). */
static struct Tables {
    uint32_t field[64], scene[4096], face[64], packets[2048], game[64];
} rooms[2], *tables = rooms; /* the second where the first lies across a line of the top byte (main) */
#define m (*tables)
static uint32_t address(const void *at) { return (uint32_t)(uintptr_t)at; }
static uint32_t *linked(uint32_t link) { return (uint32_t *)(uintptr_t)((address(&m) & ~LINK) | link); }

static void clear(uint32_t *table, int count)
{
    int i;
    for (i = 0; i < count; i++) table[i] = i ? address(&table[i - 1]) & LINK : LINK;
}
/* A packet of the game's, first in an entry. */
static void sort(uint32_t *tag, uint32_t *packet)
{
    *packet = 1u << 24 | (*tag & LINK);
    *tag = (*tag & ~LINK) | (address(packet) & LINK);
}
static void frame_begins(void)
{
    memset(&m, 0, sizeof(m));
    clear(m.field, 64);
    clear(m.scene, 4096);
    clear(m.face, 64);
    sort(&m.field[30], &m.game[0]);
    sort(&m.scene[4095], &m.game[2]); /* a shadow */
    sort(&m.scene[40], &m.game[4]);   /* two cards */
    sort(&m.scene[40], &m.game[6]);
    sort(&m.scene[0], &m.game[8]);
    sort(&m.face[63], &m.game[10]);
}
static uint32_t finish(uint32_t frame, uint32_t room)
{
    return GpuScene_Finish(address(m.packets), room, frame, address(&m.field[63]), address(m.scene), 4096, address(&m.face[63]));
}
/* The marker first in an entry: its first word, 0 for none there. */
static uint32_t marker(const uint32_t *tag, uint32_t frame)
{
    const uint32_t *packet = linked(*tag & LINK);
    if (packet < m.packets || packet >= m.packets + 2048) return 0;
    CHECK(packet[0] >> 24 == 3 && packet[1] == GPU_SCENE_MARK && packet[3] == frame);
    CHECK(!(packet[1] >> 24) && !(packet[2] >> 24) && !(packet[3] >> 24)); /* NOPs to whoever does not know them */
    CHECK(GpuScene_DataWords(packet[1]) == 2);
    return packet[2];
}
/* What follows it. */
static const uint32_t *behind(const uint32_t *tag) { return linked(*linked(*tag & LINK) & LINK); }

static int place(int owner, int handle, uint32_t frame, const ScenePose *pose)
{
    return GpuScene_Place(owner, handle, frame, pose, 256, 128, 0, 0, address(&m.scene[4095]));
}

static void pose_of(ScenePose *pose) /* as ModelService_ScenePose */
{
    memset(pose, 0, sizeof(*pose));
    pose->scale = pose->height = MODEL_ONE;
    pose->tint = 0x808080;
    pose->light = 1;
    pose->sky = pose->horizon = pose->edge = -1;
    pose->table = MODEL_TABLE_SCENE;
    pose->depth = MODEL_OWN_DEPTH;
}

int main(void)
{
    char why[200];
    static uint32_t before[sizeof(m) / 4];
    int handles[17], i;
    ScenePose pose;
    const GpuScenePose *made;
    uint32_t data[2], bytes, all = (uint32_t)sizeof(m.packets);
    if ((address(rooms) ^ (address(rooms + 1) - 1u)) & ~LINK) tables = rooms + 1;
    pose_of(&pose);

    /* Who has which. */
    CHECK(!ModelService_LoadScene(3, "x", 1, why, sizeof(why)) && strstr(why, "no .glb"));
    for (i = 0; i < 8; i++) CHECK((handles[i] = ModelService_LoadScene(3, "g", 1, why, sizeof(why))) == 81 + i);
    CHECK(!strcmp(why, "its animations"));
    CHECK(!ModelService_LoadScene(3, "g", 1, why, sizeof(why)) && strstr(why, "8 .glb"));
    for (; i < 16; i++) CHECK((handles[i] = ModelService_LoadScene(4, "g", 1, NULL, 0)) == 81 + i);
    CHECK(!ModelService_LoadScene(5, "g", 1, why, sizeof(why)) && strstr(why, "16 .glb") && living == 16);
    CHECK(!GpuScene_Free(3, handles[9]) && !GpuScene_Free(3, 80) && !GpuScene_Free(3, 97) && GpuScene_Free(4, handles[9]) && !GpuScene_Free(4, handles[9]));
    GpuScene_FreeOwner(3);
    CHECK(living == 7);
    weight = 193u << 20;
    CHECK(!ModelService_LoadScene(3, "g", 1, why, sizeof(why)) && strstr(why, "192 MB") && living == 7);
    weight = 100u << 20; /* one of them fits, and not another */
    CHECK((i = ModelService_LoadScene(3, "g", 1, NULL, 0)) != 0 && !ModelService_LoadScene(3, "g", 1, why, sizeof(why)) && strstr(why, "192 MB"));
    GpuScene_Free(3, i);
    weight = 1000;
    GpuScene_FreeOwner(4);
    CHECK(!living);
    CHECK(!ModelService_SceneShown(why, sizeof(why)) && strstr(why, "OpenGL"));

    /* A frame with nothing drawn has no marker. */
    handles[0] = ModelService_LoadScene(3, "g", 1, NULL, 0);
    handles[1] = ModelService_LoadScene(3, "g", 1, NULL, 0);
    frame_begins();
    memcpy(before, &m, sizeof(m));
    CHECK(!finish(7, all) && !memcmp(before, &m, sizeof(m)));

    /* One in the field's place. */
    control[0] = 0x10000000u;  /* rotation: 0, 1 */
    control[1] = 0xF0000000u;  /* 0, -1 (R21) */
    control[4] = 0x1000;
    control[5] = 10, control[6] = (uint32_t)-20, control[7] = 700;
    control[24] = 160u << 16, control[25] = 108u << 16, control[26] = 400;
    pose.x = 5, pose.yaw = 1024, pose.scale = 8192, pose.tint = 0x8080FF;
    CHECK(!place(4, handles[0], 7, &pose) && place(3, handles[0], 7, &pose));
    bytes = finish(7, all);
    CHECK(bytes == 16 * 6); /* leave, left, draw, two entries, the end */
    CHECK(marker(&m.field[63], 7) == ((uint32_t)GPU_SCENE_LEAVE << 16 | 0) && behind(&m.field[63]) == &m.field[62]);
    CHECK(marker(&m.scene[4095], 7) == (uint32_t)GPU_SCENE_LEFT << 16);
    CHECK(behind(&m.scene[4095])[2] == (uint32_t)GPU_SCENE_DRAW << 16 && linked(*behind(&m.scene[4095]) & LINK) == &m.game[2]);
    CHECK(marker(&m.scene[40], 7) == ((uint32_t)GPU_SCENE_DEPTH << 16 | 40) && behind(&m.scene[40]) == &m.game[6]);
    CHECK(marker(&m.scene[0], 7) == ((uint32_t)GPU_SCENE_DEPTH << 16 | 0) && behind(&m.scene[0]) == &m.game[8]);
    CHECK(marker(&m.face[63], 7) == (uint32_t)GPU_SCENE_END << 16 && behind(&m.face[63]) == &m.game[10]);
    CHECK(!marker(&m.scene[41], 7) && !marker(&m.field[30], 7));
    CHECK(!finish(7, all)); /* once */

    /* The same words whoever draws it: a replay's. */
    memcpy(before, &m, sizeof(m));
    GpuScene_SetPicture(GPU_SCENE_SHOWN);
    CHECK(ModelService_SceneShown(NULL, 0));
    frame_begins();
    place(3, handles[0], 7, &pose);
    CHECK(finish(7, all) == bytes && !memcmp(before, &m, sizeof(m)));

    /* What the marker stands for. */
    data[0] = (uint32_t)GPU_SCENE_DRAW << 16, data[1] = 7;
    made = GpuScene_Pose(data);
    CHECK(made && made->camera[0][1] == 1 && made->camera[1][0] == -1 && made->camera[2][2] == 1 && made->camera[0][0] == 0 && made->camera[0][3] == 10 && made->camera[1][3] == -20);
    if (made) {
        CHECK(made->place[0][3] == 5 && made->place[0][2] > 1.99f && made->place[2][0] < -1.99f && made->place[1][1] == 2);
        CHECK(made->h == 400 && made->ofx == 160 && made->ofy == 108);
        CHECK(made->color[0] == 1 && made->color[1] == 0.5f && made->color[2] == 0); /* the tint by the field's light */
        CHECK(made->fade == 1 && !made->has_sky && !made->over && !made->apart && made->edge == 0.25f);
    }
    data[1] = 8;
    CHECK(!GpuScene_Pose(data)); /* a loaded state's */
    data[1] = 7, data[0]++;
    CHECK(!GpuScene_Pose(data));

    /* Two, the first over the field, the second as if it were the field; and one that is the screen's. */
    frame_begins();
    pose.over = 1;
    place(3, handles[0], 9, &pose);
    pose.over = 0, pose.behind = 1, pose.edge = 0, pose.sky = 0xFF0000, pose.fade = 51;
    place(3, handles[1], 9, &pose);
    CHECK(finish(9, all) == 16 * 7);
    CHECK(marker(&m.field[63], 9) == ((uint32_t)GPU_SCENE_LEAVE << 16 | 1));
    CHECK(marker(&m.scene[4095], 9) == (uint32_t)GPU_SCENE_LEFT << 16);
    CHECK(behind(&m.scene[4095])[2] == ((uint32_t)GPU_SCENE_DRAW << 16 | 1)); /* the backdrop first */
    CHECK(linked(*behind(&m.scene[4095]) & LINK)[2] == (uint32_t)GPU_SCENE_DRAW << 16);
    data[0] = (uint32_t)GPU_SCENE_DRAW << 16 | 1, data[1] = 9;
    made = GpuScene_Pose(data);
    CHECK(made && made->has_sky && made->sky[0] == 1 && made->horizon[0] == 1 && made->edge == 0 && made->behind && made->fade > 0.79f && made->fade < 0.81f);
    frame_begins();
    place(3, handles[1], 10, &pose);
    CHECK(finish(10, all) == 16 * 4 && !marker(&m.scene[40], 10)); /* nothing is hidden by it: no depths */
    /* At an entry of its own: the field ends where it did, and there is no sky to cover what is farther. */
    pose_of(&pose);
    pose.depth = 20, pose.sky = 5;
    frame_begins();
    GpuScene_Place(3, handles[1], 13, &pose, 256, 256, 256, 0, address(&m.scene[20]));
    CHECK(finish(13, all) == 16 * 6 && marker(&m.scene[4095], 13) == (uint32_t)GPU_SCENE_LEFT << 16 && behind(&m.scene[4095]) == &m.game[2]);
    CHECK(marker(&m.scene[20], 13) == (uint32_t)GPU_SCENE_DRAW << 16);
    data[0] = (uint32_t)GPU_SCENE_DRAW << 16, data[1] = 13;
    CHECK((made = GpuScene_Pose(data)) != NULL && !made->has_sky);
    CHECK(!ModelService_LoadScene(-1, "g", 1, why, sizeof(why)) && strstr(why, "owner") && !ModelService_LoadScene(3, NULL, 0, why, sizeof(why)) && strstr(why, "no file"));
    pose_of(&pose);
    pose.view = MODEL_VIEW_SCREEN;
    frame_begins();
    place(3, handles[1], 11, &pose);
    CHECK(finish(11, all) == 16 * 2 && !marker(&m.field[63], 11));
    data[0] = (uint32_t)GPU_SCENE_DRAW << 16, data[1] = 11;
    CHECK((made = GpuScene_Pose(data)) != NULL && made->apart && made->over);
    CHECK(GpuScene_Free(3, handles[1]) && !GpuScene_Pose(data)); /* gone since */
    handles[1] = ModelService_LoadScene(3, "g", 1, NULL, 0);
    CHECK(!GpuScene_Pose(data)); /* another is in its place */

    /* The game's count of frames past the 24 bits that a marker has; and the same frame twice, as a loaded state goes back to it. */
    pose_of(&pose);
    for (i = 1; i <= 2; i++) {
        pose.x = i;
        frame_begins();
        CHECK(place(3, handles[0], 0x1000014, &pose) && finish(0x1000014, all) && marker(&m.scene[4095], 0x14));
    }
    data[0] = (uint32_t)GPU_SCENE_DRAW << 16, data[1] = 0x14;
    CHECK((made = GpuScene_Pose(data)) != NULL && made->place[0][3] == 2);
    /* Half of the field still to come, in a light of one, a half and none. */
    pose.sky = 0xFFFFFF, pose.horizon = 0x808080;
    frame_begins();
    CHECK(GpuScene_Place(3, handles[0], 21, &pose, 256, 128, 0, 128, address(&m.scene[4095])));
    finish(21, all);
    data[1] = 21;
    made = GpuScene_Pose(data);
    CHECK(made && made->fade > 0.49f && made->fade < 0.51f);
    CHECK(made && made->sky[0] == 1 && made->sky[1] == 0.5f && made->sky[2] == 0 && made->horizon[1] > 0.25f && made->horizon[1] < 0.26f);

    /* Eight in a frame; and no room: no marker at all, and nothing changed. */
    pose_of(&pose);
    frame_begins();
    for (i = 0; i < 8; i++) CHECK(place(3, handles[0], 12, &pose));
    CHECK(!place(3, handles[0], 12, &pose));
    memcpy(before, &m, sizeof(m));
    CHECK(!finish(12, 100) && !memcmp(before, &m, sizeof(m)));
    /* Room for some: the scenes, the end, and the nearer entries go without. */
    for (i = 0; i < 100; i++) sort(&m.scene[1000 + i], &m.game[12 + i % 40]);
    CHECK(finish(12, 220) <= 220);
    CHECK(marker(&m.face[63], 12) == (uint32_t)GPU_SCENE_END << 16 && GPU_SCENE_KIND(marker(&m.scene[4095], 12)) == GPU_SCENE_LEFT);
    CHECK(marker(&m.scene[1099], 12) && !marker(&m.scene[1000], 12));

    GpuScene_FreeOwner(3);
    CHECK(!living);
    printf("gpu_scene: %d failures\n", failures);
    return failures != 0;
}
