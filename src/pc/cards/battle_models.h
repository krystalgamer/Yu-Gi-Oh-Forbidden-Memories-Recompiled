#ifndef MEMORIES_PC_CARDS_BATTLE_MODELS_H
#define MEMORIES_PC_CARDS_BATTLE_MODELS_H
/* A mod's model bigger than a MODEL.MRG record (notes/modding.md, "Bigger
 * models") in the battle. Its model data is parsed in an arena of its slot's
 * past guest RAM (Mods_ModelArena), and the slot draws into a room of its own,
 * MODEL_PACKETS_ROOM bytes a slot (pc/models/model_check.h), instead of the
 * frame's shared packet buffer. The two are the first bytes of the mods' packet
 * area (pc/memory.h), which GPU packets' 24-bit links reach, set aside as the
 * first such model is added at startup (mods.c, map_arenas): a model that
 * would not fit is refused there, the same one everywhere. Every hook
 * is a no-op for any other model: a slot is taken for one by its data's
 * place (field_DE0 in an arena), never by its index, as 3D Monsters sorts
 * its own models in slot 0's place.
 *
 * BattleModels_Check: whether the bigger model in slot `slot`'s arena fits,
 * parsed once in the third arena first: its parts, its packets in its room, its
 * work area in the arena. Model_LoadMonsterMerge loads the base otherwise.
 * BattleModels_Parsed: Model_InitSlot's counts, which the slot keeps as u16.
 * BattleModels_Windows: so many of the polygons counted have a texture window, whose words that count leaves out.
 * BattleModels_TooManyParts: GsLinkAnim would pass MODEL_SLOT_PART_COUNT.
 * BattleModels_Page: tent_Model_RebaseTexturedPrimitives relocates a polygon's page word, as the
 * model authored it; the check refuses a page that is neither the record's
 * nor one of the model's own texture pages (Mods_ModelPages), which its slot
 * then samples from a texture bank of its own.
 * BattleModels_Image: Model_ProcessType2Unit uploads a picture or palette a
 * model carries, relocated: whether it is inside slot `slot`'s VRAM block
 * (the rest is not uploaded, and the check refuses the model).
 * BattleModels_BeginFrame: Graphics_BeginFrame set the frame's work base;
 * the slots' rooms start over too.
 * BattleModels_RoomFrom: where in the two rooms the frame's first packet is, for a save state.
 * BattleModels_BeginSort / EndSort: around Model_DrawSlot; 0 for a slot of
 * another model, -1 for one whose packets would not fit (it is not drawn).
 * With a mod's model in either slot, one of a record's size goes to the mods'
 * packet area (pc/memory.h) in a frame whose shared buffer might not hold both
 * and what comes after them: a mod's may have many more polygons than any of
 * the disc's, and nothing else looks.
 * BattleModels_Deep: around the drawing between those, with a mod's model in
 * either slot. The game sorts these slots with a step of one in a table of
 * 4096 entries (a model lent to the slot has a table of its own), where the disc's models never reach, and what is further off
 * would be written past it. It gets a table of all the 16384 depths there are
 * for that long, and what is behind the game's last entry goes into that one.
 * A model with a skin (pc/models/skins.h) becomes one run of packets between the
 * skin's markers there, at the entry in the middle of it.
 * BattleModels_Insufficient: Model_HasInsufficientBufferSpace for such a
 * slot, or -1 for another. BattleModels_State: the arenas in a save state.
 * BattleModels_Watch: after Model_UpdateAnimatedBattle's step. A fight with a
 * mod's model that has been in one phase for about a minute, more by the time
 * of its longest row (two VBlanks a frame of it), goes on to the fade-out that ends every fight, as when
 * the player presses Circle in it. The phases wait for rows and for the
 * attack's code to say that they are over, which those of a model may never
 * do; the duel worked the blow out before. BattleModels_FightState: that count,
 * and what is known of the slots' polygons. */
#include "types.h"

struct MemoriesState;
int BattleModels_Check(int slot);
void BattleModels_Parsed(const void *hmd, int packet_bytes, int normals);
/* The packet bytes of all the polygons of the model parsed last, any model. */
int BattleModels_LastCount(void);
void BattleModels_Windows(int polygons);
void BattleModels_TooManyParts(void);
void BattleModels_Page(unsigned authored);
int BattleModels_Image(int clut, int slot, int x, int y, int w, int h);
void BattleModels_BeginFrame(void);
u32 BattleModels_RoomFrom(void);
/* Whether Model_DrawSlot is at a monster's slot (0 or 1, the model service's borrowed one too) and not at the
 * field's: Fields_UnmirrorQuadUV is for the field's own quads. */
int BattleModels_SortingMonster(void);
int BattleModels_BeginSort(int index, s32 *saved);
void BattleModels_EndSort(int begun, s32 saved);
void BattleModels_Deep(int index, int begin);
/* What the picture needs to know of the body in slot `index`, just drawn, to show its skin (pc/models/skins.h); and where in
 * the models of the mods it is, or -1 when it has none. */
struct SkinBody;
int BattleModels_Skin(int index);
void BattleModels_SkinBody(int index, struct SkinBody *body);
int BattleModels_Insufficient(int index, int type);
void BattleModels_State(struct MemoriesState *state);
void BattleModels_Watch(void);
int BattleModels_ModsFight(void); /* a mod's model is in a slot, and active */
void BattleModels_FightState(struct MemoriesState *state);

#endif
