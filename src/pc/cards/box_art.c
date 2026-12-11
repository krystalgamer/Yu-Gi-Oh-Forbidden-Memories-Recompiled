/* The campaign's text box off the disc (box_art.h). Where each piece comes from is what the game's own code gives:
 * Campaign_LoadScenePackageStage places the package's image and palette, and the object Campaign_CreatePrimaryDisplayObject
 * makes (a sprite of bank 0, record 0, variant 0, color word 13, texture 0x100) walks the executable's display resource as
 * DisplayObject_UpdateCommandStream does and is drawn as DisplayObject_RenderSpriteSheet draws a sheet. */
#include "box_art.h"
#include "game/file_constants.h"
#include "pc/sdk/disc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The campaign scene package (Campaign_LoadScenePackage's request): 16 sectors of image from VRAM 0x340, 0, then a sector
 * whose first 512 bytes are the 256 x 1 palette uploaded at 0x100, 0xF0. */
enum {
    SCENE_IMAGE_SECTORS = 16, SCENE_IMAGE_X = 0x340, SCENE_IMAGE_Y = 0,
    SCENE_PALETTE_SECTOR = FILE_WA_CAMPAIGN_SCENE_START_SECTOR + SCENE_IMAGE_SECTORS,
    SCENE_PALETTE_X = 0x100, SCENE_PALETTE_Y = 0xF0, SCENE_PALETTE_W = 0x100, SCENE_PALETTE_H = 1
};
/* The object: DisplayObject_ConfigureSpriteResource's color word 13 (texture page 13, VRAM 0x340, 0) and texture 0x100 (palette
 * x 0x100, y 0xF0), resource indices 0, 0, 0. Its resource is the executable's tail data (tail_data_start, 0x801AC000, which
 * DisplayObject_AcquireSlot gives every object), read from the executable's file: a PS-X EXE's header is 0x800 bytes and it
 * loads at 0x80010000. */
#define BOX_ART_EXE_PATH "\\SLUS_014.11;1"
enum {
    OBJECT_PAGE = 13, OBJECT_CLUT_X = 0x100, OBJECT_CLUT_Y = 0xF0, OBJECT_RECORD = 0, OBJECT_VARIANT = 0,
    RESOURCE_FILE_OFFSET = 0x801AC000 - 0x80010000 + 0x800, SECTOR = 2048, RESOURCE_SECTORS = 2,
    RESOURCE_BYTES = RESOURCE_SECTORS * SECTOR
};

/* The font's text color ramps (font_art.c): the boot package's 51st sector, 16 x 8 words at 0x280, 0xE8, a row a color. */
enum { RAMP_SECTOR = 0x1690 + 50, RAMP_X = 0x280, RAMP_Y = 0xE8, RAMP_W = 16, RAMP_H = 8 };

static struct {
    int state; /* 0 unread, 1 read, -1 not readable */
    DiscArt part[3];
    uint32_t ramp[RAMP_W]; /* the yellow ramp's colors, 0xRRGGBB */
    int ramp_read;         /* ...read (kept when the box could not be: BoxArt_Ramp after a failed BoxArt_Ready) */
} art;

static int page_x(int page) { return (page & 0xF) * 64; }
static int page_y(int page) { return (page >> 4 & 1) * 256; }

static int u16_at(const unsigned char *bytes, int at)
{
    return at >= 0 && at + 1 < RESOURCE_BYTES ? bytes[at] | bytes[at + 1] << 8 : -1;
}

/* The executable's display resource, its first RESOURCE_BYTES (the box's sheet is in its first sector). */
static int read_resource(unsigned char *resource)
{
    int lba;
    unsigned size;
    if (Memories_DiscFileInfo(BOX_ART_EXE_PATH, &lba, &size) != 0 || lba < 0 ||
        size < (unsigned)(RESOURCE_FILE_OFFSET + RESOURCE_BYTES))
        return 0;
    return Memories_DiscReadSectors(lba + RESOURCE_FILE_OFFSET / SECTOR, RESOURCE_SECTORS, resource) == RESOURCE_SECTORS;
}

/* DisplayObject_UpdateCommandStream's three-level offset chain, then the stream's first command (a frame count and the
 * sheet's offset), as rank_art.c walks the result screen's. -1 if the resource does not have it. */
static int sheet_offset(const unsigned char *resource)
{
    int level1 = u16_at(resource, 0), level2, stream;
    if (level1 < 0) return -1;
    level2 = u16_at(resource, level1 + OBJECT_RECORD * 2);
    if (level2 < 0) return -1;
    stream = u16_at(resource, level2 + OBJECT_VARIANT * 2);
    if (stream < 0 || stream >= RESOURCE_BYTES || resource[stream] >= 0xF0) return -1;
    return u16_at(resource, stream + 1);
}

/* `piece` over `whole` (BOX_ART_W x BOX_ART_H) with its top left at x, y; its transparent texels leave what is there. */
static void put(uint32_t *whole, const DiscArt *piece, int x, int y, int flip)
{
    int i, j;
    for (j = 0; j < piece->height; j++) {
        for (i = 0; i < piece->width; i++) {
            const uint32_t texel = piece->pixels[j * piece->width + (flip ? piece->width - 1 - i : i)];
            const int X = x + i, Y = y + j;
            if ((texel >> 24) && X >= 0 && Y >= 0 && X < BOX_ART_W && Y < BOX_ART_H) whole[Y * BOX_ART_W + X] = texel;
        }
    }
}

/* The sheet's parts into `whole`, as DisplayObject_RenderSpriteSheet draws them at the object's place: the parts listed
 * first are drawn on top (so they go in last), each at its offset from the place (ten-bit offsets with flag 0x10, their top
 * bits in the cell and size words), its texels at its cell of the page (plus the cell's page step and u's), through the
 * palette the header names, moved by the part's own step when a flag of 0xE0 is set (the object has none of its own). */
static int draw_sheet(uint32_t *whole, const unsigned char *resource, int sheet)
{
    int count, flags, header_page, header_clut, k;
    if (sheet < 0 || sheet + 4 > RESOURCE_BYTES) return 0;
    count = resource[sheet];
    flags = resource[sheet + 1];
    header_page = resource[sheet + 2];
    header_clut = resource[sheet + 3];
    if (count <= 0 || sheet + 4 + count * 6 > RESOURCE_BYTES) return 0;
    for (k = count - 1; k >= 0; k--) {
        const unsigned char *part = resource + sheet + 4 + k * 6;
        int dx = part[0], dy = part[1], cell = part[2] | part[3] << 8, size = part[4] | part[5] << 8;
        int w = ((size >> 2) & 0x78) + 8, h = ((size >> 6) & 0x78) + 8;
        int page = OBJECT_PAGE + header_page, u = (cell & 0x1F) << 3, v = (cell & 0x3E0) >> 2;
        int clut_x = OBJECT_CLUT_X + ((header_clut & 0xF) << 4), clut_y = OBJECT_CLUT_Y + (header_clut >> 4);
        DiscArt piece;
        if (flags & 0x10) {
            dx |= (cell & 0xC000) >> 6;
            dy |= (size & 0xC000) >> 6;
            if (dx & 0x200) dx -= 0x400;
            if (dy & 0x200) dy -= 0x400;
        } else {
            if (dx > 127) dx -= 256;
            if (dy > 127) dy -= 256;
        }
        if (flags & 0xE0) {
            int value = (clut_x & 0xFF) + ((size & 0xF) << 4);
            page += (cell >> 10) & 7;
            clut_x = (clut_x & 0x300) | (value & 0xFF);
            clut_y += value >> 8;
        }
        page += u >> 8;
        if (!DiscArt_Cut(&piece, page_x(page), page_y(page), 4, u & 0xFF, v, w, h, clut_x, clut_y)) return 0;
        put(whole, &piece, BOX_ART_LEFT + dx, BOX_ART_TOP + dy, (cell & 0x2000) != 0);
        DiscArt_Free(&piece);
    }
    return 1;
}

/* Rows `top` to `top + h` of the whole frame, as a picture of their own; turned over (its last row first) when `flip`. */
static int rows(DiscArt *out, const uint32_t *whole, int top, int h, int flip)
{
    int row;
    out->pixels = malloc((size_t)BOX_ART_W * (size_t)h * sizeof(*out->pixels));
    if (!out->pixels) return 0;
    out->width = BOX_ART_W;
    out->height = h;
    for (row = 0; row < h; row++)
        memcpy(out->pixels + (size_t)row * BOX_ART_W, whole + (size_t)(top + (flip ? h - 1 - row : row)) * BOX_ART_W,
               (size_t)BOX_ART_W * sizeof(*out->pixels));
    return 1;
}

static int read_art(void)
{
    static unsigned char resource[RESOURCE_BYTES];
    uint32_t *whole;
    int ok, i;
    /* The ramp first, on its own: a strip with no box (the stone plate, hud.c) still fills its bar with it. */
    if (DiscArt_LoadRect(RAMP_SECTOR, 0, RAMP_X, RAMP_Y, RAMP_W, RAMP_H)) {
        for (i = 0; i < RAMP_W; i++) {
            const uint16_t word = DiscArt_Word(RAMP_X + i, RAMP_Y + BOX_ART_RAMP_ROW);
            const unsigned r = word & 31, g = word >> 5 & 31, b = word >> 10 & 31;
            art.ramp[i] = (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
        }
        art.ramp_read = 1;
    }
    if (!DiscArt_LoadImage(FILE_WA_CAMPAIGN_SCENE_START_SECTOR, SCENE_IMAGE_SECTORS, SCENE_IMAGE_X, SCENE_IMAGE_Y) ||
        !DiscArt_LoadRect(SCENE_PALETTE_SECTOR, 0, SCENE_PALETTE_X, SCENE_PALETTE_Y, SCENE_PALETTE_W, SCENE_PALETTE_H) ||
        !read_resource(resource))
        return 0;
    whole = calloc((size_t)BOX_ART_W * BOX_ART_H, sizeof(*whole));
    if (!whole) return 0;
    /* The top is the bottom edge turned over (box_art.h); the band is the fill's middle, under the game's own top edge. */
    ok = draw_sheet(whole, resource, sheet_offset(resource)) &&
         rows(&art.part[0], whole, BOX_ART_BOTTOM_AT, BOX_ART_TOP_H, 1) &&
         rows(&art.part[1], whole, BOX_ART_BAND_TOP, BOX_ART_BAND_H, 0) &&
         rows(&art.part[2], whole, BOX_ART_BOTTOM_AT, BOX_ART_BOTTOM_H, 0);
    free(whole);
    return ok;
}

/* The parts are this unit's blocks (rows), freed here: on arm64 this is a host-heap unit (build_arm64.py), and its blocks
 * must not go to another unit's free. */
void BoxArt_Reset(void)
{
    int i;
    for (i = 0; i < 3; i++) {
        free(art.part[i].pixels);
        memset(&art.part[i], 0, sizeof(art.part[i]));
    }
    art.state = art.ramp_read = 0;
}

int BoxArt_Ready(void)
{
    if (!art.state) {
        if (!read_art()) {
            const int ramp_read = art.ramp_read;
            BoxArt_Reset();
            art.ramp_read = ramp_read;
            art.state = -1;
            fprintf(stderr, "memories-pc: replay strip: the campaign's text box is not on this disc\n");
        } else {
            art.state = 1;
        }
        /* The pieces are cut; the private VRAM is not needed again. */
        DiscArt_Reset();
    }
    return art.state > 0;
}

const DiscArt *BoxArt_Part(int part) { return art.state > 0 && part >= 0 && part < 3 ? &art.part[part] : NULL; }
uint32_t BoxArt_Ramp(int index) { return art.ramp_read && index >= 0 && index < RAMP_W ? art.ramp[index] : 0; }
