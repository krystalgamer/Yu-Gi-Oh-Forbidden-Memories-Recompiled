#ifndef MEMORIES_PC_BOX_ART_H
#define MEMORIES_PC_BOX_ART_H
/* The campaign's text box off the disc (disc_art.h), for the replay remote's timeline strip (hud.c): the stone frame and
 * its dark fill that the story's dialogue is set in, at the foot of the screen (Campaign_CreatePrimaryDisplayObject, x 0x10,
 * y 0xB0, its box 0x120 x 0x30). Its sprite sheet is the executable's own display resource (the tail data at 0x801AC000,
 * record 0 of bank 0), eleven parts drawn by DisplayObject_RenderSpriteSheet; its texels the campaign scene package's first
 * phase (WA sector 0x1E57, 16 sectors to VRAM 0x340, 0, page 13) and its palette that package's next sector (256 x 1 at
 * 0x100, 0xF0). Nothing of the game is kept in the repository: it is read off the player's disc the first time. */
#include "disc_art.h"

/* The whole frame, put together as the game draws it: BOX_ART_W x BOX_ART_H, with the box's own corner (its text's place) at
 * BOX_ART_LEFT, BOX_ART_TOP. */
enum { BOX_ART_W = 320, BOX_ART_H = 88, BOX_ART_LEFT = 16, BOX_ART_TOP = 22 };
/* The frame cut in three across, for a box much shorter than the game's: a band of the fill's middle with the sides, and
 * the bottom edge, which is also the top turned over (the game's own top edge is twice as tall, 24 lines, and a strip of
 * one line of text is as short as the art allows with the thinner edge on both sides). The bottom edge is its 12 drawn
 * lines from BOX_ART_BOTTOM_AT: the sheet's last 4 lines are clear (the game's box reaches 2 lines past the screen), and
 * kept they would leave the picture's own last lines showing under the strip. A box of any height is the top, the band
 * stretched (or cut), the bottom. */
enum { BOX_ART_TOP_H = 12, BOX_ART_BAND_H = 14, BOX_ART_BOTTOM_H = 12, BOX_ART_BAND_TOP = 25, BOX_ART_BOTTOM_AT = 72 };

/* Reads it the first time (a failure is kept, and logged once). 1 when it is there. */
int BoxArt_Ready(void);
/* 0 the top, 1 the band, 2 the bottom; NULL before BoxArt_Ready. */
const DiscArt *BoxArt_Part(int part);
/* The font's yellow text ramp (font_art.h, FONT_ART_YELLOW: the boot package's ramps, the row BOX_ART_RAMP_ROW), entry `index`
 * (0-15: 0 the transparent one, then dark to light) as 0xRRGGBB, kept with the frame: the strip's played part is filled
 * with it, and so is the stone plate hud.c falls back to when the box cannot be read. 0 before BoxArt_Ready, or when
 * the ramp itself could not be read. */
enum { BOX_ART_RAMP_ROW = 1 };
uint32_t BoxArt_Ramp(int index);
void BoxArt_Reset(void);
#endif
