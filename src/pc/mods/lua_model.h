#ifndef MEMORIES_PC_MODS_LUA_MODEL_H
#define MEMORIES_PC_MODS_LUA_MODEL_H
/* yfm.model (notes/modding.md, "3D models"): a script draws with the port's model service (pc/models/model_service.h).
 *
 * A script holds numbers of its own, 1 to 12 for its models, 33 to 56 for its pictures, never the service's: another
 * mod's models change none of them, and after a save state the same number is the same model, whatever the service gave it.
 * A .glb file's number comes of its name, so it is the same one for ever.
 *
 * The game's side of it is src/pc/models/lua_models.c; this one links in tests that have no game. */
#include "lua_runtime.h"
#include "pc/models/model_service.h"
#include "pc/third_party/lua/lauxlib.h"

/* The service's calls of the same names, and what the game's side adds to them. */
typedef struct MemoriesLuaModels {
    int (*find)(int card); /* the model of a card, 0 for none */
    int (*of_mod)(int place); /* the model at a place of Mods_ModelNamed or Mods_ModelFile */
    int (*load)(int owner, int model, int star);
    int (*picture)(int owner, const uint8_t *texels, const uint16_t *colors, int w, int h);
    int (*card_picture)(int owner, int card, int *w, int *h);
    int (*free)(int owner, int handle);
    void (*free_owner)(int owner);
    int (*save)(int owner, int handle, ModelSaved *out);
    int (*restore)(int owner, const ModelSaved *from); /* takes no time of the game */
    int (*play)(int owner, int handle, int row, int percent, int once);
    int (*seek)(int owner, int handle, int row, int frame);
    int (*speed)(int owner, int handle, int percent);
    int (*row_frames)(int owner, int handle, int row);
    int (*animation)(int owner, int handle, ModelAnimation *out);
    int (*sounds)(int owner, int handle, ModelSound *out, int most);
    int (*read_record)(int owner, int handle, int first, int sectors, void *out);
    int (*begin)(int owner, int view, int restore);
    void (*end)(int owner);
    int (*draw)(int owner, int handle, const ModelPose *pose, ModelBounds *drawn);
    int (*bounds)(int owner, int handle, const ModelPose *pose, ModelBounds *out);
    int (*settle)(int owner, int handle);
    int (*body)(int owner, int handle, int yaw, ModelBody *out);
    int (*parts)(int owner, int handle, const ModelPose *pose, ModelPlace *out, int most);
    int (*project)(int owner, int view, int x, int y, int z, int *sx, int *sy, int *depth);
    int (*draw_picture)(int owner, int handle, const ModelQuad *quad);
    int (*effect)(int owner, int handle, int target, int x, int z);
    int (*effect_state)(int owner, int handle, ModelEffect *out);
    void (*effect_end)(int owner);
    int (*lent)(void); /* a mod's model is in the game's slot: someone draws one just now */
    int (*field)(void); /* the duel's field is what the game shows */
    int (*sine)(int angle); /* the game's, of 4096 */
    int (*cosine)(int angle);
    int (*load_scene)(int owner, const void *bytes, uint32_t size, char *why, int why_size); /* a .glb file */
    int (*draw_scene)(int owner, int handle, const ScenePose *pose);
    int (*scene_shown)(char *why, int why_size);
} MemoriesLuaModels;

/* NULL until the cards are there, as MemoriesLuaView_Set; mods.c. */
void MemoriesLuaModels_Set(const MemoriesLuaModels *models);
/* The game's own; src/pc/models/lua_models.c. */
void MemoriesLuaModels_Install(void);

/* Around the script's frame(), the only place it draws in: Enter returns what Leave takes back. The first drawing begins a
 * pass of the service, and Leave ends it, however frame() went. */
MemoriesLua *MemoriesLuaModel_Enter(MemoriesLua *lua);
void MemoriesLuaModel_Leave(MemoriesLua *outer);
/* All that it has goes back, as the script ends. */
void MemoriesLuaModel_Close(MemoriesLua *lua);

/* Save states. Pack writes the script's models after its yfm.state, in at most `room` bytes: how many, or 0 for no room; none
 * are 0 bytes needed and 1 returned. When a state was loaded: Keep for every script (with `kept` the models it has now are what
 * comes back, for a script that has no state), then the service forgets all, then Restore for every script,
 * from `from`, `size` bytes where Pack wrote or NULL, before any script hears of it. */
int MemoriesLuaModel_Pack(MemoriesLua *lua, unsigned char *out, size_t room);
void MemoriesLuaModel_Keep(MemoriesLua *lua);
void MemoriesLuaModel_Restore(MemoriesLua *lua, const unsigned char *from, size_t size);
/* ...once every script has asked for its own places in the service: the models whose places another has by now. */
void MemoriesLuaModel_RestoreRest(MemoriesLua *lua);

extern const luaL_Reg MemoriesLuaModel_Functions[];

#endif
