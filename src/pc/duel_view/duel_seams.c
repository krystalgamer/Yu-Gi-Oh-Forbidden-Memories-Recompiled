/* The places where the duel's presentation, and two of its rules, can be taken over by a mod. Each function here is
 * called by the game where it would draw or decide something, and on its own gives the answer that leaves the game as it
 * is: a mod replaces the ones it wants with host->hook (host->symbol finds them by name). What each one is for, and who
 * owns a group, is in notes/modding.md ("The duel's seams"). */
#include "duel_view.h"
#include "pc/cards/rules.h"
#include "pc/mods/events.h"
#include "pc/mods/hooks.h"
#include "pc/mods/mods.h"
#include "game/duel_scene.h"

/* Port code is not built with the entry a hook needs (the game's own is, tools/pc/build_game32.py). */
#if defined(__aarch64__)
#define SEAM __attribute__((patchable_function_entry(4, 3), noinline))
#else
#define SEAM __attribute__((patchable_function_entry(8, 6), noinline))
#endif


/* --- The duel's step and drawing. */

SEAM void DuelView_Tick(void) { }

SEAM int DuelView_Busy(void) { return 0; }

SEAM void DuelView_DrawEntities(GsOT *table) { (void)table; }

SEAM int DuelView_FogShift(void) { return 0; }


/* --- The cards on the board and the flat ones. */

SEAM int DuelView_FieldCard(const void *record, const MATRIX *lm, const POLY_GT4 *quad, GsOT *table, unsigned pri) { (void)record; (void)lm; (void)quad; (void)table; (void)pri; return 0; }

SEAM int DuelView_ShadowFade(const void *record) { (void)record; return 256; }

SEAM int DuelView_FlatCard(struct DisplayObject *object, int ot, int x, int y, void (*stock)(struct DisplayObject *, int, int, int)) { (void)object; (void)ot; (void)x; (void)y; (void)stock; return 0; }

SEAM int DuelCard_PositionTurn(struct DisplayObject *object) { (void)object; return 0; }


/* --- A battle (duel_scene_battle.c and what it uses). */

SEAM void DuelView_BattleMove(void *object) { (void)object; }

SEAM void AttackAnim_Begin(int attacker, int target) { (void)attacker; (void)target; }

SEAM int AttackAnim_Active(void) { return 0; }

SEAM int AttackAnim_Impact(void) { return 1; }

SEAM int AttackAnim_Keep(int index) { (void)index; return 0; }

SEAM void AttackAnim_ReleaseKept(void) { }

SEAM int AttackAnim_Survivor(int index) { (void)index; return 0; }

SEAM int AttackAnim_Returning(void) { return 0; }

SEAM int AttackAnim_TrayStays(void) { return 0; }

SEAM int AttackAnim_FadeStep(int step) { (void)step; return step; }

SEAM int AttackAnim_SkipReplay(void) { return 0; }

SEAM int AttackAnim_ViewFrames(int frames) { (void)frames; return frames; }

SEAM void AttackAnim_HideGhosts(void) { }

SEAM void AttackAnim_DamageBegin(int who, int amount) { (void)who; (void)amount; }

SEAM int AttackAnim_Numbering(void) { return 0; }

SEAM void AttackAnim_BurnBegin(int who) { (void)who; }

SEAM void AttackAnim_BurnDue(int who) { (void)who; }

SEAM int AttackAnim_Burning(void) { return 0; }

SEAM int AttackAnim_EffectPos(int who, int *x, int *y) { (void)who; (void)x; (void)y; return 0; }

SEAM int AttackAnim_Effect2Scale(void) { return 4096; }

SEAM int AttackAnim_ForceDirectStep(void) { return 0; }

SEAM int AttackAnim_TestDamage(int damage) { (void)damage; return damage; }

SEAM int AttackAnim_LifeCounts(int side) { (void)side; return 1; }

SEAM void AttackAnim_SetLifeHud(int side, int x, int y, int placed) { (void)side; (void)x; (void)y; (void)placed; }


/* --- A magic or trap card being used. */

SEAM void CardInfo_Announce(int id, int side, int record) { (void)id; (void)side; (void)record; }

SEAM int CardUse_Custom(void) { return 0; }

SEAM int CardUse_Active(void) { return 0; }

SEAM void CardUse_Begin(int index) { (void)index; }

SEAM int CardUse_Held(void) { return 1; }

SEAM void CardUse_HideVanilla(void) { }

SEAM void CardUse_Pending(const void *object) { (void)object; }

SEAM int CardUse_FieldArm(int index) { (void)index; return 0; }

SEAM int CardUse_OnField(void) { return 0; }

SEAM void CardUse_FieldBegin(int index) { (void)index; }

SEAM int CardUse_FieldHeld(int ticks_since_effect) { (void)ticks_since_effect; return 1; }

SEAM void CardUse_FieldGone(void) { }

SEAM void CardUse_FieldEnd(void) { }

SEAM int CardUse_BumpToZone(struct DisplayObject *object) { (void)object; return 0; }

SEAM void CardUse_FieldLiftBegin(int index, unsigned flags) { (void)index; (void)flags; }

SEAM void CardUse_BeginTrap(int index) { (void)index; }

SEAM int CardUse_TrapHeld(void) { return 1; }

SEAM int CardUse_TrapRemoved(int x, int y, int z) { (void)x; (void)y; (void)z; return 0; }

SEAM void CardUse_TrapDone(void) { }

SEAM int CardUse_KeepsCamera(void) { return 0; }


/* --- Cards destroyed by an effect, and Dark Hole. */

SEAM void DuelView_EffectLog(int id) { (void)id; }

SEAM int CardUse_EffectBurn(int index) { (void)index; return 0; }

SEAM int CardUse_BoardBurn(int index) { (void)index; return 0; }

SEAM int CardUse_KeepObject(const void *record) { (void)record; return 0; }

SEAM void CardUse_GhostShow(void) { }

SEAM void CardUse_GhostHide(void) { }

SEAM void CardUse_HoleShow(void) { }

SEAM void CardUse_HoleHide(void) { }

SEAM int CardUse_HoleStays(void) { return 0; }

SEAM void CardUse_HoleDone(void) { }

SEAM int CardUse_HoleOver(void) { return 0; }


/* --- The fusion chain (duel_scene_card_placement.c). */

SEAM int FusionAnim_Fast(void) { return 0; }

SEAM int FusionAnim_Quiet(void) { return 0; }

SEAM int FusionAnim_StageX(void) { return 64; }

SEAM int FusionAnim_StageY(void) { return 82; }

SEAM void FusionAnim_StatsFrom(int value) { (void)value; }

SEAM void FusionAnim_StatsTo(int value) { (void)value; }

SEAM int FusionAnim_Effect(void) { return 0; }


/* --- Rules a mod may change. */

SEAM int DuelRules_MagicOnField(void) { return 0; }

SEAM int DuelRules_TrapSetOnly(void) { return 0; }


/* --- What a mod that shows a fusion before it happens needs to know, which only the game can see: */
int DuelView_FusionPlanTrusted(void)
{
    /* Only code that can change WHICH cards fuse or equip counts: a mod's code in that question, or an event it answers. Hooks on the
     * placement step or on the stats change how it looks or what is shown, not what the chain does. */
    return !(Mods_HasSubscribers(MEMORIES_EVENT_FUSION) || Mods_HasSubscribers(MEMORIES_EVENT_EQUIP) ||
             Hooks_IsHooked((const void *)Duel_CheckFusion) || Hooks_IsHooked((const void *)Duel_CheckEquip) ||
             Hooks_IsHooked((const void *)CardRules_Fusion) || Hooks_IsHooked((const void *)CardRules_Equip));
}
