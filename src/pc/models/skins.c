/* skins.h: who has which, the clip and the place of each in a frame. The picture's half is render/gl_scene.inc. */
#include "skins.h"
#include "pc/compat/fs.h"
#include "pc/compat/gte.h"
#include "pc/render/gpu_scene.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef MEMORIES_NATIVE_MODELS /* the addresses are the guest's, this unit is the host's (build_arm64.py) */
#include "pc/guest/translated_runtime.h"
#define AT(address, size) ((uint8_t *)GuestRuntime_ResolveData((void *)(uintptr_t)(address), (size)))
#define TEXT(address) ((const char *)AT(address, 1))
#else
#define AT(address, size) ((uint8_t *)(uintptr_t)(address))
#define TEXT(address) (address)
#endif

#define ROWS 10
#define NAME 64
#define PLACES 32           /* whose last pose is kept: a battle's two and the service's models */
#define OVER 6              /* frames that the bones take from one row's clip to the next's */
#define ONE 4096.0f
/* What all that are kept may take, here and as much again in the graphics memory, and less where the machine has little
 * (GpuScene_MemoryMost). The one that was drawn longest ago goes first; none that is in use. */
#define BYTES_MOST (sizeof(void *) > 4 ? (size_t)2 << 30 : (size_t)448 << 20)
#define IN_USE 2            /* frames since it was drawn, */
#define AWAITED 600         /* or since it was asked for, as the models of a battle are loaded one after the other */

typedef struct Skin {
    int mod;
    char *path;
    SkinWish wish;
    char named[ROWS][NAME]; /* the manifest's names for clips */
    uint32_t triangles;
    size_t bytes;           /* what it takes, or is going to by its head */
    int failed;             /* 1 for good; 2 there was no room beside the others: it is asked for again as it is next wanted, by its
                             * size alone; 3 the system had no memory as it was read: only once another was let go since */
    unsigned let_go;        /* `let_go` then */
    char why[200];
    GlbScene *scene;        /* NULL: not in memory */
    int slot;               /* the picture's */
    int clips[ROWS];        /* -1 none */
    float low[3], high[3];  /* of its rest */
    uint32_t drawn;         /* the game's frame then, or as it was asked for */
    int awaited;            /* it was not drawn since */
    char said[200];         /* what the log was last told of why it is not shown, or SHOWN: once for each change */
    int fitted;             /* its body was measured (Skins_Fit), */
    float middle[3], top, feet, broad; /* and this is what of it */
} Skin;
static Skin *skins;         /* by the model's place among the mods' */
static int skin_count;
static unsigned let_go;     /* how many were */

/* What the picture showed of each last. */
typedef struct Shown {
    int model, row;
    unsigned generation;
    uint32_t since, frame;  /* the row began to be shown; and it was last shown */
    GlbTurn *now, *from;    /* its nodes */
    int nodes, placed;
    float at[2];            /* where on the floor, in the body's space */
} Shown;
static Shown shown[PLACES];

/* Every way in which a body stands in for its skin comes here, and that it is shown, so that the log says which it is. */
static const char SHOWN[] = "shown";
static void told(Skin *skin, const char *why)
{
    if (!strcmp(skin->said, why)) return;
    snprintf(skin->said, sizeof(skin->said), "%s", why);
    if (why == SHOWN) fprintf(stderr, "memories-pc: %s is shown\n", skin->path);
    else fprintf(stderr, "memories-pc: a model's .glb is not shown, its body stands in: %s: %s\n", skin->path, why);
}

static void fail(Skin *skin, const char *why, int how)
{
    const char *slash = strrchr(skin->path, '/');
    skin->failed = how ? how : 1;
    skin->let_go = let_go;
    snprintf(skin->why, sizeof(skin->why), "%.60s: %.120s", slash ? slash + 1 : skin->path, why);
    if (how) told(skin, skin->why); /* else who asked does */
    else snprintf(skin->said, sizeof(skin->said), "%s", skin->why);
}

static int in_use(const Skin *skin, uint32_t frame) { return frame - skin->drawn <= (skin->awaited ? AWAITED : IN_USE); }

/* MEMORIES_TRACE_SKINS=1: a line for every one placed, for the tests. */
static int tracing(void)
{
    static int on = -1;
    if (on < 0) on = getenv("MEMORIES_TRACE_SKINS") != NULL;
    return on;
}

static void say(char *why, int why_size, const char *text)
{
    if (why && why_size > 0) snprintf((char *)AT(why, (size_t)why_size), (size_t)why_size, "%s", text);
}

static Skin *skin_of(int model) { return model >= 0 && model < skin_count && skins[model].path ? &skins[model] : NULL; }
int Skins_Has(int model) { return skin_of(model) != NULL; }
int Skins_Any(void)
{
    int i;
    for (i = 0; i < skin_count; i++) if (skins[i].path && skins[i].failed != 1) return 1;
    return 0;
}

static void drop(Skin *skin)
{
    if (!skin->scene) return;
    GpuScene_DropSkin(skin->slot);
    Glb_Free(skin->scene);
    skin->scene = NULL;
    let_go++;
}

void Skins_Move(int from, int to)
{
    Skin *skin = skin_of(from);
    if (from == to || !skin) return;
    if (to < 0) {
        drop(skin);
        free(skin->path);
    } else {
        skins[to] = *skin; /* it only ever goes down, to a place that is free */
    }
    memset(skin, 0, sizeof(*skin));
}

/* The whole file, or its first `most` bytes. */
static uint8_t *file_of(const char *path, size_t most, size_t *size, size_t *all)
{
    FILE *file = fopen(path, "rb");
    uint8_t *bytes = NULL;
    long long end;
    if (!file) return NULL;
    if (!fseek(file, 0, SEEK_END) && (end = ftell(file)) > 0 && end <= (long long)GLB_FILE_MOST && !fseek(file, 0, SEEK_SET)) {
        *all = (size_t)end;
        *size = *all < most ? *all : most;
        bytes = malloc(*size);
        if (bytes && fread(bytes, 1, *size, file) != *size) {
            free(bytes);
            bytes = NULL;
        }
    }
    fclose(file);
    return bytes;
}

/* GlbLookIn. */
static int look_in(void *file, size_t at, uint8_t *out, size_t size)
{
    return at < GLB_FILE_MOST && !fseek(file, (long)at, SEEK_SET) && fread(out, 1, size, file) == size;
}

int Skins_Declare(int model, int mod, const char *path, const SkinWish *wish, const char *clips, char *why, int why_size)
{
    char text[200] = "it cannot be read, or is larger than 256 MB";
    const char *from = TEXT(path), *names = TEXT(clips);
    uint8_t *bytes = NULL;
    size_t size, all, head = 20, memory = 0;
    uint32_t triangles = 0;
    Skin *skin;
    FILE *file;
    int row;
    if (model < 0) return 0;
    if (model >= skin_count) {
        const int count = model + 1 > skin_count * 2 ? model + 1 : skin_count * 2;
        Skin *more = realloc(skins, (size_t)count * sizeof(*more));
        if (!more) return 0;
        memset(more + skin_count, 0, (size_t)(count - skin_count) * sizeof(*more));
        skins = more;
        skin_count = count;
    }
    skin = &skins[model];
    drop(skin);
    free(skin->path);
    memset(skin, 0, sizeof(*skin));
    if ((bytes = file_of(from, head, &size, &all)) && size == head) {
        head = Glb_Head(bytes, all);
        free(bytes);
        bytes = head ? file_of(from, head, &size, &all) : NULL;
        if (!head) snprintf(text, sizeof(text), "it is no .glb file (glTF Binary)");
    }
    if (bytes && (file = fopen(from, "rb")) != NULL) {
        triangles = Glb_Count(bytes, size, all, look_in, file, &memory, text, sizeof(text));
        fclose(file);
    }
    free(bytes);
    if (!(skin->path = malloc(strlen(from) + 1))) return 0;
    strcpy(skin->path, from);
    skin->mod = mod;
    skin->triangles = triangles;
    skin->bytes = memory;
    if (!triangles) { /* its body stands in, which is loaded and sorted as if it were there */
        fail(skin, text, 0);
        say(why, why_size, text);
        return 0;
    }
    fprintf(stderr, "memories-pc: %s: %u triangles, for model %d of the mods'\n", from, (unsigned)triangles, model);
    memcpy(&skin->wish, AT(wish, sizeof(*wish)), sizeof(skin->wish));
    for (row = 1; names && row < ROWS && *names; row++) {
        const char *end = strchr(names, '\n');
        const size_t length = end ? (size_t)(end - names) : strlen(names);
        size_t most = length;
        if (most >= NAME) for (most = NAME - 1; most && ((unsigned char)names[most] & 0xC0) == 0x80; most--) continue; /* whole characters, as the file's (glb.c, copy_name) */
        snprintf(skin->named[row], NAME, "%.*s", (int)most, names);
        names += length + (end != NULL);
    }
    say(why, why_size, "");
    return (int)triangles;
}

int Skins_Of(int mod, uint32_t *triangles, char *why, int why_size)
{
    uint32_t sum = 0;
    int i, count = 0;
    say(why, why_size, "");
    for (i = 0; i < skin_count; i++) {
        if (!skins[i].path || skins[i].mod != mod) continue;
        count++;
        sum += skins[i].triangles;
        if (skins[i].failed) say(why, why_size, skins[i].why);
        else if (skins[i].scene && GpuScene_SkinHasFailed(skins[i].slot)) say(why, why_size, "the graphics memory has no room for one of them");
    }
    if (count && GpuScene_SkinsRefused()) say(why, why_size, GpuScene_SkinsRefused());
    memcpy(AT(triangles, sizeof(sum)), &sum, sizeof(sum));
    return count;
}

/* --- its clips ------------------------------------------------------------ */

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c; }

/* 2: the clip's name is `word`; 1: it begins with it and no letter follows ("Attack_01"); without what comes before the last
 * bar, which Blender puts there ("Armature|Idle"). */
static int fits(const char *name, const char *word)
{
    const char *bar = strrchr(name, '|');
    size_t i;
    if (bar) name = bar + 1;
    for (i = 0; word[i]; i++) if (lower(name[i]) != lower(word[i])) return 0;
    return !name[i] ? 2 : !((lower(name[i]) >= 'a' && lower(name[i]) <= 'z') || (unsigned char)name[i] >= 0x80);
}

static int clip_named(const GlbScene *scene, const char *const *words)
{
    int i, best = -1;
    for (; *words && best < 0; words++) {
        int how = 0;
        for (i = 0; i < scene->motion->clip_count; i++) {
            const int now = fits(scene->motion->clips[i].name, *words);
            if (now > how) best = i, how = now;
        }
    }
    return best;
}

static void choose_clips(Skin *skin)
{
    static const char *const words[ROWS][8] = {
        [1] = {"rest", "idle", "stand"}, [2] = {"appear", "enter", "entrance", "spawn"}, [3] = {"attack1", "attack"}, [4] = {"attack2", "attack"},
        [5] = {"hit", "hurt", "damage"}, [6] = {"defeat", "fall", "death", "die"}, [7] = {"win", "victory", "cheer", "taunt"},
        [8] = {"guard", "block", "defend", "hit", "hurt", "damage"}, [9] = {"row9"}};
    const GlbScene *scene = skin->scene;
    int row;
    for (row = 1; row < ROWS; row++) {
        const char *const own[2] = {skin->named[row], NULL};
        skin->clips[row] = skin->named[row][0] ? clip_named(scene, own) : -1;
        if (skin->clips[row] < 0) skin->clips[row] = clip_named(scene, words[row]);
    }
    if (skin->clips[1] < 0 && scene->motion->clip_count == 1) skin->clips[1] = 0;
    fprintf(stderr, "memories-pc: %s: %d bones, %d clips; appear %s, rest %s, attack %s and %s, hit %s, defeat %s, guard %s%s%s\n", skin->path, scene->motion->bone_count,
            scene->motion->clip_count, skin->clips[2] >= 0 ? scene->motion->clips[skin->clips[2]].name : "-", skin->clips[1] >= 0 ? scene->motion->clips[skin->clips[1]].name : "-", skin->clips[3] >= 0 ? scene->motion->clips[skin->clips[3]].name : "-",
            skin->clips[4] >= 0 ? scene->motion->clips[skin->clips[4]].name : "-", skin->clips[5] >= 0 ? scene->motion->clips[skin->clips[5]].name : "-",
            skin->clips[6] >= 0 ? scene->motion->clips[skin->clips[6]].name : "-", skin->clips[8] >= 0 ? scene->motion->clips[skin->clips[8]].name : "-",
            scene->left_out[0] ? "; left out: " : "", scene->left_out);
}

/* --- keeping -------------------------------------------------------------- */

/* Room for `more` bytes: those that were drawn longest ago go; none if that would not do. */
static int room_for(size_t more, uint32_t frame)
{
    const size_t most = GpuScene_MemoryMost(BYTES_MOST);
    size_t used = 0;
    int i;
    unsigned count = 0;
    for (i = 0; i < skin_count; i++) if (skins[i].scene && in_use(&skins[i], frame)) used += skins[i].bytes, count++;
    if (more > most || used > most - more || count >= GPU_SCENE_SKINS) return 0;
    for (;;) {
        size_t all = 0;
        Skin *oldest = NULL;
        for (i = 0; i < skin_count; i++) {
            Skin *skin = &skins[i];
            if (!skin->scene) continue;
            all += skin->bytes;
            if (!in_use(skin, frame) && (!oldest || frame - skin->drawn > frame - oldest->drawn)) oldest = skin;
        }
        if (all <= most - more && GpuScene_SkinRoom()) return 1;
        if (!oldest) return 0;
        drop(oldest);
    }
}

/* The system had none: what is not in use goes, and only then, or as something else does, is it read once more. */
static void short_of_memory(Skin *skin, const char *why, uint32_t frame)
{
    int i;
    fail(skin, why, 3);
    for (i = 0; i < skin_count; i++) if (skins[i].scene && !in_use(&skins[i], frame)) drop(&skins[i]);
}

static const char NO_ROOM[] = "no memory left for it beside the others that are shown";
static int there(Skin *skin, uint32_t frame)
{
    char why[160] = "";
    size_t size = 0, all = 0;
    uint8_t *bytes;
    GlbScene *scene;
    GlbTurn *turns;
    float (*bones)[3][4];
    if (skin->scene) return 1;
    if (skin->failed) return 0;
    if (!room_for(skin->bytes, frame)) { /* before the file is read, which may take a second */
        fail(skin, NO_ROOM, 2);
        return 0;
    }
    if (!(bytes = file_of(skin->path, GLB_FILE_MOST, &size, &all))) {
        short_of_memory(skin, "it cannot be read (or there is no memory left for it)", frame);
        return 0;
    }
    skin->scene = Glb_ReadMoving(bytes, size, why, sizeof(why));
    free(bytes);
    if (!skin->scene) {
        if (strstr(why, "no memory")) short_of_memory(skin, why, frame);
        else fail(skin, why, 1);
        return 0;
    }
    scene = skin->scene;
    skin->scene = NULL; /* it takes no room of its own */
    skin->bytes = scene->bytes;
    if (!room_for(skin->bytes, frame) || (skin->slot = GpuScene_KeepSkin(scene)) < 0) {
        Glb_Free(scene);
        fail(skin, NO_ROOM, 2);
        return 0;
    }
    skin->scene = scene;
    choose_clips(skin);
    turns = malloc((size_t)(skin->scene->motion->node_count + 1) * sizeof(*turns));
    bones = malloc((size_t)(skin->scene->motion->bone_count + 1) * sizeof(*bones));
    if (turns) Glb_Pose(skin->scene, skin->clips[1], 0, turns);
    if (!turns || !bones || !Glb_Bones(skin->scene, turns, bones) || !Glb_Reach(skin->scene, (const float (*)[3][4])bones, skin->low, skin->high) ||
        !(skin->high[1] - skin->low[1] > 0.001f)) {
        drop(skin);
        fail(skin, "it has no height as it rests", 1);
    }
    free(turns);
    free(bones);
    return skin->scene != NULL;
}

int Skins_Fitted(int model)
{
    const Skin *skin = skin_of(model);
    return !skin || skin->fitted || skin->failed == 1 || GpuScene_SkinsNotShown();
}

void Skins_Fit(int model, const SkinRest *rest)
{
    Skin *skin = skin_of(model);
    SkinRest r;
    int k;
    if (!skin) return;
    memcpy(&r, AT(rest, sizeof(r)), sizeof(r));
    skin->fitted = 1;
    skin->top = (float)r.low[1];
    skin->feet = (float)r.high[1];
    skin->broad = 0;
    for (k = 0; k < 3; k++) {
        skin->middle[k] = (float)r.middle[k];
        if (k != 1) skin->broad = fmaxf(skin->broad, fmaxf((float)(r.high[k] - r.middle[k]), (float)(r.middle[k] - r.low[k])));
    }
}

void Skins_Want(int model, uint32_t frame)
{
    Skin *skin = skin_of(model);
    if (!skin) return;
    if (GpuScene_SkinsNotShown()) {
        told(skin, GpuScene_SkinsNotShown());
        return;
    }
    if (skin->failed == 2 || (skin->failed == 3 && skin->let_go != let_go)) skin->failed = 0;
    if (there(skin, frame)) {
        skin->drawn = frame;
        skin->awaited = 1;
    }
}

/* --- a frame -------------------------------------------------------------- */

static float limited(float value, float least, float most) { return value > least ? value < most ? value : most : least; }

/* A point of the world in the body's own space. */
static int to_body(const SkinBody *b, const float world[3], float out[3])
{
    float m[3][3], v[3], det;
    int i, k;
    for (i = 0; i < 3; i++) {
        for (k = 0; k < 3; k++) m[i][k] = (float)b->root[i][k] / ONE;
        v[i] = world[i] - (float)b->root_at[i];
    }
    det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    if (!(fabsf(det) > 1e-9f)) return 0;
    for (i = 0; i < 3; i++) {
        const int j = (i + 1) % 3, l = (i + 2) % 3;
        out[i] = (v[0] * (m[1][j] * m[2][l] - m[1][l] * m[2][j]) + v[1] * (m[2][j] * m[0][l] - m[2][l] * m[0][j]) + v[2] * (m[0][j] * m[1][l] - m[0][l] * m[1][j])) / det;
    }
    return 1;
}

/* Its nodes as this frame has them, in `s->now`: the row's clip, and for a few frames what it comes from. The rest's place is by
 * the game's own count of VBlanks, which a state and a replay have in them: after a jump it is what it was. */
static int move(const Skin *skin, Shown *s, const SkinBody *b, unsigned generation)
{
    const GlbMotion *m = skin->scene->motion;
    const int row = b->row > 0 && b->row < ROWS ? b->row : 1, rests = row == 1 || skin->clips[row] < 0, clip = skin->clips[rests ? 1 : row];
    const float length = clip >= 0 ? m->clips[clip].length : 0;
    float at = 0;
    if (s->model != b->model || s->generation != generation || s->nodes != m->node_count || !s->now || !s->from) {
        GlbTurn *now = realloc(s->now, (size_t)(m->node_count + 1) * sizeof(*now)), *from = realloc(s->from, (size_t)(m->node_count + 1) * sizeof(*from));
        if (now) s->now = now;
        if (from) s->from = from;
        if (!now || !from) return 0;
        s->model = b->model;
        s->generation = generation;
        s->nodes = m->node_count;
        s->placed = 0;
        s->row = row;
        s->since = b->frame - OVER;
    } else if (s->row != row) {
        memcpy(s->from, s->now, (size_t)m->node_count * sizeof(*s->from));
        s->row = row;
        s->since = b->frame;
    } else if (b->frame - s->frame > 60) s->since = b->frame - OVER; /* a while not shown, or a state from before it */
    if (length > 0) {
        if (rests) at = (float)fmod((double)b->clock / 60, length);
        else at = b->length > 0 ? limited((float)b->position / (float)b->length, 0, 1) * length : 0;
    }
    Glb_Pose(skin->scene, clip, at, s->now);
    if (tracing()) fprintf(stderr, "memories-pc: skin %d of %d: frame %u, clock %u, row %d, at %.4f s\n", b->who, b->model, (unsigned)b->frame, (unsigned)b->clock, row, at);
    if (b->frame - s->since < OVER) Glb_Between(skin->scene, s->from, s->now, (float)(b->frame - s->since + 1) / (OVER + 1));
    s->frame = b->frame;
    return 1;
}

/* Where the body's middle is now. */
static int middle_of(const Skin *skin, Shown *s, const SkinBody *b, float middle[3])
{
    const float world[3] = {(float)b->middle[0], (float)b->middle[1], (float)b->middle[2]};
    if (!to_body(b, world, middle)) return 0;
    if (!s->placed) {
        const float *at = skin->wish.follow && b->row != 1 ? middle : skin->middle;
        s->at[0] = at[0];
        s->at[1] = at[2];
        s->placed = 1;
    }
    return 1;
}

static uint32_t placed_count, placed_us;
uint32_t Skins_Placed(int time)
{
    const uint32_t us = placed_us;
    if (!time) return placed_count;
    placed_count = placed_us = 0;
    return us;
}

static int place(const SkinBody *body, int index);
void Skins_Place(const SkinBody *body, int index)
{
    struct timespec from, to;
    int done;
    clock_gettime(CLOCK_MONOTONIC, &from);
    done = place(body, index);
    clock_gettime(CLOCK_MONOTONIC, &to);
    placed_count += done != 0;
    placed_us += (uint32_t)((to.tv_sec - from.tv_sec) * 1000000 + (to.tv_nsec - from.tv_nsec) / 1000);
}

/* 1 when it is shown. */
static int place(const SkinBody *body, int index)
{
    SkinBody b;
    Skin *skin;
    Shown *s;
    GpuScenePose *p;
    float middle[3], fit, tall, wide, angle, own[3][4], (*bones)[3][4];
    unsigned generation;
    int i, k, j;
    memcpy(&b, AT(body, sizeof(b)), sizeof(b));
    if (!(skin = skin_of(b.model))) return 0;
    if (GpuScene_SkinsNotShown()) {
        told(skin, GpuScene_SkinsNotShown());
        return 0;
    }
    if (!there(skin, b.frame)) return 0; /* which has said why */
    if (b.who < 0 || b.who >= PLACES || index < 0 || index >= SKINS_EACH_FRAME) {
        told(skin, "there is no place for it in the frame");
        return 0;
    }
    skin->drawn = b.frame;
    skin->awaited = 0;
    if (b.unseen) { /* nothing is drawn, the body's own parts are only left out (scene_draw): and it is no step of its clips */
        if ((p = GpuScene_SkinPose(b.frame, index, skin->slot, skin->scene->motion->bone_count, &bones)) != NULL) p->behind = 1;
        return 0;
    }
    tall = skin->feet - skin->top;
    if (!skin->fitted || !(tall >= 1)) {
        told(skin, "its body has no size");
        return 0;
    }
    s = &shown[b.who];
    GpuScene_Get(skin->slot, &generation, NULL, NULL);
    if (!move(skin, s, &b, generation)) {
        told(skin, "no memory left for its bones");
        return 0;
    }
    if (!middle_of(skin, s, &b, middle)) {
        told(skin, "its body has no size");
        return 0;
    }
    if (!(p = GpuScene_SkinPose(b.frame, index, skin->slot, skin->scene->motion->bone_count, &bones))) {
        told(skin, "no memory left for its bones");
        return 0;
    }
    if (!Glb_Bones(skin->scene, s->now, bones)) {
        p->index = 0; /* none after all */
        told(skin, "no memory left for its bones");
        return 0;
    }
    told(skin, SHOWN);
    /* As high as the body, but no broader; and at least half as high. */
    fit = tall / (skin->high[1] - skin->low[1]);
    wide = fmaxf(fmaxf(-skin->low[0], skin->high[0]), fmaxf(-skin->low[2], skin->high[2]));
    if (wide * fit > skin->broad) fit = fmaxf(skin->broad / wide, fit * 0.5f);
    fit *= (float)skin->wish.size / 100;
    /* Under the body's middle; at rest it does not go with its breath. */
    for (k = 0; k < 2; k++) {
        const float to = skin->wish.follow && b.row != 1 ? middle[k * 2] : skin->middle[k * 2];
        s->at[k] += (to - s->at[k]) * 0.35f;
    }
    angle = (float)skin->wish.turn * 3.14159265f / 180;
    own[0][0] = own[2][2] = cosf(angle) * fit;
    own[0][2] = sinf(angle) * fit;
    own[2][0] = -own[0][2];
    own[1][1] = fit;
    own[0][1] = own[1][0] = own[1][2] = own[2][1] = 0;
    own[0][3] = s->at[0];
    own[1][3] = skin->feet - skin->high[1] * fit; /* its lowest corner at rest where the body's is */
    if (tracing()) fprintf(stderr, "memories-pc: skin %d of %d: %.1f high, its floor at %.1f\n", b.who, b.model, fit * (skin->high[1] - skin->low[1]), own[1][3] + skin->high[1] * fit);
    own[2][3] = s->at[1];
    for (i = 0; i < 3; i++) {
        for (k = 0; k < 4; k++) {
            p->place[i][k] = k == 3 ? (float)b.root_at[i] : 0;
            for (j = 0; j < 3; j++) p->place[i][k] += (float)b.root[i][j] / ONE * own[j][k];
        }
        for (k = 0; k < 3; k++) p->camera[i][k] = (float)b.camera[i][k] / ONE;
        p->camera[i][3] = (float)b.camera_at[i];
        p->color[i] = limited((float)b.light[i] / 256, 0, 4);
    }
    {   /* the turn alone, for its normals */
        const float c = p->place[0][0], n = p->place[0][2], length = sqrtf(c * c + n * n);
        p->turned[0] = length > 0 ? c / length : 1;
        p->turned[1] = length > 0 ? n / length : 0;
    }
    p->ofx = (float)(int32_t)Memories_GteReadControl(24) / 65536;
    p->ofy = (float)(int32_t)Memories_GteReadControl(25) / 65536;
    p->h = (float)(Memories_GteReadControl(26) & 0xffffu);
    p->fade = limited((float)b.fade / 255, 0, 1);
    p->blend = b.blend;
    p->light = !skin->wish.unlit;
    return 1;
}
