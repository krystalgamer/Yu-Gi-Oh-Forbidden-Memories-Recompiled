/* A card's text longer than its view (src/pc/cards/card_text.c): which lines the box is given, how the buttons turn them,
 * what the arrow keeps, and that a text that fits is given as it is. The text box is a stand-in that lays the letters out
 * as the game's does (TextBox_WrapLineIfNeeded, DuelEffect_AppendEntry), with room for as many as the test says. */
#include <stdio.h>
#include <string.h>

#include "types.h"
#include "ygo_types.h"
#include "game/display_object.h"
#include "game/display_object_system.h"
#include "game/duel_effect_states.h"
#include "game/duel_effect_text.h"
#include "game/input.h"
#include "pc/cards/card_text.h"
#include "pc/cards/cards.h"
#include "pc/debug/log.h"
#include "pc/text/language.h"

static int failures;
#define CHECK(condition, ...)                                                                   \
    do {                                                                                        \
        if (!(condition)) {                                                                     \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                \
            fprintf(stderr, __VA_ARGS__);                                                       \
            fputc('\n', stderr);                                                                \
            failures++;                                                                         \
        }                                                                                       \
    } while (0)

#define CARD 7
#define TOP 80
#define LINE 12

DuelEffectChannel gText_aChannels[DUEL_EFFECT_CHANNEL_COUNT];
static DuelEffectEntry pool[900];
void *TextEntries_Pool(void) { return pool; }
s16 gDuel_wSelectedCardID;
static DisplayObject slots[8];
static int arrows, sounds, room = 255, made, colors[900];
static u8 *own, *disc;

int Log_Wanted(LogChannel channel) { (void)channel; return 0; }
void Log_Printf(LogChannel channel, const char *format, ...) { (void)channel; (void)format; }
int Cards_Valid(int id) { return id == CARD; }
int Cards_BaseId(int id) { return id; }
const unsigned char *Cards_DescriptionText(int id) { (void)id; return own; }
u8 *Text_LookupString(s32 unused, s32 id) { (void)unused; CHECK(id == 0xD100 + CARD, "the disc's text"); return disc; }
int Language_Advance(unsigned flags, int code, int *shift) { (void)flags; *shift = 0; return code == 9 ? -2 : 0; }
static int above, below;
void TextDrag_Area(int x, int y, int w, int h, int line, int up, int down)
{
    (void)x;
    CHECK(y == 14 && w == 168 && h == 192 && line == LINE, "the place to drag: %d %d %d %d", y, w, h, line);
    above = up;
    below = down;
}
void SD_SEPlayFull(u32 id) { (void)id; sounds++; }
/* One that is let go is the next one's. */
s32 DisplayObject_FindFreeSlot(void)
{
    int i;
    for (i = 0; slots[i].field_3C.size.w; i++) CHECK(i < 7, "arrows that are not let go");
    return i;
}
void *DisplayObject_AcquireSlot(s32 slot, s32 list)
{
    CHECK(list == 1, "a plain sprite");
    arrows++;
    memset(&slots[slot], 0, sizeof(slots[slot]));
    return &slots[slot];
}
DisplayObject *DisplayObject_ConfigureScreenSprite(DisplayObject *object, s32 x, s32 y, s32 w, s32 h, s32 u, s32 v, s32 page,
                                                   s32 clut_x, s32 clut_y)
{
    (void)x; (void)y; (void)h; (void)u; (void)v; (void)page; (void)clut_x; (void)clut_y;
    object->field_3C.size.w = (u16)w;
    return object;
}
void DisplayObject_SelectOrderingTable1(DisplayObject *object) { (void)object; }
s32 DisplayObject_SetDepthOffset(DisplayObject *object, s8 depth) { (void)object; CHECK(depth == 22, "over the box"); return 0; }
void DisplayObject_ReleaseIfPresent(DisplayObject *object) { if (object) object->field_3C.size.w = 0; }
void TextBox_Destroy(DuelEffectChannel *box)
{
    box->status.f.flags = 0;
    DisplayObject_ReleaseIfPresent(box->prompt_object);
    DisplayObject_ReleaseIfPresent(box->aux_object);
    box->prompt_object = box->aux_object = NULL;
}
DuelEffectChannel *TextBox_Create(s32 index, s32 id, s32 x, s32 y, s32 w, s32 h)
{
    DuelEffectChannel *box = &gText_aChannels[index];
    memset(box, 0, sizeof(*box));
    memset(colors, 0xFF, sizeof(colors));
    box->channel_index = (u8)index;
    box->rect_x = (s16)x, box->rect_y = (s16)y, box->rect_width = (s16)w, box->rect_height = (s16)h;
    box->status.f.initial_string_id = (u16)id;
    box->status.f.flags = DUEL_EFFECT_CHANNEL_FLAG_ACTIVE;
    box->line_advance_y = LINE;
    box->entry_range_start = (u16)(index * 255);
    box->entry_range_count = (u16)room;
    box->entry_begin = box->entry_write_cursor = (void *)&gDuelEffect_aEntries[box->entry_range_start];
    return box;
}
static void letter(DuelEffectChannel *box, int code, int across, int color)
{
    DuelEffectEntry *entry = (DuelEffectEntry *)box->entry_write_cursor;
    int shift;
    if (code < 0x100 && box->pen_x >= box->rect_width) box->pen_x = 0, box->pen_y += LINE;
    if (code && entry < &gDuelEffect_aEntries[box->entry_range_start + box->entry_range_count - 1]) {
        entry->glyph_code = (u16)code;
        entry->local_x = box->pen_x;
        entry->local_y = box->pen_y;
        colors[entry - gDuelEffect_aEntries] = color;
        box->entry_write_cursor = (void *)(entry + 1);
    }
    box->pen_x += across + Language_Advance(0, code, &shift);
}
void TextBox_BuildBlocking(DuelEffectChannel *box)
{
    const u8 *text;
    int i, color = box->color_index;
    made++;
    for (i = 0; i < 5; i++) letter(box, 200, 8, color);   /* the card's kind */
    box->pen_x = 0;
    box->pen_y = TOP;
    text = CardText_Page(box, own ? own : disc);
    CHECK(gDuel_wSelectedCardID == CARD, "the card its fields read");
    while (*text != 0xFF) {
        if (*text == 0xFE) box->pen_x = 0, box->pen_y += LINE, text++;
        else if (*text == 0xF8) {
            if (text[1] == 0x0A) color = text[2];
            else letter(box, 0x1000 + text[2], 16, color);
            text += 3;
        } else if (*text >= 0xF1) letter(box, 0x200 + text[1], 8, color), text += 2;
        else letter(box, *text, 8, color), text++;
    }
    box->color_index = (u8)color;   /* as the game leaves it */
    box->status.f.flags |= TEXT_BOX_FLAG_DONE;
}

static DuelEffectChannel *open_card(int channel)
{
    DuelEffectChannel *box;
    TextBox_Destroy(&gText_aChannels[channel]);
    gDuel_wSelectedCardID = CARD;
    box = TextBox_Create(channel, 3, 148, 14, 168, 192);
    box->glyph_delay = 1;
    box->depth_offset = 21;
    TextBox_BuildBlocking(box);
    gDuel_wSelectedCardID = 99;
    CardText_Update(box, CARD);
    CHECK(gDuel_wSelectedCardID == 99, "the selected card is given back");
    return box;
}

/* The first letter of each line on view, as a text. */
static const char *on_view(const DuelEffectChannel *box)
{
    static char out[64];
    const DuelEffectEntry *entry = &gDuelEffect_aEntries[box->entry_range_start];
    int row = -1, n = 0;
    for (; entry < (const DuelEffectEntry *)box->entry_write_cursor; entry++) {
        if (entry->local_y < TOP || entry->local_y == row) continue;
        row = entry->local_y;
        out[n++] = (char)entry->glyph_code;
    }
    out[n] = 0;
    return out;
}
#define SHOWS(box, rows) CHECK(!strcmp(on_view(box), rows), "on view %s, not %s", on_view(box), rows)

/* The texts are kept to the end: a box may still be typing one. */
static u8 *new_text(void)
{
    static u8 texts[16][4096];
    static int used;
    CHECK(used < 16, "room for the texts");
    return texts[used++ % 16];
}

/* Lines of one letter each. */
static u8 *lines(const char *letters, int width)
{
    u8 *text = new_text(), *at = text;
    for (; *letters; letters++) {
        if (at != text) *at++ = 0xFE;
        memset(at, *letters, (size_t)width);
        at += width;
    }
    *at = 0xFF;
    return text;
}

static int press(DuelEffectChannel *box, unsigned button) { return CardText_Scroll(box, CARD, button, button); }

int main(void)
{
    DuelEffectChannel *box;
    u8 *at;
    int i;

    /* Fits: the same text, no arrow, no button taken, the box made once. */
    own = lines("ABCDEFGH", 20);
    box = open_card(0);
    SHOWS(box, "ABCDEFGH");
    CHECK(CardText_Page(box, own) == own, "the text itself");
    CHECK(!arrows && !box->prompt_object && !box->aux_object && made == 1, "no arrow");
    CHECK(!press(box, PAD_DIRECTION_DOWN) && !press(box, PAD_BUTTON_R1) && made == 1, "no button taken");

    /* Twelve lines. */
    own = lines("ABCDEFGHIJKL", 20);
    box = open_card(1);
    SHOWS(box, "ABCDEFGH");
    CHECK(box->prompt_object && !((DisplayObject *)box->prompt_object)->field_20.h.rotation_z, "the arrow, down");
    CHECK(!box->aux_object && ((DisplayObject *)box->prompt_object)->xy.h.y == 14 + 176, "none up, and where it is");
    CHECK(box->glyph_delay == 1 && box->rect_x == 148 && box->rect_height == 192, "the box as it was");
    CHECK(!press(box, PAD_DIRECTION_UP), "a new press at the start is the list's");
    CHECK(CardText_Scroll(box, CARD, 0, PAD_DIRECTION_UP), "one that is held is not");
    CHECK(press(box, PAD_DIRECTION_DOWN), "a line on");
    SHOWS(box, "BCDEFGHI");
    CHECK(box->prompt_object && box->aux_object, "both arrows");
    box->rect_x = 40;
    CardText_Update(box, CARD);
    CHECK(((DisplayObject *)box->aux_object)->xy.h.x == 40 + 155, "they slide with the box");
    CHECK(box->depth_offset == 21 && box->rect_y == 14 && sounds == 1, "the box set up again");
    /* What a state has: the game's memory. Another card's text was on view since. */
    CardText_Page(&gText_aChannels[2], own);
    CardText_Update(box, CARD);
    CHECK(press(box, PAD_DIRECTION_DOWN), "a line on");
    SHOWS(box, "CDEFGHIJ");
    CHECK(press(box, PAD_BUTTON_R1), "a page on");
    SHOWS(box, "EFGHIJKL");
    CHECK(above == 2 && below == 2, "what there was to drag before it: %d above, %d below", above, below);
    CHECK(!box->prompt_object && box->aux_object && ((DisplayObject *)box->aux_object)->field_20.h.rotation_z, "the arrow, up");
    CHECK(!press(box, PAD_DIRECTION_DOWN), "a new press at the end is the list's");
    CHECK(press(box, PAD_BUTTON_L1), "a page back");
    SHOWS(box, "ABCDEFGH");
    CHECK(CardText_Remake(box, 0xFFFE, CARD), "the layout with the password");
    CHECK(press(box, PAD_DIRECTION_DOWN) && box->status.f.initial_string_id == 0xFFFE, "turned as well");
    SHOWS(box, "BCDEFGHI");
    CardText_Remake(box, 3, CARD);
    SHOWS(box, "BCDEFGHI");
    box = open_card(1);
    SHOWS(box, "ABCDEFGH");

    /* The Library types it: a press before the end turns it and has all of it there. A text that fits is typed on. */
    TextBox_Destroy(&gText_aChannels[0]);
    gDuel_wSelectedCardID = 99;
    box = TextBox_Create(0, 3, 148, 14, 168, 192);
    box->depth_offset = 21;
    made = 0;
    CardText_Update(box, CARD);
    CHECK(!made && !box->prompt_object, "no arrow while it is typed");
    CHECK(!press(box, PAD_DIRECTION_UP) && !made, "nothing to turn back");
    CHECK(press(box, PAD_DIRECTION_DOWN) && made == 1 && (box->status.f.flags & TEXT_BOX_FLAG_DONE), "typed at once");
    SHOWS(box, "BCDEFGHI");
    own = lines("ABCDEFGH", 20);
    TextBox_Destroy(box);
    box = TextBox_Create(0, 3, 148, 14, 168, 192);
    CHECK(!press(box, PAD_DIRECTION_DOWN) && made == 1, "one that fits is left to type");

    /* Eight lines in a box with fewer letters: as many lines as are whole. */
    room = 160;
    own = lines("ABCDEFGH", 20);
    box = open_card(1);
    SHOWS(box, "ABCDEFG");
    CHECK(press(box, PAD_DIRECTION_DOWN), "its last line");
    SHOWS(box, "BCDEFGH");
    CHECK(!press(box, PAD_DIRECTION_DOWN), "the end");
    /* Exactly as many as there is room for. */
    room = 5 + 8 * 19 + 1;
    own = lines("ABCDEFGH", 19);
    made = 0;
    box = open_card(1);
    SHOWS(box, "ABCDEFGH");
    CHECK(made == 1 && !box->prompt_object, "the last letter found its place");
    room = 255;

    /* A word longer than the line goes on in the next; letters the European font has closer; an icon two letters wide; a
     * color begun above the lines on view. */
    own = at = new_text();
    memset(at, 'A', 21), at += 21;
    memset(at, 'B', 21), at += 21;
    *at++ = 0xFE;
    memset(at, 9, 28), at += 28;
    *at++ = 0xFE, *at++ = 0xF8, *at++ = 0x0B, *at++ = 3;
    memset(at, 'C', 19), at += 19;
    *at++ = 'D', *at++ = 0xFE, *at++ = 0xF8, *at++ = 0x0A, *at++ = 5;
    for (i = 0; i < 9; i++) *at++ = (u8)('E' + i), *at++ = 0xF1, *at++ = 0xFF, *at++ = i < 8 ? 0xFE : 0xFF;
    box = open_card(0);
    SHOWS(box, "AB\t\003DEFG");
    for (i = 0; i < 6; i++) CHECK(press(box, PAD_DIRECTION_DOWN), "line %d", i + 1);
    SHOWS(box, "FGHIJKLM");
    CHECK(!press(box, PAD_DIRECTION_DOWN), "the end");
    for (i = 0; gDuelEffect_aEntries[i].local_y < TOP;) i++;
    CHECK(colors[i] == 5, "the color begun on the line above: %d", colors[i]);
    CHECK(colors[0] == 0, "the box begins in its own color, not in the text's last: %d", colors[0]);

    /* A page keeps one line of the last one, both ways. */
    own = lines("ABCDEFGHIJKLMNOPQRSTUVWX", 5);
    box = open_card(0);
    CHECK(press(box, PAD_BUTTON_R1), "a page on");
    SHOWS(box, "HIJKLMNO");
    CHECK(press(box, PAD_BUTTON_R1), "another");
    SHOWS(box, "OPQRSTUV");
    CHECK(press(box, PAD_BUTTON_L1), "one back");
    SHOWS(box, "HIJKLMNO");

    /* One with a code of its own is the disc's: as it is. */
    own = NULL;
    disc = lines("ABCDEFGHIJ", 10);
    CHECK(CardText_Page(box, disc) != disc, "a translation's long text");
    disc[0] = 0xF8, disc[1] = 0x05;
    CHECK(CardText_Page(box, disc) == disc, "a text with another code");
    box->status.f.initial_string_id = 0x52;
    disc = lines("ABCDEFGHIJ", 10);
    CHECK(CardText_Page(box, disc) == disc, "another box");

    if (failures) return 1;
    puts("A long card text is turned line by line; one that fits is given as it is");
    return 0;
}
