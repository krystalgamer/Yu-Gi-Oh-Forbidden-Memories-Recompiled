/* Models the GPU draws: the mesh, the pose, the marker and its polygons
 * (gpu_model.h). */
#include "pc/compat/fs.h"
#include "gpu_model.h"
#include "soft_gpu.h"
#include "texture_dump.h"
#include "pc/compat/gte.h"
#include "pc/compat/libgs_ot.h"
#include "pc/compat/pgxp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef MEMORIES_NATIVE_MODELS /* arm64: the addresses are the guest's, this unit is the host's (build_arm64.py) */
#include "pc/guest/translated_runtime.h"
#define AT(address, size) ((uint8_t *)GuestRuntime_ResolveData((void *)(uintptr_t)(address), (size)))
#else
#define AT(address, size) ((uint8_t *)(uintptr_t)(address))
#endif

#define LINK_MASK 0xffffffu
#define PACKET(link) (0x80000000u | (link)) /* as the console links: 24 bits */
#define TABLE_ENTRIES 0x4000

/* What the drivers are being watched for: nothing, a new mesh, a pose, or
 * nothing any more (they draw this one themselves). */
enum { OFF, TAKING, POSING, REGULAR };
static int phase;
static int able;                /* GpuModel_SetPicture */
static int verifying;           /* GPU_MODEL_* of the drawing under way */
static uint32_t arena_at, arena_size;
static GpuModelMesh meshes[GPU_MODEL_MESHES];
static GpuModelMesh *mesh;      /* between Begin and End */
static unsigned generations;
static int vertex_room, normal_room, polygon_room, block_room; /* of the mesh being taken */
static int part, failed, fresh, first_unit; /* fresh: the unit has no part yet */

/* The poses, a ring. A frame has as many as models are drawn in it (24 of each
 * owner at the most, mostly ten or fewer), a held marker is rastered within two
 * frames, a recorded one is replayed when GpuModel_Behind says so. */
#define POSES 512u
static GpuModelPose *poses;
static uint32_t pose_numbers, replayed;
static uint32_t listed, handed;   /* the last pose made before the last list was copied out, and before the one before it: that one was drawn */
static GpuModelPose *pose;      /* between Begin and End */
static unsigned frames;

/* The pose being made: each vertex projected, and the polygons that are drawn,
 * in the order of their records. */
typedef struct Kept {
    uint16_t polygon;
    int16_t entry;
    uint32_t at; /* bytes from the pose's first packet */
    int next;    /* the one sorted before it into the same entry */
} Kept;
static Kept *kept;
static int kept_count, kept_room;
static int *kept_order, kept_order_room;
static GpuModelPoint *points;
static int points_room;
static int32_t (*exact)[2];     /* the same vertices, exactly (Pgxp_Exactly) */
static int exact_room;
/* A polygon left out that faces us exactly, in the order of the records too. */
typedef struct Edge {
    uint16_t polygon;
    int16_t entry;
    int after, next; /* how many were kept before it; the edge before it in the same entry */
} Edge;
static Edge *edges;
static int edge_count, edge_room;
static int heads[TABLE_ENTRIES];
static uint8_t part_done[GPU_MODEL_PARTS];
static int next_block;
static uint32_t table_tags, own_tags; /* the table the drivers sort into; the game's (GpuModel_Table), */
static int own_entries;               /* and how many entries it has */
static int odd_unit;                  /* the unit, as a mesh is being taken: its drivers' blocks are not to be (GpuModel_Unit) */
static uint8_t entry_met[TABLE_ENTRIES]; /* the entries the pose has polygons in, and their list */
static uint16_t met[TABLE_ENTRIES];
static int met_count;
static uint32_t befores[TABLE_ENTRIES]; /* what headed each entry as the pose's first polygon came to it */
static uint32_t cache_at;       /* where the slot keeps its lights, in mode 0 */
static unsigned kept_stamps;
/* A pose of the game's own that waits for the list to be whole (GpuModel_LinkLater): its polygons by the entry they go into,
 * in the order they are drawn. `held`: they were the first in entry 0, and what that leads to is known only once the tables are
 * joined (GsSortOt): an empty packet at `at` has their place in the table from the start. */
typedef struct Group {
    int entry, first, count, held;
    uint32_t before, at; /* the link they go before, and where the first of them lies */
} Group;
/* Edges alone in an entry (GpuModelEdge): an empty packet has their place while the markers are joined. It lies in the room of
 * a polygon that no marker takes, `at`; `with_next`: the marker they go with is the next, not the last; `alone`: neither, and the
 * packet becomes one (GpuModel_EdgesAlone). */
typedef struct Loose {
    int entry, first, with_next, alone;
    uint32_t before, at;
} Loose;
#define WAITING 6 /* the two slots', and some more drawn twice */
/* The most markers of them in a list, each a draw of its own. One with more is drawn as it is, and after it the drivers have
 * these models for so many frames (REST; two counts of `frames` each): both ways give the same picture. */
int GpuModel_Pieces = 160;
#define REST 60
static unsigned rested[2];      /* `frames` up to which they have: slot 0's and 1's in table 2, slot 2 in table 3 */
#define RESTED(model) rested[(model) == GPU_MODEL_SLOT(2)]
static struct Waiting {
    uint32_t number, tags;
    int entries;    /* the table's */
    unsigned *rest; /* RESTED, for its model */
    Group *groups;
    Loose *loose;
    int count, room, loose_count, loose_room;
    unsigned edges; /* the drivers' edges there were (pgxp.h): the later ones lie over the pose's polygons */
} waiting[WAITING];
static int waiting_count;
static int elsewhere;           /* `failed` for a polygon where this frame's pose cannot have one: the mesh is what it was */
static int retaken[GPU_MODEL_SLOTS];          /* how often each slot's model was not what its mesh is, since it was loaded */
#define RETAKES 16
static const uint16_t *(*pack_map)(void);
static unsigned (*pack_generation)(void);

typedef struct Room {
    uint32_t pose; /* whose points and lights it holds */
    GpuModelPoint *points;
    uint32_t *lights, *words;
    int points_room, lights_room, words_room;
} Room;
static Room rooms[GPU_MODEL_ROOMS][2]; /* two each: two models' markers can take turns in a list */
static int room_last[GPU_MODEL_ROOMS]; /* the one used last */

static GpuModelStats stats;
static unsigned long long started_us, spent_us; /* SoftGpu_Clock's */

enum { CHECK_NONE, CHECK_PACKETS, CHECK_SHADER, CHECK_DEPTHS, CHECK_PARTED };
static int checking(void)
{
    static int what = -1;
    if (what < 0) {
        const char *env = getenv("MEMORIES_GPU_MODELS_CHECK");
        what = !env ? CHECK_NONE : !strcmp(env, "packets") ? CHECK_PACKETS : !strcmp(env, "shader") ? CHECK_SHADER :
               !strcmp(env, "depths") ? CHECK_DEPTHS : !strcmp(env, "parted") ? CHECK_PARTED : CHECK_NONE;
    }
    return what;
}

int GpuModel_CheckShader(void) { return checking() == CHECK_SHADER; }

static unsigned long long now_us(void) { return SoftGpu_Clock ? SoftGpu_Clock() : 0; }

static int grow(void **items, int *room, int need, size_t size)
{
    int wanted = *room ? *room : 1024;
    void *more;
    if (need <= *room) return 1;
    while (wanted < need) wanted *= 2;
    if (!(more = realloc(*items, (size_t)wanted * size))) return 0;
    *items = more;
    *room = wanted;
    return 1;
}

static int16_t half(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }
static uint32_t word_at(const uint8_t *p) { return (uint16_t)half(p) | (uint32_t)(uint16_t)half(p + 2) << 16; }
static void put_word(uint8_t *p, uint32_t word) { memcpy(p, &word, sizeof(word)); } /* the hosts are little-endian too */

static int packed; /* GpuModel_SetPacked */
static int (*pack_fits)(const GpuModelPose *);
static int takes_packs(const GpuModelPose *p);
void GpuModel_SetPicture(int on) { able = on; }
void GpuModel_SetPacked(int can) { packed = can; }
int GpuModel_Active(void) { return phase == TAKING || phase == POSING; }
void GpuModel_Frame(void)
{
    frames++;
    handed = listed;
    listed = pose_numbers;
}
void GpuModel_FrameOver(void)
{
    frames++;
    waiting_count = 0;
}
int GpuModel_Behind(void) { return pose_numbers - replayed > POSES / 2; }

/* --- meshes --------------------------------------------------------------- */
static void drop(GpuModelMesh *m)
{
    if (!m->generation) return;
    /* A held marker of it is rastered while it is still here; a recorded one finds it gone. */
    if (m->last_pose && SoftGpu_HoldsModels(m->last_pose)) SoftGpu_Settle(0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT);
    free(m->vertices);
    free(m->normals);
    free(m->vertex_from);
    free(m->normal_from);
    free(m->normal_kept);
    free(m->kept);
    free(m->polygons);
    free(m->blocks);
    memset(m, 0, sizeof(*m));
}

void GpuModel_Forget(int model)
{
    int i;
    if (model >= GPU_MODEL_SLOT(0)) retaken[model - GPU_MODEL_SLOT(0)] = 0;
    for (i = 0; i < GPU_MODEL_MESHES; i++) {
        if (meshes[i].generation && meshes[i].model == model + 1) meshes[i].model = 0;
    }
}

void GpuModel_StateLoaded(void)
{
    int slot;
    GpuModel_FrameOver();
    for (slot = 0; slot < GPU_MODEL_SLOTS; slot++) GpuModel_Forget(GPU_MODEL_SLOT(slot));
}

void GpuModel_Replayed(void)
{
    int i;
    replayed = pose_numbers;
    for (i = 0; i < GPU_MODEL_MESHES; i++) {
        GpuModelMesh *m = &meshes[i];
        if (m->generation && !m->model && m->last_pose <= handed && !(m->last_pose && SoftGpu_HoldsModels(m->last_pose))) drop(m);
    }
}

unsigned GpuModel_Generation(int slot) { return meshes[slot].generation; }

static GpuModelMesh *mesh_of(int model)
{
    int i;
    for (i = 0; i < GPU_MODEL_MESHES; i++) {
        if (meshes[i].generation && meshes[i].model == model + 1) return &meshes[i];
    }
    return NULL;
}

/* An empty slot, or that of the model gone whose last pose is the oldest. */
static GpuModelMesh *mesh_slot(void)
{
    GpuModelMesh *oldest = NULL;
    int i;
    for (i = 0; i < GPU_MODEL_MESHES; i++) {
        if (!meshes[i].generation) return &meshes[i];
        if (!meshes[i].model && (!oldest || meshes[i].last_pose < oldest->last_pose)) oldest = &meshes[i];
    }
    if (oldest) drop(oldest);
    return oldest;
}

static uint32_t sum_of(const uint8_t *bytes, size_t size)
{
    uint32_t sum = 2166136261u;
    size_t i;
    for (i = 0; i + 4 <= size; i += 4) sum = (sum ^ word_at(bytes + i)) * 16777619u;
    return sum;
}

static int vectors_same(const GpuModelVector *v, const uint32_t *from, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        const uint8_t *now = AT(from[i], 8);
        if (v[i].x != half(now) || v[i].y != half(now + 2) || v[i].z != half(now + 4)) return 0;
    }
    return 1;
}

/* Whether the drivers would still find what the mesh was taken from. */
static int mesh_same(const GpuModelMesh *m)
{
    int i;
    for (i = 0; i < m->block_count; i++) {
        const GpuModelBlock *b = &m->blocks[i];
        if (b->kind && sum_of(AT(b->polygon, b->count * b->stride), b->count * b->stride) != b->sum) return 0;
    }
    return vectors_same(m->vertices, m->vertex_from, m->vertex_count) &&
           vectors_same(m->normals, m->normal_from, m->normal_count);
}

/* Where a shared vertex's or normal's result lies, to the vector taken for it:
 * the drivers pick results up by their place (Model_PrepareSharedPrimitiveCaches). */
#define PLACES 65536u /* a mesh's vectors are 65,535 at the most */
static struct { uint32_t address, stamp; int index; } places[2][PLACES];
static uint32_t place_stamp;

static void places_clear(void)
{
    if (++place_stamp == 0) {
        memset(places, 0, sizeof(places));
        place_stamp = 1;
    }
}

/* The slot of a place, found or (`make`) free; NULL for none. */
static int *place(int normal, uint32_t address, int make)
{
    unsigned at = (address * 2654435761u) >> 16, tries;
    for (tries = 0; tries < PLACES; tries++, at = (at + 1) & (PLACES - 1)) {
        if (places[normal][at].stamp != place_stamp) {
            if (!make) return NULL;
            places[normal][at].stamp = place_stamp;
            places[normal][at].address = address;
            return &places[normal][at].index;
        }
        if (places[normal][at].address == address) return &places[normal][at].index;
    }
    return NULL;
}

static int in_arena(uint32_t address, uint32_t size)
{
    return address >= arena_at && size <= arena_size && address - arena_at <= arena_size - size;
}

/* `light_at`: of a normal, GpuModelMesh.normal_kept. */
static int add_vector(int normal, uint32_t address, uint32_t light_at)
{
    GpuModelVector **list = normal ? &mesh->normals : &mesh->vertices, *v;
    uint32_t **sources = normal ? &mesh->normal_from : &mesh->vertex_from;
    int *count = normal ? &mesh->normal_count : &mesh->vertex_count, *room = normal ? &normal_room : &vertex_room;
    int source_room = *room, light_room = *room;
    const uint8_t *from;
    if (!in_arena(address, 8) || *count > 0xfffe || !grow((void **)sources, &source_room, *count + 1, sizeof(**sources)) ||
        (normal && !grow((void **)&mesh->normal_kept, &light_room, *count + 1, sizeof(*mesh->normal_kept))) ||
        !grow((void **)list, room, *count + 1, sizeof(**list))) {
        failed = 1;
        return 0;
    }
    from = AT(address, 8);
    v = &(*list)[*count];
    v->x = half(from);
    v->y = half(from + 2);
    v->z = half(from + 4);
    v->part = (uint16_t)part;
    (*sources)[*count] = address;
    if (normal) mesh->normal_kept[*count] = light_at;
    return (*count)++;
}

static void take_shared(int normal, unsigned count, uint32_t source, uint32_t result)
{
    unsigned i;
    for (i = 0; i < count && !failed; i++) {
        int *index = place(normal, result + i * 8, 1), added;
        if (!index) {
            failed = 1;
            return;
        }
        added = add_vector(normal, source + i * 8, result + i * 8 + 4);
        *index = added;
    }
}

/* A vector a block names by its own address, taken once a unit. Its name is told
 * apart from a result's, and from another unit's, by the part in it (guest
 * addresses are even). */
static int own_vector(int normal, uint32_t base, uint32_t number)
{
    const uint32_t address = base + number * 8;
    uint32_t name = address ^ ((uint32_t)(part + 1) * 0x9e3779b1u) ^ 1u;
    int *index = place(normal, name, 0);
    if (index) {
        /* Another section's: its light is kept elsewhere. A mod's model keeps none. */
        if (normal && mesh->vram && mesh->normal_kept[*index] != number) failed = 1;
        return *index;
    }
    if (!(index = place(normal, name, 1))) {
        failed = 1;
        return 0;
    }
    return *index = add_vector(normal, address, number);
}

/* What a polygon reads of VRAM, into the mesh's list. */
static void take_reads(const GpuModelPolygon *p)
{
    const uint16_t page = p->page & 0x19f;
    const int corners = p->kind & GPU_MODEL_QUAD ? 4 : 3;
    GpuModelReads *r = mesh->reads;
    int i;
    if ((page >> 7 & 3) >= 2) { /* a capture's texels have their colour from the picture (SoftGpu_Capture), and are of 16 bits */
        failed = 1;
        return;
    }
    while (r < mesh->reads + mesh->read_count && (r->page != page || r->clut != p->clut || r->window != p->window)) r++;
    if (r == mesh->reads + GPU_MODEL_READS) {
        failed = 1;
        return;
    }
    if (r == mesh->reads + mesh->read_count) {
        mesh->read_count++;
        r->page = page;
        r->clut = p->clut;
        r->window = p->window;
        r->uv[0] = r->uv[1] = 255;
        r->uv[2] = r->uv[3] = 0;
    }
    for (i = 0; i < corners; i++) {
        const uint8_t u = (uint8_t)p->uv[i], v = (uint8_t)(p->uv[i] >> 8);
        if (u < r->uv[0]) r->uv[0] = u;
        if (v < r->uv[1]) r->uv[1] = v;
        if (u > r->uv[2]) r->uv[2] = u;
        if (v > r->uv[3]) r->uv[3] = v;
    }
}

static void take_polygon(const GpuModelBlock *b, const uint8_t *from, uint32_t first_page)
{
    const int quad = (b->kind & GPU_MODEL_QUAD) != 0, gouraud = (b->kind & GPU_MODEL_GOURAUD) != 0;
    const int corners = quad ? 4 : 3;
    const uint8_t *record = from + (b->kind & GPU_MODEL_WINDOW ? 4 : 0);
    unsigned v[4] = {0}, n[4] = {0};
    GpuModelPolygon *p = &mesh->polygons[mesh->polygon_count++];
    int i;
    memset(p, 0, sizeof(*p));
    p->kind = (uint8_t)b->kind;
    p->semi = (b->kind & GPU_MODEL_TRANSLUCENT) != 0;
    p->window = b->kind & GPU_MODEL_WINDOW ? word_at(from) : 0;
    for (i = 0; i < corners; i++) {
        p->uv[i] = (uint16_t)half(record + i * 4);
        if (gouraud) {
            n[i] = (uint16_t)half(record + 2 * (quad && i == 0 ? 5 : 6 + i * 2));
            v[i] = (uint16_t)half(record + 2 * (7 + i * 2));
        } else {
            n[i] = (uint16_t)half(record + 2 * (quad ? 7 : 6));
            v[i] = (uint16_t)half(record + 2 * ((quad ? 8 : 7) + i));
        }
    }
    p->clut = (uint16_t)half(record + 2);
    p->pad = quad ? (uint16_t)half(record + 14) : 0;
    p->third = (uint16_t)half(record + 10);
    p->page = (uint16_t)half(record + 6);
    if (p->semi) p->page = (uint16_t)((p->page & ~0x60u) | (first_page & 0x60u)); /* the block's first says how it blends */
    if (p->page & 0xfc00u) failed = 1; /* a bank of its own, or a mark of the port's */
    if (mesh->vram && !failed) take_reads(p);
    if (p->window) mesh->windows = 1;
    if (p->semi && (p->page & 0x60u) == 0x40u) mesh->subtractive = 1;
    if (!p->semi) mesh->mixes |= 1u << (p->page >> 5 & 3);
    if ((p->page >> 7 & 3) >= 2 || GpuModel_SolidClut(p->clut) == p->clut) mesh->solid = 0;
    for (i = 0; i < corners && !failed; i++) {
        if (b->kind & GPU_MODEL_SHARED) {
            int *vertex = place(0, b->normals + v[i] * 8, 0), *normal = place(1, b->colors + n[i] * 8, 0);
            if (!vertex || !normal) { /* a result no pre-pass left */
                failed = 1;
                return;
            }
            p->vertex[i] = (uint16_t)*vertex;
            p->normal[i] = (uint16_t)*normal;
        } else {
            p->vertex[i] = (uint16_t)own_vector(0, b->vertices, v[i]);
            p->normal[i] = i && !gouraud ? p->normal[0] : (uint16_t)own_vector(1, b->normals, n[i]);
        }
    }
}

static void take_block(const GpuModelBlock *b)
{
    const uint8_t *records;
    uint32_t first_page;
    GpuModelBlock *mine;
    unsigned i;
    if (b->count > GPU_MODEL_POLYGONS || !in_arena(b->polygon, b->count * b->stride)) {
        failed = 1;
        return;
    }
    records = AT(b->polygon, b->count * b->stride);
    first_page = (uint16_t)half(records + (b->kind & GPU_MODEL_WINDOW ? 4 : 0) + 6);
    if (mesh->polygon_count + (int)b->count > GPU_MODEL_POLYGONS ||
        !grow((void **)&mesh->blocks, &block_room, mesh->block_count + 1, sizeof(*mesh->blocks)) ||
        !grow((void **)&mesh->polygons, &polygon_room, mesh->polygon_count + (int)b->count, sizeof(*mesh->polygons))) {
        failed = 1;
        return;
    }
    mine = &mesh->blocks[mesh->block_count++];
    *mine = *b;
    mine->first = mesh->polygon_count;
    mine->part = part;
    mine->sum = sum_of(records, b->count * b->stride);
    for (i = 0; i < b->count && !failed; i++) take_polygon(mine, records + i * b->stride, first_page);
}

/* A mesh's lights: a word each, and after them two of what each is before its fade (light), if it has fog. */
static int light_words(const GpuModelMesh *m) { return m->normal_count * (m->fog ? 3 : 1); }

static int room_reserve(Room *room, const GpuModelMesh *m)
{
    return grow((void **)&room->points, &room->points_room, m->vertex_count, sizeof(*room->points)) &&
           grow((void **)&room->lights, &room->lights_room, light_words(m), sizeof(*room->lights)) &&
           grow((void **)&room->words, &room->words_room, m->polygon_count * 14, sizeof(*room->words));
}

/* The mesh is whole: room for all that is made of it, here and never later, since
 * a held marker can be rastered from the clock's tick. */
static void taken(void)
{
    int i, ok = !failed && mesh->polygon_count && part >= 0;
    if (SoftGpu_HoldClock) SoftGpu_HoldClock(1); /* a tick may be rastering another's in one of them */
    for (i = 0; i < GPU_MODEL_ROOMS * 2 && ok; i++) ok = room_reserve(&rooms[i / 2][i & 1], mesh);
    if (SoftGpu_HoldClock) SoftGpu_HoldClock(0);
    ok = ok && grow((void **)&points, &points_room, mesh->vertex_count, sizeof(*points)) &&
         grow((void **)&exact, &exact_room, mesh->vertex_count, sizeof(*exact)) &&
         grow((void **)&kept, &kept_room, mesh->polygon_count, sizeof(*kept)) &&
         grow((void **)&edges, &edge_room, mesh->polygon_count, sizeof(*edges)) &&
         grow((void **)&kept_order, &kept_order_room, mesh->polygon_count, sizeof(*kept_order));
    if (!ok) {
        mesh->refused = 1;
        stats.refused++;
        fprintf(stderr, "memories-pc: a model's mesh could not be taken: its polygons are drawn as ever\n");
        return;
    }
    if (checking() == CHECK_PACKETS && mesh->mixes & ~1u)
        fprintf(stderr, "memories-pc: a model has blend modes in polygons that do not blend: %x\n", mesh->mixes);
    mesh->parts = part + 1;
    mesh->part_vertex[mesh->parts] = mesh->vertex_count;
    mesh->part_normal[mesh->parts] = mesh->normal_count;
    stats.taken++;
}

/* --- the GTE, for a part of a pose ------------------------------------------ */
static void read_matrix(int16_t m[9], const uint32_t *words)
{
    int i;
    for (i = 0; i < 4; i++) {
        m[i * 2] = (int16_t)words[i];
        m[i * 2 + 1] = (int16_t)(words[i] >> 16);
    }
    m[8] = (int16_t)words[4];
}

static int32_t row(const int16_t *m, const GpuModelVector *v, int32_t t)
{
    int64_t sum = (int64_t)t * 4096 + (int64_t)m[0] * v->x + (int64_t)m[1] * v->y + (int64_t)m[2] * v->z;
    return (int32_t)(sum >> 12);
}

uint32_t GpuModel_Reciprocal(int i)
{
    int value = (0x40000 / (i + 0x100) + 1) / 2;
    return value < 0x101 ? 0x101 : (uint32_t)value;
}

static uint32_t divide(uint32_t h, uint32_t sz, int *error)
{
    static uint16_t table[0x101];
    uint32_t n, d, u;
    int z = 0, i;
    if (!table[0]) { /* the last written: a tick in the middle writes the same */
        for (i = 0x100; i >= 0; i--) table[i] = (uint16_t)GpuModel_Reciprocal(i);
    }
    if (h >= sz * 2) {
        *error = 1;
        return 0x1ffff;
    }
    while (!((sz << z) & 0x8000)) z++;
    n = h << z;
    d = sz << z;
    u = table[(d - 0x7fc0) >> 7];
    d = (0x2000080u - d * u) >> 8;
    d = (0x0000080u + d * u) >> 8;
    n = (uint32_t)(((uint64_t)n * d + 0x8000u) >> 16);
    return n > 0x1ffff ? 0x1ffff : n;
}

/* RTPS, as gte.c has it (rtp): the same words, and the flags that make its
 * error bit. The vertices `first` to `last` - 1, all of one part. */
static void project(const GpuModelPose *from, const GpuModelMesh *m, int which, GpuModelPoint *out)
{
    const uint32_t *words = from->part[which];
    const int32_t t[3] = {(int32_t)words[5], (int32_t)words[6], (int32_t)words[7]};
    const int32_t dqa = (int16_t)from->dqa, dqb = (int32_t)from->dqb, ofx = (int32_t)from->ofx, ofy = (int32_t)from->ofy;
    const uint32_t h = from->h & 0xffffu;
    int16_t r[9];
    int i;
    read_matrix(r, words);
    for (i = m->part_vertex[which]; i < m->part_vertex[which + 1]; i++) {
        const GpuModelVector *v = &m->vertices[i];
        int32_t ir1 = row(r, v, t[0]), ir2 = row(r + 3, v, t[1]), z = row(r + 6, v, t[2]);
        int64_t x, y, cue;
        uint32_t q;
        int error = 0;
        if (ir1 < -0x8000) ir1 = -0x8000, error = 1;
        if (ir1 > 0x7fff) ir1 = 0x7fff, error = 1;
        if (ir2 < -0x8000) ir2 = -0x8000, error = 1;
        if (ir2 > 0x7fff) ir2 = 0x7fff, error = 1;
        if (z < 0) z = 0, error = 1;
        if (z > 0xffff) z = 0xffff, error = 1;
        q = divide(h, (uint32_t)z, &error);
        x = (int64_t)q * ir1 + ofx;
        y = (int64_t)q * ir2 + ofy;
        if (x != (int32_t)x || y != (int32_t)y) error = 1;
        x = (int32_t)(x >> 16);
        y = (int32_t)(y >> 16);
        if (x < -0x400) x = -0x400, error = 1;
        if (x > 0x3ff) x = 0x3ff, error = 1;
        if (y < -0x400) y = -0x400, error = 1;
        if (y > 0x3ff) y = 0x3ff, error = 1;
        cue = (int64_t)q * dqa + dqb;
        out[i].cue = (int16_t)(cue < 0 ? 0 : cue >> 12 > 0x1000 ? 0x1000 : cue >> 12);
        out[i].x = (int16_t)x;
        out[i].y = (int16_t)y;
        out[i].z = (uint16_t)z;
        out[i].error = (uint8_t)error;
        out[i].entered = 0;
        out[i].error_last = (uint8_t)(error || cue != (int32_t)cue);
    }
}

/* Where a vertex really is, as rtp() in gte.c has it with positions. Of one
 * that has no error. */
static void exactly(const GpuModelPose *from, const GpuModelVector *v, int32_t at[2])
{
    const uint32_t *words = from->part[v->part];
    int16_t r[9];
    int32_t line[3];
    int i;
    read_matrix(r, words);
    for (i = 0; i < 3; i++) {
        line[i] = (int32_t)(((int64_t)(int32_t)words[5 + i] * 4096 + (int64_t)r[i * 3] * v->x + (int64_t)r[i * 3 + 1] * v->y +
                             (int64_t)r[i * 3 + 2] * v->z) >> 8);
    }
    at[0] = Pgxp_Exactly(line[0], line[2], from->h & 0xffffu, (int32_t)from->ofx);
    at[1] = Pgxp_Exactly(line[1], line[2], from->h & 0xffffu, (int32_t)from->ofy);
}

void GpuModel_Exactly(const GpuModelPose *from, int vertex, int32_t at[2])
{
    exactly(from, &from->mesh->vertices[vertex], at);
}

/* NCCS: the lit colours of a part's normals, as RGB2's three bytes. With fog also IR1 to IR3 before the colour, for faded(). */
static void light(const GpuModelPose *from, const GpuModelMesh *m, int which, uint32_t *out)
{
    int16_t l[9], c[9];
    int i, k;
    read_matrix(l, from->part[which] + 8);
    read_matrix(c, from->color);
    for (i = m->part_normal[which]; i < m->part_normal[which + 1]; i++) {
        const GpuModelVector *n = &m->normals[i];
        GpuModelVector ir;
        int32_t v[3];
        uint32_t lit = 0;
        for (k = 0; k < 3; k++) {
            v[k] = row(l + k * 3, n, 0);
            v[k] = v[k] < 0 ? 0 : v[k] > 0x7fff ? 0x7fff : v[k];
        }
        ir.x = (int16_t)v[0];
        ir.y = (int16_t)v[1];
        ir.z = (int16_t)v[2];
        for (k = 0; k < 3; k++) {
            int32_t value = row(c + k * 3, &ir, (int32_t)from->back[k]);
            v[k] = value = value < 0 ? 0 : value > 0x7fff ? 0x7fff : value;
            value = (int32_t)(from->rgb >> (8 * k) & 255u) * value >> 12;
            lit |= (uint32_t)(value > 255 ? 255 : value) << (8 * k);
        }
        out[i] = lit;
        if (m->fog) {
            out[m->normal_count + i * 2] = (uint32_t)v[0] | (uint32_t)v[1] << 16;
            out[m->normal_count + i * 2 + 1] = (uint32_t)v[2];
        }
    }
}

/* NCDS after its two matrices: the colour, moved to the far one by the corner's cue. */
static uint32_t faded(const GpuModelPose *from, const uint32_t ir[2], int cue)
{
    const int32_t at[3] = {(int32_t)(ir[0] & 0x7fffu), (int32_t)(ir[0] >> 16), (int32_t)ir[1]};
    uint32_t lit = 0;
    int k;
    for (k = 0; k < 3; k++) {
        const int32_t in = ((int32_t)(from->rgb >> (8 * k) & 255u) * at[k]) << 4;
        int64_t away = ((int64_t)(int32_t)from->far_color[k] * 4096 - in) >> 12;
        int32_t value;
        away = away < -0x8000 ? -0x8000 : away > 0x7fff ? 0x7fff : away;
        value = (int32_t)((away * cue + in) >> 12) >> 4;
        lit |= (uint32_t)(value < 0 ? 0 : value > 255 ? 255 : value) << (8 * k);
    }
    return lit;
}

uint32_t GpuModel_Light(const GpuModelPose *from, const GpuModelPolygon *p, int k, const GpuModelPoint *at, const uint32_t *lights)
{
    if (!(p->kind & GPU_MODEL_FOG) || from->kept) return lights[p->normal[k]]; /* only the sample has both */
    return faded(from, lights + from->mesh->normal_count + p->normal[k] * 2, at[p->vertex[k]].cue);
}

/* A part's lights as its polygons have them: lit now, or kept. */
static void lights_of(const GpuModelPose *from, const GpuModelMesh *m, int which, uint32_t *out)
{
    const int first = m->part_normal[which], count = m->part_normal[which + 1] - first;
    if (!from->kept) light(from, m, which, out);
    else if (count > 0) memcpy(out + first, from->lights + first, (size_t)count * sizeof(*out));
}

static int nclip(const GpuModelPoint *a, const GpuModelPoint *b, const GpuModelPoint *c)
{
    return a->x * b->y + b->x * c->y + c->x * a->y - a->x * c->y - b->x * a->y - c->x * b->y;
}

/* The polygon's table entry from its corners' depths (AVSZ3, AVSZ4). */
static int entry_of(const GpuModelPose *from, const GpuModelPolygon *p, const GpuModelPoint *at)
{
    int64_t sum = (int64_t)at[p->vertex[0]].z + at[p->vertex[1]].z + at[p->vertex[2]].z;
    if (p->kind & GPU_MODEL_FOG) { /* no AVSZ: of each a quarter (gte_stszotz), and then their mean's sixteenth */
        const int three = (at[p->vertex[0]].z >> 2) + (at[p->vertex[1]].z >> 2) + (at[p->vertex[2]].z >> 2);
        return (p->kind & GPU_MODEL_QUAD ? (three + (at[p->vertex[3]].z >> 2)) / 4 : three / 3) >> 4;
    }
    sum = p->kind & GPU_MODEL_QUAD ? (sum + at[p->vertex[3]].z) * (int16_t)(from->zsf >> 16) : sum * (int16_t)from->zsf;
    sum >>= 12;
    return (int)((sum < 0 ? 0 : sum > 0xffff ? 0xffff : sum) >> from->shift);
}

/* Whether the drivers would send it (draw, model_polygon_drivers.c). */
static int sent(const GpuModelPolygon *p, const GpuModelPoint *at)
{
    const GpuModelPoint *a = &at[p->vertex[0]], *b = &at[p->vertex[1]], *c = &at[p->vertex[2]], *d = &at[p->vertex[3]];
    const int quad = p->kind & GPU_MODEL_QUAD;
    if (p->kind & GPU_MODEL_FOG) return !(a->error_last || b->error_last || c->error_last) && nclip(a, b, c) > 0; /* whatever the fourth */
    if (p->kind & GPU_MODEL_SHARED) {
        if (a->error_last || b->error_last || c->error_last || (quad && d->error_last)) return 0;
        if (!(p->kind & GPU_MODEL_CULL)) return 1;
        return nclip(a, b, c) > 0 || (quad && nclip(d, b, c) <= 0);
    }
    if (a->error || b->error || c->error_last) return 0;
    if ((p->kind & GPU_MODEL_CULL) && nclip(a, b, c) <= 0) return 0;
    return !quad || !d->error_last;
}

static int64_t exact_area(int a, int b, int c)
{
    return (int64_t)(exact[b][0] - exact[a][0]) * (exact[c][1] - exact[a][1]) -
           (int64_t)(exact[b][1] - exact[a][1]) * (exact[c][0] - exact[a][0]);
}

/* Whether a polygon faces us at its corners' exact places (faces_us, model_polygon_drivers.c).
 * `second`: a quad does with either half. */
static int faces_us(const GpuModelPolygon *p, int second)
{
    const uint16_t *v = p->vertex;
    return !(p->kind & GPU_MODEL_CULL) || exact_area(v[0], v[1], v[2]) > 0 ||
           (second && (p->kind & GPU_MODEL_QUAD) && exact_area(v[3], v[1], v[2]) < 0);
}

/* Whether one the drivers do not send faces us all the same (left_out there). */
static int on_edge(const GpuModelPolygon *p, const GpuModelPoint *at)
{
    const uint16_t *v = p->vertex;
    const int quad = p->kind & GPU_MODEL_QUAD, shared = p->kind & GPU_MODEL_SHARED;
    if (p->kind & GPU_MODEL_FOG) return !at[v[0]].error_last && !at[v[1]].error_last && !at[v[2]].error_last && (!quad || !at[v[3]].error) && faces_us(p, 0);
    if (!(p->kind & GPU_MODEL_CULL) || (shared ? at[v[0]].error_last || at[v[1]].error_last : at[v[0]].error || at[v[1]].error) ||
        at[v[2]].error_last || (quad && at[v[3]].error_last)) return 0;
    return faces_us(p, shared);
}

/* Whether a triangle has pixels: neither flat nor past the console's sizes. */
static int has_pixels(int of_a, int of_b, int of_c)
{
    const GpuModelPoint *a = &points[of_a], *b = &points[of_b], *c = &points[of_c];
    int x0 = a->x < b->x ? a->x : b->x, x1 = a->x > b->x ? a->x : b->x;
    int y0 = a->y < b->y ? a->y : b->y, y1 = a->y > b->y ? a->y : b->y;
    x0 = c->x < x0 ? c->x : x0;
    x1 = c->x > x1 ? c->x : x1;
    y0 = c->y < y0 ? c->y : y0;
    y1 = c->y > y1 ? c->y : y1;
    return x1 - x0 <= 1023 && y1 - y0 <= 511 && (pose->exact ? exact_area(of_a, of_b, of_c) != 0 : nclip(a, b, c) != 0);
}

/* The marks of its triangles that have (GpuModelPose.order). */
static uint16_t with_pixels(int which, const GpuModelPolygon *p)
{
    /* Only whole pixels turn it to us: the picture has none of it. The fog drivers do not look. */
    if (pose->exact && !(p->kind & GPU_MODEL_FOG) && !faces_us(p, 1)) return (uint16_t)which;
    return (uint16_t)(which | (has_pixels(p->vertex[0], p->vertex[1], p->vertex[2]) ? 0x4000 : 0) |
                      (p->kind & GPU_MODEL_QUAD && has_pixels(p->vertex[1], p->vertex[2], p->vertex[3]) ? 0x8000 : 0));
}

static int packet_words(const GpuModelPolygon *p)
{
    const int corners = p->kind & GPU_MODEL_QUAD ? 4 : 3;
    return corners * 2 + (p->kind & GPU_MODEL_GOURAUD ? corners : 1) + (p->kind & GPU_MODEL_WINDOW ? 2 : 0);
}

/* --- a polygon's words ------------------------------------------------------ */
uint32_t GpuModel_Page(const GpuModelPose *from, const GpuModelPolygon *p)
{
    if (!p->semi) return p->page | from->page_bits;
    return from->active ? (p->page & ~0x60u) | from->page_bits : p->page;
}

int GpuModel_Blends(const GpuModelPose *from, const GpuModelPolygon *p) { return p->semi || from->semi; }

/* As the drivers write them, and unless `bare` or VRAM's, as the service then stamps
 * them (model_service.c, stamp_bank). Returns the word after them. */
static uint32_t *put_polygon(const GpuModelPose *from, const GpuModelPolygon *p, const GpuModelPoint *at,
                             const uint32_t *lights, int bare, uint32_t *to)
{
    const int corners = p->kind & GPU_MODEL_QUAD ? 4 : 3;
    const uint32_t code = (0x24u | (corners == 4 ? 8u : 0u) | (p->kind & GPU_MODEL_GOURAUD ? 16u : 0u) |
                           (GpuModel_Blends(from, p) ? 2u : 0u)) << 24;
    uint32_t beside[4] = {p->clut, GpuModel_Page(from, p), p->third, p->pad};
    int k;
    if (!bare && from->bank) {
        if (from->solid) beside[0] = GpuModel_SolidClut(beside[0]);
        beside[1] |= SOFT_GPU_BANK_TPAGE(from->bank);
        beside[2] = from->fade ? SOFT_GPU_FADE | (uint32_t)from->fade : 0;
    }
    if (p->kind & GPU_MODEL_WINDOW) *to++ = p->window;
    if (p->kind & GPU_MODEL_FOG) beside[2] = from->beside & 0xffffu, beside[3] = from->beside >> 16;
    for (k = 0; k < corners; k++) {
        const GpuModelPoint *s = &at[p->vertex[k]];
        if (!k || (p->kind & GPU_MODEL_GOURAUD)) {
            const uint32_t light = GpuModel_Light(from, p, k, at, lights);
            /* One kept is the word the slot has, but for the first, which has the packet's command. */
            if (from->kept) *to++ = k ? light : (p->kind & GPU_MODEL_SHARED ? light : light & 0xffffffu) | code;
            else *to++ = light | (k && (p->kind & (GPU_MODEL_SHARED | GPU_MODEL_FOG)) ? 0u : code);
        }
        *to++ = (uint16_t)s->x | (uint32_t)(uint16_t)s->y << 16;
        *to++ = p->uv[k] | beside[k] << 16;
    }
    if (p->kind & GPU_MODEL_WINDOW) *to++ = 0xe2000000u;
    return to;
}

/* --- the pose, as the drivers go through the model --------------------------- */
int GpuModel_Begin(int model, int bank, int fade, int solid, int verify, uint32_t arena, uint32_t size)
{
    GpuModelPose *old;
    const int own = model >= GPU_MODEL_SLOT(0);
    phase = OFF;
    pose = NULL;
    own_tags = 0;
    if (own && (waiting_count == WAITING || (int)(RESTED(model) - frames) > 0 || retaken[model - GPU_MODEL_SLOT(0)] >= RETAKES)) return 0;
    if (!able && checking() != CHECK_PACKETS) return 0;
    /* Another recorder than the picture that said it can, a texture dump that wants each polygon, a card burning away
     * that takes what stands on it along polygon by polygon, a bank never made (its polygons sample VRAM). */
    if ((checking() != CHECK_PACKETS && !SoftGpu_CopyKept()) || TextureDump_Enabled || SoftGpu_FadeRegions() ||
        (bank && !SoftGpu_BankPixels(bank))) return 0;
    started_us = now_us();
    verifying = verify;
    arena_at = arena;
    arena_size = size;
    part = -1;
    failed = elsewhere = 0;
    first_unit = 1;
    if ((mesh = mesh_of(model)) != NULL) {
        if (mesh->refused) return 0;
        if (verify && !mesh_same(mesh)) {
            if (verify == GPU_MODEL_WRITTEN) return 0;
            if (own) retaken[model - GPU_MODEL_SLOT(0)]++;
            mesh->model = 0; /* what it was taken from is not there any more */
            mesh = NULL;
        }
    }
    if (mesh) {
        if (!poses && !(poses = calloc(POSES, sizeof(*poses)))) return 0;
        /* The place of a pose whose marker may still be in the frame being made, or in the record: there are more models
         * than there is room for. */
        old = &poses[(pose_numbers + 1 ? pose_numbers + 1 : 1) % POSES];
        if (able && old->number && (old->frame == frames || old->number > replayed)) {
            mesh = NULL;
            return 0;
        }
        pose_numbers++;
        if (!pose_numbers) pose_numbers++;
        pose = old;
        if (old->number && SoftGpu_HoldsModels(old->number)) SoftGpu_Settle(0, 0, SOFT_GPU_WIDTH, SOFT_GPU_HEIGHT);
        pose->number = 0;
        pose->mesh = mesh;
        if (!bank && GpuModel_Painted(pose) && !takes_packs(pose)) return 0;
        pose->generation = mesh->generation;
        pose->frame = frames;
        pose->bank = bank;
        pose->own = own;
        pose->fade = fade & 255;
        pose->solid = solid;
        pose->bytes = pose->count = pose->stretch_count = 0;
        pose->bounds[GPU_MODEL_LEFT] = pose->bounds[GPU_MODEL_TOP] = 0x7fff;
        pose->bounds[GPU_MODEL_RIGHT] = pose->bounds[GPU_MODEL_BOTTOM] = -0x7fff;
        pose->bounds[GPU_MODEL_NEAREST] = 0x7fff;
        pose->exact = Pgxp_Positions;
        pose->kept = 0;
        pose->edge_count = 0;
        kept_count = edge_count = 0;
        while (met_count) entry_met[met[--met_count]] = 0;
        next_block = 0;
        memset(part_done, 0, sizeof(part_done));
        phase = POSING;
        return 2;
    }
    if (!(mesh = mesh_slot())) return 0;
    mesh->model = model + 1;
    mesh->generation = ++generations;
    mesh->solid = 1;
    mesh->vram = !bank;
    vertex_room = normal_room = polygon_room = block_room = 0;
    places_clear();
    phase = TAKING;
    return 1;
}

/* With Precise geometry: where the GTE would have a vertex of the pose fall, and its depth. 0 when it has no such place. */
static int place_of_corner(int vertex, double to[3])
{
    const GpuModelVector *v = &mesh->vertices[vertex];
    const GpuModelPoint *at = &points[vertex];
    const uint32_t *words = pose->part[v->part];
    int16_t r[9];
    int64_t sum[3];
    int k;
    read_matrix(r, words);
    for (k = 0; k < 3; k++) {
        sum[k] = (int64_t)(int32_t)words[5 + k] * 4096 + (int64_t)r[k * 3] * v->x + (int64_t)r[k * 3 + 1] * v->y +
                 (int64_t)r[k * 3 + 2] * v->z;
    }
    return Pgxp_Place(sum[0], sum[1], sum[2], 4096, pose->h & 0xffffu, (int32_t)pose->ofx, (int32_t)pose->ofy, at->z, at->x, at->y, to);
}

/* Those of a polygon's corners, a bit for each that has one. */
static int places_of(const GpuModelPolygon *p, float to[4][3])
{
    int i, k, known = 0;
    for (i = 0; i < (p->kind & GPU_MODEL_QUAD ? 4 : 3); i++) {
        double at[3];
        if (!place_of_corner(p->vertex[i], at)) continue;
        for (k = 0; k < 3; k++) to[i][k] = (float)at[k];
        known |= 1 << i;
    }
    return known;
}

/* A polygon that undo() has made at `packet`: its corners' places for the picture, as the drivers store them. Without them it
 * would stand on whole pixels beside the drivers' own, with a gap between. */
static void store_places(const GpuModelPolygon *p, uint32_t packet)
{
    const int corners = p->kind & GPU_MODEL_QUAD ? 4 : 3, step = p->kind & GPU_MODEL_GOURAUD ? 3 : 2;
    float to[4][3];
    const int known = places_of(p, to);
    /* One that only whole pixels turn to us is not for the picture; the fog drivers do not look (with_pixels). */
    const int hidden = pose->exact && !(p->kind & GPU_MODEL_FOG) && known == (1 << corners) - 1 && !faces_us(p, 1);
    int i;
    packet += 8 + (p->kind & GPU_MODEL_WINDOW ? 4 : 0);
    for (i = 0; i < corners; i++) {
        const uint32_t at = packet + (uint32_t)(i * step) * 4;
        if (hidden) to[i][2] = -to[i][2];
        Pgxp_StoreAt(at & LINK_MASK, word_at(AT(at, 4)), known >> i & 1 ? to[i] : NULL);
    }
}

/* What was left out so far, as the drivers would have left it, and the rest theirs:
 * the model is not what its mesh was taken from, or a polygon of it has no place. */
static void undo(void)
{
    Room *room = &rooms[GPU_MODEL_ROOM_NOW][0];
    int i, k, e = 0;
    stats.undone++;
    phase = REGULAR;
    if (pose->own && elsewhere) {
        elsewhere = 0;
    } else if (pose->own) { /* the game gives it other drivers, for one (Model_RemapPrimitiveHandlers): taken anew the next time */
        retaken[mesh->model - 1 - GPU_MODEL_SLOT(0)]++;
        mesh->model = 0;
    } else if (verifying != GPU_MODEL_WRITTEN && ++mesh->undone == 3) mesh->refused = 1; /* it is not so by chance */
    if (SoftGpu_HoldClock) SoftGpu_HoldClock(1); /* a tick may want the room */
    room->pose = 0;
    memset(room->lights, 0, (size_t)light_words(mesh) * sizeof(*room->lights));
    for (i = 0; i < mesh->parts; i++)
        if (part_done[i]) lights_of(pose, mesh, i, room->lights);
    for (i = 0; i <= kept_count; i++) {
        const GpuModelPolygon *p;
        int words;
        uint8_t *packet, *entry;
        uint32_t made[16];
        for (; e < edge_count && edges[e].after == i; e++) { /* the polygons that only the picture has (left_out, model_polygon_drivers.c) */
            float to[4][3];
            p = &mesh->polygons[edges[e].polygon & 0x3fff];
            k = p->kind & GPU_MODEL_QUAD ? 4 : 3;
            words = (int)(put_polygon(pose, p, points, room->lights, 1, made) - made);
            entry = AT(table_tags + (uint32_t)edges[e].entry * 4, 4);
            if (places_of(p, to) == (1 << k) - 1) Pgxp_Edge(word_at(entry), made, (unsigned)words, to, (unsigned)k);
        }
        if (i == kept_count) break;
        p = &mesh->polygons[kept[i].polygon & 0x3fff];
        words = packet_words(p);
        packet = AT(pose->at + kept[i].at, (size_t)(words + 1) * 4);
        entry = AT(table_tags + (uint32_t)kept[i].entry * 4, 4);
        put_polygon(pose, p, points, room->lights, 1, made);
        put_word(packet, (word_at(entry) & LINK_MASK) | (uint32_t)words << 24);
        for (k = 0; k < words; k++) put_word(packet + 4 + k * 4, made[k]);
        put_word(entry, (pose->at + kept[i].at) & LINK_MASK);
        if (Pgxp_Active) store_places(p, pose->at + kept[i].at);
    }
    /* The pre-pass's results that polygons still to come may pick up: of the game's own model they are there. */
    for (i = 0; i < next_block; i++) {
        const GpuModelBlock *b = &mesh->blocks[i];
        if (pose->own || b->kind || !part_done[b->part]) continue;
        for (k = 0; k < (int)b->count; k++) {
            const GpuModelPoint *s = &points[b->first + k];
            uint8_t *result = AT(b->normals + (uint32_t)k * 8, 8);
            put_word(result, (uint16_t)s->x | (uint32_t)(uint16_t)s->y << 16);
            put_word(result + 4, s->error_last ? 0xffffffffu : s->z);
            if (Pgxp_Active) {
                double at[3];
                const int known = !s->error_last && place_of_corner((int)b->first + k, at);
                const float to[3] = {known ? (float)at[0] : 0, known ? (float)at[1] : 0, known ? (float)at[2] : 0};
                Pgxp_StoreAt(b->normals + (uint32_t)k * 8, word_at(result), known ? to : NULL);
            }
        }
        for (k = 0; k < (int)b->stride; k++) put_word(AT(b->colors + (uint32_t)k * 8, 4), room->lights[b->polygon + (uint32_t)k]);
    }
    if (SoftGpu_HoldClock) SoftGpu_HoldClock(0);
}

/* Whether a blending tint of mode `bits` leaves every polygon to one blending
 * equation: it is ORed onto the mode a polygon that does not blend has in its
 * page, and what comes of it can subtract where the tint adds, or the other way. */
static int one_equation(const GpuModelMesh *m, unsigned bits)
{
    unsigned mode;
    for (mode = 0; mode < 4; mode++)
        if ((m->mixes >> mode & 1u) && ((mode | bits) == 2) != (bits == 2)) return 0;
    return 1;
}

/* Room for the pose's own copy of the lights: what the last one had, for the parts that are not drawn this time. */
static int kept_room_for(GpuModelPose *p)
{
    GpuModelMesh *m = mesh;
    if (!m->kept && !(m->kept = calloc((size_t)m->normal_count, sizeof(*m->kept)))) return 0;
    if (!grow((void **)&p->lights, &p->lights_room, m->normal_count, sizeof(*p->lights))) return 0;
    memcpy(p->lights, m->kept, (size_t)m->normal_count * sizeof(*p->lights));
    return 1;
}

int GpuModel_Unit(int mode, uint32_t ft3, uint32_t ft4, uint32_t gt3, uint32_t gt4, uint32_t page_bits,
                  uint32_t second_clut, int blend_active, uint32_t tags, unsigned shift, uint32_t cache)
{
    const uint32_t rgb = gt3 & 0xffffffu, blends = gt3 & 0x02000000u;
    if (!GpuModel_Active()) return 0;
    fresh = 1;
    table_tags = tags;
    if (!first_unit) return 1;
    first_unit = 0;
    odd_unit = 0;
    if (phase == POSING && mesh->fog) { /* the slot's tint and mode are nothing to its drivers */
        pose->kept = pose->semi = pose->active = 0;
        pose->page_bits = 0;
        pose->shift = shift;
        return 1;
    }
    /* Only the lights (1), lights that are to be kept (a cache, in another mode than 0) or that should be there and are
     * not, templates that are not one colour's (Model_DrawSlot's always are), or each polygon drawn twice: not here. */
    if (mode == 1 || (mode != 0) != (cache == 0) || (ft3 & 0x02ffffffu) != (rgb | blends) || (ft4 & 0x02ffffffu) != (rgb | blends) ||
        (gt4 & 0x02ffffffu) != (rgb | blends) || second_clut) {
        if (phase == TAKING) { /* unless they are the fog drivers' */
            odd_unit = 1;
            return 1;
        }
        phase = REGULAR;
        return 0;
    }
    if (phase == TAKING) return 1;
    pose->kept = mode == 0;
    cache_at = cache;
    if (pose->kept && !kept_room_for(pose)) {
        phase = REGULAR;
        return 0;
    }
    pose->rgb = rgb;
    pose->semi = blends != 0;
    pose->active = blend_active != 0;
    pose->page_bits = (uint16_t)(page_bits >> 16);
    pose->shift = shift;
    /* Subtracting goes over a model whole, in one go, or not here: opaque texels among them would need a second. */
    if (pose->semi && !one_equation(mesh, pose->page_bits >> 5 & 3u)) {
        phase = REGULAR;
        return 0;
    }
    if (pose->semi && pose->page_bits == 0x40u ? !mesh->solid || !pose->solid : mesh->subtractive && !pose->active) {
        phase = REGULAR;
        return 0;
    }
    return 1;
}

/* The unit's part, taken or posed before its first polygons. */
static void begin_part(int which)
{
    unsigned i;
    part = which;
    if (part >= GPU_MODEL_PARTS) {
        failed = 1;
        part = GPU_MODEL_PARTS - 1;
        return;
    }
    if (phase == TAKING) {
        mesh->part_vertex[part] = mesh->vertex_count;
        mesh->part_normal[part] = mesh->normal_count;
        return;
    }
    if (next_block == 0) {
        pose->h = Memories_GteReadControl(26);
        pose->zsf = (Memories_GteReadControl(29) & 0xffffu) | Memories_GteReadControl(30) << 16;
        pose->dqa = Memories_GteReadControl(27);
        pose->dqb = Memories_GteReadControl(28);
        pose->ofx = Memories_GteReadControl(24);
        pose->ofy = Memories_GteReadControl(25);
        for (i = 0; i < 5; i++) pose->color[i] = Memories_GteReadControl(16 + i);
        for (i = 0; i < 3; i++) pose->back[i] = Memories_GteReadControl(13 + i);
        for (i = 0; i < 3; i++) pose->far_color[i] = Memories_GteReadControl(21 + i);
    }
    for (i = 0; i < GPU_MODEL_PART_WORDS; i++) pose->part[part][i] = Memories_GteReadControl(i);
    project(pose, mesh, part, points);
    for (i = (unsigned)mesh->part_vertex[part]; pose->exact && i < (unsigned)mesh->part_vertex[part + 1]; i++)
        if (!points[i].error) exactly(pose, &mesh->vertices[i], exact[i]);
    for (i = (unsigned)mesh->part_normal[part]; pose->kept && i < (unsigned)mesh->part_normal[part + 1]; i++) {
        const uint32_t at = mesh->normal_kept[i];
        pose->lights[i] = word_at(AT(at < 0x10000u ? cache_at + at * 4 : at, 4));
    }
    part_done[part] = 1;
}

/* The mesh's block the drivers are at: the next, or one further on when parts are
 * hidden. NULL when it is none of the mesh's. */
static const GpuModelBlock *at_block(const GpuModelBlock *now)
{
    int i;
    for (i = next_block; i < mesh->block_count; i++) {
        const GpuModelBlock *b = &mesh->blocks[i];
        if (b->kind == now->kind && b->count == now->count && b->stride == now->stride && (b->polygon == now->polygon || !now->kind) &&
            b->vertices == now->vertices && b->normals == now->normals && b->colors == now->colors) {
            if (fresh) {
                fresh = 0;
                begin_part(b->part);
            }
            next_block = i + 1;
            return part == b->part ? b : NULL;
        }
    }
    return NULL;
}

static int parts_there(const GpuModelPolygon *p)
{
    int i;
    for (i = 0; i < (p->kind & GPU_MODEL_QUAD ? 4 : 3); i++)
        if (!part_done[mesh->vertices[p->vertex[i]].part] || !part_done[mesh->normals[p->normal[i]].part]) return 0;
    return 1;
}

/* Whether the drivers go on to a quad's fourth corner: its first three face us, or do exactly (left_out there). */
static int fourth_too(const GpuModelPolygon *p)
{
    const GpuModelPoint *a = &points[p->vertex[0]], *b = &points[p->vertex[1]], *c = &points[p->vertex[2]];
    if (p->kind & GPU_MODEL_FOG && (a->error_last || b->error_last)) return 0;
    return (p->kind & GPU_MODEL_QUAD) && !a->error && !b->error && !c->error_last &&
           (!(p->kind & GPU_MODEL_CULL) || nclip(a, b, c) > 0 || (pose->exact && faces_us(p, 0)));
}

/* MEMORIES_GPU_MODELS_CHECK=depths: the GTE projects the corners after all, as the drivers have it do, so that what is looked
 * up by its screen word (pgxp.h) finds what it finds with the models off. */
static void project_again(const GpuModelPolygon *p)
{
    int i;
    if (p->kind & GPU_MODEL_SHARED) return; /* the pre-pass did */
    for (i = 0; i < (fourth_too(p) ? 4 : 3); i++) {
        const GpuModelVector *v = &mesh->vertices[p->vertex[i]];
        Memories_GteWriteData(0, (uint16_t)v->x | (uint32_t)(uint16_t)v->y << 16);
        Memories_GteWriteData(1, (uint16_t)v->z);
        Memories_GteCommand(0x0180001); /* RTPS */
    }
}

/* What heads an entry as the pose's first polygon or edge comes to it. */
static void meet(int entry)
{
    if (entry_met[entry]) return;
    entry_met[entry] = 1;
    met[met_count++] = (uint16_t)entry;
    befores[entry] = table_tags == own_tags && entry >= own_entries ? 0 : word_at(AT(table_tags + (uint32_t)entry * 4, 4)) & LINK_MASK;
}

/* With Precise geometry what the port does not follow, an attack's light say, is given the depth of what was projected to its
 * screen word. That may be a corner of the monster, or two things that then are no one's: so the corners the drivers would have
 * the GTE project are entered as it does, each once, and the picture is what it is with the models off. */
static void enter_corners(const GpuModelPolygon *p)
{
    int i;
    if (p->kind & GPU_MODEL_SHARED) return; /* the pre-pass did */
    for (i = 0; i < (fourth_too(p) ? 4 : 3); i++) {
        GpuModelPoint *at = &points[p->vertex[i]];
        double to[3];
        if (at->entered) continue;
        at->entered = 1;
        if (place_of_corner(p->vertex[i], to)) Pgxp_Project((uint32_t)(uint16_t)at->x | (uint32_t)(uint16_t)at->y << 16, to[0], to[1], to[2]);
    }
}

static void pose_polygon(int which)
{
    const GpuModelPolygon *p = &mesh->polygons[which];
    const int corners = p->kind & GPU_MODEL_QUAD ? 4 : 3;
    int i, *b = pose->bounds;
    Kept *k;
    if (Pgxp_Active && checking() == CHECK_DEPTHS) project_again(p);
    else if (Pgxp_Active && pose->own) enter_corners(p);
    /* A quad's fourth corner that has no place, which its driver does not ask about: the picture has not got its depth then. */
    if (Pgxp_Active && (p->kind & (GPU_MODEL_FOG | GPU_MODEL_QUAD)) == (GPU_MODEL_FOG | GPU_MODEL_QUAD) && points[p->vertex[3]].error && fourth_too(p)) {
        failed = elsewhere = 1;
        return;
    }
    if (!sent(p, points)) {
        if (pose->exact && on_edge(p, points) && entry_of(pose, p, points) < TABLE_ENTRIES) {
            Edge *e = &edges[edge_count++];
            e->polygon = with_pixels(which, p);
            e->entry = (int16_t)entry_of(pose, p, points);
            e->after = kept_count;
            if (pose->own) meet(e->entry);
        }
        return;
    }
    k = &kept[kept_count++];
    k->polygon = with_pixels(which, p);
    i = entry_of(pose, p, points);
    k->entry = (int16_t)i;
    /* Past the end of the game's own table the drivers write what is no entry. */
    if (i >= (pose->own && table_tags == own_tags ? own_entries : TABLE_ENTRIES)) failed = elsewhere = 1;
    else if (pose->own) meet(i);
    if (i < b[GPU_MODEL_NEAREST]) b[GPU_MODEL_NEAREST] = i;
    k->at = (uint32_t)pose->bytes;
    pose->bytes += (packet_words(p) + 1) * 4;
    for (i = 0; i < corners; i++) {
        const GpuModelPoint *s = &points[p->vertex[i]];
        if (s->x < b[GPU_MODEL_LEFT]) b[GPU_MODEL_LEFT] = s->x;
        if (s->x > b[GPU_MODEL_RIGHT]) b[GPU_MODEL_RIGHT] = s->x;
        if (s->y < b[GPU_MODEL_TOP]) b[GPU_MODEL_TOP] = s->y;
        if (s->y > b[GPU_MODEL_BOTTOM]) b[GPU_MODEL_BOTTOM] = s->y;
    }
}

static uint32_t fog_rgb, fog_beside; /* of the block at hand */
int GpuModel_FogBlock(int quad, unsigned count, uint32_t at, uint32_t polygon, uint32_t vertices, uint32_t normals, uint32_t rgb,
                      uint32_t beside)
{
    fog_rgb = rgb;
    fog_beside = beside;
    return GpuModel_Block((quad ? GPU_MODEL_QUAD : 0u) | GPU_MODEL_GOURAUD | GPU_MODEL_CULL | GPU_MODEL_FOG, count, quad ? 28 : 24, at,
                          polygon, vertices, normals, 0);
}

int GpuModel_Block(unsigned kind, unsigned count, unsigned stride, uint32_t at, uint32_t polygon, uint32_t vertices,
                   uint32_t normals, uint32_t colors)
{
    GpuModelBlock now = {0};
    const GpuModelBlock *b;
    const int fog = (kind & GPU_MODEL_FOG) != 0;
    int before, bytes, i, left;
    if (!GpuModel_Active() || !count || failed) return -1;
    if (phase == TAKING && odd_unit && !fog) {
        phase = REGULAR;
        return -1;
    }
    now.kind = kind | 0x100u; /* no run of the pre-pass's, whose kind is 0 */
    now.count = count;
    now.stride = stride;
    now.polygon = polygon;
    now.vertices = vertices;
    now.normals = normals;
    now.colors = kind & GPU_MODEL_SHARED ? colors : 0;
    if (phase == TAKING) {
        if (fresh) {
            fresh = 0;
            begin_part(part + 1);
        }
        if (!mesh->block_count) mesh->fog = fog;
        if (mesh->fog != fog || (fog && fog_rgb >> 24)) failed = 1; /* the two lights are not of one model; nor has a tint a command's byte */
        if (!failed) take_block(&now);
        return -1;
    }
    if (!(b = at_block(&now)) || (kept_count && at != pose->at + (uint32_t)pose->bytes)) {
        undo();
        return -1;
    }
    if (!kept_count) pose->at = at;
    if (fog) {
        pose->rgb = fog_rgb & 0xffffffu;
        pose->beside = fog_beside;
    }
    before = pose->bytes;
    bytes = kept_count;
    left = edge_count;
    for (i = 0; i < (int)count; i++) {
        if (!parts_there(&mesh->polygons[b->first + i])) failed = 1;
        else pose_polygon(b->first + i);
    }
    if (failed) { /* this block is the driver's, too */
        failed = 0;
        kept_count = bytes;
        edge_count = left;
        pose->bytes = before;
        undo();
        return -1;
    }
    return checking() == CHECK_PACKETS ? -1 : pose->bytes - before;
}

int GpuModel_Shared(unsigned vertices, uint32_t vertex_source, uint32_t vertex_result, unsigned normals,
                    uint32_t normal_source, uint32_t normal_result)
{
    /* Kept as a block of kind 0: its results' places, and where the vectors begin. */
    GpuModelBlock now = {0};
    if (!GpuModel_Active() || failed) return 0;
    now.count = vertices;
    now.vertices = vertex_source;
    now.normals = vertex_result;
    now.stride = normals;
    now.colors = normal_result;
    if (phase == TAKING && odd_unit) {
        phase = REGULAR;
        return 0;
    }
    if (phase == TAKING) {
        if (fresh) {
            fresh = 0;
            begin_part(part + 1);
        }
        if (failed || !grow((void **)&mesh->blocks, &block_room, mesh->block_count + 1, sizeof(*mesh->blocks))) {
            failed = 1;
            return 0;
        }
        now.first = mesh->vertex_count;
        now.part = part;
        now.polygon = (uint32_t)mesh->normal_count;
        mesh->blocks[mesh->block_count++] = now;
        take_shared(0, vertices, vertex_source, vertex_result);
        take_shared(1, normals, normal_source, normal_result);
        return 0;
    }
    if (!at_block(&now)) {
        undo();
        return 0;
    }
    return checking() != CHECK_PACKETS && !pose->own;
}

void GpuModel_Unknown(void)
{
    if (phase == TAKING) failed = 1;
    else if (phase == POSING) undo();
}

/* The drawn polygons from the table's far end to its near one, and in an entry
 * the last sorted first: what each entry's list would have been. The edges go
 * among them, each with the place it has in the order. */
#define AN_EDGE 0x10000 /* a number in `heads` and `next` from here on */
static int put_in_order(void)
{
    int i, e, k = 0, most = -1, least = pose->bounds[GPU_MODEL_NEAREST], n = 0;
    if (!grow((void **)&pose->order, &pose->order_room, kept_count, sizeof(*pose->order)) ||
        (edge_count && !grow((void **)&pose->edges, &pose->edge_room, edge_count, sizeof(*pose->edges)))) return 0;
    for (i = 0; i < kept_count; i++) most = kept[i].entry > most ? kept[i].entry : most;
    for (i = 0; i < edge_count; i++) {
        most = edges[i].entry > most ? edges[i].entry : most;
        least = edges[i].entry < least ? edges[i].entry : least;
    }
    for (e = least; e <= most; e++) heads[e] = -1;
    for (i = 0; i <= kept_count; i++) {
        for (; k < edge_count && edges[k].after == i; k++) {
            edges[k].next = heads[edges[k].entry];
            heads[edges[k].entry] = AN_EDGE + k;
        }
        if (i == kept_count) break;
        kept[i].next = heads[kept[i].entry];
        heads[kept[i].entry] = i;
    }
    for (e = most; e >= least; e--) {
        for (i = heads[e]; i >= 0; i = i < AN_EDGE ? kept[i].next : edges[i - AN_EDGE].next) {
            if (i < AN_EDGE) {
                kept_order[n] = i;
                pose->order[n++] = kept[i].polygon;
            } else {
                pose->edges[pose->edge_count].polygon = edges[i - AN_EDGE].polygon;
                pose->edges[pose->edge_count].entry = edges[i - AN_EDGE].entry;
                pose->edges[pose->edge_count].alone = 0;
                pose->edges[pose->edge_count++].before = n;
            }
        }
    }
    return 1;
}

int GpuModel_End(void)
{
    int was = phase;
    phase = OFF;
    if (was == TAKING && first_unit) was = REGULAR; /* nothing was drawn */
    if (was == TAKING) {
        taken();
        spent_us += now_us() - started_us;
        return -1;
    }
    if (was == REGULAR && mesh && mesh->generation && !mesh->polygon_count) { /* it was to be taken, but not from this drawing */
        mesh->last_pose = 0;
        drop(mesh);
    }
    if (was != POSING) return -1;
    if (kept_count) {
        if (!put_in_order()) {
            undo();
            phase = OFF;
            return -1;
        }
        if (pose->kept) {
            const size_t size = (size_t)mesh->normal_count * sizeof(*mesh->kept);
            if (!mesh->kept_stamp || memcmp(mesh->kept, pose->lights, size)) {
                memcpy(mesh->kept, pose->lights, size);
                if (!++kept_stamps) kept_stamps++;
                mesh->kept_stamp = kept_stamps;
            }
            pose->lights_stamp = mesh->kept_stamp;
        }
        pose->count = kept_count;
        pose->number = pose_numbers;
        mesh->last_pose = pose_numbers;
        stats.poses++;
        stats.grounds += mesh->model - 1 == GPU_MODEL_SLOT(2);
    }
    spent_us += now_us() - started_us;
    return checking() == CHECK_PACKETS ? -1 : pose->bytes;
}

int GpuModel_Bound(int which) { return pose && which >= 0 && which < 5 ? pose->bounds[which] : 0; }

/* A marker of the stretch into entry `entry`, behind what is there. */
static void put_marker(uint32_t tags, uint32_t end, int entry, int first, int count)
{
    const uint32_t stop = entry ? (tags + (uint32_t)(entry - 1) * 4) & LINK_MASK : end & LINK_MASK;
    const uint32_t at = pose->at + kept[kept_order[first]].at;
    uint8_t *last = AT(tags + (uint32_t)entry * 4, 4), *marker;
    GpuModelStretch *s;
    if (!grow((void **)&pose->stretches, &pose->stretch_room, pose->stretch_count + 1, sizeof(*pose->stretches))) return;
    while ((word_at(last) & LINK_MASK) != stop) last = AT(PACKET(word_at(last) & LINK_MASK), 4);
    marker = AT(at, 4 * (2 + GPU_MODEL_MARK_WORDS));
    put_word(marker, stop | (uint32_t)(1 + GPU_MODEL_MARK_WORDS) << 24);
    put_word(marker + 4, GPU_MODEL_MARK | GPU_MODEL_MARK_WORDS);
    put_word(marker + 8, pose->number);
    put_word(marker + 12, (uint32_t)first);
    put_word(marker + 16, (uint32_t)count);
    put_word(last, (word_at(last) & ~LINK_MASK) | (at & LINK_MASK));
    s = &pose->stretches[pose->stretch_count++];
    s->first = first;
    s->count = count;
    s->at = at;
    s->entry = entry;
    stats.markers++;
}

void GpuModel_Link(uint32_t tags, unsigned count, uint32_t end)
{
    int e, far_entry, near_entry, first = 0, last = 0, entry;
    if (!pose || !pose->number || !pose->count || pose->stretch_count || count > TABLE_ENTRIES) return;
    entry = far_entry = kept[kept_order[0]].entry;
    near_entry = pose->bounds[GPU_MODEL_NEAREST];
    /* An entry that has something else in it parts the polygons before it from those in it and after. */
    for (e = far_entry - 1; e >= near_entry; e--) {
        const uint32_t link = word_at(AT(tags + (uint32_t)e * 4, 4)) & LINK_MASK;
        if (link == (e ? (tags + (uint32_t)(e - 1) * 4) & LINK_MASK : end & LINK_MASK)) continue;
        while (last < pose->count && kept[kept_order[last]].entry > e) last++;
        if (last > first) put_marker(tags, end, entry, first, last - first);
        first = last;
        entry = e;
    }
    put_marker(tags, end, entry, first, pose->count - first);
}

/* --- the game's own table ----------------------------------------------------- */
void GpuModel_Table(uint32_t own, int entries)
{
    own_tags = own;
    own_entries = entries;
}

/* The entries that have edges and no polygon. */
static void note_loose(struct Waiting *w)
{
    int i, g = 0, n = 0, polygon = -1, group = 0;
    w->loose_count = 0;
    if (!pose->edge_count || !grow((void **)&w->loose, &w->loose_room, met_count, sizeof(*w->loose))) return;
    for (i = 0; i < pose->edge_count; i++) {
        const int entry = pose->edges[i].entry;
        Loose *l = &w->loose[n];
        if (entry < 1 || entry >= own_entries || (n && w->loose[n - 1].entry == entry)) continue;
        while (g < w->count && w->groups[g].entry > entry) g++;
        if (g < w->count && w->groups[g].entry == entry) continue;
        do { /* a polygon that is not the first of its group */
            polygon++;
            while (group < w->count && w->groups[group].first < polygon) group++;
        } while (polygon < pose->count && group < w->count && w->groups[group].first == polygon);
        if (polygon == pose->count) break; /* no more room: the rest go by their entries */
        l->entry = entry;
        l->first = i;
        l->with_next = 1;
        l->alone = 0;
        l->before = befores[entry];
        l->at = pose->at + kept[kept_order[polygon]].at;
        n++;
    }
    w->loose_count = n;
}

void GpuModel_LinkLater(void)
{
    struct Waiting *w = &waiting[waiting_count];
    int i, n = 0;
    if (!pose || !pose->number || !pose->own || !pose->count || !own_tags || waiting_count == WAITING) return;
    if (!grow((void **)&w->groups, &w->room, met_count, sizeof(*w->groups))) return; /* not seen in this frame */
    for (i = 0; i < pose->count; i++) {
        const Kept *k = &kept[kept_order[i]];
        const int entry = k->entry < own_entries ? k->entry : own_entries; /* all past its end are one */
        if (!n || w->groups[n - 1].entry != entry) {
            w->groups[n].entry = entry;
            w->groups[n].first = i;
            w->groups[n].count = 0;
            w->groups[n].at = pose->at + k->at;
            w->groups[n].held = 0;
            w->groups[n].before = entry < own_entries ? befores[entry] : word_at(AT(own_tags + (uint32_t)(own_entries - 1) * 4, 4)) & LINK_MASK;
            n++;
        }
        w->groups[n - 1].count++;
    }
    /* Those past the table's end go into its last entry with that entry's own. With nothing between the two they are one group, the far
     * ones first: as two, the nearer would be put in first and the far ones behind it. */
    if (n > 1 && w->groups[0].entry == own_entries && w->groups[1].entry == own_entries - 1 && w->groups[0].before == w->groups[1].before) {
        w->groups[0].entry = own_entries - 1;
        w->groups[0].count += w->groups[1].count;
        memmove(&w->groups[1], &w->groups[2], (size_t)(--n - 1) * sizeof(*w->groups));
    }
    w->count = n;
    note_loose(w);
    if (w->groups[n - 1].entry == 0 && (w->groups[n - 1].before == LINK_MASK || w->groups[n - 1].before == (MEMORIES_OT_TAIL_FIRST & LINK_MASK))) {
        const uint32_t at = w->groups[n - 1].at;
        put_word(AT(at, 4), w->groups[n - 1].before);
        put_word(AT(own_tags, 4), (word_at(AT(own_tags, 4)) & ~LINK_MASK) | (at & LINK_MASK));
        w->groups[n - 1].held = 1;
    }
    w->number = pose->number;
    w->tags = own_tags;
    w->entries = own_entries;
    w->rest = &RESTED(mesh->model - 1);
    w->edges = Pgxp_Edges();
    waiting_count++;
}

/* The word that leads to where a group goes: the link to what headed its entry, or the entry's last if that is gone. */
static uint32_t place_of(const struct Waiting *w, int group_entry, uint32_t before)
{
    const uint32_t tags = w->tags;
    const int entry = group_entry < w->entries ? group_entry : w->entries - 1;
    const uint32_t stop = entry ? (tags + (uint32_t)(entry - 1) * 4) & LINK_MASK : LINK_MASK;
    uint32_t at = tags + (uint32_t)entry * 4, link;
    while ((link = word_at(AT(at, 4)) & LINK_MASK) != before) {
        if (link == stop) {
            stats.lost++;
            break;
        }
        at = PACKET(link);
    }
    return at;
}

static void put_link(uint32_t at, uint32_t link)
{
    uint8_t *word = AT(at, 4);
    put_word(word, (word_at(word) & ~LINK_MASK) | (link & LINK_MASK));
}

static int keep_bytes(uint32_t at, uint32_t size);
static void make(Room *room, const GpuModelPose *from);
static Room *room_of(int which, const GpuModelPose *from);

/* Into a state: the polygons of the poses that wait, as the drivers would have left them, table and all (keep_bytes). The last pose first: of two that found the same thing at an entry's head the later lies in front. */
static void put_waiting(void)
{
    int w, g, k, i;
    for (w = waiting_count - 1; w >= 0; w--) {
        const struct Waiting *one = &waiting[w];
        const GpuModelPose *p = &poses[one->number % POSES];
        const GpuModelMesh *m = p->mesh;
        Room *room = room_of(GPU_MODEL_ROOM_STATE, p);
        uint32_t *offsets, at = 0;
        if (p->number != one->number || m->generation != p->generation || !(offsets = malloc((size_t)m->polygon_count * sizeof(*offsets)))) continue;
        if (!keep_bytes(p->at, (uint32_t)p->bytes)) {
            free(offsets);
            continue;
        }
        make(room, p);
        memset(offsets, 0xff, (size_t)m->polygon_count * sizeof(*offsets));
        for (i = 0; i < p->count; i++) offsets[p->order[i] & 0x3fffu] = 0;
        for (i = 0; i < m->polygon_count; i++) {
            if (offsets[i]) continue;
            offsets[i] = at;
            at += (uint32_t)(packet_words(&m->polygons[i]) + 1) * 4;
        }
        for (g = one->count - 1; g >= 0; g--) {
            const Group *group = &one->groups[g];
            const uint32_t from = group->held ? group->at : place_of(one, group->entry, group->before);
            const uint32_t before = word_at(AT(from, 4)) & LINK_MASK;
            for (k = group->first; k < group->first + group->count; k++) {
                const int which = p->order[k] & 0x3fff, words = packet_words(&m->polygons[which]);
                const uint32_t next = k + 1 < group->first + group->count ? p->at + offsets[p->order[k + 1] & 0x3fff] : before;
                uint8_t *packet = AT(p->at + offsets[which], (size_t)(words + 1) * 4);
                uint32_t made[16];
                put_polygon(p, &m->polygons[which], room->points, room->lights, 0, made);
                put_word(packet, (next & LINK_MASK) | (uint32_t)words << 24);
                for (i = 0; i < words; i++) put_word(packet + 4 + i * 4, made[i]);
            }
            if (group->held) continue; /* what leads there does already */
            if (!keep_bytes(from, 4)) break;
            put_link(from, group->at);
        }
        free(offsets);
    }
}

/* A marker at `at` of a pose that waits: which of them, or -1. */
static int waits_at(uint32_t at)
{
    const uint8_t *packet = AT(at, 4);
    int w;
    if (word_at(packet) >> 24 != 1 + GPU_MODEL_MARK_WORDS) return -1;
    packet = AT(at, 4 * (2 + GPU_MODEL_MARK_WORDS));
    if (word_at(packet + 4) != (GPU_MODEL_MARK | GPU_MODEL_MARK_WORDS)) return -1;
    for (w = 0; w < waiting_count; w++)
        if (waiting[w].number == word_at(packet + 8)) return w;
    return -1;
}

/* The edges whose place the empty packet at `at` has, and whose pose they are. */
static Loose *loose_at(uint32_t at, int *of)
{
    int w, i;
    for (w = 0; w < waiting_count; w++)
        for (i = 0; i < waiting[w].loose_count; i++)
            if (((waiting[w].loose[i].at ^ at) & LINK_MASK) == 0) {
                *of = w;
                return &waiting[w].loose[i];
            }
    return NULL;
}

/* The first edge of a stretch that begins at `first` of the order, in entry `entry`: of those that lie between it and the last
 * one, the first that its own polygons' entry has or that has nothing between it and this one. */
static int edge_from(const struct Waiting *w, const GpuModelPose *p, int first, int entry)
{
    int i, l = 0;
    if (!first) return 0;
    for (i = 0; i < p->edge_count; i++) {
        const struct GpuModelEdge *e = &p->edges[i];
        if (e->before > first) break;
        if (e->before < first) continue;
        if (e->entry <= entry) break;
        while (l < w->loose_count && w->loose[l].entry > e->entry) l++;
        if (l < w->loose_count && w->loose[l].entry == e->entry && w->loose[l].with_next) break;
    }
    return i;
}

static int others_edges; /* whether the drivers have kept any in this frame */

/* From table entry `far` on through what lies there: markers of one pose with nothing between, other poses' edges
 * included, made one. How many there are after it. Edges go with a marker of their pose that is right before them or after. */
static int join_markers(uint32_t tags, int entries, int far_entry, int left)
{
    const uint32_t first = tags & LINK_MASK;
    uint32_t at = tags + (uint32_t)far_entry * 4, link, last = 0; /* the marker, while what follows is all its pose's */
    Loose *open[32]; /* the edges met since something else's packet, with no marker yet */
    int of = -1, opened = 0, n = 0, i;
    /* `left` of them have been put in: after the last there is nothing to look at, and past entry 0 are other tables. */
    while (left && (link = word_at(AT(at, 4)) & LINK_MASK) != LINK_MASK) {
        const uint32_t next = PACKET(link);
        uint8_t *marker = AT(next, 4);
        Loose *l = NULL;
        int now = waits_at(next);
        const int is_marker = now >= 0;
        if (others_edges && Pgxp_EdgeBefore(link)) { /* something else's edge, before this */
            for (i = 0; i < opened; i++) open[i]->alone = 1;
            opened = 0;
            last = 0;
            of = -1;
        }
        if (!is_marker && !(word_at(marker) >> 24)) {
            if (link - first < (uint32_t)entries * 4 || !(l = loose_at(next, &now))) { /* a tag, or an empty packet of another's */
                at = next;
                continue;
            }
        }
        left -= l || is_marker;
        if (now != of || now < 0 || opened == 32) {
            for (i = 0; i < opened; i++) open[i]->alone = 1;
            opened = 0;
            last = 0;
            of = now;
        }
        if (l) {
            l->with_next = !last;
            if (!last) open[opened++] = l;
        } else if (is_marker && last) {
            uint8_t *whole = AT(last, 4 * (2 + GPU_MODEL_MARK_WORDS));
            marker = AT(next, 4 * (2 + GPU_MODEL_MARK_WORDS));
            put_word(whole + 16, word_at(whole + 16) + word_at(marker + 16));
            put_link(at, word_at(marker));
            continue;
        } else if (is_marker) {
            last = next;
            opened = 0;
            n++;
        }
        at = next;
    }
    for (i = 0; i < opened; i++) open[i]->alone = 1;
    return n;
}

/* The poses that wait for the table of `tags`: their markers put into it, and joined. */
static void link_table(uint32_t tags, int entries, unsigned *rest)
{
    int w, g, pieces, far_entry = 0, put = 0;
    others_edges = Pgxp_EdgesBegin();
    for (w = waiting_count - 1; w >= 0; w--) {
        const struct Waiting *one = &waiting[w];
        if (one->tags != tags) continue;
        for (g = one->count - 1; g >= 0; g--) {
            const Group *group = &one->groups[g];
            const uint32_t from = group->held ? group->at : place_of(one, group->entry, group->before);
            const uint32_t before = word_at(AT(from, 4)) & LINK_MASK;
            uint8_t *marker = AT(group->at, 4 * (2 + GPU_MODEL_MARK_WORDS));
            put_word(marker, before | (uint32_t)(1 + GPU_MODEL_MARK_WORDS) << 24);
            put_word(marker + 4, GPU_MODEL_MARK | GPU_MODEL_MARK_WORDS);
            put_word(marker + 8, one->number);
            put_word(marker + 12, (uint32_t)group->first);
            put_word(marker + 16, (uint32_t)group->count);
            if (!group->held) {
                put_link(from, group->at);
                if (others_edges) Pgxp_EdgesOnto(one->edges, before, group->at);
            }
            put++;
            far_entry = group->entry > far_entry ? group->entry : far_entry;
        }
        for (g = 0; g < one->loose_count; g++) {
            const Loose *l = &one->loose[g];
            const uint32_t from = place_of(one, l->entry, l->before), before = word_at(AT(from, 4)) & LINK_MASK;
            put_word(AT(l->at, 4), before);
            put_link(from, l->at);
            if (others_edges) Pgxp_EdgesOnto(one->edges, before, l->at);
            put++;
            far_entry = l->entry > far_entry ? l->entry : far_entry;
        }
    }
    far_entry = far_entry < entries ? far_entry : entries - 1;
    others_edges = others_edges && Pgxp_EdgesBegin(); /* where they are now */
    pieces = join_markers(tags, entries, far_entry, put);
    if (pieces > (int)stats.most) stats.most = (unsigned)pieces;
    if (pieces > GpuModel_Pieces || (checking() == CHECK_PARTED && pieces > 3)) {
        *rest = frames + 2 * REST;
        stats.parted++;
    }
}

void GpuModel_LinkNow(void)
{
    int w, g, k;
    if (!waiting_count) return;
    started_us = now_us();
    for (w = 0; w < waiting_count; w++) {
        for (k = 0; k < w && waiting[k].tags != waiting[w].tags;) k++;
        if (k == w) link_table(waiting[w].tags, waiting[w].entries, waiting[w].rest);
    }
    for (w = 0; w < waiting_count; w++) {
        const struct Waiting *one = &waiting[w];
        GpuModelPose *p = &poses[one->number % POSES];
        for (g = 0; g < one->count;) {
            const Group *group = &one->groups[g];
            const uint8_t *marker = AT(group->at, 4 * (2 + GPU_MODEL_MARK_WORDS));
            GpuModelStretch *s;
            if (!grow((void **)&p->stretches, &p->stretch_room, p->stretch_count + 1, sizeof(*p->stretches))) break;
            s = &p->stretches[p->stretch_count++];
            s->first = group->first;
            s->count = (int)word_at(marker + 16);
            s->at = group->at;
            s->entry = group->entry < one->entries ? group->entry : TABLE_ENTRIES;
            s->edge = edge_from(one, p, s->first, s->entry);
            while (g < one->count && one->groups[g].first < s->first + s->count) g++;
            stats.markers++;
        }
    }
    for (w = 0; w < waiting_count; w++) {
        const struct Waiting *one = &waiting[w];
        const GpuModelPose *p = &poses[one->number % POSES];
        for (g = 0; g < one->loose_count; g++) {
            const Loose *l = &one->loose[g];
            uint8_t *marker = AT(l->at, 4 * (2 + GPU_MODEL_MARK_WORDS));
            int i;
            if (!l->alone) continue;
            for (i = l->first; i < p->edge_count && p->edges[i].entry == l->entry; i++) p->edges[i].alone = 1;
            put_word(marker, (word_at(marker) & LINK_MASK) | (uint32_t)(1 + GPU_MODEL_MARK_WORDS) << 24);
            put_word(marker + 4, GPU_MODEL_MARK | GPU_MODEL_MARK_WORDS);
            put_word(marker + 8, one->number);
            put_word(marker + 12, (uint32_t)l->first);
            put_word(marker + 16, 0);
        }
    }
    waiting_count = 0;
    spent_us += now_us() - started_us;
}

/* --- the renderers' side ----------------------------------------------------- */
void GpuModel_SetPackMap(const uint16_t *(*map)(void), unsigned (*generation)(void))
{
    pack_map = map;
    pack_generation = generation;
}

void GpuModel_SetPackFits(int (*fits)(const GpuModelPose *)) { pack_fits = fits; }
void GpuModel_PackRefused(const GpuModelPose *from)
{
    GpuModelMesh *m = (GpuModelMesh *)from->mesh;
    m->fits_at = pack_generation ? pack_generation() + 1 : 0;
    m->fits = 0;
}

/* Whether the picture draws a painted pose's mesh. */
static int takes_packs(const GpuModelPose *from)
{
    GpuModelMesh *m = (GpuModelMesh *)from->mesh;
    if (!packed) return 0;
    if (m->fits_at != pack_generation() + 1 || !m->fits_at) {
        m->fits_at = pack_generation() + 1;
        m->fits = !pack_fits || pack_fits(from);
    }
    return m->fits;
}

GpuModelTexel GpuModel_FirstTexel(const GpuModelPose *from, const GpuModelPolygon *p)
{
    const uint32_t page = GpuModel_Page(from, p);
    const int depth = (int)(page >> 7 & 3);
    const GpuModelTexel at = {(int)(page & 15) * 64, (int)(page >> 4 & 1) * 256, depth == 3 ? 2 : depth, (p->clut & 0x3f) * 16,
                              p->clut >> 6 & 0x1ff, p->uv[0] & 0xff, p->uv[0] >> 8};
    return at;
}

int GpuModel_Painted(const GpuModelPose *from)
{
    GpuModelMesh *m = (GpuModelMesh *)from->mesh; /* only its last answer is written */
    const uint16_t *map = m->vram && pack_map ? pack_map() : NULL;
    int i, x, y;
    if (!map) return 0;
    if (m->painted_at == pack_generation() + 1 && m->painted_at) return m->painted;
    m->painted_at = pack_generation() + 1;
    m->painted = 0;
    for (i = 0; i < m->read_count && !m->painted; i++) {
        const GpuModelReads *r = &m->reads[i];
        const int shift = 2 - (r->page >> 7 & 3), page_x = (r->page & 15) * 64, page_y = (r->page >> 4 & 1) * 256;
        const int folds_x = (r->window & 0x1f) != 0, folds_y = (r->window >> 5 & 0x1f) != 0;
        for (y = folds_y ? 0 : r->uv[1]; y <= (folds_y ? 255 : r->uv[3]) && !m->painted; y++)
            for (x = (folds_x ? 0 : r->uv[0]) >> shift; x <= (folds_x ? 255 : r->uv[2]) >> shift; x++)
                if (map[(size_t)(page_y + y) * SOFT_GPU_WIDTH + ((page_x + x) & (SOFT_GPU_WIDTH - 1))]) m->painted = 1;
    }
    return m->painted;
}

const GpuModelPose *GpuModel_Pose(const uint32_t data[GPU_MODEL_MARK_WORDS])
{
    const GpuModelPose *p = poses && data[0] ? &poses[data[0] % POSES] : NULL;
    return p && p->number == data[0] && p->mesh->generation == p->generation && data[1] < (uint32_t)p->count && data[2] &&
                   data[2] <= (uint32_t)p->count - data[1] ? p : NULL;
}

const GpuModelPose *GpuModel_EdgesAlone(const uint32_t data[GPU_MODEL_MARK_WORDS], int *from, int *to)
{
    const GpuModelPose *p = poses && data[0] && !data[2] ? &poses[data[0] % POSES] : NULL;
    if (!p || p->number != data[0] || p->mesh->generation != p->generation || data[1] >= (uint32_t)p->edge_count) return NULL;
    for (*from = *to = (int)data[1]; *to < p->edge_count && p->edges[*to].entry == p->edges[*from].entry;) ++*to;
    return p;
}

int GpuModel_FirstEdge(const GpuModelPose *from, uint32_t first)
{
    int entry = -1, i;
    if (!first) return 0;
    for (i = 0; i < from->stretch_count; i++) {
        if (from->stretches[i].first != (int)first) continue;
        if (from->own) return from->stretches[i].edge;
        entry = from->stretches[i].entry;
    }
    for (i = 0; i < from->edge_count; i++) {
        const struct GpuModelEdge *e = &from->edges[i];
        if (e->before > (int)first || (e->before == (int)first && e->entry <= entry)) break;
    }
    return i;
}

int GpuModel_Slot(const GpuModelPose *from) { return (int)(from->mesh - meshes); }

/* One of the user's two rooms: the one that has the pose, or that was not used last. */
static Room *room_of(int which, const GpuModelPose *from)
{
    if (rooms[which][room_last[which]].pose != from->number) room_last[which] ^= 1;
    return &rooms[which][room_last[which]];
}

static void make(Room *room, const GpuModelPose *from)
{
    const GpuModelMesh *m = from->mesh;
    int i;
    if (room->pose == from->number) return;
    room->pose = 0;
    for (i = 0; i < m->parts; i++) {
        project(from, m, i, room->points);
        lights_of(from, m, i, room->lights);
    }
    room->pose = from->number;
}

size_t GpuModel_Expand(const uint32_t data[GPU_MODEL_MARK_WORDS], int which, const uint32_t **out)
{
    const GpuModelPose *from = GpuModel_Pose(data);
    Room *room;
    uint32_t *to, i;
    *out = NULL;
    if (!from) return 0;
    room = room_of(which, from);
    *out = to = room->words;
    make(room, from);
    for (i = data[1]; i < data[1] + data[2]; i++)
        to = put_polygon(from, &from->mesh->polygons[from->order[i] & 0x3fffu], room->points, room->lights, 0, to);
    stats.expanded++;
    return (size_t)(to - room->words);
}

void GpuModel_Made(int room, const GpuModelPoint **at, const uint32_t **lights)
{
    *at = rooms[room][room_last[room]].points;
    *lights = rooms[room][room_last[room]].lights;
}

int GpuModel_Leaves(const uint32_t data[GPU_MODEL_MARK_WORDS], uint32_t *clut, uint32_t *page)
{
    const GpuModelPose *from = GpuModel_Pose(data);
    const GpuModelPolygon *p;
    uint32_t i;
    if (!from) return 0;
    p = &from->mesh->polygons[from->order[data[1] + data[2] - 1] & 0x3fffu];
    *clut = from->solid ? GpuModel_SolidClut(p->clut) : p->clut;
    *page = GpuModel_Page(from, p) | SOFT_GPU_BANK_TPAGE(from->bank);
    for (i = data[1]; from->mesh->windows && i < data[1] + data[2]; i++)
        if (from->mesh->polygons[from->order[i] & 0x3fffu].kind & GPU_MODEL_WINDOW) return 1;
    return 0;
}

/* --- save states -------------------------------------------------------------- */
/* Whether the pose's markers are where they were put, to the last word: a packet of a newer frame can begin on the
 * count, and its tag is not to be taken for the old marker's. */
static int in_buffers(const GpuModelPose *p)
{
    int i;
    if (!p->number || p->mesh->generation != p->generation || !p->stretch_count) return 0;
    for (i = 0; i < p->stretch_count; i++) {
        const uint8_t *marker = AT(p->stretches[i].at, 4 * (2 + GPU_MODEL_MARK_WORDS));
        if (word_at(marker) >> 24 != 1 + GPU_MODEL_MARK_WORDS || word_at(marker + 4) != (GPU_MODEL_MARK | GPU_MODEL_MARK_WORDS) ||
            word_at(marker + 8) != p->number || word_at(marker + 12) != (uint32_t)p->stretches[i].first ||
            word_at(marker + 16) != (uint32_t)p->stretches[i].count) return 0;
    }
    return 1;
}

/* What was there before the state was written, to be put back word for word. */
static struct Saved {
    uint32_t at, size;
    uint8_t *bytes;
} *saved;
static int saved_count, saved_room;

static int keep_bytes(uint32_t at, uint32_t size)
{
    struct Saved *s;
    if (!grow((void **)&saved, &saved_room, saved_count + 1, sizeof(*saved))) return 0;
    s = &saved[saved_count];
    s->at = at;
    s->size = size;
    if (!(s->bytes = malloc(size))) return 0;
    memcpy(s->bytes, AT(at, size), size);
    saved_count++;
    return 1;
}

/* A pose whose list was drawn: nothing walks its packets again, and its room may
 * be another's already (the mods' packet area starts over with each frame). Only
 * the markers go: to words the GPU does nothing at. */
static void blank_markers(const GpuModelPose *p)
{
    int i, k;
    for (i = 0; i < p->stretch_count; i++) {
        if (!keep_bytes(p->stretches[i].at + 4, 4 * (1 + GPU_MODEL_MARK_WORDS))) return;
        for (k = 1; k < 2 + GPU_MODEL_MARK_WORDS; k++) put_word(AT(p->stretches[i].at + (uint32_t)k * 4, 4), 0);
    }
}

/* A pose of the frame being made: its room is its own until that is drawn. */
static void put_packets(const GpuModelPose *p)
{
    const GpuModelMesh *m = p->mesh;
    Room *room = room_of(GPU_MODEL_ROOM_STATE, p);
    uint32_t *offsets = malloc((size_t)m->polygon_count * sizeof(*offsets)), at = 0;
    int i, k;
    if (!offsets || !keep_bytes(p->at, (uint32_t)p->bytes)) {
        free(offsets);
        return; /* the state has the markers, which nothing draws */
    }
    make(room, p);
    memset(offsets, 0xff, (size_t)m->polygon_count * sizeof(*offsets));
    for (i = 0; i < p->count; i++) offsets[p->order[i] & 0x3fffu] = 0;
    for (i = 0; i < m->polygon_count; i++) {
        if (offsets[i]) continue;
        offsets[i] = at;
        at += (uint32_t)(packet_words(&m->polygons[i]) + 1) * 4;
    }
    for (i = 0; i < p->stretch_count; i++) {
        const GpuModelStretch *s = &p->stretches[i];
        const uint32_t after = word_at(saved[saved_count - 1].bytes + (s->at - p->at)) & LINK_MASK; /* its marker's */
        for (k = s->first; k < s->first + s->count; k++) {
            const int which = p->order[k] & 0x3fff, words = packet_words(&m->polygons[which]);
            uint8_t *packet = AT(p->at + offsets[which], (size_t)(words + 1) * 4);
            uint32_t made[16], next = k + 1 < s->first + s->count ? p->at + offsets[p->order[k + 1] & 0x3fff] : after;
            int w;
            put_polygon(p, &m->polygons[which], room->points, room->lights, 0, made);
            put_word(packet, (next & LINK_MASK) | (uint32_t)words << 24);
            for (w = 0; w < words; w++) put_word(packet + 4 + w * 4, made[w]);
        }
    }
    free(offsets);
}

void GpuModel_InPackets(int polygons)
{
    uint32_t n;
    if (!poses) return;
    if (polygons) {
        saved_count = 0;
        for (n = pose_numbers > POSES - 1 ? pose_numbers - (POSES - 1) : 1; n && n <= pose_numbers; n++) {
            const GpuModelPose *p = &poses[n % POSES];
            if (p->number != n || !in_buffers(p)) continue;
            if (p->frame == frames) put_packets(p);
            else blank_markers(p);
        }
        put_waiting();
        return;
    }
    while (saved_count) { /* the last first: rooms of older poses may lie under newer ones */
        struct Saved *s = &saved[--saved_count];
        memcpy(AT(s->at, s->size), s->bytes, s->size);
        free(s->bytes);
    }
}

/* --- a sample for the picture to try itself on -------------------------------- */
const GpuModelPose *GpuModel_Sample(const GpuModelPoint **at, const uint32_t **lights)
{
    static GpuModelVector all_vertices[16], all_normals[8];
    static GpuModelPolygon polygons[7];
    static uint16_t order[7];
    static GpuModelPoint made[16];
    static uint32_t lit[24];
    static GpuModelMesh sample;
    static GpuModelPose of;
    static const int16_t corners[16][3] = {
        {-40, -40, 0}, {216, -40, 0}, {-40, 216, 0}, {30, 40, -900}, {-300, 700, 32000}, {123, -77, 45}, {-128, 127, 255}, {5, 9, 7},
        {17, -190, 60}, {210, 33, -210}, {-32000, 31000, 900}, {64, 64, 64}, {-7, -5, -3}, {1000, -1000, 12000}, {90, 80, 70}, {0, 0, 0}};
    static const int16_t directions[8][3] = {{0, 0, -4096}, {4096, 0, 0}, {-2300, 2300, 2300}, {100, -4090, 60},
                                             {0, 0, 4096}, {-4096, 0, 0}, {1200, -3000, -2500}, {-1, 1, 4095}};
    static const uint8_t joints[7][4] = {{0, 1, 2, 2}, {3, 9, 5, 12}, {8, 4, 6, 6}, {13, 10, 14, 7}, {5, 6, 11, 11}, {9, 8, 3, 15}, {15, 2, 13, 4}};
    int i, k;
    memset(&sample, 0, sizeof(sample));
    memset(&of, 0, sizeof(of));
    for (i = 0; i < 16; i++) {
        const GpuModelVector v = {corners[i][0], corners[i][1], corners[i][2], (uint16_t)(i >> 3)};
        all_vertices[i] = v;
    }
    for (i = 0; i < 8; i++) {
        const GpuModelVector n = {directions[i][0], directions[i][1], directions[i][2], (uint16_t)(i >> 2)};
        all_normals[i] = n;
    }
    for (i = 0; i < 7; i++) {
        GpuModelPolygon *p = &polygons[i];
        memset(p, 0, sizeof(*p));
        p->kind = (uint8_t)((i & 1 ? GPU_MODEL_QUAD : 0) | (i ? GPU_MODEL_GOURAUD : 0) | (i == 3 ? GPU_MODEL_WINDOW : 0) |
                            (i == 1 || i == 4 ? GPU_MODEL_FOG : 0) |
                            (i == 5 ? GPU_MODEL_TRANSLUCENT : 0));
        p->semi = i == 5;
        for (k = 0; k < 4; k++) {
            p->vertex[k] = joints[i][k];
            p->normal[k] = (uint16_t)(i ? (i * 3 + k * 5) & 7 : 0);
            p->uv[k] = (uint16_t)(i ? (i * 37 + k * 91) & 255 : 5) | (uint16_t)((i ? (i * 71 + k * 53) & 255 : 5) << 8);
        }
        p->clut = (uint16_t)(i ? 0xF3 << 6 | i : 0);
        p->page = (uint16_t)(i ? i | (i & 3) << 7 | 0x10 : 0); /* the first: 4-bit texels of page 0, and the palette in its corner */
        p->window = i == 3 ? 0xe2000000u | 3u | 5u << 5 | 2u << 10 | 1u << 15 : 0;
        order[i] = (uint16_t)(i | 0xc000);
    }
    sample.vertices = all_vertices;
    sample.normals = all_normals;
    sample.polygons = polygons;
    sample.parts = 2;
    sample.fog = 1;
    sample.vertex_count = 16;
    sample.normal_count = 8;
    sample.polygon_count = 7;
    sample.part_vertex[1] = 8;
    sample.part_vertex[2] = 16;
    sample.part_normal[1] = 4;
    sample.part_normal[2] = 8;
    of.number = ~0u;
    of.mesh = &sample;
    of.h = 512;
    of.dqa = 0xff80; /* half faded near, more farther */
    of.dqb = 0x1000000;
    of.far_color[0] = 300;
    of.far_color[1] = 2000;
    of.far_color[2] = 4080;
    of.ofx = 8u << 16;
    of.ofy = 8u << 16 | 0x8000u;
    {
        static const int16_t turned[9] = {3547, -1200, 1660, 1448, 3800, -300, -1500, 900, 3700}, plain[9] = {4096, 0, 0, 0, 4096, 0, 0, 0, 4096};
        const int16_t *m[4] = {plain, turned, turned, plain};
        int32_t t[2][3] = {{0, 0, 512}, {-90, 55, 1900}};
        for (k = 0; k < 2; k++) {
            uint32_t *w = of.part[k];
            for (i = 0; i < 4; i++) {
                w[i] = (uint16_t)m[k][i * 2] | (uint32_t)(uint16_t)m[k][i * 2 + 1] << 16;
                w[8 + i] = (uint16_t)m[2 + k][i * 2] | (uint32_t)(uint16_t)m[2 + k][i * 2 + 1] << 16;
            }
            w[4] = (uint32_t)(int32_t)m[k][8];
            w[12] = (uint32_t)(int32_t)m[2 + k][8];
            for (i = 0; i < 3; i++) w[5 + i] = (uint32_t)t[k][i];
        }
        for (i = 0; i < 4; i++) of.color[i] = (uint16_t)(plain[i * 2] / 2 + 300) | (uint32_t)(uint16_t)(plain[i * 2 + 1] / 2 + 200) << 16;
        of.color[4] = 2100;
        of.back[0] = 900;
        of.back[1] = 1400;
        of.back[2] = 2000;
    }
    of.rgb = 0x8090a0;
    of.bank = 1;
    of.count = 7;
    of.order = order;
    for (i = 0; i < 2; i++) {
        project(&of, &sample, i, made);
        light(&of, &sample, i, lit);
    }
    *at = made;
    *lights = lit;
    return &of;
}

/* --- checking ----------------------------------------------------------------- */
int GpuModel_ComparesPackets(void) { return checking() == CHECK_PACKETS; }

void GpuModel_Compare(void)
{
    uint32_t whole[GPU_MODEL_MARK_WORDS], made[16];
    const GpuModelPoint *at;
    const uint32_t *lights, *list;
    int i, k, same = 1;
    if (checking() != CHECK_PACKETS || !pose || !pose->number || pose->number != pose_numbers || !pose->count) return;
    whole[0] = pose->number;
    whole[1] = 0;
    whole[2] = (uint32_t)pose->count;
    GpuModel_Expand(whole, GPU_MODEL_ROOM_STATE, &list);
    GpuModel_Made(GPU_MODEL_ROOM_STATE, &at, &lights);
    for (i = 0; i < kept_count && same; i++) {
        const GpuModelPolygon *p = &pose->mesh->polygons[kept[i].polygon & 0x3fffu];
        const int words = packet_words(p);
        const uint8_t *packet = AT(pose->at + kept[i].at, (size_t)(words + 1) * 4);
        put_polygon(pose, p, at, lights, 0, made);
        if (word_at(packet) >> 24 != (uint32_t)words) same = 0;
        for (k = 0; k < words && same; k++) same = word_at(packet + 4 + k * 4) == made[k];
        if (!same && stats.wrong < 4)
            fprintf(stderr, "memories-pc: a model's polygon %d is not the driver's: word %d %08x, the driver's %08x\n",
                    kept[i].polygon & 0x3fff, k - 1, k ? made[k - 1] : 0, word_at(packet + k * 4));
    }
    stats.compared++;
    stats.wrong += !same;
}

void GpuModel_Stats(GpuModelStats *out)
{
    out = (GpuModelStats *)AT(out, sizeof(*out)); /* libgpu.c is the guest's */
    *out = stats;
    out->us = (unsigned)(spent_us);
    memset(&stats, 0, sizeof(stats));
    spent_us = 0;
}
