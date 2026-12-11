#include "hud.h"
#include "log.h"
#include "recorder.h"
#include "replay_remote.h"
#include "replay_strip.h"
#include "pc/cards/box_art.h"
#include "pc/cards/rank_art.h"
#include "pc/cards/font_art.h"
#include "pc/text/overlay_text.h"
#include "pc/cards/fusion_helper.h"
#include "pc/cards/free_duel_progress.h"
#include "pc/cards/rank_meter.h"
#include "pc/audio/spu.h"
#include "pc/mods/modapi.h"
#include "pc/mods/mods.h"
#include "pc/guest/state.h"
#include "pc/platform/platform.h"
#include "pc/platform/settings.h"
#include "pc/platform/title_screen.h"
#include "pc/saves/deck_menu.h"
#include "pc/saves/save_menu.h"
#include "pc/sdk/disc.h"
#include "pc/sdk/display.h"
#include <stdio.h>
#include <string.h>

static struct { int x, y, w, h; } bounds, others;
/* The mods' overlays when Hud_DrawMods drew them ahead of the next Hud_Draw:
 * what they covered. */
static struct { int drawn, x, y, w, h; } mods_first;

static uint32_t blend(uint32_t under, uint32_t over, unsigned alpha)
{
    unsigned inverse = 255 - alpha;
    unsigned r = ((over >> 16 & 255) * alpha + (under >> 16 & 255) * inverse) / 255;
    unsigned g = ((over >> 8 & 255) * alpha + (under >> 8 & 255) * inverse) / 255;
    unsigned b = ((over & 255) * alpha + (under & 255) * inverse) / 255;
    unsigned a = alpha + (under >> 24) * inverse / 255;
    return a << 24 | r << 16 | g << 8 | b;
}

static void panel(MenuCanvas *canvas, int x, int y, int w, int h)
{
    int row, column;
    for (row = y; row < y + h && row < canvas->height; row++) {
        for (column = x; column < x + w && column < canvas->width; column++) {
            uint32_t *pixel = canvas->pixels + (size_t)row * (size_t)canvas->stride + (size_t)column;
            *pixel = blend(*pixel, 0x101216u, 210);
        }
    }
}

static void text(MenuCanvas *canvas, int x, int *y, const char *value)
{
    int s = Menu_Scale();
    Menu_DrawText(canvas, x, *y + 8 * s, value, 0xf2f2f4u);
    *y += 17 * s;
}

static void draw_stats(MenuCanvas *canvas)
{
    const FrameStats *stats = Memories_FrameStats();
    char line[512], rate[32] = "";
    int level = Settings_Get(SET_SHOW_HUD), y, queued, lba, music = 0, sfx = 0, v, s = Menu_Scale();
    unsigned underruns, bytes_per_second, fifo_queued, fifo_skipped;
    const char *tail[8];
    int tail_count, i;
    bounds.x = bounds.y = bounds.w = bounds.h = 0;
    if (!level || !canvas || !canvas->pixels) return;
    if (Platform_ClockRate() == 0) snprintf(rate, sizeof(rate), " [paused]");
    else if (Platform_ClockRate() == -1) snprintf(rate, sizeof(rate), " [uncapped]");
    else if (Platform_ClockRate() != 100) snprintf(rate, sizeof(rate), " [%d%%]", Platform_ClockRate());
    snprintf(line, sizeof(line), "%u.%u fps%s, %u.%u shown", stats->fps_tenths / 10, stats->fps_tenths % 10, rate,
             stats->shown_tenths / 10, stats->shown_tenths % 10);
    if (level == 1) {
        bounds.w = Menu_TextWidth(line) + 16 * s;
        bounds.h = 24 * s;
        bounds.x = canvas->width - bounds.w - 6 * s;
        bounds.y = 4 * s;
        panel(canvas, bounds.x, bounds.y, bounds.w, bounds.h);
        Menu_DrawText(canvas, bounds.x + 8 * s, bounds.y + 12 * s, line, 0xf2f2f4u);
        return;
    }
    bounds.x = 8 * s;
    bounds.y = Menu_Height() + 8 * s;
    bounds.w = canvas->width < 620 * s ? canvas->width - 16 * s : 612 * s;
    bounds.h = 300 * s;
    panel(canvas, bounds.x, bounds.y, bounds.w, bounds.h);
    y = bounds.y + 8 * s;
    text(canvas, bounds.x + 10 * s, &y, line);
    snprintf(line, sizeof(line), "frame %u / VBlank %u", Memories_PresentedFrames(), Platform_VBlankCount());
    text(canvas, bounds.x + 10 * s, &y, line);
    snprintf(line, sizeof(line), "game %u us (max %u), present %u us (max %u)", stats->game_us,
             stats->game_max_us, stats->present_us, stats->present_max_us);
    text(canvas, bounds.x + 10 * s, &y, line);
    snprintf(line, sizeof(line), "missed VBlanks %u/120; DrawOTag %u words, %u us; present cap %d (%u us)",
             stats->missed_vblanks, stats->draw_words, stats->draw_us, Platform_PresentCap(),
             Platform_PresentPeriodUs());
    text(canvas, bounds.x + 10 * s, &y, line);
    /* While a replay records or plays, the device plays the game's frames
     * from the stepped mixer's FIFO: its own fill and counts. */
    if (Platform_AudioFifoStats(&fifo_queued, NULL, &underruns, &fifo_skipped)) {
        snprintf(line, sizeof(line), "audio FIFO %u ms queued, underruns %u, skipped %u frames",
                 fifo_queued * 1000u / 44100u, underruns, fifo_skipped);
    } else {
        Platform_AudioStats(&queued, &underruns);
        snprintf(line, sizeof(line), "audio queued %d frames, late callbacks %u", queued, underruns);
    }
    text(canvas, bounds.x + 10 * s, &y, line);
    Memories_DiscStats(&lba, &bytes_per_second);
    snprintf(line, sizeof(line), "disc LBA %d, %u bytes/s", lba, bytes_per_second);
    text(canvas, bounds.x + 10 * s, &y, line);
    for (v = 0; v < SPU_VOICES; v++) if (Spu_KeyStatus((unsigned)v)) {
        if (v < 20) music++; else sfx++;
    }
    snprintf(line, sizeof(line), "voices music %d, SFX %d; clock %d; state slot %d (loaded %d)",
             music, sfx, Platform_ClockRate(), Platform_StateSlot(), Memories_LastStateSlot());
    text(canvas, bounds.x + 10 * s, &y, line);
    tail_count = Log_Tail(8, tail);
    for (i = 0; i < tail_count; i++) {
        snprintf(line, sizeof(line), "%.90s", tail[i]);
        line[strcspn(line, "\n")] = 0;
        Menu_TextTrim(line);
        text(canvas, bounds.x + 10 * s, &y, line);
    }
}

/* One rectangle over what has been drawn so far and x, y, w, h: into the
 * HUD's bounds, and when it is not the mods' into `others` too. */
static void grow(int *bx, int *by, int *bw, int *bh, int x, int y, int w, int h)
{
    if (!w || !h) return;
    if (*bw && *bh) {
        int right = *bx + *bw > x + w ? *bx + *bw : x + w;
        int bottom = *by + *bh > y + h ? *by + *bh : y + h;
        x = *bx < x ? *bx : x;
        y = *by < y ? *by : y;
        w = right - x;
        h = bottom - y;
    }
    *bx = x; *by = y; *bw = w; *bh = h;
}

static void cover(int x, int y, int w, int h)
{
    grow(&bounds.x, &bounds.y, &bounds.w, &bounds.h, x, y, w, h);
    grow(&others.x, &others.y, &others.w, &others.h, x, y, w, h);
}

static void cover_mods(int x, int y, int w, int h)
{
    grow(&bounds.x, &bounds.y, &bounds.w, &bounds.h, x, y, w, h);
}

void Hud_DrawMods(MenuCanvas *canvas)
{
    Mods_DrawOverlay(canvas, Menu_Scale(), Menu_DrawTextScaled, Menu_TextWidthScaled, &mods_first.x, &mods_first.y,
                     &mods_first.w, &mods_first.h);
    mods_first.drawn = 1;
}

void Hud_ListMods(MenuCanvas *canvas)
{
    int x, y, w, h;
    Mods_DrawOverlay(canvas, Menu_Scale(), Menu_DrawTextScaled, Menu_TextWidthScaled, &x, &y, &w, &h);
}

/* A replay in play that has parted from its recording (recorder.c, the out-of-step check): a red "!" and the frame
 * it parted at, in the game's own font (font_art.h) at the picture's top right, for the rest of the play. Host-drawn
 * and never in VRAM, so it cannot reach the hash. Under the statistics' panel when that one is there (it sits at the
 * window's top right too): below it. */
enum { PARTED_MIDDLE = 9, PARTED_MARGIN = 3 };
static struct { int x, y, w, h; } stats_box; /* the statistics' panel as draw_stats left it, before the other overlays grew `bounds` */

static void draw_parted(MenuCanvas *canvas, int *x, int *y, int *w, int *h)
{
    unsigned frame;
    char text[24];
    FontArtView picture;
    int middle = PARTED_MIDDLE;
    *x = *y = *w = *h = 0;
    if (Recorder_ReplayState(&frame) != 2) return;
    FusionHelper_GetViewport(&picture.x, &picture.y, &picture.w, &picture.h);
    if (picture.w <= 0 || picture.h <= 0) return;
    picture.width_2d = Platform_Widescreen() ? 426 : 320;
    /* Under the level-1 statistics' panel, which the stats drew first (stats_box). */
    if (Settings_Get(SET_SHOW_HUD) == 1 && stats_box.w && stats_box.h && stats_box.y + stats_box.h > picture.y)
        middle = (stats_box.y + stats_box.h - picture.y) * 240 / picture.h + PARTED_MIDDLE;
    snprintf(text, sizeof(text), "!%u", frame);
    FontArt_Draw(canvas, &picture, 160 + picture.width_2d / 2 - PARTED_MARGIN, middle, text, FONT_ART_RED, x, y, w, h);
}

/* The replay remote's timeline strip (replay_strip.h): the campaign's own text box (box_art.h) cut short at the foot of the
 * picture, as wide as the game's boxes are (the 2D's 320, centred in widescreen), with the played part of the play in the
 * font's yellow ramp, a dimmer part where a running jump heads, and the time in the font's white digits. Host-drawn and
 * never in VRAM, as the out-of-step mark (which keeps its place at the top right), so it cannot reach the hash. */
static const unsigned char strip_ramp[REPLAY_STRIP_BAR_H] = {15, 14, 13, 12, 10, 8}; /* the bar's rows, lit from above */
enum { STRIP_DIM_ALPHA = 96 };

static int strip_x(const FontArtView *view, int x) { return view->x + view->w / 2 + (x - 160) * view->w / view->width_2d; }
static int strip_y(const FontArtView *view, int y) { return view->y + y * view->h / 240; }

/* The box's piece `part` into game picture rows top..top+h, the box's width. */
static void strip_part(MenuCanvas *canvas, const FontArtView *view, int part, int left, int top, int h)
{
    const int x0 = strip_x(view, left), x1 = strip_x(view, left + REPLAY_STRIP_W);
    const int y0 = strip_y(view, top), y1 = strip_y(view, top + h);
    DiscArt_Draw(canvas, BoxArt_Part(part), x0, y0, x1 - x0, y1 - y0);
}

/* The bar's rows from `from` to `to` (game picture x from the box's left), in the yellow ramp at `alpha`. */
static void strip_fill(MenuCanvas *canvas, const FontArtView *view, int left, int top, const ReplayStripLayout *layout,
                       int from, int to, unsigned alpha)
{
    int row, x, y;
    if (to <= from) return;
    for (row = layout->bar_top; row < layout->bar_bottom; row++) {
        const uint32_t color = BoxArt_Ramp(strip_ramp[row - layout->bar_top]);
        const int y0 = strip_y(view, top + row), y1 = strip_y(view, top + row + 1);
        const int x0 = strip_x(view, left + from), x1 = strip_x(view, left + to);
        for (y = y0 < 0 ? 0 : y0; y < y1 && y < canvas->height; y++)
            for (x = x0 < 0 ? 0 : x0; x < x1 && x < canvas->width; x++) OverlayText_Blend(canvas, x, y, color, alpha);
    }
}

static void draw_strip(MenuCanvas *canvas, int *x, int *y, int *w, int *h)
{
    ReplayRemoteStrip strip;
    ReplayStripLayout layout;
    FontArtView picture;
    int left, top, band, tx, ty, tw, th, x0, y0, x1, y1, boxed;
    *x = *y = *w = *h = 0;
    if (!ReplayRemote_Strip(&strip)) return;
    FusionHelper_GetViewport(&picture.x, &picture.y, &picture.w, &picture.h);
    if (picture.w <= 0 || picture.h <= 0 || !FontArt_Ready()) return;
    /* A disc whose box cannot be read (said once in the log): the duel rank's stone plate, stretched, instead. */
    boxed = BoxArt_Ready();
    if (!boxed && !RankArt_Ready()) return;
    picture.width_2d = Platform_Widescreen() ? 426 : 320;
    ReplayStrip_Layout(&strip, &layout);
    left = 160 - REPLAY_STRIP_W / 2;
    top = 240 - REPLAY_STRIP_H;
    if (boxed) {
        band = REPLAY_STRIP_H - BOX_ART_TOP_H - BOX_ART_BOTTOM_H;
        strip_part(canvas, &picture, 0, left, top, BOX_ART_TOP_H);
        strip_part(canvas, &picture, 1, left, top + BOX_ART_TOP_H, band);
        strip_part(canvas, &picture, 2, left, top + BOX_ART_TOP_H + band, BOX_ART_BOTTOM_H);
    } else {
        x0 = strip_x(&picture, left);
        y0 = strip_y(&picture, top);
        DiscArt_Draw(canvas, RankArt_Plate(), x0, y0, strip_x(&picture, left + REPLAY_STRIP_W) - x0,
                     strip_y(&picture, top + REPLAY_STRIP_H) - y0);
    }
    strip_fill(canvas, &picture, left, top, &layout, layout.bar_left, layout.played, 255);
    strip_fill(canvas, &picture, left, top, &layout, layout.dim_left, layout.dim_right, STRIP_DIM_ALPHA);
    FontArt_Draw(canvas, &picture, left + layout.text_right, top + layout.text_middle, layout.text, FONT_ART_WHITE, &tx, &ty,
                 &tw, &th);
    x0 = strip_x(&picture, left);
    y0 = strip_y(&picture, top);
    x1 = strip_x(&picture, left + REPLAY_STRIP_W);
    y1 = strip_y(&picture, top + REPLAY_STRIP_H);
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

/* The statistics, the fusion helper, duel rank and Free Duel progress, the
 * mods' overlays (unless Hud_DrawMods drew them first), then the save slot or
 * deck menu over them. */
void Hud_Draw(MenuCanvas *canvas)
{
    int x, y, w, h, mods_drawn = mods_first.drawn;
    unsigned hidden = Mods_HiddenHud(); /* parts a mod hides (host->hide_hud) */
    mods_first.drawn = 0;
    draw_stats(canvas);
    others = bounds; /* the statistics' */
    stats_box.x = bounds.x; stats_box.y = bounds.y; stats_box.w = bounds.w; stats_box.h = bounds.h;
    if (mods_drawn) cover_mods(mods_first.x, mods_first.y, mods_first.w, mods_first.h);
    if (!(hidden & MEMORIES_HUD_FUSION_HELPER)) {
        FusionHelper_Draw(canvas, &x, &y, &w, &h);
        cover(x, y, w, h);
    }
    if (!(hidden & MEMORIES_HUD_RANK)) {
        RankMeter_Draw(canvas, &x, &y, &w, &h);
        cover(x, y, w, h);
    }
    if (!(hidden & MEMORIES_HUD_FREE_DUEL_PROGRESS)) {
        FreeDuelProgress_Draw(canvas, &x, &y, &w, &h);
        cover(x, y, w, h);
    }
    TitleScreen_Draw(canvas, &x, &y, &w, &h);
    cover(x, y, w, h);
    draw_parted(canvas, &x, &y, &w, &h);
    cover(x, y, w, h);
    draw_strip(canvas, &x, &y, &w, &h);
    cover(x, y, w, h);
    if (!mods_drawn) {
        Mods_DrawOverlay(canvas, Menu_Scale(), Menu_DrawTextScaled, Menu_TextWidthScaled, &x, &y, &w, &h);
        cover_mods(x, y, w, h);
    }
    SaveMenu_Draw(canvas, &x, &y, &w, &h);
    if (!w || !h) DeckMenu_Draw(canvas, &x, &y, &w, &h);
    cover(x, y, w, h);
}

/* The strip's, and where the picture is while it shows: a picture that changes its size or place (a screen of another
 * height) moves the strip, whose old place must be drawn again. */
static unsigned strip_signature(void)
{
    int x, y, w, h;
    unsigned shown = ReplayRemote_StripSignature(), signature;
    if (!shown) return 0;
    FusionHelper_GetViewport(&x, &y, &w, &h);
    /* ...and the 2D's width it is laid out in (widescreen), which moves it within the same picture. */
    signature = shown ^ ((unsigned)x * 73856093u) ^ ((unsigned)y * 19349663u) ^ ((unsigned)w * 83492791u) ^
                ((unsigned)h * 2654435761u) ^ ((unsigned)Platform_Widescreen() * 40503u);
    return signature ? signature : 1u;   /* 0 is "no strip" */
}

static unsigned parted_signature(void)
{
    unsigned frame;
    return Recorder_ReplayState(&frame) == 2 ? frame * 2u + 1u : 0;
}

static unsigned stats_signature(void)
{
    const FrameStats *stats = Memories_FrameStats();
    int level = Settings_Get(SET_SHOW_HUD);
    if (!level) return 0;
    if (level == 2) return Memories_PresentedFrames() * 4u + 2u;
    return (stats->fps_tenths * 4096u + stats->shown_tenths) * 512u + (unsigned)(Platform_ClockRate() + 1) * 4u + 1u;
}

unsigned Hud_OtherSignature(void)
{
    unsigned hidden = Mods_HiddenHud();
    return stats_signature() ^ SaveMenu_Signature() * 2654435761u ^ DeckMenu_Signature() * 40503u ^
           (hidden & MEMORIES_HUD_FUSION_HELPER ? 0 : FusionHelper_Signature()) * 16777619u ^
           (hidden & MEMORIES_HUD_RANK ? 0 : RankMeter_Signature()) * 3266489917u ^ hidden * 2654435741u ^
           (hidden & MEMORIES_HUD_FREE_DUEL_PROGRESS ? 0 : FreeDuelProgress_Signature()) * 2654435789u ^
           TitleScreen_Signature() * 2166136261u ^ parted_signature() * 2654435723u ^
           strip_signature() * 2246822507u;
}

unsigned Hud_ModsSignature(void)
{
    return Mods_OverlaySignature(Memories_PresentedFrames()) * 2246822519u;
}

unsigned Hud_Signature(void)
{
    return Hud_OtherSignature() ^ Hud_ModsSignature();
}

void Hud_Bounds(int *x, int *y, int *w, int *h)
{
    *x = bounds.x; *y = bounds.y; *w = bounds.w; *h = bounds.h;
}

void Hud_OtherBounds(int *x, int *y, int *w, int *h)
{
    *x = others.x; *y = others.y; *w = others.w; *h = others.h;
}
