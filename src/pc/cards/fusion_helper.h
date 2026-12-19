#ifndef MEMORIES_PC_FUSION_HELPER_H
#define MEMORIES_PC_FUSION_HELPER_H
#include "pc/platform/menu.h"
#include "fusion.h"
/* View > Fusion helper (SET_FUSION_HELPER): the best fusion in the human
 * player's hand, and what the cards picked so far make. */
void FusionHelper_Viewport(int x, int y, int w, int h);
/* Where the picture is in the window, as the platform last set it (also
 * View > Duel rank's, rank_meter.h, and View > Free Duel progress's,
 * free_duel_progress.h). */
void FusionHelper_GetViewport(int *x, int *y, int *w, int *h);
unsigned FusionHelper_Signature(void);
void FusionHelper_Draw(MenuCanvas *, int *x, int *y, int *w, int *h);
/* One step of a fusion chain by the duel's rules (Fusion_Step): 1 when the two cards fuse or one equips the other, with
 * what they make in *out; 0 otherwise, *out the card that stays. For a code mod, which cannot hand the planner rules of
 * its own: the planner's card callback returns a structure, which a mod's compiler returns differently on Windows. */
int FusionHelper_Step(const FusionCard *first, const FusionCard *second, FusionCard *out);
#endif
