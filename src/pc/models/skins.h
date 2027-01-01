#ifndef MEMORIES_PC_MODELS_SKINS_H
#define MEMORIES_PC_MODELS_SKINS_H
/* A mod's monster of any size, a .glb with its bones and clips, shown by the GPU in the place of a battle model (notes/modding.md,
 * "Models of any size (.glb)").
 *
 * The game never knows. It loads, moves, sorts and saves the model's body, a record of the mod's or of its base, on every machine
 * alike; what is here is its skin, which the picture draws in the body's place when it can (render/gpu_scene.h, GPU_SCENE_SKIN).
 * So a state or a replay is the same whichever is shown, holds nothing of the skin, and does not grow with it.
 *
 * Plain numbers and the host's memory, as gpu_scene.h: in the translated builds an address may be the guest's. */
#include <stddef.h>
#include <stdint.h>

/* A model's skin, as its manifest has it, once at startup: `model` is its place among the mods' (Mods_Model), `mod` whose it is.
 * `clips`: names for rows 1 to 9, one after the other with a line break after each, an empty one for none. Nothing of the file
 * is read but its head: how many triangles it has comes back, or 0 and why it cannot be shown. It has a skin all the same: whether
 * this machine can read the file may not change how the game loads and sorts its body. */
typedef struct SkinWish {
    int32_t size;   /* percent of the body's */
    int32_t turn;   /* degrees */
    int32_t follow; /* it goes where the body goes */
    int32_t unlit;  /* the colours as they are in the file */
} SkinWish;
int Skins_Declare(int model, int mod, const char *path, const SkinWish *wish, const char *clips, char *why, int why_size);
/* A model has another place among the mods', or with -1 none any more. */
void Skins_Move(int from, int to);
int Skins_Has(int model);
/* Whether any of the mods' models has one that can be read: the picture then makes what it draws them with as the game starts. */
int Skins_Any(void);
/* What the body it stands in for reaches as it rests, in the body's own space (y down), and the middle of its parts. One with no
 * height: it cannot be measured, and the body stays. Once a session, before it is first placed: Skins_FitBody sees to that, the
 * game's side of it (model_service.c), which reads the body's own record; Skins_Fitted says that there is nothing to do. */
typedef struct SkinRest {
    int32_t low[3], high[3], middle[3];
} SkinRest;
int Skins_Fitted(int model);
void Skins_Fit(int model, const SkinRest *rest);
void Skins_FitBody(int model);
/* It is going to be drawn: read now, while the game loads anyway. `frame`: as SkinBody's. Skins_Ready: both, for the game (model_service.c). */
void Skins_Want(int model, uint32_t frame);
void Skins_Ready(int model);
/* A mod's: how many models have one, their triangles together, and, once one could not be shown, why ("" so far none). */
int Skins_Of(int mod, uint32_t *triangles, char *why, int why_size);

/* What the game has of the body in this frame. */
typedef struct SkinBody {
    int32_t model;
    int32_t who;           /* 0 and 1 the battle's slots, 2 up the model service's */
    int32_t row, position, length; /* its animation, in sixteenths of a frame */
    uint32_t frame;        /* the game's own count of frames */
    uint32_t clock;        /* and of sixtieths of a second (VBlanks), which a frame that is late has more of */
    int32_t camera[3][3], camera_at[3]; /* world to eye, as a MATRIX has it */
    int32_t root[3][3], root_at[3];     /* the body's own space to the world */
    int32_t middle[3];     /* the mean of its parts' places in the world */
    int32_t light[3];      /* 256 as it is */
    int32_t fade;          /* 255 whole to 0 gone */
    int32_t blend;         /* 0 over what is behind, 1 half of each, 2 added, 3 taken away, 4 a quarter added */
    int32_t unseen;        /* only some parts of the body, drawn once more for an effect: the skin has none like them */
} SkinBody;
/* The pose for the frame's skin `index` (0 up, in the order they are drawn), for the picture to find by the marker. The GTE has
 * the camera's projection. Nothing comes back: whether there is one is no matter of the game's. */
#define SKINS_EACH_FRAME 64
void Skins_Place(const SkinBody *body, int index);
/* For the log: how many were placed since it was last asked, and with `time` the microseconds it took, which begins both anew. */
uint32_t Skins_Placed(int time);
#endif
