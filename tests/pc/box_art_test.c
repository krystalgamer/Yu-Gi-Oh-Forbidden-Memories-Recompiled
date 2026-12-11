/* The replay strip's art (src/pc/cards/box_art.c) off the real game files: game/DATA/WA_MRG.MRG and game/SLUS_014.11 under
 * the source folder, or under MEMORIES_BOX_ART_GAME_DIR (skipped when they are not there). The campaign's text box must come
 * out as the game draws it: 320 x 88, its stone frame opaque and grey, its fill a dark blue, its corners' outside clear; cut
 * in three; the yellow ramp the font's. MEMORIES_BOX_ART_SHEET=<file.ppm> writes the strip as hud.c lays it (the box cut
 * short, over a green ground) to look at. */
#include "pc/cards/box_art.h"
#include "pc/sdk/disc.h"
#include "pc/text/overlay_text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MEMORIES_SOURCE_DIR
#define MEMORIES_SOURCE_DIR "."
#endif
#define WA_LBA 5000
#define EXE_LBA 900000

static FILE *wa, *exe;
static long wa_size, exe_size;
static int reads, failures;

#define CHECK(condition)                                                                          \
    do {                                                                                          \
        if (!(condition)) {                                                                       \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);               \
            failures++;                                                                           \
        }                                                                                         \
    } while (0)

int Memories_DiscFileInfo(const char *path, int *lba, unsigned *size)
{
    if (wa && !strcmp(path, DISC_ART_WA_PATH)) {
        *lba = WA_LBA;
        *size = (unsigned)wa_size;
        return 0;
    }
    if (exe && !strcmp(path, "\\SLUS_014.11;1")) {
        *lba = EXE_LBA;
        *size = (unsigned)exe_size;
        return 0;
    }
    return -1;
}

int Memories_DiscReadSectors(int lba, int sectors, void *out)
{
    FILE *file = lba >= EXE_LBA ? exe : wa;
    reads++;
    if (!file || fseek(file, (long)(lba - (lba >= EXE_LBA ? EXE_LBA : WA_LBA)) * 2048, SEEK_SET)) return 0;
    return (int)fread(out, 2048, (size_t)sectors, file);
}

/* The opaque canvas's blend of overlay_text.c. */
void OverlayText_Blend(const MenuCanvas *canvas, int x, int y, uint32_t color, unsigned alpha)
{
    uint32_t *at, under;
    if (x < 0 || y < 0 || x >= canvas->width || y >= canvas->height || !alpha) return;
    at = canvas->pixels + (size_t)y * (size_t)canvas->stride + (size_t)x;
    under = *at;
#define MIX(shift) ((((color >> shift) & 255) * alpha + ((under >> shift) & 255) * (255 - alpha)) / 255)
    *at = 0xFF000000u | MIX(16) << 16 | MIX(8) << 8 | MIX(0);
#undef MIX
}

static uint32_t at(const DiscArt *art, int x, int y) { return art->pixels[y * art->width + x]; }
static unsigned red(uint32_t c) { return c >> 16 & 255; }
static unsigned green(uint32_t c) { return c >> 8 & 255; }
static unsigned blue(uint32_t c) { return c & 255; }

static void write_sheet(const char *path)
{
    enum { W = 320, H = 54 };
    static uint32_t pixels[W * H];
    MenuCanvas canvas = {pixels, W, W, H, 0};
    FILE *out;
    int i, x, y, band = 38 - BOX_ART_TOP_H - BOX_ART_BOTTOM_H;
    for (i = 0; i < W * H; i++) pixels[i] = 0xFF2A5A34u;
    DiscArt_Draw(&canvas, BoxArt_Part(0), 0, 8, W, BOX_ART_TOP_H);
    DiscArt_Draw(&canvas, BoxArt_Part(1), 0, 8 + BOX_ART_TOP_H, W, band);
    DiscArt_Draw(&canvas, BoxArt_Part(2), 0, 8 + BOX_ART_TOP_H + band, W, BOX_ART_BOTTOM_H);
    for (y = 8 + 16; y < 8 + 22; y++)
        for (x = 22; x < 140; x++) OverlayText_Blend(&canvas, x, y, BoxArt_Ramp(15 - (y - 24) / 2), 255);
    out = fopen(path, "wb");
    if (!out) return;
    fprintf(out, "P6\n%d %d\n255\n", W, H);
    for (i = 0; i < W * H; i++) {
        unsigned char rgb[3] = {(unsigned char)red(pixels[i]), (unsigned char)green(pixels[i]), (unsigned char)blue(pixels[i])};
        fwrite(rgb, 1, 3, out);
    }
    fclose(out);
}

int main(void)
{
    const char *dir = getenv("MEMORIES_BOX_ART_GAME_DIR"), *sheet = getenv("MEMORIES_BOX_ART_SHEET");
    char path[1024];
    const DiscArt *top, *band, *bottom;
    int before, x, y, stone = 0;

    /* No disc: nothing, and the failure is kept. */
    CHECK(!BoxArt_Ready() && !BoxArt_Part(0) && !BoxArt_Ramp(15));
    BoxArt_Reset();

    if (!dir || !*dir) dir = MEMORIES_SOURCE_DIR "/game";
    snprintf(path, sizeof(path), "%s/DATA/WA_MRG.MRG", dir);
    wa = fopen(path, "rb");
    snprintf(path, sizeof(path), "%s/SLUS_014.11", dir);
    exe = fopen(path, "rb");
    if (!wa || !exe) {
        printf("box art: no %s/DATA/WA_MRG.MRG and SLUS_014.11, skipped\n", dir);
        return 77;
    }
    fseek(wa, 0, SEEK_END);
    wa_size = ftell(wa);
    fseek(exe, 0, SEEK_END);
    exe_size = ftell(exe);
    CHECK(BoxArt_Ready());
    before = reads;
    CHECK(BoxArt_Ready() && reads == before);   /* read once */
    top = BoxArt_Part(0);
    band = BoxArt_Part(1);
    bottom = BoxArt_Part(2);
    CHECK(top && band && bottom && !BoxArt_Part(3));
    if (!top || !band || !bottom) return 1;
    CHECK(top->width == BOX_ART_W && top->height == BOX_ART_TOP_H);
    CHECK(band->width == BOX_ART_W && band->height == BOX_ART_BAND_H);
    CHECK(bottom->width == BOX_ART_W && bottom->height == BOX_ART_BOTTOM_H);
    /* The band: stone at both sides (opaque, grey: no channel far from the others), the dark blue fill between. */
    for (y = 0; y < BOX_ART_BAND_H; y++)
        for (x = 0; x < 16; x++) {
            const uint32_t left = at(band, x, y), right = at(band, BOX_ART_W - 1 - x, y);
            stone += (left >> 24) && (right >> 24);
        }
    CHECK(stone > 16 * BOX_ART_BAND_H * 3 / 4);
    for (x = 40; x < 280; x += 20) {
        const uint32_t fill = at(band, x, BOX_ART_BAND_H / 2);
        CHECK((fill >> 24) && blue(fill) > red(fill) && blue(fill) > green(fill) && blue(fill) < 0x80);
    }
    /* The top's stone runs the whole width; the strip's first and last lines are drawn (the sheet's clear last lines are
     * left out), so its stone sits on the picture's foot and nothing of the picture shows under it. */
    for (x = 16; x < BOX_ART_W - 16; x += 8) {
        CHECK(at(top, x, BOX_ART_TOP_H / 2) >> 24);
        CHECK(at(top, x, 0) >> 24);
        CHECK(at(bottom, x, BOX_ART_BOTTOM_H - 1) >> 24);
    }
    /* The yellow ramp: no blue, lighter as it goes. */
    CHECK(BoxArt_Ramp(15) && !blue(BoxArt_Ramp(15)) && red(BoxArt_Ramp(15)) > red(BoxArt_Ramp(8)) && !BoxArt_Ramp(16));
    if (sheet && *sheet) write_sheet(sheet);
    fclose(wa);
    fclose(exe);
    if (failures) {
        fprintf(stderr, "box art: %d failed\n", failures);
        return 1;
    }
    printf("box art: ok\n");
    return 0;
}
