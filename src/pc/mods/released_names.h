/* Declarations released SDKs gave code mods for names the game still lends
 * by those names but upstream's decomp no longer declares (#520), with the
 * types they had. New mods use upstream's names: D_800E9D98 is
 * gGraphics_apOrderingTables[2] (ordering_tables.h), D_801A8008 the
 * password table, SortedEntry_Compare the sorted list's comparison; the
 * rest are aliases (config/pc/released_exports.txt) of
 * gModel_SubdividedEffectConfig, gModel_DiscEffectConfig, gModel_BurstImages
 * and gModel_BurstRingPalette (model_effect_handlers.c),
 * gMemCard_bTransferRetriesRemaining and gDuelEffect_aEntries. */
#ifndef MEMORIES_PC_MODS_RELEASED_NAMES_H
#define MEMORIES_PC_MODS_RELEASED_NAMES_H

#include "types.h"
#include "psyq/libgs.h"
#include "game/duel_effect_states.h"
#include "game/model_effect_handlers.h"

extern GsOT *G32 D_800E9D98;
extern s32 D_801A8008[];
int SortedEntry_Compare(const u32 *left, const u32 *right);

extern u32 D_800915E8[];
extern ModelDiscEffectConfig D_80091604;
extern u16 D_80091610[];
extern u32 D_800916D4[];
extern u8 D_8009B436;
/* The entries are wherever the language's table is (pc/text/entry_layout.h):
 * the name reads them through gDuelEffect_aEntries, as it did. */
extern DuelEffectEntry D_800EB288[DUEL_EFFECT_ENTRY_COUNT];
#define D_800EB288 gDuelEffect_aEntries

#endif
