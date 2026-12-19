#ifndef MEMORIES_PC_DUEL_VIEW_H
#define MEMORIES_PC_DUEL_VIEW_H
/* The duel's seams: what the game calls where a mod can take over how a duel is shown (duel_seams.c, where each one's
 * answer is explained). With no mod hooking them the duel is the game's own. */
#include "types.h"
#include "psyq/libgte.h"
#include "psyq/libgpu.h"
#include "psyq/libgs.h"
#include "fusion_anim.h"

struct DisplayObject;

void DuelView_Tick(void);
int DuelView_Busy(void);
void DuelView_DrawEntities(GsOT *table);
int DuelView_FogShift(void);
int DuelView_FieldCard(const void *record, const MATRIX *lm, const POLY_GT4 *quad, GsOT *table, unsigned pri);
int DuelView_ShadowFade(const void *record);
int DuelView_FlatCard(struct DisplayObject *object, int ot, int x, int y, void (*stock)(struct DisplayObject *, int, int, int));
int DuelCard_PositionTurn(struct DisplayObject *object);
void DuelView_BattleMove(void *object);
void AttackAnim_Begin(int attacker, int target);
int AttackAnim_Active(void);
int AttackAnim_Impact(void);
int AttackAnim_Keep(int index);
void AttackAnim_ReleaseKept(void);
int AttackAnim_Survivor(int index);
int AttackAnim_Returning(void);
int AttackAnim_TrayStays(void);
int AttackAnim_FadeStep(int step);
int AttackAnim_SkipReplay(void);
int AttackAnim_ViewFrames(int frames);
void AttackAnim_HideGhosts(void);
void AttackAnim_DamageBegin(int who, int amount);
int AttackAnim_Numbering(void);
void AttackAnim_BurnBegin(int who);
void AttackAnim_BurnDue(int who);
int AttackAnim_Burning(void);
int AttackAnim_EffectPos(int who, int *x, int *y);
int AttackAnim_Effect2Scale(void);
int AttackAnim_ForceDirectStep(void);
int AttackAnim_TestDamage(int damage);
int AttackAnim_LifeCounts(int side);
void AttackAnim_SetLifeHud(int side, int x, int y, int placed);
void CardInfo_Announce(int id, int side, int record);
int CardUse_Custom(void);
int CardUse_Active(void);
void CardUse_Begin(int index);
int CardUse_Held(void);
void CardUse_HideVanilla(void);
void CardUse_Pending(const void *object);
int CardUse_FieldArm(int index);
int CardUse_OnField(void);
void CardUse_FieldBegin(int index);
int CardUse_FieldHeld(int ticks_since_effect);
void CardUse_FieldGone(void);
void CardUse_FieldEnd(void);
int CardUse_BumpToZone(struct DisplayObject *object);
void CardUse_FieldLiftBegin(int index, unsigned flags);
void CardUse_BeginTrap(int index);
int CardUse_TrapHeld(void);
int CardUse_TrapRemoved(int x, int y, int z);
void CardUse_TrapDone(void);
int CardUse_KeepsCamera(void);
void DuelView_EffectLog(int id);
int CardUse_EffectBurn(int index);
int CardUse_BoardBurn(int index);
int CardUse_KeepObject(const void *record);
void CardUse_GhostShow(void);
void CardUse_GhostHide(void);
void CardUse_HoleShow(void);
void CardUse_HoleHide(void);
int CardUse_HoleStays(void);
void CardUse_HoleDone(void);
int CardUse_HoleOver(void);
int DuelRules_MagicOnField(void);
int DuelRules_TrapSetOnly(void);

/* Not a seam: 1 when no mod's code changes which cards fuse or equip. */
int DuelView_FusionPlanTrusted(void);
#endif
