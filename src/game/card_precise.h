#ifndef MEMORIES_GAME_CARD_PRECISE_H
#define MEMORIES_GAME_CARD_PRECISE_H
#ifdef MEMORIES_PC
/* The big card (CardPreview_CreateResourceObjects, drawn by CardPreview_DrawDetailPanel and its frame plate's
 * DisplayObject_RenderSpriteSheet) scaled: the console rounds every corner
 * the GTE projects to a whole pixel, so a mod's small card, 0.4 say, got
 * digits of uneven height and a name plate of uneven width. A card scaled
 * flat, without a turn about x or y, has one depth for all of it: its pieces
 * go to the picture as the single quad each is, where they are exactly
 * (pgxp.h, Pgxp_CardBegin). A card at full size, a turning one, the software
 * picture and 1x are drawn as retail does. The scope ends in the caller's
 * wrapper (Pgxp_CardEnd).
 *
 * `proj` is the ProjectionOut DisplayObject_ProjectRotationFacing just filled: its divisions is how many
 * times DisplayObject_SubmitPacket divides a piece into sub-quads, whose own
 * corners round again. */
#include "display_object.h"
#include "display_object_system.h"
#include "card_preview.h"
#include "duel_scene.h"
#include "pc/compat/pgxp.h"

/* The card's frame plate: what CardPreview_CreateResourceObjects sets CardPreview_UpdateVariant
 * as the callback of (the card object itself is CardPreview_DrawDetailPanel's). */
static inline int CardPrecise_IsFrame(const DisplayObject *object)
{
    return object->back_face_handler.word == (u32)CardPreview_UpdateVariant;
}

static inline int CardPrecise_Begin(const DisplayObject *card, struct ProjectionOut *proj)
{
    if (!Pgxp_CardAllowed) return 0;
    /* A card the game itself animates in an effect (the ritual's grows from nothing) keeps the console's divided
     * polygons: the software GPU rasters them too, and VRAM must not depend on the setting or the scale. */
    if (gDuel_wCardEffectFlags) return 0;
    if (card->field_20.b.rotation_x || card->field_20.b.rotation_y) return 0;
    if (card->field_44.scale.x == 0x1000 && card->field_44.scale.y == 0x1000) return 0;
    Pgxp_CardBegin();
    proj->divisions = 0;
    return 1;
}
#endif
#endif
