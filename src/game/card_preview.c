#include "../types.h"
#include "scratchpad.h"

/* The duel card preview, one translation unit from CardPreview_HandleResourceTransfer
 * (US 0x800289BC) through DuelEffect_ClearResourceObjectPointers: the preview
 * resource transfer stage, the detail panel draw callback, the facing variant
 * update, and the request, creation and release of the preview resource
 * objects. */

#include "../psyq/libgte.h"
#include "../psyq/libgpu.h"
#include "file_transfer.h"
#include "duel_scene.h"
#include "card_preview.h"
#ifdef MEMORIES_PC
#define MAIN_MODE_STATE_ACTIVE_AS_SCALAR
#include "main_mode_state.h"
#include "pc/cards/cards.h"
#include "pc/cards/card_layout.h"
#endif
#ifdef MEMORIES_PC
#include "pc/cards/cards.h"
#include "pc/text/hd_text.h"
#include "pc/render/gl_picture.h"
#include "pc/cards/title_font.h"
#endif
#ifdef MEMORIES_PC
#include "../psyq/libgpu.h"
#include "pc/cards/tables.h"
#include "pc/cards/pack_shop.h"
#include "pc/cards/card_layout.h"
#include "pc/cards/card_layout_art.h"
#include "pc/cards/card_foil.h"
#include "card_precise.h"
#include "pc/cards/cards.h"
#include "pc/platform/platform.h"
#include "pc/text/hd_text.h"
#include "pc/cards/attributes.h"
#include "pc/debug/log.h"
#endif
#ifdef MEMORIES_PC
/* Stretches the card's own picture to fill a "card_layout" mod's larger art
 * rect (card_layout.h's CARD_LAYOUT_ART) instead of retail's small
 * 0x66x0x60 quad -- routed through the projected pipeline (case 5) rather
 * than a hand-built bypass, same as CardLayout_DrawFrame below.
 *
 * `src` is PRM at the point retail has it fully set up for the small
 * picture (attribute/tpage/cxcy/uv/extent all already correct) -- this
 * reads its texel footprint and clut/tpage encoding from there, exactly
 * like the default dispatch case builds a POLY_FT4, but keeps that UV span
 * fixed to the original 0x66x0x60 box while x/y/w/h set the quad's own
 * (bigger) on-screen size independently. Confirmed by research: the shared
 * default dispatch ties vertex size and UV span to the same extent value,
 * so enlarging PRM->extent directly would also enlarge the texel read and
 * sample past the art's real texture block.
 *
 * clut/tpage encode exactly like the default case's own POLY_FT4 build
 * (func_80028B08.c already does this for the digits' packet) -- POLY_FT4
 * and POLY_GT4 share the same byte layout for those two fields, standard
 * PSX GPU packet format, so that formula is reused rather than re-derived.
 * Routed through case 5 (the POLY_GT4 sibling of the plaque's case 4)
 * rather than the default case, since the default case is exactly the
 * extent-coupled path this function exists to avoid. */
static void CardLayout_DrawArt(SpritePrim *src, s32 x, s32 y, s32 w, s32 h,
                                GsOT *ot, s32 mode, DisplayObjectPacketOrigin *origin, s32 clip_x, s32 clip_y, s32 clip_w,
                                s32 clip_h)
{
    POLY_GT4 art;
    u32 attr = src->attribute;
    s32 u_left, u_right, v_top, v_bottom;
    s32 x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    s32 projected = ((u32)mode >> 16) == 0xF;
    s32 packet_attr = (projected ? 0x04000000 : 0) | (attr & 0x70000000);
    s32 art_mode = (mode & 0xFFFF) | 0x50000;

    setPolyGT4(&art);
    /* The word after vertex 2's UVs is a bank-sampling polygon's fade
     * (soft_gpu.h's SoftGpu_FadeOf): this packet is a stack local, so
     * without this it is whatever the stack held. */
    art.pad2 = 0;
    art.pad3 = 0;
    setRGB0(&art, (u8)src->rgb.word, (u8)(src->rgb.word >> 8), (u8)(src->rgb.word >> 16));
    setRGB1(&art, (u8)src->rgb.word, (u8)(src->rgb.word >> 8), (u8)(src->rgb.word >> 16));
    setRGB2(&art, (u8)src->rgb.word, (u8)(src->rgb.word >> 8), (u8)(src->rgb.word >> 16));
    setRGB3(&art, (u8)src->rgb.word, (u8)(src->rgb.word >> 8), (u8)(src->rgb.word >> 16));

    art.clut = (src->cxcy.h.cy << 6) | ((src->cxcy.h.cx >> 4) & 0x3F);
    art.tpage = src->tpage | (((attr >> 17) & 0x180) | ((attr >> 23) & 0x60));

    if (attr & 0x800000) {
        art.u1 = art.u3 = src->uv.b.lo;
        art.u0 = art.u2 = src->uv.b.lo + src->extent.wh.w.word - 1;
        art.v0 = art.v1 = src->uv.b.hi;
        art.v2 = art.v3 = src->uv.b.hi + src->extent.wh.h - 1;
    } else {
        art.u0 = art.u2 = src->uv.b.lo;
        art.v0 = art.v1 = src->uv.b.hi;
        if (attr & 0x80) {
            art.u1 = art.u3 = src->uv.b.lo + src->extent.wh.w.word;
            art.v2 = art.v3 = src->uv.b.hi + src->extent.wh.h;
        } else {
            art.u1 = art.u3 = src->uv.b.lo + src->extent.wh.w.word - 1;
            art.v2 = art.v3 = src->uv.b.hi + src->extent.wh.h - 1;
        }
    }

    /* A picture bigger than the card (a full art card's: its rectangle runs past the card's edges) is
     * cut at the card's box (clip_w/clip_h 0: not cut): the rectangle shrinks to what is inside and the
     * texture's corners move in the same proportion. A picture inside the box is drawn as ever. */
    if (clip_w > 0 && clip_h > 0 && w > 0 && h > 0 &&
        (x0 < clip_x || y0 < clip_y || x1 > clip_x + clip_w || y1 > clip_y + clip_h)) {
        s32 nx0 = x0 < clip_x ? clip_x : x0, ny0 = y0 < clip_y ? clip_y : y0;
        s32 nx1 = x1 > clip_x + clip_w ? clip_x + clip_w : x1, ny1 = y1 > clip_y + clip_h ? clip_y + clip_h : y1;

        if (nx1 <= nx0 || ny1 <= ny0) return;
        u_left = art.u0;
        u_right = art.u1;
        v_top = art.v0;
        v_bottom = art.v2;
        art.u0 = art.u2 = (u8)(u_left + ((u_right - u_left) * (nx0 - x0) + (u_right >= u_left ? w / 2 : -w / 2)) / w);
        art.u1 = art.u3 = (u8)(u_left + ((u_right - u_left) * (nx1 - x0) + (u_right >= u_left ? w / 2 : -w / 2)) / w);
        art.v0 = art.v1 = (u8)(v_top + ((v_bottom - v_top) * (ny0 - y0) + (v_bottom >= v_top ? h / 2 : -h / 2)) / h);
        art.v2 = art.v3 = (u8)(v_top + ((v_bottom - v_top) * (ny1 - y0) + (v_bottom >= v_top ? h / 2 : -h / 2)) / h);
        x0 = nx0;
        y0 = ny0;
        x1 = nx1;
        y1 = ny1;
    }

    setXY4(&art, (short)x0, (short)y0, (short)x1, (short)y0,
           (short)x0, (short)y1, (short)x1, (short)y1);

    DisplayObject_SubmitPacket((SpritePrim *G32)packet_attr, &art,
                               ot, art_mode, origin);
}

/* A "card_layout" mod's own frame (card_layout.h's CardLayout_Get
 * (CARD_LAYOUT_FRAME) w/h): a mod-owned textured quad (card_layout_art.h)
 * through the same case-5 projected dispatch CardLayout_DrawArt above uses
 * (so it rotates with the card too), or simply not drawn if no mod gives
 * one or the asset isn't available (bank allocation or decode failed) --
 * purely decorative, nothing depends on it being there.
 *
 * A *backdrop*, not a mask: submitted last, like every other element
 * here. This port's OT prepends to its bucket's head, so the most recently
 * submitted primitive at a shared depth ends up walked -- drawn -- first,
 * underneath everything submitted before it, which is why this is
 * submitted after art/digits/stars/attribute: it just needs to sit behind
 * them. CardArt_IndexedImage's own entry-0-transparent handling means a
 * genuine cutout in the mod's own art (for the card picture, say) works
 * exactly the same as painted matching background would -- whatever is
 * drawn after this submission paints over it either way, hole or not. */
/* The quad both CardLayout_DrawFrame and a full-bleed spell card's type-icon
 * badge need: cell_w x cell_h texels from (tpage, u, v) through clut,
 * stretched to w x h at x,y -- no src object to inherit blend bits from
 * (neither has a real card sprite behind it), so attribute is built fresh
 * here rather than through CardLayout_DrawArt's src->attribute, which ORs
 * its own extra tpage/blend bits in from whatever that src was last
 * configured for (wrong, and silently so, for an unrelated tpage like the
 * type-icon sheet's 0xB -- confirmed by research after the badge drew
 * nothing). */
static void CardLayout_DrawCell(s32 x, s32 y, s32 w, s32 h, s32 tpage, s32 u, s32 v, s32 clut,
                                s32 cell_w, s32 cell_h, GsOT *ot, s32 mode, u32 rgb, DisplayObjectPacketOrigin *origin)
{
    POLY_GT4 art;
    s32 projected = ((u32)mode >> 16) == 0xF;
    s32 attribute = projected ? 0x04000000 : 0;
    s32 art_mode = (mode & 0xFFFF) | 0x50000;

    setPolyGT4(&art);
    /* The word after vertex 2's UVs is a bank-sampling polygon's fade
     * (soft_gpu.h's SoftGpu_FadeOf): this packet is a stack local, so
     * without this it is whatever the stack held. */
    art.pad2 = 0;
    art.pad3 = 0;
    /* The card's own color (the object's color word, which is what the art
     * and the stars are drawn with): the whole card fades together at the end
     * of an attack, so this quad has to take it, not a fixed neutral grey. */
    setRGB0(&art, (u8)rgb, (u8)(rgb >> 8), (u8)(rgb >> 16));
    setRGB1(&art, (u8)rgb, (u8)(rgb >> 8), (u8)(rgb >> 16));
    setRGB2(&art, (u8)rgb, (u8)(rgb >> 8), (u8)(rgb >> 16));
    setRGB3(&art, (u8)rgb, (u8)(rgb >> 8), (u8)(rgb >> 16));
    art.clut = (u16)clut;
    art.tpage = (u16)tpage;
    art.u0 = art.u2 = (u8)u;
    art.u1 = art.u3 = (u8)(u + cell_w - 1);
    art.v0 = art.v1 = (u8)v;
    art.v2 = art.v3 = (u8)(v + cell_h - 1);
    setXY4(&art, (short)x, (short)y, (short)(x + w), (short)y,
           (short)x, (short)(y + h), (short)(x + w), (short)(y + h));
    DisplayObject_SubmitPacket((SpritePrim *G32)attribute, &art,
                               ot, art_mode, origin);
}

static int CardLayout_DrawFrame(s32 x, s32 y, s32 w, s32 h, GsOT *ot, s32 mode, u32 rgb, DisplayObjectPacketOrigin *origin)
{
    int col, row, tpage, clut, tile_w, tile_h;

    /* The frame's tiles, abutting: each edge is a whole-pixel share of w/h,
     * so neighbours meet exactly with no gap or overlap. */
    for (row = 0; row < CARD_LAYOUT_FRAME_ROWS; row++) {
        for (col = 0; col < CARD_LAYOUT_FRAME_COLS; col++) {
            s32 x0 = x + w * col / CARD_LAYOUT_FRAME_COLS, x1 = x + w * (col + 1) / CARD_LAYOUT_FRAME_COLS;
            s32 y0 = y + h * row / CARD_LAYOUT_FRAME_ROWS, y1 = y + h * (row + 1) / CARD_LAYOUT_FRAME_ROWS;

            if (!CardLayoutArt_FrameTile(col, row, &tpage, &clut, &tile_w, &tile_h)) return 0;
            CardLayout_DrawCell(x0, y0, x1 - x0, y1 - y0, tpage, 0, 0, clut, tile_w, tile_h, ot, mode, rgb, origin);
        }
    }
    return 1;
}

/* A mod's own digits (card_layout.h's CardLayout_Digits), on a full-bleed
 * frame or on retail's: the visible digits of `buf` (least significant
 * first, a value past 9 is a blank), at the mod's size, centred on (cx, cy)
 * in the card's own units: one to four digits always centred on the box.
 * 0, nothing drawn, when the strip is not there. */
/* buf1/buf2 (CardPreview_DrawDetailPanel's own locals) are each u8[5]: Text_EncodeDecimalDigits
 * never gives this more than five digits, so five resolved cells is always enough. */
#define CARD_LAYOUT_DRAW_DIGITS_MAX 5
static int CardLayout_DrawDigits(s32 base_x, s32 base_y, s32 cx, s32 cy, const u8 *buf, s32 count, s32 dim,
                                 GsOT *ot, s32 mode, u32 rgb, DisplayObjectPacketOrigin *origin)
{
    char path[1024];
    s32 dw, dh, step, tpage, u, v, clut, cw, ch, i, shown = 0, x;
    s32 cell_tpage[CARD_LAYOUT_DRAW_DIGITS_MAX], cell_u[CARD_LAYOUT_DRAW_DIGITS_MAX];
    s32 cell_v[CARD_LAYOUT_DRAW_DIGITS_MAX], cell_clut[CARD_LAYOUT_DRAW_DIGITS_MAX];
    s32 cell_w[CARD_LAYOUT_DRAW_DIGITS_MAX], cell_h[CARD_LAYOUT_DRAW_DIGITS_MAX];

    if (!CardLayout_Digits(path, sizeof(path), &dw, &dh, &step)) return 0;
    if (!CardLayoutArt_DigitCell(0, dim, &tpage, &u, &v, &clut, &cw, &ch)) return 0;
    for (i = 0; i < count; i++) {
        if (buf[i] < 10) shown = i + 1;
    }
    /* Text_EncodeDecimalDigits never blanks the ones place (text_encode_decimal_digits.c),
     * so an actual stat value always has shown >= 1; this is a guard against a future
     * caller that fills `buf` some other way, not a path reachable from ATK/DFD today. */
    if (shown <= 0 || shown > CARD_LAYOUT_DRAW_DIGITS_MAX) return 0;
    if (shown > 4) {   /* a stat past 9999 (a mod's cap): squeezed to the width of four */
        dw = dw * 4 / shown;
        step = step * 4 / shown;
    }
    /* Resolve every digit's cell before drawing any of them, into a local
     * array rather than drawing straight off each resolution: the strip
     * itself is already known good (the probe call above), but a digit
     * failing here too -- not reachable today, every failure path inside
     * CardLayoutArt_DigitCell is state this function already validated for
     * the whole strip, but cheap to guard against a future one that isn't --
     * must not leave a mix of already-drawn custom glyphs and a retail
     * fallback drawn on top of them by the caller. Resolving into an array
     * also means a digit is read back exactly as resolved, not re-resolved
     * (and so implicitly assumed stable) a second time to draw it. */
    for (i = shown - 1; i >= 0; i--) {
        if (!CardLayoutArt_DigitCell(buf[i], dim, &cell_tpage[i], &cell_u[i], &cell_v[i], &cell_clut[i],
                                     &cell_w[i], &cell_h[i])) return 0;
    }
    x = base_x + cx - ((shown - 1) * step + dw) / 2;
    for (i = shown - 1; i >= 0; i--) {
        CardLayout_DrawCell(x, base_y + cy - dh / 2, dw, dh, cell_tpage[i], cell_u[i], cell_v[i], cell_clut[i],
                            cell_w[i], cell_h[i], ot, mode, rgb, origin);
        x += step;
    }
    return 1;
}

/* The style's own level star (card_layout.h's CardLayout_StarImage), `count` of them, the first's left edge
 * at (x, y) and the rest each a step to its left; the row centred on x instead when `centered` (the layout's
 * older convention, as the game's own row is). 1 when drawn, 0 when the style has none: the game's own stars
 * are drawn then. */
static int CardLayout_DrawStars(s32 x, s32 y, s32 count, s32 centered, GsOT *ot, s32 mode, u32 rgb,
                                DisplayObjectPacketOrigin *origin)
{
    char path[1024];
    s32 w, h, step, tpage, u, v, clut, cell_w, cell_h, i;

    if (!CardLayout_StarImage(path, sizeof(path), &w, &h, &step) ||
        !CardLayoutArt_StarCell(&tpage, &u, &v, &clut, &cell_w, &cell_h)) return 0;
    if (centered) x += step * count / 2 - step;
    for (i = 0; i < count; i++) {
        CardLayout_DrawCell(x - i * step, y, w, h, tpage, u, v, clut, cell_w, cell_h, ot, mode, rgb, origin);
    }
    return 1;
}

/* A frame style's static ATK/DFD caption. It is separate from the digit
 * strip so a style can use any art and move either caption independently.
 * 1 when the style's image was drawn; 0 when it has none (or it did not
 * load), so the caller draws retail's own caption, as for a type label. */
static int CardLayout_DrawStatLabel(s32 base_x, s32 base_y, s32 dfd, GsOT *ot, s32 mode, u32 rgb, DisplayObjectPacketOrigin *origin)
{
    char path[1024];
    s32 x, y, w, h, tpage, u, v, clut, cell_w, cell_h;

    if (!CardLayout_StatLabel(dfd, path, sizeof(path), &x, &y, &w, &h) ||
        !CardLayoutArt_StatLabelCell(dfd, &tpage, &u, &v, &clut, &cell_w, &cell_h)) return 0;
    CardLayout_DrawCell(base_x + x, base_y + y, w, h, tpage, u, v, clut, cell_w, cell_h, ot, mode, rgb, origin);
    return 1;
}

/* The "[Trap Card]"-style caption's own replacement image (card_layout.h's
 * CardLayout_TypeLabel), in place of retail's own built-in one for `kind`
 * (CARD_TYPE_MAGIC..CARD_TYPE_EQUIP). 1 when a replacement was drawn.
 * `*visible` is filled in either way: 0 with it still true tells the caller
 * to draw retail's own built-in artwork instead (no replacement image, but
 * not hidden); 0 with it false means draw nothing there at all. */
static int CardLayout_DrawTypeLabel(s32 kind, s32 base_x, s32 base_y, GsOT *ot, s32 mode, u32 rgb,
                                    DisplayObjectPacketOrigin *origin, s32 *visible)
{
    char path[1024];
    s32 x, y, w, h, tpage, u, v, clut, cell_w, cell_h;

    if (!CardLayout_TypeLabel(kind, path, sizeof(path), &x, &y, &w, &h, visible)) return 0;
    if (!CardLayoutArt_TypeLabelCell(kind, &tpage, &u, &v, &clut, &cell_w, &cell_h)) return 0;
    CardLayout_DrawCell(base_x + x, base_y + y, w, h, tpage, u, v, clut, cell_w, cell_h, ot, mode, rgb, origin);
    return 1;
}

/* With HD Text disabled the retail title plate's ink is black, so a title
 * style uses this white indexed mask. HD mode keeps the original primitive
 * instead: gl_picture.c turns that atlas's ink white at high resolution. */
static int CardLayout_DrawTitleMask(const SpritePrim *src, s32 x, s32 y, GsOT *ot, s32 mode, u32 rgb,
                                    DisplayObjectPacketOrigin *origin)
{
    s32 tpage, u, v, clut, w, h;
    if (!CardLayoutArt_TitleCell(src->tpage, src->uv.b.lo, src->uv.b.hi,
                                 src->extent.wh.w.word, src->extent.wh.h,
                                 &tpage, &u, &v, &clut, &w, &h)) return 0;
    CardLayout_DrawCell(x, y, src->extent.wh.w.word, src->extent.wh.h,
                        tpage, u, v, clut, w, h, ot, mode, rgb, origin);
    return 1;
}

/* A card's foil finish (card_foil.h): its gouraud quads, added onto the card. Submitted first among the
 * card's pieces, which are drawn in the opposite order, so that it ends up over them all. */
static void CardLayout_DrawFoil(s32 finish, s32 x, s32 y, s32 w, s32 h, s32 art_x, s32 art_y, s32 art_w, s32 art_h,
                                GsOT *ot, s32 mode, u32 rgb, DisplayObjectPacketOrigin *origin)
{
    /* Not on the stack: a frame past a page needs the compiler's stack probe, which the game's 32-bit build lacks. */
    static CardFoilQuad quads[CARD_FOIL_MAX];
    CardFoilRect card, art;
    s32 projected = ((u32)mode >> 16) == 0xF;
    s32 attribute = (projected ? 0x04000000 : 0) | 0x50000000; /* semi-transparent, added (rate 1) */
    s32 art_mode = (mode & 0xFFFF) | 0x40000;
    s32 count, i;

    card.x = x;
    card.y = y;
    card.w = w;
    card.h = h;
    art.x = art_x;
    art.y = art_y;
    art.w = art_w;
    art.h = art_h;
    count = CardFoil_Quads(finish, &card, &art, Platform_VBlankCount(), (u8)rgb, quads, CARD_FOIL_MAX);
    for (i = 0; i < count; i++) {
        POLY_G4 poly;
        const CardFoilQuad *q = &quads[i];

        setPolyG4(&poly);
        setRGB0(&poly, q->r[0], q->g[0], q->b[0]);
        setRGB1(&poly, q->r[1], q->g[1], q->b[1]);
        setRGB2(&poly, q->r[2], q->g[2], q->b[2]);
        setRGB3(&poly, q->r[3], q->g[3], q->b[3]);
        setXY4(&poly, q->x[0], q->y[0], q->x[1], q->y[1], q->x[2], q->y[2], q->x[3], q->y[3]);
        DisplayObject_SubmitPacket((SpritePrim *G32)attribute, &poly, ot, art_mode, origin);
    }
}

/* `rgb`'s own three channels, each scaled by `r`/`g`/`b` (CardLayoutPart's
 * convention: 0x80 is 1x, so a mod with no "color" of its own leaves `rgb`
 * unchanged) and clamped to a byte -- a filter over whatever the card's own
 * fade tint (win->field_0C) already is, not a replacement for it, the same
 * way the GPU's own vertex-color multiply works. */
#ifdef MEMORIES_PC
/* A piece of the card submitted while the card is projected (turning, or scaled: the mode's 0xF0000) is drawn from the packet, whose colour was set once from the card's own
 * tint (win->rgb), not from the piece's sprite: a layout's tint of a part (a manga style's black title, the colour of its digits and stars) was lost then and the part came out
 * as the picture's own ink (a white title on a turning card, on the mulligan's scaled cards). The piece's colour is put in the packet first. Unprojected pieces take it from the sprite
 * already. Without a layout the two are the same word. */
static void CardSubmit(SpritePrim *prm, POLY_FT4 *packet, GsOT *ot, s32 mode, DisplayObjectPacketOrigin *origin)
{
    if (((u32)mode >> 16) == 0xF) {
        packet->r0 = (u8)prm->rgb.word;
        packet->g0 = (u8)(prm->rgb.word >> 8);
        packet->b0 = (u8)(prm->rgb.word >> 16);
    }
    DisplayObject_SubmitPacket(prm, packet, ot, mode, origin);
}
#define CARD_SUBMIT(prm, packet, ot, mode, origin) CardSubmit(prm, packet, ot, mode, origin)
#else
#define CARD_SUBMIT(prm, packet, ot, mode, origin) DisplayObject_SubmitPacket(prm, packet, ot, mode, origin)
#endif

static u32 CardLayout_Tint(u32 rgb, s32 r, s32 g, s32 b)
{
    s32 tr = (s32)(u8)rgb * r / 0x80;
    s32 tg = (s32)(u8)(rgb >> 8) * g / 0x80;
    s32 tb = (s32)(u8)(rgb >> 16) * b / 0x80;
    if (tr > 0xFF) tr = 0xFF;
    if (tg > 0xFF) tg = 0xFF;
    if (tb > 0xFF) tb = 0xFF;
    return (u32)tr | ((u32)tg << 8) | ((u32)tb << 16);
}
#endif

/* Regional values: the package size and the offset of its last image. The
   European package holds one 0x2A0-byte third image per text language
   (gText_bLanguageIndex, below), so the fourth image moves from 0x2AE0 to 0x3560
   (inline below). The European build (src/game/european/) defines the size. */
#ifndef CARD_PREVIEW_TRANSFER_PHASE_SIZE
#define CARD_PREVIEW_TRANSFER_PHASE_SIZE 0x3800
#endif

void CardPreview_HandleResourceTransfer(FileTransferDescriptor *object, s32 mode)
{
    DuelEffectResourceRecord *e;
    RECT *rect;
    /* Each image is a word view of the transfer buffer taken at its
       assignment; gFile_TransferBufferBase is reloaded after every LoadImage. */
    u32 *image_source;
    s32 x;
#ifdef VERSION_EUROPE
    s32 offset;
#endif

    if (mode == 0) {
        object->phase_size = CARD_PREVIEW_TRANSFER_PHASE_SIZE;
        gFile_dwTransferState &= 0xFFDCFFFF;
        object->alternate_sector_destination = gFile_TransferBufferBase;
        object->sector_destination = gFile_TransferBufferBase;
        object->transfer_mode = 1;
        return;
    }

    e = &gCardPreview_Resources[(s32)object->callback_data];
#ifdef MEMORIES_PC
    /* A card a mod added may have artwork of its own over its base's. */
    Cards_PatchArtRecord(e->card_id, (u8 *G32)gFile_TransferBufferBase);
#endif

    rect = &e->rects[0];
    image_source = (u32 *)gFile_TransferBufferBase;
    e->rects[0].w = 0x33;
    e->rects[0].h = 0x60;
    e->rects[0].x = e->src_x;
    e->rects[0].y = e->src_y;
    LoadImage(rect, image_source);

    rect = &e->rects[1];
    x = e->clut_x;
    image_source = (u32 *)(gFile_TransferBufferBase + 0x2640);
    e->rects[1].w = 0x100;
    e->rects[1].h = 1;
    e->rects[1].x = x;
    e->rects[1].y = e->clut_y;
    LoadImage(rect, image_source);

    rect = &e->rects[2];
#ifdef VERSION_EUROPE
    /* The third image of the current text language. */
    offset = gText_bLanguageIndex * 0x2A0 + 0x2840;
    image_source = (u32 *)(gFile_TransferBufferBase + offset);
    e->rects[2].w = 0x18;
    e->rects[2].h = 0xE;
    e->rects[2].x = e->src_x;
#else
    x = e->src_x;
    image_source = (u32 *)(gFile_TransferBufferBase + 0x2840);
    e->rects[2].w = 0x18;
    e->rects[2].h = 0xE;
    e->rects[2].x = x;
#endif
    e->rects[2].y = e->src_y + 0x60;
#ifdef MEMORIES_PC
    /* The name in the card's frame style's own font (title_font.h). */
    TitleFont_Apply(e->card_id, image_source);
#endif
    LoadImage(rect, image_source);
#ifdef MEMORIES_PC
    /* HD text sets the card's title anew from its name (hd_text.h). */
    HdText_TitleUploaded(e->card_id, x, e->src_y + 0x60);
#endif

    rect = &e->rects[3];
#ifdef VERSION_EUROPE
    image_source = (u32 *)(gFile_TransferBufferBase + 0x3560);
#else
    image_source = (u32 *)(gFile_TransferBufferBase + 0x2AE0);
#endif
    e->rects[3].w = 8;
    e->rects[3].h = 0x58;
    e->rects[3].x = e->src_x + 0x38;
    e->rects[3].y = e->src_y;
    LoadImage(rect, image_source);
}

#include "util.h"
#include "display_object_system.h"
#include "../psyq/libgs.h"
#include "display_object.h"
#include "sprite_primitive.h"
#include "card_constants.h"
#include "../ygo_types.h"

/*
 * Duel card-detail panel: builds the scratchpad sprite parameters for the
 * panel frame, the card image, the ATK/DEF digit rows, the repeated level
 * icons and the attribute tile, and submits each through
 * DisplayObject_SubmitPacket. Byte-exact under gcc_2_8_1_g8_split with no
 * register pins, aliases or inline assembly.
 *
 * Three constructs exist only to steer the compiler and emit no code:
 *
 *  - `sa`/`sb` with the 0x00090009 extent inside a do/while (0): the loop
 *    note after the x load is a scheduling barrier, which gives retail's
 *    `lhu; lui; ori; addiu` order at the level-icon block.
 *
 *  - the two guarded write-backs (`win->flags = flags;` and the second
 *    `PRM->cxcy.h.cy = white;`). Each stores a value its destination already
 *    holds. cse keeps such a store, so the guard and its condition are real
 *    code for flow, both scheduling passes and both register allocators;
 *    reload's cse then deletes the no-op store, and jump2 deletes the empty
 *    branch together with the whole condition chain. Nothing reaches the
 *    object, but while they exist they shape the conflict graph:
 *      - the first makes the 14 (`k`) and the 0xFEFFFFFF mask (`m`) global
 *        pseudos that conflict with each other and with the two temporaries
 *        in v0/v1, so global-alloc gives `k` t1 and `m` t2 as retail has
 *        (local-alloc alone puts the 14 in v0 and the mask in t1). `k` and
 *        `m` are read before their only assignment on purpose: a second
 *        assignment would stop `li k` being placed next to its store and
 *        lift it above the argument moves. `k` is u16 because an SImode 14
 *        lets reload's cse rewrite `addiu t0,t0,14` as `addu t0,t0,t1`.
 *      - the second keeps the 0xF8 (`white`) live while the clamp counter
 *        `i` holds s0, so `white` takes s4. Its condition repeats the shape
 *        of the clamp test that follows, which keeps local-alloc's order
 *        for the two field loads.
 *    With those registers the second scheduling pass floats `li t1,14` and
 *    `li s4,248` to the top of the second submit block by itself.
 */
/* Regional values: the panel's CLUT row and column, the second frame
   sprite's semi-transparency bits, and where the ATK and DEF digit rows sit.
   The European build (src/game/european/) defines its own. */
#ifndef CARD_PREVIEW_PANEL_CLUT_Y
#define CARD_PREVIEW_PANEL_CLUT_Y 0xF8
#endif
#ifndef CARD_PREVIEW_PANEL_CLUT_X
#define CARD_PREVIEW_PANEL_CLUT_X 0x1C0
#endif
#ifndef CARD_PREVIEW_PANEL_FRAME_ATTRIBUTE
#define CARD_PREVIEW_PANEL_FRAME_ATTRIBUTE 0x60000000
#endif
#ifndef CARD_PREVIEW_PANEL_ATK_X
#define CARD_PREVIEW_PANEL_ATK_X 0x61
#endif
#ifndef CARD_PREVIEW_PANEL_ATK_Y
#define CARD_PREVIEW_PANEL_ATK_Y 0x9D
#endif
#ifndef CARD_PREVIEW_PANEL_DEF_X
#define CARD_PREVIEW_PANEL_DEF_X 0x61
#endif
#ifndef CARD_PREVIEW_PANEL_DEF_Y
#define CARD_PREVIEW_PANEL_DEF_Y 0xAB
#endif

#ifdef MEMORIES_PC
static void card_preview_draw(DisplayObject *obj, GsOT *ordering_table) {
#else
void CardPreview_DrawDetailPanel(DisplayObject *obj, GsOT *ordering_table) {
#endif
    u8 buf1[5];
    u8 buf2[5];
    DisplayObjectPacketOrigin *origin;
    SpritePrim *PRM;
    POLY_FT4 *packet;
    DisplayObject *win;
    DuelEffectResourceRecord *rec;
    s32 arg;
    s32 i;
    u16 flags;
    u32 f4;
    u32 tile;
    u32 lo;
    s32 wrap;
    u16 k;
    s32 white;
    s32 sa;
    s32 sb;
    u32 m;
#ifdef MEMORIES_PC
    /* A "card_layout" mod (card_layout.h): win's own position is close to
     * screen origin (~2,4) -- retail's own offsets below (+0x13, +0x9D,
     * ...) are the entire positioning mechanism, not padding inside an
     * already-placed frame, confirmed by research before touching this a
     * second time. So every placement below stays in retail's own
     * coordinate neighbourhood, not a reset-to-zero origin: card_layout.c
     * is the single place that knows where each element sits when a mod
     * applies. Enlarging the art itself (CardLayout_DrawArt above) needed
     * its own POLY_GT4 build rather than a bigger PRM->extent: extent is
     * the texel-read size for every submission path reachable here, not an
     * independent draw size, confirmed by research -- a bigger extent
     * would sample past the art's real texture block, not just stretch
     * it. */
    /* The record isn't loaded as `rec` until further down (its own
     * assignment stays where retail has it) -- gCardPreview_Resources[obj->field_67] is
     * read again here, a plain read with no effect on that assignment,
     * only so every CardLayout_Get call below already answers for the
     * right card's frame (cards.h's CARD_FRAME_*), not the previous one
     * this object happened to draw. */
    CardLayout_SetCard((s32)(s16)gCardPreview_Resources[obj->resource_root_index].card_id);
    CardLayoutPart frame_layout = CardLayout_Part(CARD_LAYOUT_FRAME);
    CardLayoutPart title_layout = CardLayout_Part(CARD_LAYOUT_TITLE);
    CardLayoutPart atk_layout = CardLayout_Part(CARD_LAYOUT_ATK);
    CardLayoutPart def_layout = CardLayout_Part(CARD_LAYOUT_DEF);
    CardLayoutPart atk_label_layout = CardLayout_Part(CARD_LAYOUT_ATK_LABEL);
    CardLayoutPart def_label_layout = CardLayout_Part(CARD_LAYOUT_DEF_LABEL);
    CardLayoutPart star_layout = CardLayout_Part(CARD_LAYOUT_LEVEL_STARS);
    CardLayoutPart attr_layout = CardLayout_Part(CARD_LAYOUT_ATTRIBUTE);
    CardLayoutPart art_layout = CardLayout_Part(CARD_LAYOUT_ART);
    SpritePrim art_prim;      /* the art's quad, drawn after the parts: see below */
    s32 art_deferred = 0;
#endif

    wrap = 0xFFFF;
    win = obj->field_54.link;
#ifdef MEMORIES_PC
    /* The retail plate hidden only by a frame drawn this call (the end of
     * this function): a return before it leaves the plate shown. */
    win->attribute &= ~GsDOFF;
#endif
    if ((obj->attribute & (1<<31) ) != 0) {
        return;
    }
    flags = win->flags;
    if ((obj->texture_page & m) ^ (obj->resource_root_index & k)) {
        win->flags = flags;
    }
    if ((flags & DISPLAY_OBJECT_FLAG_RENDERABLE) == 0) {
        return;
    }
    origin = (DisplayObjectPacketOrigin *)SCRATCH_ADDR(0x398);
    PRM = (SpritePrim *)SCRATCH_ADDR(0x320);
    packet = (POLY_FT4 *)SCRATCH_ADDR(0x344);
    arg = (((s16)win->ot_depth - 1) & 0xFFFF) | 0x10000;
    if (flags & DISPLAY_OBJECT_FLAG_CLIP_TEST) {
        obj->field_20.word = win->field_20.word;
        f4 = obj->attribute & ~(1<<27) ;
        obj->field_44.word = win->field_44.word;
        obj->attribute = f4;
        f4 = f4 | (win->attribute & 0x08000000);
        obj->attribute = f4;
        if (DisplayObject_ProjectRotationFacing(
                obj, win->xy.s.x + (s16)win->field_18.center.x,
                win->xy.s.y + (s16)win->field_18.center.y, origin
            ) <= 0) {
            return;
        }
#ifdef MEMORIES_PC
        CardPrecise_Begin(win, (struct ProjectionOut *)origin);
#endif
        arg = (((s16)win->ot_depth - 1) & 0xFFFF) | 0xF0000;
        /* r0, g0, b0 and code in one store; the SDK's POLY_FT4 has no word member. */
        *(u32 *)&packet->r0 = win->rgb.word;
        setlen(packet, 9);
        packet->code = 0x2C;
    }

#ifdef MEMORIES_PC
    {
        /* A card pack's whole picture (pack_shop.h): drawn as the art is,
           turning with the card, in the place of all the rest. */
        PackShopPicture picture;

        if (PackShop_Picture(obj, &picture)) {
            PRM->attribute = obj->attribute;
            PRM->xy.h.x = win->xy.h.x + picture.x;
            PRM->xy.h.y = win->xy.h.y + picture.y;
            PRM->extent.wh.w.word = picture.width;
            PRM->extent.wh.h = picture.height;
            PRM->rgb.word = win->rgb.word;
            PRM->cxcy.h.cx = picture.clut_x;
            PRM->cxcy.h.cy = picture.clut_y;
            PRM->uv.b.lo = picture.u;
            PRM->uv.b.hi = picture.v;
            PRM->tpage = picture.tpage;
            CARD_SUBMIT(PRM, packet, ordering_table, arg, origin);
            return;
        }
    }
#endif
    PRM->attribute = obj->attribute;
    PRM->xy.h.x = win->xy.h.x + 0x13;
    PRM->xy.h.y = win->xy.h.y + 0x32;
    PRM->extent.wh.w.word = 0x66;
    PRM->extent.wh.h = 0x60;
    PRM->rgb.word = win->rgb.word;
    PRM->cxcy.word = obj->field_40.word;
    PRM->uv.word = obj->texture_uv.word;
    PRM->tpage = obj->texture_page;
#ifdef MEMORIES_PC
    if (Cards_Finish((s32)(s16)gCardPreview_Resources[obj->resource_root_index].card_id) != 0) {
        s32 card_w = CardLayout_FullBleed() && frame_layout.w != 0 ? frame_layout.w : 140;
        s32 card_h = CardLayout_FullBleed() && frame_layout.h != 0 ? frame_layout.h : 192;
        s32 left = win->xy.h.x, top = win->xy.h.y;

        if (art_layout.visible && art_layout.w != 0) {
            CardLayout_DrawFoil(Cards_Finish((s32)(s16)gCardPreview_Resources[obj->resource_root_index].card_id), left, top, card_w, card_h,
                                left + art_layout.x, top + art_layout.y, art_layout.w, art_layout.h, ordering_table, arg,
                                win->rgb.word, origin);
        } else {
            CardLayout_DrawFoil(Cards_Finish((s32)(s16)gCardPreview_Resources[obj->resource_root_index].card_id), left, top, card_w, card_h,
                                left + 0x13, top + 0x32, 0x66, 0x60, ordering_table, arg, win->rgb.word, origin);
        }
    }
#endif
#ifdef MEMORIES_PC
    /* A "card_layout" mod's full-bleed stretches the art (CardLayout_DrawArt)
     * in place of retail's own small quad -- PRM is still fully set up with
     * the original attribute/tpage/cxcy/uv/extent at this point, which is
     * exactly what that helper reads its texel footprint from. */
    if (art_layout.visible && art_layout.w != 0) {
        if (CardLayout_PartsOverArt()) {
            /* Kept for later (art_prim, drawn below the name, stars, element and ATK/DEF and above the frame): a
             * picture may be bigger than its window (a full art card's), and those must show over it. The packet
             * submitted last is drawn first, so the art goes in after the parts and before the frame. */
            art_prim = *PRM;
            art_deferred = 1;
        } else {
            CardLayout_DrawArt(PRM, win->xy.h.x + art_layout.x,
                               win->xy.h.y + art_layout.y,
                               art_layout.w, art_layout.h, ordering_table, arg, origin,
                               win->xy.h.x, win->xy.h.y, frame_layout.w, frame_layout.h);
        }
    } else if (art_layout.visible)
#endif
    CARD_SUBMIT(
        PRM, packet, ordering_table, arg, origin);

    packet->code |= 2;
    PRM->xy.h.x = win->xy.h.x + 0xC;
    PRM->xy.h.y = win->xy.h.y + 0xE;
    PRM->uv.b.hi = PRM->uv.b.hi + 0x60;
    m = 0xFEFFFFFF;
    PRM->attribute = (PRM->attribute & m) | CARD_PREVIEW_PANEL_FRAME_ATTRIBUTE;
    PRM->extent.wh.w.word = 0x60;
    k = 0xE;
    PRM->extent.wh.h = k;
    PRM->cxcy.h.cx = CARD_PREVIEW_PANEL_CLUT_X + 0x20;
    white = CARD_PREVIEW_PANEL_CLUT_Y;
    PRM->cxcy.h.cy = white;
#ifdef MEMORIES_PC
    /* A full-bleed style opts into this existing localized title sprite with
     * `title: {"x", "y"}`. No name PNG or per-card manifest entry is needed. */
    PRM->xy.h.x = win->xy.h.x + title_layout.x;
    PRM->xy.h.y = win->xy.h.y + title_layout.y;
    PRM->rgb.word = CardLayout_Tint(win->rgb.word, title_layout.r, title_layout.g, title_layout.b);
    if (title_layout.visible) {
        /* The name as a white mask, which its color tints, unless the HD text draws it (white there too): that is the
         * GPU picture's alone, from 2x on. At 1x, or drawn by the CPU, the game's own name is black, which shows no
         * color, and black tinted to black is a texel that is not drawn at all. */
        if (!(HdText_Enabled() && GlPicture_Scale() >= 2) && CardLayout_FullBleed() && !CardLayout_GameTitle() &&
            CardLayout_DrawTitleMask(PRM, PRM->xy.h.x, PRM->xy.h.y, ordering_table, arg, PRM->rgb.word, origin)) {
            /* The low-resolution white mask was submitted. */
        } else
#endif
#ifdef VERSION_EUROPE
    /* The European frame is drawn at three quarters of the object's colour,
       which is then restored. */
    PRM->rgb.c.r = packet->r0 = obj->rgb.c.r * 3u >> 2;
    PRM->rgb.c.g = packet->g0 = obj->rgb.c.g * 3u >> 2;
    PRM->rgb.c.b = packet->b0 = obj->rgb.c.b * 3u >> 2;
    CARD_SUBMIT(
        PRM, packet, ordering_table, arg, origin);
    packet->r0 = obj->rgb.c.r;
    packet->g0 = obj->rgb.c.g;
    packet->b0 = obj->rgb.c.b;
    PRM->rgb.word = win->rgb.word;
    PRM->attribute = (PRM->attribute & 0x8FFFFFFF) | 0x60000000;
#else
    CARD_SUBMIT(
        PRM, packet, ordering_table, arg, origin);
#endif
#ifdef MEMORIES_PC
    }
#endif
#ifdef MEMORIES_PC
    PRM->rgb.word = win->rgb.word;
#endif

    origin->divisions = 0;
    rec = &gCardPreview_Resources[obj->resource_root_index];
    PRM->tpage = 0x1F;
    PRM->cxcy.h.cx = PRM->cxcy.h.cx + 0x10;
    PRM->xy.h.x = win->xy.h.x + obj->xy.h.x;
    PRM->xy.h.y = win->xy.h.y + obj->xy.h.y;
    PRM->extent.word = obj->field_3C.word;
    PRM->uv.word = obj->resource_uv.word;
    if (obj->resource_branch_index < CARD_TYPE_MAGIC) {
        if (rec->stat_palette_flags & 0x80) {
            PRM->cxcy.h.cy = PRM->cxcy.h.cy + 1;
        }
#ifdef MEMORIES_PC
        /* "ATK"/"DFD" (same shared font page as the digits, positioned via
         * obj->field_30 -- a fixed per-screen offset set at setup, never
         * touched by card_layout.c). Retail's stacked layout has room for
         * this label to the left of each value; a full-bleed mod's
         * relocated, side-by-side boxes may not, so it is left out
         * entirely while one is active -- the boxes read by position
         * alone, no label text, as the reference layout this feature
         * followed did.
         * A style that keeps retail's frame may give its own "atk_label"
         * picture: it is drawn here, in the caption's place in the draw
         * order, and retail's sprite (a separate one on the font page, not
         * part of the plate) is not submitted under it. A full-bleed style
         * that keeps the game's own frame (game_frame) has retail's sprite. */
        if (atk_label_layout.visible &&
            ((!CardLayout_FullBleed() &&
              !CardLayout_DrawStatLabel(win->xy.h.x, win->xy.h.y, 0, ordering_table, arg,
                                        CardLayout_Tint(win->rgb.word, atk_label_layout.r, atk_label_layout.g,
                                                        atk_label_layout.b), origin)) ||
             (CardLayout_FullBleed() && CardLayout_GameLabel(0))))
#endif
        CARD_SUBMIT(
            PRM, packet, ordering_table, arg, origin);
        PRM->cxcy.h.cy = white;
#ifdef VERSION_EUROPE
        PRM->uv.b.lo = PRM->uv.b.lo + 32;
        PRM->xy.h.x = PRM->xy.h.x + 51;
#else
        PRM->uv.b.hi = PRM->uv.b.hi + PRM->extent.wh.h;
        PRM->xy.h.y = PRM->xy.h.y + (PRM->extent.wh.h + wrap);
#endif
        if (rec->stat_palette_flags & 0x40) {
            PRM->cxcy.h.cy = CARD_PREVIEW_PANEL_CLUT_Y + 1;
        }
#ifdef MEMORIES_PC
        if (def_label_layout.visible &&
            ((!CardLayout_FullBleed() &&
              !CardLayout_DrawStatLabel(win->xy.h.x, win->xy.h.y, 1, ordering_table, arg,
                                        CardLayout_Tint(win->rgb.word, def_label_layout.r, def_label_layout.g,
                                                        def_label_layout.b), origin)) ||
             (CardLayout_FullBleed() && CardLayout_GameLabel(1))))
#endif
        CARD_SUBMIT(
            PRM, packet, ordering_table, arg, origin);
        PRM->cxcy.h.cy = white;

#ifdef MEMORIES_PC
        {
            /* The caps are a mod's "limits" (pc/cards/tables.h). Past 9999
               the numbers take five digits, five pixels apart (the digits'
               own width, so they touch), where four six apart go: the ATK
               and DFD labels on the left and the plate's edge on the right
               leave no room for more. */
            s32 attack = rec->attack + rec->attack_adjustment;
            s32 defense = rec->defense + rec->defense_adjustment;
            s32 digits, step, atk_left, def_left, atk_top, def_top;

            if (attack > Tables_StatCap(0)) {
                attack = Tables_StatCap(0);
            }
            if (defense > Tables_StatCap(1)) {
                defense = Tables_StatCap(1);
            }
            digits = attack >= 10000 || defense >= 10000 ? 5 : 4;
            step = digits == 5 ? 5 : 6;
            atk_left = digits == 5 ? atk_layout.x - 1 : atk_layout.x;
            def_left = digits == 5 ? def_layout.x - 1 : def_layout.x;
            atk_top = atk_layout.y;
            def_top = def_layout.y;
            if (CardLayout_FullBleed()) {
                /* atk_layout.x/y and def_layout.x/y are each stat box's own
                 * centre now (a full-bleed mod's own frame art bakes the
                 * box itself in, no separate plaque sprite to anchor a
                 * corner to), not the retail-stacked-layout's top-left
                 * corner convention above -- centre the digit row under/in
                 * it directly. Replaces the -1 nudge above rather than
                 * adding to it. Height is the glyph's own fixed 0x0D
                 * regardless of digit count; width depends on it
                 * (step/count). */
                s32 digit_width = (digits - 1) * step + 6;
                atk_left = atk_layout.x - digit_width / 2;
                def_left = def_layout.x - digit_width / 2;
                atk_top = atk_layout.y - 0x0D / 2;
                def_top = def_layout.y - 0x0D / 2;
            }
            Text_EncodeDecimalDigits(attack, digits, buf1);
            Text_EncodeDecimalDigits(defense, digits, buf2);
            /* The retail digit code below sets the texture row (uv.b.hi) the
             * level stars are drawn from, too: set it whichever digits draw. */
            PRM->uv.b.hi = (PRM->uv.b.hi & 0x80) + 0x10;
            /* A mod's own digits, centred on each box. The stat the
             * attack screen dims (rec->field_3C's 0x80 ATK, 0x40 DEF: the
             * retail digits' grey palette row) is drawn from the strip's
             * greyed digits. On a style that keeps retail's frame the box is
             * the one retail's digits fill (atk_left/atk_top are its corner,
             * the glyphs 0x0D high); on a full-bleed frame that centre is
             * atk_layout.x/y itself, as computed above. Retail's digits are
             * drawn only where the strip was not. A card no style claims
             * keeps retail's digits: a layout's shared strip is for its
             * styles' cards (and a game before mod API 25 drew it only on a
             * full-bleed frame, which such a card never has).
             * A label's and a digit strip's own "color" multiplies the picture (white
             * ink takes any color); the game's own digits below are drawn by
             * subtraction instead, and cannot be given a color of their own. */
            if (CardLayout_FullBleed() && atk_label_layout.visible) {
                CardLayout_DrawStatLabel(win->xy.h.x, win->xy.h.y,
                                         0, ordering_table, arg,
                                         CardLayout_Tint(win->rgb.word, atk_label_layout.r, atk_label_layout.g,
                                                         atk_label_layout.b), origin);
            }
            if (CardLayout_FullBleed() && def_label_layout.visible) {
                CardLayout_DrawStatLabel(win->xy.h.x, win->xy.h.y,
                                         1, ordering_table, arg,
                                         CardLayout_Tint(win->rgb.word, def_label_layout.r, def_label_layout.g,
                                                         def_label_layout.b), origin);
            }
            {
            s32 atk_custom = 0, def_custom = 0;
            s32 row_width = (digits - 1) * step + 6;
            if (CardLayout_Styled() && atk_layout.visible)
                atk_custom = CardLayout_DrawDigits(win->xy.h.x, win->xy.h.y,
                                                    atk_left + row_width / 2, atk_top + 0x0D / 2, buf1, digits,
                                                    (rec->stat_palette_flags & 0x80) != 0, ordering_table, arg,
                                                    CardLayout_Tint(win->rgb.word, atk_layout.r, atk_layout.g,
                                                                    atk_layout.b), origin);
            if (CardLayout_Styled() && def_layout.visible)
                def_custom = CardLayout_DrawDigits(win->xy.h.x, win->xy.h.y,
                                                    def_left + row_width / 2, def_top + 0x0D / 2, buf2, digits,
                                                    (rec->stat_palette_flags & 0x40) != 0, ordering_table, arg,
                                                    CardLayout_Tint(win->rgb.word, def_layout.r, def_layout.g,
                                                                    def_layout.b), origin);

            /* A fallback style's own "color" (card_layout.h's CardLayoutPart):
             * a filter on the card's own fade tint, not a replacement for it,
             * so the box still dims/fades with the rest of the card. */
            if (!atk_custom && atk_layout.visible) {
            PRM->rgb.word = CardLayout_Tint(win->rgb.word, atk_layout.r, atk_layout.g, atk_layout.b);
            PRM->uv.b.hi = (PRM->uv.b.hi & 0x80) + 0x10;
            PRM->xy.h.x = win->xy.h.x + atk_left;
            PRM->xy.h.y = win->xy.h.y + atk_top;
            *(u32 *)&PRM->extent = 0x000D0006;
            if (rec->stat_palette_flags & 0x80) {
                PRM->cxcy.h.cy = 0xF9;
            }
            for (i = digits - 1; i >= 0; i--) {
                PRM->uv.b.lo = buf1[i] * 6 + 0x10;
                CARD_SUBMIT(PRM, packet, ordering_table, arg, origin);
                PRM->xy.h.x = PRM->xy.h.x + step;
            }
            }

            if (!def_custom && def_layout.visible) {
            PRM->rgb.word = CardLayout_Tint(win->rgb.word, def_layout.r, def_layout.g, def_layout.b);
            PRM->xy.h.x = win->xy.h.x + def_left;
            PRM->xy.h.y = win->xy.h.y + def_top;
            /* ATK's own fallback block (above) is the only other place this
             * digit glyph footprint gets set, and -- now that the two
             * fallbacks run independently -- it may not have run this call
             * (ATK drawn via the custom strip, or hidden outright). Set it
             * here too rather than leaving this block trusting whatever
             * extent the earlier ATK/DFD label sprite (field_3C.word, line
             * ~446) left behind. */
            *(u32 *)&PRM->extent = 0x000D0006;
            PRM->cxcy.h.cy = 0xF8;
            if (rec->stat_palette_flags & 0x40) {
                PRM->cxcy.h.cy = 0xF9;
            }
            for (i = digits - 1; i >= 0; i--) {
                PRM->uv.b.lo = buf2[i] * 6 + 0x10;
                CARD_SUBMIT(PRM, packet, ordering_table, arg, origin);
                PRM->xy.h.x = PRM->xy.h.x + step;
            }
            }
            PRM->rgb.word = win->rgb.word;
            }
        }
#else
        i = rec->attack + rec->attack_adjustment;
        if (i > 9999) {
            PRM->cxcy.h.cy = white;
        }
        if (i > 9999 ) {
            i = 9999 ;
        }
        Text_EncodeDecimalDigits(i, 4, buf1);
        i = rec->defense + rec->defense_adjustment;
        if (i > 9999 ) {
            i = 9999 ;
        }
        Text_EncodeDecimalDigits(i, 4, buf2);

        PRM->uv.b.hi = (PRM->uv.b.hi & 0x80) + 0x10;
        PRM->xy.h.x = win->xy.h.x + CARD_PREVIEW_PANEL_ATK_X;
        PRM->xy.h.y = win->xy.h.y + CARD_PREVIEW_PANEL_ATK_Y;
        PRM->extent.word = 0x000D0006;
        if (rec->stat_palette_flags & 0x80) {
            PRM->cxcy.h.cy = CARD_PREVIEW_PANEL_CLUT_Y + 1;
        }
        i = 3;
        do {
            PRM->uv.b.lo = buf1[i] * 6 + 0x10;
            CARD_SUBMIT(
                PRM, packet, ordering_table, arg, origin);
            PRM->xy.h.x = PRM->xy.h.x + 6;
            i--;
        } while (i >= 0);

        PRM->xy.h.x = win->xy.h.x + CARD_PREVIEW_PANEL_DEF_X;
        PRM->xy.h.y = win->xy.h.y + CARD_PREVIEW_PANEL_DEF_Y;
        PRM->cxcy.h.cy = CARD_PREVIEW_PANEL_CLUT_Y;
        if (rec->stat_palette_flags & 0x40) {
            PRM->cxcy.h.cy = CARD_PREVIEW_PANEL_CLUT_Y + 1;
        }
        i = 3;
        do {
            PRM->uv.b.lo = buf2[i] * 6 + 0x10;
            CARD_SUBMIT(
                PRM, packet, ordering_table, arg, origin);
            PRM->xy.h.x = PRM->xy.h.x + 6;
            i--;
        } while (i >= 0);
#endif

        sa = win->xy.h.x;
        do { sb = 0x00090009; } while (0);
        PRM->xy.h.x = sa + 0x77;
        PRM->xy.h.y = win->xy.h.y + 0x20;
#ifdef MEMORIES_PC
        PRM->xy.h.x = sa + star_layout.x;
        PRM->xy.h.y = win->xy.h.y + star_layout.y;
        /* Shared, pre-frame-style layouts (including the bundled HD anime
         * frame) documented their stars.x as the row's centre.  Style-local
         * stars.x is a literal rightmost-star anchor, which makes the Frames
         * editor's drag position stable across card levels. */
        if (CardLayout_StarsCentered()) {
            PRM->xy.h.x += 9 * (s32)rec->level / 2 - 9;
        }
        PRM->rgb.word = CardLayout_Tint(win->rgb.word, star_layout.r, star_layout.g, star_layout.b);
#endif
        PRM->extent.word = sb;
        PRM->uv.b.lo = 0;
        PRM->cxcy.h.cx = CARD_PREVIEW_PANEL_CLUT_X;
        PRM->cxcy.h.cy = CARD_PREVIEW_PANEL_CLUT_Y;
#ifdef MEMORIES_PC
        /* The style's own star picture, when it has one: drawn instead of the game's row. */
        if (star_layout.visible && rec->level != 0 &&
            CardLayout_DrawStars(win->xy.h.x + star_layout.x,
                                 win->xy.h.y + star_layout.y, (s32)rec->level,
                                 CardLayout_StarsCentered(), ordering_table, arg,
                                 CardLayout_Tint(win->rgb.word, star_layout.r, star_layout.g, star_layout.b), origin)) {
        } else
        if (star_layout.visible && rec->level != 0) {
#else
        if (rec->level != 0) {
#endif
            i = 0;
            do {
                CARD_SUBMIT(
                    PRM, packet, ordering_table, arg, origin);
                PRM->xy.h.x = PRM->xy.h.x - 9;
                i++;
            } while (i < (s32)rec->level);
        }
    } else {
#ifdef MEMORIES_PC
        /* Retail's own "[Normal Magic Card]"/"[Trap Card]"/"[Ritual Magic
         * Card]"/"[Equip Magic Card]" caption, PRM already set up for it
         * (tpage/xy/extent/uv above) from obj->field_30/field_3C/field_5E,
         * baked in once at setup (duel_effect_resource_setup.c) -- this is
         * the one retail sprite in this function that never got the
         * card_layout treatment every other element here has: no visibility
         * check, no reposition, drawn unconditionally regardless of
         * full_bleed, painting over a full-bleed style's own frame art no
         * matter what it draws there. A style's own "type_label" entry
         * replaces it; "hide" leaves nothing there at all, matching every
         * other movable part's convention. */
        s32 type_label_visible = 1;
        if (!CardLayout_DrawTypeLabel(obj->resource_branch_index, win->xy.h.x, win->xy.h.y,
                                      ordering_table, arg, win->rgb.word, origin, &type_label_visible) &&
            type_label_visible)
#endif
        CARD_SUBMIT(
            PRM, packet, ordering_table, arg, origin);
    }

    PRM->xy.h.x = win->xy.h.x + 0x6E;
    /* Stored through the address: the extent.word member store is
       scheduled differently against the following xy.h.y store. */
    *(u32 *)&PRM->extent = 0x00100010;
    PRM->xy.h.y = win->xy.h.y + 0xD;
#ifdef MEMORIES_PC
    /* sync520: the port stored xy.h.y ahead of the extent here; upstream's
       order (extent, then y) is kept and the block runs after both, which
       gives the same values. */
    PRM->xy.h.x = win->xy.h.x + attr_layout.x;
    PRM->xy.h.y = win->xy.h.y + attr_layout.y;
    PRM->rgb.word = CardLayout_Tint(win->rgb.word, attr_layout.r, attr_layout.g, attr_layout.b);
#endif
    lo = rec->attribute_icon << 4;
    PRM->uv.b.lo = lo;
    PRM->uv.b.hi = PRM->uv.b.hi & 0x80;
    tile = PRM->uv.b.lo;
    PRM->cxcy.h.cx = win->field_40.clut.x + tile;
    PRM->cxcy.h.cy = CARD_PREVIEW_PANEL_CLUT_Y + 7;
#ifdef MEMORIES_PC
    {
        int tpage, u, v, cx, cy;
        if (Attributes_IconCell(rec->attribute_icon, &tpage, &u, &v, &cx, &cy)) {
            PRM->tpage = (u16)tpage;
            PRM->uv.b.lo = (u8)u;
            PRM->uv.b.hi = (u8)v;
            PRM->cxcy.h.cx = (s16)cx;
            PRM->cxcy.h.cy = (s16)cy;
        } else if (rec->attribute_icon >= 8) {
            /* A bank-icon attribute no active mod declares (its mod got
             * disabled, or never declared it): lo/cxcy above just read
             * rec->attribute_icon as if it were a 0-5 retail index into the
             * six-icon strip and walked off its end. Draw attribute 0
             * instead of whatever texel happens to sit past the strip. */
            PRM->uv.b.lo = 0;
            PRM->uv.b.hi = PRM->uv.b.hi & 0x80;
            PRM->cxcy.h.cx = win->field_40.clut.x;
            PRM->cxcy.h.cy = CARD_PREVIEW_PANEL_CLUT_Y + 7;
        }
    }
    /* A full-bleed mod stretches whatever this slot already draws
     * (retail's own elemental-attribute texture, rec->attribute_icon/PRM, set up
     * just above -- unchanged, not swapped for anything else) into its own
     * frame cutout (CARD_LAYOUT_ATTRIBUTE's own w/h), the same way the
     * card's own picture is enlarged above. Magic/trap/ritual answer with
     * "spell"."icon" there instead of "attribute" (card_layout.c): same
     * mechanism, just the mod's other position for it. */
    if (attr_layout.visible && attr_layout.w != 0) {
        CardLayout_DrawArt(PRM, win->xy.h.x + attr_layout.x,
                           win->xy.h.y + attr_layout.y,
                           attr_layout.w, attr_layout.h, ordering_table, arg, origin, 0, 0, 0, 0);
    } else if (attr_layout.visible)
#endif
    CARD_SUBMIT(
        PRM, packet, ordering_table, arg, origin);
#ifdef MEMORIES_PC
    if (art_deferred) {
        CardLayout_DrawArt(&art_prim, win->xy.h.x + art_layout.x,
                           win->xy.h.y + art_layout.y,
                           art_layout.w, art_layout.h, ordering_table, arg, origin,
                           win->xy.h.x, win->xy.h.y, frame_layout.w, frame_layout.h);
    }
    /* Last on purpose (CardLayout_DrawFrame's own comment explains why):
     * submitted after art/digits/stars/attribute above, so it ends up
     * drawn before them -- underneath. */
    if (CardLayout_FullBleed()) {
        LOG(LOG_CARD_LAYOUT, "DrawFrame: x=%d y=%d w=%d h=%d ot=%d mode=0x%x",
            win->xy.h.x, win->xy.h.y, frame_layout.w, frame_layout.h,
            (int)(intptr_t)ordering_table, (unsigned)arg); /* sync520: the old arg1 was an s32 */
        /* The retail sprite-sheet frame is opaque and is submitted after
         * these tiles, so it would cover a successfully loaded custom
         * frame. Keep it during the opening animation (when an image may
         * still fail to decode), then turn only that sprite off once all
         * custom tiles are available -- and back on the moment they stop
         * being available (a new "image" still decoding, a save state
         * loaded mid-animation, a mod swapped out): this runs every frame
         * the viewer is open, so GsDOFF must track this frame's own result,
         * never just latch on, or a `win` object a later card reuses could
         * inherit a stale "hidden" bit with nothing behind it to show. */
        /* Keep the replacement in the same draw bucket as the other card
         * contents.  The viewer deliberately puts that bucket one step in
         * front of the retail plate; moving only the replacement back to the
         * plate's depth changes the ordering shared by Build Deck previews
         * and lets cards cross the right-hand panel.  The frame is submitted
         * last, so within this bucket it remains behind the art and text. */
        if (CardLayout_DrawFrame(win->xy.h.x, win->xy.h.y,
                                 frame_layout.w, frame_layout.h, ordering_table, arg, win->rgb.word, origin))
            win->attribute |= GsDOFF;
        else
            win->attribute &= ~GsDOFF;
    } else {
        win->attribute &= ~GsDOFF;
    }
#endif
}

#ifdef MEMORIES_PC
/* The card's exact-place scope (card_precise.h) ends here, whichever return
 * the drawing took. */
void CardPreview_DrawDetailPanel(DisplayObject *obj, GsOT *ordering_table) {
    card_preview_draw(obj, ordering_table);
    Pgxp_CardEnd();
}
#endif

#include "display_object.h"

void CardPreview_UpdateVariant(DisplayObject *source, s32 facing_area)
{
    int requested_variant = 2;

    if (facing_area >= 0) {
        requested_variant = source->kind_index.front_variant;
    }
    if (requested_variant != source->resource_variant) {
        DisplayObject_SetResourceVariant(source, requested_variant);
        DisplayObject_UpdateCommandStream(source);
        gDisplayObject_fRenderRetry = 1;
    }
}

#include "card_constants.h"
#include "file_transfer.h"
#include "display_object.h"
#include "duel_card.h"

#ifndef DUEL_RESOURCE_TRANSFER_POSITION
#ifdef VERSION_EUROPE
#define DUEL_RESOURCE_TRANSFER_POSITION(value) \
    ((value) * 8 + CARD_COUNT - 8)
#else
#define DUEL_RESOURCE_TRANSFER_POSITION(value) \
    (((value) - 1) * 7 + CARD_COUNT)
#endif
#endif
#ifndef DUEL_RESOURCE_TRANSFER_SECTORS
#define DUEL_RESOURCE_TRANSFER_SECTORS 7
#endif
#ifndef DUEL_RESOURCE_DEFAULT_X
#define DUEL_RESOURCE_DEFAULT_X 0x48
#endif
#ifndef DUEL_RESOURCE_VARIANT_17_DELTA
#define DUEL_RESOURCE_VARIANT_17_DELTA 0x20
#endif
#ifndef DUEL_RESOURCE_VARIANT_15_DELTA
#define DUEL_RESOURCE_VARIANT_15_DELTA 0x10
#endif
#ifndef DUEL_RESOURCE_PATH_Y
#define DUEL_RESOURCE_PATH_Y 0x9E
#endif
#ifndef DUEL_RESOURCE_PATH_FIELD_5E
#define DUEL_RESOURCE_PATH_FIELD_5E 0xCE
#endif
#ifndef DUEL_RESOURCE_PATH_WIDTH
#define DUEL_RESOURCE_PATH_WIDTH 0x18
#endif
#ifndef DUEL_RESOURCE_PATH_HEIGHT
#define DUEL_RESOURCE_PATH_HEIGHT 0xC
#endif
#ifndef DUEL_RESOURCE_SECONDARY_X
#define DUEL_RESOURCE_SECONDARY_X 4
#endif
#ifndef DUEL_RESOURCE_SECONDARY_Y
#define DUEL_RESOURCE_SECONDARY_Y 0x62
#endif

FileTransferDescriptor *CardPreview_RequestResourceTransfer(s32 slot, s32 card_id)
{
    FileTransferDescriptor *object;

    gCardPreview_Resources[slot].card_id = card_id;
#ifdef MEMORIES_PC
    Cards_PrepareArt(card_id);
    /* A card past the disc's has its base's artwork (Cards_BaseId). */
    object = File_TryRequestAsyncTransfer(
        FILE_LBA_INDEX_WA_MRG, 0, DUEL_RESOURCE_TRANSFER_POSITION(Cards_BaseId(card_id)),
        DUEL_RESOURCE_TRANSFER_SECTORS, CardPreview_HandleResourceTransfer, 0, 0);
#else
    object = File_TryRequestAsyncTransfer(
        FILE_LBA_INDEX_WA_MRG, 0, DUEL_RESOURCE_TRANSFER_POSITION(card_id),
        DUEL_RESOURCE_TRANSFER_SECTORS, CardPreview_HandleResourceTransfer, 0, 0);
#endif
    object->callback_data = (void *G32)slot;
    gFile_dwTransferState =
        object->status_flags | FILE_TRANSFER_STATE_PRIMARY_ACTIVE;
    return object;
}

/*
 * Retail leaves the primary preview object in $v0 and callers consume that
 * pointer. The stat overrides feed the default path before setup is reused;
 * a negative signed low halfword selects the packed base-stat fallback.
 * The primary object is published at record offset zero
 * and linked from the secondary object at offset four.
 */
DisplayObject *CardPreview_CreateResourceObjects(s32 index, s32 attack, s32 defense)
{
    DuelEffectResourceRecord *entry;
    DisplayObject *object;
    s32 variant;
    s32 setup;
    s32 card_id;
    u8 byte_value;

    setup = attack;
    entry = &gCardPreview_Resources[index];

    object = DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(), 6);
    DisplayObject_ConfigureScreenSprite(object, 0, 0, 0x66, 0x60, 0, 0,
        ((s16)entry->src_x >> 6) + (((s16)entry->src_y >> 8) << 4),
        (s16)entry->clut_x, (s16)entry->clut_y);

    object->xy.word = 0x001F0048;
    object->field_3C.word = 0x00100038;
#ifdef VERSION_EUROPE
    object->attribute |= 0x01000000;
    object->resource_uv.word = ((gText_bLanguageIndex << 4) + 0x9E) << 8;
#else
    object->resource_uv.word = 0x9E00;
    object->attribute |= 0x01000000;
#endif

    card_id = (s16)entry->card_id;
    variant = (gDuel_adwCardStats[card_id - 1] >> CARD_STAT_TYPE_SHIFT) & CARD_STAT_TYPE_MASK;
    object->resource_root_index = index;
    object->resource_branch_index = (u8)variant;
#ifdef MEMORIES_PC
    /* Ahead of CARD_LAYOUT_FRAME below: harmless for that one call
     * (visibility there is full_bleed-only, not kind-specific), but keeps
     * this object's card_layout.c state from reading as whatever card
     * CardPreview_DrawDetailPanel last drew instead of its own. */
    CardLayout_SetCard(card_id);
#endif

    switch (variant) {
    case 0x16:
        setup = 0x103;
        variant = 1;
        break;

    case 0x17:
#ifdef VERSION_EUROPE
        byte_value = object->resource_uv.b.u;
        byte_value = (u8)(byte_value + DUEL_RESOURCE_VARIANT_17_DELTA);
        object->resource_uv.b.u = byte_value;
#else
        byte_value = object->resource_uv.b.v;
        byte_value = (u8)(byte_value + DUEL_RESOURCE_VARIANT_17_DELTA);
        object->resource_uv.b.v = byte_value;
#endif
        /* fall through */
    case 0x14:
        setup = 0x101;
        variant = 1;
        break;

    case 0x15:
        setup = 0x102;
#ifdef VERSION_EUROPE
        byte_value = object->resource_uv.b.u;
#else
        byte_value = object->resource_uv.b.v;
#endif
        variant = 1;
        byte_value = (u8)(byte_value + DUEL_RESOURCE_VARIANT_15_DELTA);
#ifdef VERSION_EUROPE
        object->resource_uv.b.u = byte_value;
#else
        object->resource_uv.b.v = byte_value;
#endif
        break;

    default:
        object->xy.h.x = DUEL_RESOURCE_DEFAULT_X;
        object->xy.h.y = DUEL_RESOURCE_PATH_Y;
#ifdef VERSION_EUROPE
        object->resource_uv.b.u = DUEL_RESOURCE_PATH_FIELD_5E;
#else
        object->resource_uv.b.v = DUEL_RESOURCE_PATH_FIELD_5E;
#endif
        object->field_3C.size.w = DUEL_RESOURCE_PATH_WIDTH;
        object->field_3C.size.h = DUEL_RESOURCE_PATH_HEIGHT;
#ifdef VERSION_EUROPE
        object->resource_uv.b.v = (gText_bLanguageIndex << 4) - 0x60;
#endif

        {
            /* ATK up to 65535 with a mod's "limits" (types.h, STAT16): only
               the caller's -1 asks for the printed stat. */
#ifdef MEMORIES_PC
            s32 attack_value = setup;
#else
            s16 attack_value = setup;
#endif
            entry->attack = attack_value;
            if (attack_value < 0) {
                entry->attack =
                    (s16)((gDuel_adwCardStats[card_id - 1] & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE);
            }
        }
        {
#ifdef MEMORIES_PC
            s32 defense_value = defense;
#else
            s16 defense_value = defense;
#endif
            entry->defense = defense_value;
            if (defense_value < 0) {
                entry->defense =
                    (s16)(((gDuel_adwCardStats[card_id - 1] >> CARD_STAT_DEFENSE_SHIFT) & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE);
            }
        }
        setup = 0x100;
        variant = 0;
        entry->defense_adjustment = 0;
        entry->attack_adjustment = 0;
        break;
    }

#ifdef MEMORIES_PC
    entry->attribute_icon = (u8)Cards_Attribute(card_id);
#else
    entry->attribute_icon = (u8)(gDuel_abCardLevelAttr[card_id] >> 4);
#endif
    entry->level =(u8)(gDuel_abCardLevelAttr[card_id] & 0xF);
    entry->stat_palette_flags = 0;

    object->field_4C.draw = CardPreview_DrawDetailPanel;
    DisplayObject_SelectOrderingTable1(object);

    entry->secondary_object = object;

#ifdef MEMORIES_PC
    object = DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(),
        /* List 2 is what actually draws a sprite-sheet object's own
         * graphic (DisplayObject_RenderSpriteSheetList); list 0 only ever
         * runs its update callback (DisplayObject_RunUpdateCallbackList),
         * never submits one. CardPreview_DrawDetailPanel does not care which list this
         * object is in -- it reaches it directly through field_54, below
         * -- so this is invisible to it either way; only the frame's own
         * drawn graphic goes. Its flags (DISPLAY_OBJECT_RENDERABLE_MASK,
         * which CardPreview_DrawDetailPanel does check) come from AcquireSlot itself
         * and are the same regardless of the list argument.
         *
         * Hiding this the instant full_bleed was on used to leave a real
         * gap: CardLayout_DrawFrame's own replacement does not start
         * drawing until this object is renderable, which the open
         * animation reaches several frames after this one is created, and
         * nothing filled that window -- confirmed live, the frame/art/
         * stats area sat empty through the slide-in where retail always
         * has this sprite showing. A mod with its own frame image always
         * ends up fully covering this by the time it settles (checked:
         * no seam or double-frame), so keep it as a stopgap. Only a mod
         * that configures no frame image at all for this card's kind
         * (notes/modding.md's "art and stats floating with no backing at
         * all") hides it immediately, since nothing will ever cover it. */
        !CardLayout_Part(CARD_LAYOUT_FRAME).visible && !*CardLayout_FramePath() ? 0 : 2
    );
    /* A mod's frame color (Cards_FrameColor) is the frame's palette row;
     * the layout stays the type's. */
    if (Cards_FrameColor(card_id) >= 0) {
        setup = 0x100 + Cards_FrameColor(card_id);
    }
#else
    object = DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(), 2);
#endif
    DisplayObject_ConfigureSpriteAtPosition(
        object, 2, DUEL_RESOURCE_SECONDARY_X, 1, 0, variant, 0x1C,
        setup + 8);

    object->field_18.center.x = 0x46;
    object->field_48.pivot.x = 0x46;
    object->field_18.center.y = DUEL_RESOURCE_SECONDARY_Y;
    object->field_48.pivot.y = DUEL_RESOURCE_SECONDARY_Y;
    object->kind_index.front_variant = (u8)variant;
    object->attribute |= 0x01000000;
    object->flags |= DISPLAY_OBJECT_FLAG_SCREEN_SPACE;

    DisplayObject_SelectOrderingTable1(object);
#ifdef MEMORIES_PC
    /* Card details use the preview's depth minus one. During duels, keep
     * both the frame and details in front of the FIELD sprite. Other card
     * viewers retain the original depth. */
    DisplayObject_SetDepthOffset(object, (gMain_bActiveModeState & 0x1F) == 3 ? 1 : -1);
#else
    DisplayObject_SetDepthOffset(object, -1);
#endif

    entry->secondary_object->subdivisions = 3;
    object->subdivisions = 3;
    object->back_face_handler.word = (u32)CardPreview_UpdateVariant;

    {
        DisplayObject *secondary = entry->secondary_object;
        DisplayObject *primary;

        primary = object;

        entry->primary_object = primary;
        secondary->field_54.link = primary;
    }
    return object;
}

void DuelEffect_ReleaseResourceObjects(s32 index)
{
    DuelEffectResourceRecord *entry = &gCardPreview_Resources[index];

    DisplayObject_ReleaseIfPresent(entry->primary_object);
    DisplayObject_ReleaseIfPresent(entry->secondary_object);
    entry->secondary_object = 0;
    entry->primary_object = 0;
}

void DuelEffect_ClearResourceObjectPointers(int index)
{
    DuelEffectResourceRecord *entry = &gCardPreview_Resources[index];

    entry->secondary_object = 0;
    entry->primary_object = 0;
}
