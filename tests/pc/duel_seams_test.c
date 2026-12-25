/* The seams' defaults (src/pc/duel_view/duel_seams.c): with no mod hooking one, the game gets the answer that leaves it
 * as it was. A seam whose default changes is to be changed here and in notes/modding.md. */
#include <assert.h>
#include <stddef.h>
#include "pc/cards/rules.h"
#include "pc/duel_view/duel_view.h"
#include "pc/mods/hooks.h"
#include "pc/mods/mods.h"
#include "game/duel_scene.h"

int Mods_HasSubscribers(int type) { (void)type; return 0; }
int Hooks_IsHooked(const void *function) { (void)function; return 0; }
s32 Duel_CheckFusion(s32 a, s32 b) { (void)a; (void)b; return 0; }
s32 Duel_CheckEquip(s32 a, s32 b) { (void)a; (void)b; return 0; }
int CardRules_Fusion(int a, int b) { (void)a; (void)b; return 0; }
int CardRules_Equip(int a, int b) { (void)a; (void)b; return 0; }

int main(void)
{
    DuelView_Tick();
    assert(DuelView_Busy() == 0);
    DuelView_DrawEntities(NULL);
    assert(DuelView_FogShift() == 0);
    assert(DuelView_FieldCard(NULL, NULL, NULL, NULL, 7) == 0);
    assert(DuelView_ShadowFade(NULL) == 256);
    assert(DuelView_FlatCard(NULL, 7, 7, 7, NULL) == 0);
    assert(DuelCard_PositionTurn(NULL) == 0);
    DuelView_BattleMove(NULL);
    AttackAnim_Begin(7, 7);
    assert(AttackAnim_Active() == 0);
    assert(AttackAnim_Impact() == 1);
    assert(AttackAnim_Keep(7) == 0);
    AttackAnim_ReleaseKept();
    assert(AttackAnim_Survivor(7) == 0);
    assert(AttackAnim_Returning() == 0);
    assert(AttackAnim_TrayStays() == 0);
    assert(AttackAnim_FadeStep(7) == 7);
    assert(AttackAnim_SkipReplay() == 0);
    assert(AttackAnim_ViewFrames(7) == 7);
    AttackAnim_HideGhosts();
    AttackAnim_DamageBegin(7, 7);
    assert(AttackAnim_Numbering() == 0);
    AttackAnim_BurnBegin(7);
    AttackAnim_BurnDue(7);
    assert(AttackAnim_Burning() == 0);
    assert(AttackAnim_EffectPos(7, NULL, NULL) == 0);
    assert(AttackAnim_Effect2Scale() == 4096);
    assert(AttackAnim_ForceDirectStep() == 0);
    assert(AttackAnim_TestDamage(7) == 7);
    assert(AttackAnim_LifeCounts(7) == 1);
    AttackAnim_SetLifeHud(7, 7, 7, 7);
    CardInfo_Announce(7, 7, 7);
    assert(CardUse_Custom() == 0);
    assert(CardUse_Active() == 0);
    CardUse_Begin(7);
    assert(CardUse_Held() == 1);
    CardUse_HideVanilla();
    CardUse_Pending(NULL);
    assert(CardUse_FieldArm(7) == 0);
    assert(CardUse_OnField() == 0);
    CardUse_FieldBegin(7);
    assert(CardUse_FieldHeld(7) == 1);
    CardUse_FieldGone();
    CardUse_FieldEnd();
    assert(CardUse_BumpToZone(NULL) == 0);
    CardUse_FieldLiftBegin(7, 7);
    CardUse_BeginTrap(7);
    assert(CardUse_TrapHeld() == 1);
    assert(CardUse_TrapRemoved(7, 7, 7) == 0);
    CardUse_TrapDone();
    assert(CardUse_KeepsCamera() == 0);
    DuelView_EffectLog(7);
    assert(CardUse_EffectBurn(7) == 0);
    assert(CardUse_BoardBurn(7) == 0);
    assert(CardUse_KeepObject(NULL) == 0);
    CardUse_GhostShow();
    CardUse_GhostHide();
    CardUse_HoleShow();
    CardUse_HoleHide();
    assert(CardUse_HoleStays() == 0);
    CardUse_HoleDone();
    assert(CardUse_HoleOver() == 0);
    assert(FusionAnim_Fast() == 0);
    assert(FusionAnim_Quiet() == 0);
    assert(FusionAnim_StageX() == 64);
    assert(FusionAnim_StageY() == 82);
    FusionAnim_StatsFrom(7);
    FusionAnim_StatsTo(7);
    assert(FusionAnim_Effect() == 0);
    assert(DuelRules_MagicOnField() == 0);
    assert(DuelRules_TrapSetOnly() == 0);
    assert(DuelView_FusionPlanTrusted() == 1);
    return 0;
}
