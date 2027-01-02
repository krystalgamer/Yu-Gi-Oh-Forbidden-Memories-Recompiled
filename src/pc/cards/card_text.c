/* A card's text that is longer than its view (card_text.h). */
#include "card_text.h"
#include "cards.h"
#include "pc/debug/log.h"
#include "pc/guest/low_memory.h"
#include "pc/platform/text_drag.h"
#include "pc/text/language.h"
#include "types.h"
#include "ygo_types.h"
#include "psyq/libgs.h"
#include "game/display_object.h"
#include "game/display_object_system.h"
#include "game/duel_effect_states.h"
#include "game/duel_effect_text.h"
#include "game/input.h"
#include "game/sound.h"
#include "game/text_constants.h"
#include <stdlib.h>
#include <string.h>

/* The card view's strings, a monster's layout and the others', and the one with the password (passwords.h). */
#define LAYOUT_MONSTER 3
#define LAYOUT_OTHER 4
#define LAYOUT_PASSWORD 0xFFFE

#define CARD_TEXTS 0xD100 /* the disc's, and a translation's: this plus the card's number */
#define ROWS 8            /* of 12 pixels: the panel, from the box's 80 down to its frame */
#define LETTER 8          /* pixels across; an icon takes two */
#define END 0xFF
#define NEW_LINE 0xFE
#define PAGE_BYTES 1024   /* eight lines of 21 letters of two bytes, and codes of color between them */
#define SOUND_CURSOR 6
#define HALF_TURN 0x80    /* of a sprite's rotation_z */
#define ARROW_W 10
#define ARROW_H 10
#define ARROW_X 155
#define ARROW_UP_Y 68
#define ARROW_DOWN_Y 176

/* The lines the next box is made with: the first, and how many at most. Anything but the start of a text is set by
 * make() around its building only. */
static int page_top, page_rows = ROWS;

static int is_card_text(const DuelEffectChannel *box)
{
    const unsigned id = box->status.f.initial_string_id;
    return id == LAYOUT_MONSTER || id == LAYOUT_OTHER || id == LAYOUT_PASSWORD;
}

/* One code of a card's text (text_stream_commands.h): its bytes, 0 at the end, -1 for one that no card's text of a mod or a
 * translation has (the disc's German limbs of Exodia set their own line height, and fit). */
static int code_bytes(const u8 *at)
{
    if (at[0] == END) return 0;
    if (at[0] < 0xF0 || at[0] == NEW_LINE) return 1;
    if (at[0] <= 0xF5) return 2;                                      /* a letter past the first 240 */
    if (at[0] == 0xF8 && (at[1] == 0x0A || at[1] == 0x0B)) return 3;  /* a color, an icon */
    return -1;
}

/* Where line `row` begins, or the end when there are fewer; `*rows` counts them all. As the box breaks them
 * (TextBox_WrapLineIfNeeded): at a line break, and before a letter that would start past its edge. `*color` is the color
 * code in force there, NULL for the text's own. -1 for a text with another code. */
static const u8 *find_row(const DuelEffectChannel *box, const u8 *text, int row, int *rows, const u8 **color)
{
    const u8 *found = row == 0 ? text : NULL, *in_force = NULL;
    int count = 1, x = 0, bytes;
    *color = NULL;
    for (; (bytes = code_bytes(text)) > 0; text += bytes) {
        int shift = 0;
        if (text[0] == NEW_LINE) {
            x = 0;
            if (count++ == row) found = text + 1, *color = in_force;
        } else if (text[0] == 0xF8) {
            if (text[1] == 0x0A) in_force = text;
            else x += 2 * LETTER;
        } else {
            if (x >= box->rect_width) {
                x = 0;
                if (count++ == row) found = text, *color = in_force;
            }
            x += LETTER + Language_Advance(box->status.f.flags, bytes == 1 ? text[0] : (text[0] - 0xF0) << 8 | text[1], &shift);
        }
    }
    *rows = bytes < 0 ? -1 : count;
    return found ? found : text;
}

u8 *CardText_Page(const DuelEffectChannel *box, u8 *text)
{
    static u8 *pages;
    const u8 *from, *to, *color, *unused;
    u8 *page;
    size_t size;
    int rows;
    if (!text || !is_card_text(box)) return text;
    from = find_row(box, text, page_top, &rows, &color);
    if (rows < 0 || (rows <= page_rows && page_top == 0)) return text;
    if (!pages && !(pages = Memories_LowAlloc(DUEL_EFFECT_CHANNEL_COUNT * PAGE_BYTES))) return text;
    page = pages + box->channel_index * PAGE_BYTES;
    to = find_row(box, text, page_top + page_rows, &rows, &unused);
    size = (size_t)(to - from);
    if (size && page_top + page_rows < rows && from[size - 1] == NEW_LINE) size--;
    if (size > PAGE_BYTES - 4) {   /* only with a code of color at nearly every letter; never half a code */
        size_t used = 0;
        while (used + (size_t)code_bytes(from + used) <= PAGE_BYTES - 4) used += (size_t)code_bytes(from + used);
        size = used;
    }
    if (color) memcpy(page, color, 3);
    memcpy(page + (color ? 3 : 0), from, size);
    page[size + (color ? 3 : 0)] = END;
    return page;
}

/* The lines of the card's whole text, as Text_ExpandSelectedCardInfo takes it; -1 when it is none to turn. */
static int text_rows(const DuelEffectChannel *box, int card)
{
    const u8 *color, *text = Cards_DescriptionText(card);
    int rows = -1;
    if (!text) text = Text_LookupString(0, CARD_TEXTS + Cards_BaseId(card));
    if (text) find_row(box, text, 0, &rows, &color);
    return rows;
}

/* --- the arrows, and what they keep --- */

/* The one that is there: both hold the first line on view and how many are. */
static const DisplayObject *an_arrow(const DuelEffectChannel *box)
{
    return box->prompt_object ? box->prompt_object : box->aux_object;
}
static int arrow_top(const DisplayObject *arrow) { return arrow->field_2C.word & 0xFFFF; }
static int arrow_rows(const DisplayObject *arrow) { return (arrow->field_2C.word >> 16) & 0xFF; }

/* On the panel's stone, under the text and over it (the box slides in and out with the panel). */
static void place_arrows(DuelEffectChannel *box)
{
    DisplayObject *down = box->prompt_object, *up = box->aux_object;
    if (down) down->xy.h.x = box->rect_x + ARROW_X, down->xy.h.y = box->rect_y + ARROW_DOWN_Y;
    if (up) up->xy.h.x = box->rect_x + ARROW_X, up->xy.h.y = box->rect_y + ARROW_UP_Y;
}

/* The arrow of the picture a dialogue waits with (Dialog_OpenChoice's sheet, without the button under it). */
static DisplayObject *arrow(const DuelEffectChannel *box, int kept)
{
    DisplayObject *made = DisplayObject_AcquireSlot(DisplayObject_FindFreeSlot(), 1);
    DisplayObject_ConfigureScreenSprite(made, 0, 0, ARROW_W, ARROW_H, 0x13, 0x30, 0xB, 0x240, 0xFC);
    DisplayObject_SelectOrderingTable1(made);
    DisplayObject_SetDepthOffset(made, (s8)(box->depth_offset + 1));
    made->field_2C.word = kept;
    return made;
}

static void set_arrows(DuelEffectChannel *box, int top, int shown, int rows)
{
    const int kept = top | shown << 16;
    DisplayObject_ReleaseIfPresent(box->prompt_object);
    DisplayObject_ReleaseIfPresent(box->aux_object);
    box->prompt_object = top + shown < rows ? arrow(box, kept) : NULL;
    box->aux_object = top > 0 ? arrow(box, kept) : NULL;
    if (box->aux_object) {
        ((DisplayObject *)box->aux_object)->attribute &= ~GsROTOFF;
        ((DisplayObject *)box->aux_object)->field_20.h.rotation_z = HALF_TURN;
    }
    place_arrows(box);
    LOG(LOG_DUEL_EFFECTS, "card text: lines %d to %d of %d on view (channel %d)", top + 1, top + shown, rows, box->channel_index);
}

/* Whether every letter found an entry: the last one that did is the last one there was. */
static int all_in(const DuelEffectChannel *box)
{
    const DuelEffectGlyphEntry *first = &gDuelEffect_aEntries[box->entry_range_start], *last = box->entry_write_cursor - 1;
    if (box->entry_range_count == 0 || last + 1 < first + box->entry_range_count - 1) return 1;
    return last->local_y == box->pen_y && (s16)box->pen_x - last->local_x <= 2 * LETTER;
}

/* The box made again with these lines of its text; `rows` 0: with no arrows. */
static int make(DuelEffectChannel *box, int id, int card, int top, int shown, int rows)
{
    s16 x = box->rect_x, y = box->rect_y, w = box->rect_width, h = box->rect_height, selected = gDuel_wSelectedCardID;
    u8 delay = box->glyph_delay, depth = box->depth_offset, index = box->channel_index;
    DuelEffectChannel *made;
    TextBox_Destroy(box);
    gDuel_wSelectedCardID = (s16)card;
    made = TextBox_Create(index, id, x, y, w, h);
    made->glyph_delay = delay;
    made->color_index = 0;   /* as every view sets it: a text's own code of color may have left another */
    made->depth_offset = depth;
    page_top = top;
    page_rows = shown;
    TextBox_BuildBlocking(made);
    page_top = 0;
    page_rows = ROWS;
    gDuel_wSelectedCardID = selected;
    if (rows) set_arrows(made, top, shown, rows);
    return (int)(made->entry_write_cursor - &gDuelEffect_aEntries[made->entry_range_start]) < made->entry_range_count - 1;
}

int CardText_Remake(DuelEffectChannel *box, int id, int card)
{
    const DisplayObject *kept = is_card_text(box) ? an_arrow(box) : NULL;
    if (!kept) return make(box, id, card, 0, ROWS, 0);
    return make(box, id, card, arrow_top(kept), arrow_rows(kept), text_rows(box, card));
}

static int is_shown(const DuelEffectChannel *box, int card)
{
    return box && (box->status.f.flags & DUEL_EFFECT_CHANNEL_FLAG_ACTIVE) && is_card_text(box) && Cards_Valid(card);
}

void CardText_Update(DuelEffectChannel *box, int card)
{
    int top, shown, rows;
    if (!is_shown(box, card) || !(box->status.f.flags & TEXT_BOX_FLAG_DONE)) return;
    place_arrows(box);
    if (an_arrow(box) && all_in(box)) return;
    if ((rows = text_rows(box, card)) < 0) return;
    top = an_arrow(box) ? arrow_top(an_arrow(box)) : 0;
    shown = an_arrow(box) ? arrow_rows(an_arrow(box)) : ROWS;
    if (shown > rows) shown = rows;
    /* A box with room for fewer letters than its lines have (the duel's: 160) shows fewer lines. */
    while (!all_in(box) && shown > 1) make(box, box->status.f.initial_string_id, card, top, --shown, rows);
    if (!an_arrow(box) && rows > shown) set_arrows(box, 0, shown, rows);
}

int CardText_Scroll(DuelEffectChannel *box, int card, unsigned pressed, unsigned repeat)
{
    int top = 0, shown = ROWS, rows, to;
    if (!is_shown(box, card)) return 0;
    rows = text_rows(box, card);
    if (an_arrow(box)) {
        top = arrow_top(an_arrow(box));
        shown = arrow_rows(an_arrow(box));
    } else if (rows <= ROWS) {
        return 0;   /* it fits */
    }   /* else the Library is typing it still: turning it makes the box with all its letters in */
    to = top;
    /* A finger or the mouse may drag it, by these same buttons. */
    TextDrag_Area(box->rect_x, box->rect_y, box->rect_width, box->rect_height, box->line_advance_y, top, rows - shown - top);
    if (repeat & PAD_DIRECTION_DOWN) to = top + 1;
    else if (repeat & PAD_DIRECTION_UP) to = top - 1;
    else if (pressed & PAD_BUTTON_R1) to = top + shown - 1;
    else if (pressed & PAD_BUTTON_L1) to = top - (shown - 1);
    else return 0;
    if (to > rows - shown) to = rows - shown;
    if (to < 0) to = 0;
    /* At an end, a new press goes to the list under the viewer; a button still held from the turning does not. */
    if (to == top) return !(pressed & (PAD_DIRECTION_DOWN | PAD_DIRECTION_UP));
    make(box, box->status.f.initial_string_id, card, to, shown, rows);
    SD_SEPlayFull(SOUND_CURSOR);
    return 1;
}
