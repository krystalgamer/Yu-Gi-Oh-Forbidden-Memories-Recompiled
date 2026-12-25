/* The on-screen controller's pictures (touch_pad_art.h). */
#include "touch_pad_art.h"
#include "touch_pad.h"
#include "touch_pad_large_art.h"
#include "settings.h"
#include "pc/cards/disc_art.h"
#include "pc/text/overlay_text.h"
#include <stdio.h>
#include <string.h>

/* Main_RunBootSequence's package (font_art.c has its layout): 48 sectors of
 * image from VRAM 0x280, 0, then two sectors of palettes loaded at 0x200,
 * 0xF8 (256 x 8), then the text color ramps at 0x280, 0xE8. The buttons
 * are 4-bit on the page at 0x2C0 (page 11) with the palette at 0x200, 0xFC,
 * the same the password screen's OK/END row and the duel's help use; the
 * text font is on the page at 0x280. */
enum {
    BOOT_SECTOR = 0x1690, IMAGE_SECTORS = 48, IMAGE_X = 0x280, IMAGE_Y = 0,
    PALETTE_SECTOR = BOOT_SECTOR + 48, PALETTE_X = 0x200, PALETTE_Y = 0xF8, PALETTE_W = 0x100, PALETTE_H = 8,
    RAMP_SECTOR = BOOT_SECTOR + 50, RAMP_X = 0x280, RAMP_Y = 0xE8, RAMP_W = 16, RAMP_H = 8,
    BUTTON_PAGE = 0x2C0, BUTTON_CLUT_X = 0x200, BUTTON_CLUT_Y = 0xFC, FONT_PAGE = 0x280
};

typedef struct { int u, v, w, h; } Cell;
/* Where each button's picture is on the button page. Left is Right's arrow
 * turned round: the page has no box pointing left. */
static const Cell cells[TOUCH_BUTTONS] = {
    [TOUCH_UP] = {112, 176, 16, 16}, [TOUCH_DOWN] = {112, 160, 16, 16},
    [TOUCH_LEFT] = {96, 160, 16, 16}, [TOUCH_RIGHT] = {96, 160, 16, 16},
    [TOUCH_CROSS] = {16, 128, 16, 16}, [TOUCH_TRIANGLE] = {32, 128, 16, 16},
    [TOUCH_SQUARE] = {48, 128, 16, 16}, [TOUCH_CIRCLE] = {64, 128, 16, 16},
    [TOUCH_L1] = {0, 216, 16, 16}, [TOUCH_R1] = {16, 216, 16, 16},
    [TOUCH_L2] = {32, 224, 16, 16}, [TOUCH_R2] = {48, 216, 16, 16},
    [TOUCH_START] = {96, 128, 32, 16}};
/* SELECT, MENU and CARD in the text font (8 x 12 cells of its full-width
 * capitals; glyphs.c's retail_cell). The capitals lie on two rows: A..P on
 * row 24 from x = 0 in steps of 8, Q.. on row 36. */
static const char select_text[] = "SELECT", menu_text[] = "MENU", card_text[] = "EDIT";
static const Cell letters[] = {{16, 36, 8, 12}, {32, 24, 8, 12}, {88, 24, 8, 12}, {32, 24, 8, 12}, {16, 24, 8, 12},
                               {24, 36, 8, 12}};
static const Cell menu_letters[] = {{96, 24, 8, 12}, {32, 24, 8, 12}, {104, 24, 8, 12}, {32, 36, 8, 12}};
static const Cell card_letters[] = {{32, 24, 8, 12}, {24, 24, 8, 12}, {64, 24, 8, 12}, {24, 36, 8, 12}};

/* What the drawn buttons are to the disc's, while the game's picture is drawn
 * above the console's resolution (Video > Internal 2x and up): enough that a
 * button is shrunk to its place on a phone, not enlarged. */
enum { LARGE_SCALE = 8 };

static struct {
    int state; /* 0 unread, 1 read, -1 not readable */
    int large; /* the pictures are the drawn ones (touch_pad_large_art.h) */
    DiscArt button[TOUCH_BUTTONS], letter[sizeof(select_text) - 1], menu_letter[sizeof(menu_text) - 1],
            card_letter[sizeof(card_text) - 1];
} art;

static int read_art(void)
{
    int i;
    if (!DiscArt_LoadImage(BOOT_SECTOR, IMAGE_SECTORS, IMAGE_X, IMAGE_Y) ||
        !DiscArt_LoadRect(PALETTE_SECTOR, 0, PALETTE_X, PALETTE_Y, PALETTE_W, PALETTE_H) ||
        !DiscArt_LoadRect(RAMP_SECTOR, 0, RAMP_X, RAMP_Y, RAMP_W, RAMP_H))
        return 0;
    for (i = 0; i < TOUCH_BUTTONS; i++) {
        if (i == TOUCH_SELECT || i >= TOUCH_MENU) continue; /* in the font, or Simple's */
        if (!DiscArt_Cut(&art.button[i], BUTTON_PAGE, 0, 4, cells[i].u, cells[i].v, cells[i].w, cells[i].h,
                         BUTTON_CLUT_X, BUTTON_CLUT_Y))
            return 0;
    }
    for (i = 0; select_text[i]; i++) {
        if (!DiscArt_Cut(&art.letter[i], FONT_PAGE, 0, 4, letters[i].u, letters[i].v, letters[i].w, letters[i].h,
                         RAMP_X, RAMP_Y))
            return 0;
    }
    for (i = 0; menu_text[i]; i++) {
        if (!DiscArt_Cut(&art.menu_letter[i], FONT_PAGE, 0, 4, menu_letters[i].u, menu_letters[i].v,
                         menu_letters[i].w, menu_letters[i].h, RAMP_X, RAMP_Y))
            return 0;
    }
    for (i = 0; card_text[i]; i++) {
        if (!DiscArt_Cut(&art.card_letter[i], FONT_PAGE, 0, 4, card_letters[i].u, card_letters[i].v,
                         card_letters[i].w, card_letters[i].h, RAMP_X, RAMP_Y))
            return 0;
    }
    return 1;
}

void TouchPadArt_Reset(void)
{
    int i;
    for (i = 0; i < TOUCH_BUTTONS; i++) DiscArt_Free(&art.button[i]);
    for (i = 0; select_text[i]; i++) DiscArt_Free(&art.letter[i]);
    for (i = 0; menu_text[i]; i++) DiscArt_Free(&art.menu_letter[i]);
    for (i = 0; card_text[i]; i++) DiscArt_Free(&art.card_letter[i]);
    art.state = 0;
}

/* The drawn pictures in place of the disc's (one that cannot be made, for
 * memory, stays as it is). */
static void take(DiscArt *picture, DiscArt *large)
{
    DiscArt_Free(picture);
    *picture = *large;
}

static void large_art(void)
{
    DiscArt large;
    int i;
    for (i = 0; i < TOUCH_BUTTONS; i++)
        if (art.button[i].pixels && TouchPadArt_LargeButton(&large, (TouchButton)i, LARGE_SCALE))
            take(&art.button[i], &large);
    for (i = 0; select_text[i]; i++)
        if (TouchPadArt_LargeLetter(&large, select_text[i], LARGE_SCALE)) take(&art.letter[i], &large);
    for (i = 0; menu_text[i]; i++)
        if (TouchPadArt_LargeLetter(&large, menu_text[i], LARGE_SCALE)) take(&art.menu_letter[i], &large);
    for (i = 0; card_text[i]; i++)
        if (TouchPadArt_LargeLetter(&large, card_text[i], LARGE_SCALE)) take(&art.card_letter[i], &large);
}

static int ready(void)
{
    int want = Settings_Get(SET_INTERNAL_SCALE) >= 2;
    if (art.state > 0 && art.large != want) TouchPadArt_Reset(); /* the resolution was changed */
    if (!art.state) {
        if (!read_art()) {
            TouchPadArt_Reset();
            art.state = -1;
            fprintf(stderr, "memories-pc: touch controls: the game's button pictures are not on this disc\n");
        } else {
            art.state = 1;
            art.large = want;
            if (want) large_art();
        }
        DiscArt_Reset(); /* the pictures are cut; the private VRAM is not needed again */
    }
    return art.state > 0;
}

/* The texels window column (or row) i of n covers, of a source of s: the one
 * under its centre when enlarged, all it spans when shrunk (disc_art.c). */
static void span(int i, int n, int s, int *first, int *last)
{
    if (n >= s) {
        *first = *last = (int)(((2 * (long long)i + 1) * s) / (2 * (long long)n));
        return;
    }
    *first = (int)((long long)i * s / n);
    *last = (int)((long long)(i + 1) * s / n) - 1;
    if (*last < *first) *last = *first;
}

/* DiscArt_Draw with an opacity (0-255), and turned round left to right. */
static void draw(MenuCanvas *canvas, const DiscArt *picture, int x, int y, int w, int h, unsigned opacity, int mirror)
{
    int i, j;
    if (!picture->pixels || w <= 0 || h <= 0) return;
    for (j = 0; j < h; j++) {
        int top, bottom;
        if (y + j < 0 || y + j >= canvas->height) continue;
        span(j, h, picture->height, &top, &bottom);
        for (i = 0; i < w; i++) {
            int left, right, sx, sy;
            unsigned r = 0, g = 0, b = 0, alpha = 0, total = 0;
            if (x + i < 0 || x + i >= canvas->width) continue;
            span(mirror ? w - 1 - i : i, w, picture->width, &left, &right);
            for (sy = top; sy <= bottom; sy++) {
                for (sx = left; sx <= right; sx++) {
                    uint32_t texel = picture->pixels[sy * picture->width + sx];
                    unsigned solid = texel >> 24;
                    total++;
                    if (!solid) continue;
                    alpha += solid;
                    r += (texel >> 16 & 255) * solid;
                    g += (texel >> 8 & 255) * solid;
                    b += (texel & 255) * solid;
                }
            }
            if (!alpha) continue;
            OverlayText_Blend(canvas, x + i, y + j, (r / alpha) << 16 | (g / alpha) << 8 | b / alpha,
                              alpha * opacity / (255 * total));
        }
    }
}

static void grow(int *x0, int *y0, int *x1, int *y1, int x, int y, int w, int h)
{
    if (x < *x0) *x0 = x;
    if (y < *y0) *y0 = y;
    if (x + w > *x1) *x1 = x + w;
    if (y + h > *y1) *y1 = y + h;
}

/* A frame `thick` pixels round a rectangle, in `color` at `alpha`. */
static void frame(MenuCanvas *canvas, int x, int y, int w, int h, int thick, uint32_t color, unsigned alpha)
{
    int i, j;
    for (j = y - thick; j < y + h + thick; j++) {
        for (i = x - thick; i < x + w + thick; i++) {
            if (i >= x && i < x + w && j >= y && j < y + h) continue;
            OverlayText_Blend(canvas, i, j, color, alpha);
        }
    }
}

static void filled(MenuCanvas *canvas, int x, int y, int w, int h, uint32_t color, unsigned alpha)
{
    int i, j;
    for (j = y; j < y + h; j++) {
        for (i = x; i < x + w; i++) OverlayText_Blend(canvas, i, j, color, alpha);
    }
}

/* The edit's own: a frame round each piece (the selected one's thicker and
 * amber), and its row of controls and the hint line under it, drawn last and
 * over every button. */
void TouchPadArt_DrawEdit(MenuCanvas *canvas, int *x, int *y, int *w, int *h)
{
    const uint32_t white = 0xFFFFFFu, amber = 0xFFB020u, dark = 0x101014u;
    int i, b, bx, by, bw, bh, x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30), pixels;
    const char *hint;
    *x = *y = *w = *h = 0;
    if (!TouchPad_Editing() || !TouchPad_Shown()) return;
    for (b = 0; b < TOUCH_BUTTONS; b++) {
        int thick;
        if (!TouchPad_Rect((TouchButton)b, &bx, &by, &bw, &bh)) continue;
        thick = TouchPad_EditSelected((TouchButton)b) ? 3 : 1;
        frame(canvas, bx, by, bw, bh, thick, thick > 1 ? amber : white, 200);
        thick++; /* a dark line outside it, for a white picture */
        frame(canvas, bx - thick + 1, by - thick + 1, bw + 2 * thick - 2, bh + 2 * thick - 2, 1, dark, 200);
        grow(&x0, &y0, &x1, &y1, bx - thick, by - thick, bw + 2 * thick, bh + 2 * thick);
    }
    for (i = 0; i < TOUCH_EDIT_CONTROLS; i++) {
        int cx, cy, cw, ch;
        const char *name = TouchPad_EditControlName((TouchEditControl)i);
        if (!TouchPad_EditControlRect((TouchEditControl)i, &cx, &cy, &cw, &ch)) continue;
        filled(canvas, cx, cy, cw, ch, dark, 230);
        frame(canvas, cx, cy, cw, ch, 2, white, 220);
        pixels = ch / 2 > 4 ? ch / 2 : 4;
        while (pixels > 4 && OverlayText_Width(name, pixels) > cw * 9 / 10) pixels--; /* a wide font */
        OverlayText_Draw(canvas, cx + (cw - OverlayText_Width(name, pixels)) / 2, cy + ch / 2, cx + cw, name, pixels,
                         white);
        grow(&x0, &y0, &x1, &y1, cx - 2, cy - 2, cw + 4, ch + 4);
    }
    if (TouchPad_EditHint(&hint)) {
        int cx, cy, cw, ch, wide;
        TouchPad_EditControlRect(TOUCH_EDIT_DONE, &cx, &cy, &cw, &ch);
        pixels = ch * 2 / 5 > 4 ? ch * 2 / 5 : 4;
        while (pixels > 4 && OverlayText_Width(hint, pixels) > canvas->width * 9 / 10) pixels--;
        wide = OverlayText_Width(hint, pixels);
        cx = (canvas->width - wide) / 2;
        cy += ch * 5 / 4;
        ch = ch * 3 / 4;
        filled(canvas, cx - ch / 3, cy, wide + ch / 3 * 2, ch, dark, 230);
        OverlayText_Draw(canvas, cx, cy + ch / 2, cx + wide, hint, pixels, white);
        grow(&x0, &y0, &x1, &y1, cx - ch / 3, cy, wide + ch / 3 * 2, ch);
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > canvas->width) x1 = canvas->width;
    if (y1 > canvas->height) y1 = canvas->height;
    if (x1 <= x0 || y1 <= y0) return;
    *x = x0;
    *y = y0;
    *w = x1 - x0;
    *h = y1 - y0;
}

void TouchPadArt_Draw(MenuCanvas *canvas, int *x, int *y, int *w, int *h)
{
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30), i, bx, by, bw, bh;
    int setting = Settings_Get(SET_TOUCH_OPACITY);
    /* Let go, the picture is see-through over what is behind it, by default
     * 150 of 255 as it always was; held, it is twice as solid (so solid by
     * default) and a little smaller, as if pushed in. */
    unsigned light = setting > 0 ? (unsigned)setting * 255 / 100 : 150, held = light * 2 > 255 ? 255 : light * 2;
    if (TouchPad_Style() == TOUCH_STYLE_SIMPLE) {
        TouchPadArt_DrawSimple(canvas, x, y, w, h);
        return;
    }
    *x = *y = *w = *h = 0;
    if (!TouchPad_Shown() || !ready()) return;
    for (i = 0; i < TOUCH_BUTTONS; i++) {
        int down = TouchPad_Held((TouchButton)i), inset;
        unsigned opacity = down ? held : light;
        if (!TouchPad_Rect((TouchButton)i, &bx, &by, &bw, &bh)) continue; /* Simple's only */
        grow(&x0, &y0, &x1, &y1, bx, by, bw, bh);
        inset = down ? bw / 16 : 0;
        if (i == TOUCH_SELECT || i == TOUCH_MENU || i == TOUCH_CARD) {
            const DiscArt *word = i == TOUCH_SELECT ? art.letter : i == TOUCH_MENU ? art.menu_letter : art.card_letter;
            int n = i == TOUCH_SELECT ? (int)(sizeof(select_text) - 1)
                        : i == TOUCH_MENU ? (int)(sizeof(menu_text) - 1) : (int)(sizeof(card_text) - 1),
                k, letter_w = bw / n;
            for (k = 0; k < n; k++)
                draw(canvas, &word[k], bx + k * letter_w + inset / 2, by + inset / 2, letter_w - inset,
                     bh - inset, opacity, 0);
        } else {
            draw(canvas, &art.button[i], bx + inset, by + inset * bh / bw, bw - 2 * inset, bh - 2 * inset * bh / bw,
                 opacity, i == TOUCH_LEFT);
        }
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > canvas->width) x1 = canvas->width;
    if (y1 > canvas->height) y1 = canvas->height;
    if (x1 <= x0 || y1 <= y0) return;
    *x = x0;
    *y = y0;
    *w = x1 - x0;
    *h = y1 - y0;
}
