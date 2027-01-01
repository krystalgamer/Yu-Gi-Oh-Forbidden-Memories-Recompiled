#ifndef MEMORIES_PC_GPU_SCENE_H
#define MEMORIES_PC_GPU_SCENE_H
/* A mod's own scenes (ModelService_LoadScene, model_service.h) between the game's frame and the OpenGL picture
 * (notes/gpu-scenes.md).
 *
 * The game's side never knows who draws. A scene drawn in a frame is a few markers in the frame's tables, always the same words
 * with the same move of the packet cursor. The game's own field is sorted and rastered into VRAM as ever; only the OpenGL picture
 * leaves it out, between two markers, and only when it does draw the scene. So VRAM, the game's memory and a replay are what they
 * are on a machine that shows none. What the markers stand for is here, in host memory, which no save state has.
 *
 * That a marker in the ordering table is what the replay draws in place is the idea of pull request #636's meshes (gl_mesh.h, by
 * Syzzle07). */
#include <stddef.h>
#include <stdint.h>

/* --- the model service's side: plain numbers, addresses included, as gpu_model.h's ---------------------------------------- */

/* Scene `handle` of `owner` in this frame, whose number is `frame` (the game's own count, so that every play has the same words);
 * the GTE is set to the view's camera. `pose` is a ScenePose, wherever the caller has it. `light`: how bright the game has its field, 256 as it
 * mostly is; `appearing`: how much of the field is still to come as the duel begins, 0 to 255. `tag`: the entry its marker goes
 * to. 0: no such scene, or no more in this frame. */
int GpuScene_Place(int owner, int handle, uint32_t frame, const void *pose, uint32_t light_red, uint32_t light_green, uint32_t light_blue,
                   int appearing, uint32_t tag);
/* The frame's markers, once all mods have drawn: into the packets at `cursor`, `room` bytes of them, and the tables of the field
 * (its farthest tag), the 3D scene (all `count` tags from `scene` on) and the interface (its farthest). The bytes it took. */
uint32_t GpuScene_Finish(uint32_t cursor, uint32_t room, uint32_t frame, uint32_t field, uint32_t scene, uint32_t count, uint32_t face);
/* A run of packets, from `first` to `last` as addresses, that is the body of a skin: a marker before it and one after it are put
 * at `cursor`, GPU_SCENE_WRAP bytes, and linked with it. The marker before it is at the cursor, the one after it is the run's last
 * now. Its index among the frame's (Skins_Place), or -1: there are too many, and nothing was put. */
#define GPU_SCENE_WRAP 32u
int GpuScene_Wrap(uint32_t cursor, uint32_t first, uint32_t last, uint32_t frame);
int GpuScene_Free(int owner, int handle);
void GpuScene_FreeOwner(int owner);

#ifndef MEMORIES_MOD
#include "pc/models/glb.h"
/* --- the renderers' side ------------------------------------------------------------------------------------------------- */
/* The marker: command 0, a NOP to the console, 0xD3 and two words, both of which are NOPs too: what it is and the pose's index
 * in its frame, or a depth; and the frame. */
#define GPU_SCENE_MARK 0x00D30002u
#define GPU_SCENE_MARK_WORDS 2
enum { GPU_SCENE_LEAVE = 1, GPU_SCENE_LEFT, GPU_SCENE_DRAW, GPU_SCENE_DEPTH, GPU_SCENE_END,
       GPU_SCENE_SKIN,      /* a skin (pc/models/skins.h) is drawn here, and its body, which follows, is not... */
       GPU_SCENE_SKINNED }; /* ...up to here; where the skin cannot be, the body is seen */
#define GPU_SCENE_KIND(word) ((word) >> 16 & 15u)
#define GPU_SCENE_VALUE(word) ((word) & 0xffffu)
static inline size_t GpuScene_DataWords(uint32_t word) { return word == GPU_SCENE_MARK ? GPU_SCENE_MARK_WORDS : 0; }

typedef struct GpuScenePose {
    uint32_t frame;
    int index;           /* + 1; 0 an empty place */
    int slot;            /* the scene's */
    unsigned generation; /* another there by now, and the pose is of nothing */
    float camera[3][4];  /* the field to the eye */
    float place[3][4];   /* the scene's own units to the field */
    float turned[2];     /* its yaw's cosine and sine */
    float h, ofx, ofy;
    float color[3], fade; /* the tint and the field's light; 1 whole to 0 gone */
    float sky[3], horizon[3];
    float edge;           /* the share of its reach that fades, 0 none */
    int has_sky, light, over;
    int behind;           /* a backdrop: it hides nothing, of the game's or of another scene */
    int apart;            /* another camera than the field's: it has the depth buffer for itself, and nothing is tested by it */
    int skin;             /* a monster's: it has bones, and what follows it is not tested by it */
    int blend;            /* SkinBody's */
    int bone_count, bone_room;
    float (*bones)[3][4]; /* a corner's own place to the scene's units */
} GpuScenePose;
/* The pose of a marker's data, or NULL when it is gone since (a marker in a loaded state). */
const GpuScenePose *GpuScene_Pose(const uint32_t data[GPU_SCENE_MARK_WORDS]);

/* A skin kept: its slot, or -1. The picture reads it until it is dropped. */
int GpuScene_KeepSkin(const GlbScene *scene);
void GpuScene_DropSkin(int slot);
int GpuScene_SkinRoom(void);
/* The picture's word that its driver had no room for one, or may have by now; and that. */
void GpuScene_SkinFailed(int slot, int failed);
int GpuScene_SkinHasFailed(int slot);
/* Whether the picture draws any at all, as it is now, NULL, or why not: at 1x or with the setting off none is read. */
const char *GpuScene_SkinsNotShown(void);
/* What may be kept here for the picture: `most`, or less where the machine has little. As much again goes into the graphics
 * memory, which on a phone is the same: a sixth of the machine's, both together there. */
size_t GpuScene_MemoryMost(size_t most);
/* The picture's word that this driver does not draw one as it should: none is, for the rest of the session. */
void GpuScene_RefuseSkins(void);
const char *GpuScene_SkinsRefused(void); /* that reason, or NULL */
/* The pose that the frame's skin marker `index` stands for, with room for its bones. */
GpuScenePose *GpuScene_SkinPose(uint32_t frame, int index, int slot, int bone_count, float (**bones)[3][4]);

#define GPU_SCENE_SLOTS 16
#define GPU_SCENE_SKINS 48
#define GPU_SCENE_ALL (GPU_SCENE_SLOTS + GPU_SCENE_SKINS)
/* The scene in a slot, and its generation, another for each that is loaded; NULL and 0 for none. */
const GlbScene *GpuScene_Get(int slot, unsigned *generation, float middle[2], float *reach);

/* Why the picture draws none, or that it does: the renderer says, at each replay and as it stops. */
enum { GPU_SCENE_SOFTWARE, GPU_SCENE_LOW, GPU_SCENE_OFF, GPU_SCENE_REFUSED, GPU_SCENE_SHOWN };
void GpuScene_SetPicture(int what);
#endif
#endif
