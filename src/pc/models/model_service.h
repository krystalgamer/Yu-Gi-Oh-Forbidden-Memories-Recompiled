#ifndef MEMORIES_PC_MODELS_MODEL_SERVICE_H
#define MEMORIES_PC_MODELS_MODEL_SERVICE_H
/* The battle's 3D models, and flat pictures among them, drawn for mods in any
 * scene that draws the game's 3D (notes/model-service.md). mods/3d-monsters
 * draws with it; a script's yfm.model is to sit on it.
 *
 * What a caller has is numbers: a handle for each model or picture, and plain
 * structs that say how it is drawn. How a model is kept, and that today it is
 * drawn as the game draws its own (polygons sorted into the game's ordering
 * tables), is the service's own business and may change under this header.
 *
 * Every handle belongs to the owner that asked for it, a mod's index: another
 * owner's calls with it do nothing. The calls that return an int return 0
 * when they did nothing (not a handle of the owner's, a wrong argument, no
 * room; ModelService_Draw says what still happens then). All of it is for the
 * game's thread, from a mod's frame callback, a loaded state or the like;
 * never from an interrupt.
 *
 * Fixed-point numbers are the game's: MODEL_ONE is 1, an angle of MODEL_ONE
 * is a whole turn, y grows downwards. */
#include <stdint.h>

#define MODEL_ONE 4096

#define MODEL_SERVICE_MODELS 24       /* loaded at once, handles 1 to 24 */
#define MODEL_SERVICE_MODELS_EACH 12  /* one owner's most: the field has ten zones */
#define MODEL_SERVICE_PICTURES 48     /* handles 33 to 80 */
#define MODEL_SERVICE_PICTURES_EACH 24

/* The index of the mod with this id, or -1. */
int ModelService_Owner(const char *mod_id);

/* --- keeping ----------------------------------------------------------- */

/* A model loaded, standing still at the start of its resting row. `model` is
 * the card's whose model it is (Cards_ModelId: 1 up, a mod's own from its
 * "models"; one too big for a record stands as its base), `star` which of the
 * card's two Guardian Stars it was put down with, 0 the first and 1 the
 * second (DUEL_CARD_FLAG_USE_GUARDIAN_STAR_2): each has an attack of its own,
 * with its effects and textures. A card in defence keeps its star's. It reads
 * the disc at once, beside the game's own transfers, and takes about a VBlank
 * of its clock: the loader polls it, as the game's own does. Returns its
 * handle, or 0. */
int ModelService_Load(int owner, int model, int star);
/* A picture of `w` x `h` (256 x 224 at most) texels, a byte each, rows
 * padded to an even width, and its 256 colors as the PlayStation has them:
 * 15 bits, 0 clear, bit 15 for a color that blends when the picture does. */
int ModelService_Picture(int owner, const uint8_t *texels, const uint16_t *colors, int w, int h);
/* One model or picture given back, or all of an owner's. What is already in
 * this frame's list is still drawn, unless its place is loaded again before
 * the frame ends. */
int ModelService_Free(int owner, int handle);
void ModelService_FreeOwner(int owner);
/* ModelService_FreeOwner once a save state was loaded: the game is another
 * one, so nothing borrowed of the last one is put back into it. The service
 * does it for every owner itself before any mod's reset (Mods_Reset), so no
 * handle outlives a load: an owner only has to drop the numbers it holds. */
void ModelService_Forget(int owner);

/* What a save state needs to have a model back: 9 words, no pointers. */
typedef struct {
    int32_t handle;            /* asks for the same one; 0 for any */
    int32_t model, stance;     /* `stance` is ModelService_Load's star, under the name it began with */
    int32_t row, position, speed; /* row 0: from the start, as loaded */
    int32_t shown_row, shown;     /* where it was last drawn, 0 for not yet; less than 0: where it is, and drawn or
                                     measured there -shown_row times already */
    uint32_t packets;          /* the most room its polygons took */
} ModelSaved;
int ModelService_Save(int owner, int handle, ModelSaved *out);
/* Loads it again; its handle, or 0 (the handle it asks for is taken, too). A
 * row that was playing once goes on as one that repeats. Takes no time of the
 * game. To have several back, some of whose handles may be taken, ask for all
 * with their own first, and only then for the rest with 0. */
int ModelService_Restore(int owner, const ModelSaved *from);

/* --- animation ----------------------------------------------------------
 * A model has rows 1 to 9, some empty; 1 is its rest and MODEL_ROW_ATTACK the
 * attack of its star. It moves on once a pass (below), after it has been
 * drawn, however many times it is drawn in it. */
#define MODEL_ROW_ATTACK (-1)
#define MODEL_ROW_REST 1

/* `percent` of the model's own speed (0 holds it). `once` plays the row as
 * the battle does, going back to rest after it; else it repeats. */
int ModelService_Play(int owner, int handle, int row, int percent, int once);
/* To frame `frame` of `row` at once, its speed as it was. */
int ModelService_Seek(int owner, int handle, int row, int frame);
int ModelService_Speed(int owner, int handle, int percent);
/* A row's length in frames, 0 for one the model does not have. */
int ModelService_RowFrames(int owner, int handle, int row);

typedef struct {
    int row;              /* the one it is in: a row played starts at the next frame drawn */
    int position, length; /* in sixteenths of a frame */
    int stopped;          /* it reached the end of a row that ends */
    int attack;           /* which row is its star's attack */
} ModelAnimation;
int ModelService_Animation(int owner, int handle, ModelAnimation *out);

/* A record's sounds: at `position` / 16 = `when` of `row`, note `note` of its
 * bank, or, with `voice`, that clip of the disc. Returns how many were
 * written, `most` at most (64 is all there are). */
typedef struct {
    uint8_t row, note, voice, pad;
    uint16_t when, pad2;
} ModelSound;
int ModelService_Sounds(int owner, int handle, ModelSound *out, int most);
/* Sectors of the record a model came from, the bank and the samples being
 * there; how many were read. */
int ModelService_ReadRecord(int owner, int handle, int first, int sectors, void *out);

/* --- drawing ------------------------------------------------------------ */

/* The camera: the one the duel's field is drawn with, or one that looks
 * straight at the screen from MODEL_SCREEN_DISTANCE in front of z 0, where
 * MODEL_SCREEN_DISTANCE / MODEL_SCREEN_PROJECTION units are a pixel and 0, 0
 * is the middle of the picture. The first is there once the game has set its
 * camera up: before, what asks for it does nothing.
 *
 * Drawing and measuring (Draw, DrawPicture, Bounds, and Begin) are for a frame
 * callback: in an event or a hook of a function of the game's, and in the first
 * frame after the game starts over (a jump, the return to the title), they do
 * nothing. Body, Parts and Project answer anywhere. */
#define MODEL_VIEW_FIELD 0
#define MODEL_VIEW_SCREEN 1
#define MODEL_SCREEN_DISTANCE 0x800
#define MODEL_SCREEN_PROJECTION 0x200

#define MODEL_BLEND_NONE 0
#define MODEL_BLEND_HALF 1      /* half of it, half of what is behind */
#define MODEL_BLEND_ADD 2
#define MODEL_BLEND_SUBTRACT 3
#define MODEL_BLEND_ADD_QUARTER 4

#define MODEL_TABLE_FACE 1      /* the interface's ordering table */
#define MODEL_TABLE_SCENE 2     /* the 3D scene's */
#define MODEL_OWN_DEPTH (-1)

/* A pass is one frame's drawing by one owner: the camera is set once and what
 * the drawing borrows of the game goes back at its end. Without one open each
 * call below makes a pass of its own, so a script may leave it out, but then
 * a model drawn twice moves on twice. `restore`: the geometry registers go
 * back too; 0 leaves the view's in them, as the field's own drawing does.
 * One left open is ended by the port when the callback it was begun in
 * returns. */
int ModelService_Begin(int owner, int view, int restore);
void ModelService_End(int owner);

typedef struct {
    int view;       /* MODEL_VIEW_* */
    int x, y, z;    /* where the model's origin goes; ModelService_Body says where its body is from there */
    int yaw;
    int scale;
    int height;     /* the share of `scale` it has upright */
    uint32_t tint;  /* 0xRRGGBB, 0x808080 as it is */
    int blend;      /* MODEL_BLEND_* */
    int fade;       /* 0 whole to 255 gone */
    int table;      /* MODEL_TABLE_*, or the game's number of another */
    int depth;      /* the entry of the table it all goes to, or MODEL_OWN_DEPTH */
    int nearer;     /* entries towards the camera from its own depth */
    int leave_out;  /* 1: not drawn in a frame whose own buffer has no room for it, as 3D Monsters
                       always did; 0: its polygons go to the mods' packet area then */
} ModelPose;
/* A pose at the origin of the field, of size 1, opaque, at its own depth. */
void ModelService_Pose(ModelPose *pose);

typedef struct {
    int left, top, right, bottom; /* pixels; all 0 when nothing of it was drawn */
    int nearest;                  /* its nearest polygon's depth, 4 to an entry of a table */
} ModelBounds;

/* Draws it; `drawn`, unless NULL, is what that covered, effects and all. 0
 * also when there was no room for its polygons; its animation has moved on
 * all the same. */
int ModelService_Draw(int owner, int handle, const ModelPose *pose, ModelBounds *drawn);
/* What it would cover, nothing drawn and the animation where it was. 0 when
 * it covers nothing, too. */
int ModelService_Bounds(int owner, int handle, const ModelPose *pose, ModelBounds *out);
/* For a model drawn or measured more than once before it has moved on: before
 * the second time. The game's own drawing takes a model's parts a step along
 * each time, so without this a second one is not quite the first. Also after
 * a Play or a Seek, when it was drawn, measured or asked for its body earlier
 * in the same pass. 3D Monsters does not call this: its sizes were always
 * measured without. */
int ModelService_Settle(int owner, int handle);

/* Where its body is, standing at the origin at size 1 turned by `yaw`: the
 * mean of its parts, and the lowest one, as they were last drawn or measured
 * (a Seek or Play shows here only after that). */
typedef struct {
    int x, y, z;
    int feet;
    int parts;
} ModelBody;
int ModelService_Body(int owner, int handle, int yaw, ModelBody *out);
/* Where each part is with the model at `pose`, likewise; how many were
 * written. */
typedef struct {
    int x, y, z;
} ModelPlace;
int ModelService_Parts(int owner, int handle, const ModelPose *pose, ModelPlace *out, int most);

/* Where a point is on the screen; `depth` as ModelBounds.nearest. */
int ModelService_Project(int owner, int view, int x, int y, int z, int *sx, int *sy, int *depth);

/* A picture over a rectangle of the screen, in `depth` of `table`. Of two at
 * one depth the later is behind. */
typedef struct {
    int left, top, right, bottom;
    uint32_t tint;
    int blend, fade, table, depth;
} ModelQuad;
int ModelService_DrawPicture(int owner, int handle, const ModelQuad *quad);

/* --- a mod's own big model or scene (notes/gpu-scenes.md) ----------------
 * One .glb file, as Blender exports it, of up to 200,000 triangles, drawn by
 * the GPU with a depth for every pixel. It costs the game a few words a frame.
 *
 * It is in the OpenGL picture only, at Internal 2x and up, with Video > 3D
 * models on the GPU on. Nothing of the game can tell: VRAM, a save state and a
 * replay are the same as without it, and where it is not shown the player sees
 * the game's own field.
 *
 * A scene is an owner's as a model is, but there is nothing of the game in it:
 * a loaded state leaves it (ModelService_Forget, too). */
#define MODEL_SERVICE_SCENES 16      /* handles 81 to 96 */
#define MODEL_SERVICE_SCENES_EACH 8

/* `size` bytes of a .glb file, which the caller keeps. Its handle, and in
 * `why` what of the file is left out ("" nothing); or 0 and why it cannot be
 * had, which begins with "no room" when giving another back would help. It takes the time that reading its images does: some to a hundred
 * milliseconds. ModelService_Free gives it back. */
int ModelService_LoadScene(int owner, const void *bytes, uint32_t size, char *why, int why_size);
/* 1 when the picture draws scenes as it is now, or 0 and why not (it may be
 * NULL). For what is shown, never for the rules: another player's differs. */
int ModelService_SceneShown(char *why, int why_size);

typedef struct {
    int view;       /* MODEL_VIEW_* */
    int x, y, z, yaw, scale, height; /* as ModelPose's; at MODEL_ONE a metre of the file is 100 units */
    uint32_t tint;  /* 0xRRGGBB, 0x808080 as it is */
    int fade;       /* 0 whole to 255 gone */
    int over;       /* 0: in the place of the duel's field, and drawn only while that is; 1: the game's stays under it */
    int behind;     /* 1: a backdrop, which hides nothing: all of the game's and every other scene lie over it; 0: what is farther than a part of it is hidden by that */
    int light;      /* 1: light from above; 0: the colours as they are in the file */
    int sky, horizon; /* what is behind it, above and at the horizon, 0xRRGGBB; -1: what the game has there. Not with a table or depth of its own */
    int edge;       /* how much of its reach from its middle fades into the horizon, percent; -1: a quarter if it is wide and flat, else 0 */
    int table, depth; /* the entry of a table it is drawn at, or MODEL_OWN_DEPTH: before all of the 3D scene, or in front of it for MODEL_VIEW_SCREEN */
    int spare[4];   /* 0 */
} ScenePose;
/* In the field's place, at its middle, lit. */
void ModelService_ScenePose(ScenePose *pose);
/* Once in a frame callback, as ModelService_Draw. 1 also when the picture does
 * not show scenes (above); 0: there is no such field or camera now, or eight
 * were drawn in this frame. */
int ModelService_DrawScene(int owner, int handle, const ScenePose *pose);

/* --- an attack's effects -------------------------------------------------
 * The beams and flashes of a model's own attack, played by its control module
 * around it as it is drawn from now on, aimed at the model `target`, or with
 * 0 at x, z of the field. One model at a time, of all owners: 0 when another
 * has them, or this one has none, or a 3D battle of the game's own is on. Start it, then play MODEL_ROW_ATTACK. They
 * end by themselves (ModelEffect.on 0) when the game loads its own modules
 * where theirs is, as a 3D battle does. Ended before they are over, the field
 * has its light back as it was; so it has when a state saved in the middle of
 * them is loaded. Started again in the middle of the attack, they wait for the
 * next MODEL_ROW_ATTACK played, and start from the beginning. */
int ModelService_Effect(int owner, int handle, int target, int x, int z);
typedef struct {
    int on;      /* this model has the effects */
    int started; /* they are going */
    int hit;     /* the blow has landed */
    int done;    /* they are over */
    int frames;  /* drawn since they started */
} ModelEffect;
int ModelService_EffectState(int owner, int handle, ModelEffect *out);
void ModelService_EffectEnd(int owner);

/* The port's: what a save state keeps of the service itself. */
struct MemoriesState;
void ModelService_State(struct MemoriesState *state);

#endif
