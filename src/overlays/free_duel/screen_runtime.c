#include "../../types.h"
#include "../../ygo_types.h"
#include "../../game/card_constants.h"
#include "../../game/build_deck.h"
#include "../../game/campaign_flags.h"
#include "../../game/display_object.h"
#include "../../game/input.h"
#include "../../game/color_constants.h"
#include "../../game/duel_effect_text.h"
#include "../../game/text_staging.h"
#include "../../game/duel_effect_states.h"
#include "../../game/card_preview.h"
#include "../../game/duel_scene.h"
#include "../../game/duel_session_controls.h"
#include "../../game/main.h"
#include "../../game/text_constants.h"
#include "../../psyq/rand.h"
#include "../../game/sound.h"
#include "../../game/mem_card.h"
#include "../../game/display_object_system.h"
#ifdef MEMORIES_PC
#include "pc/free_duel/duelists.h"
#include "pc/free_duel/campaign_music.h"
#include "pc/free_duel/page_box.h"
#include "pc/cards/tables.h"
#include "pc/platform/settings.h"
#include "pc/text/language.h"

/* Which page of forty the grid shows, and the duelist a cell stands for on it.
 * The grid holds forty at a time whatever the roster is: page 0 is the disc's
 * own -- Deck Build and the thirty-nine opponents -- and a page past it shows
 * the duelists a mod added (notes/more-duelists.md). Every index the screen
 * takes from the cursor is a cell; everything that means a duelist goes
 * through here, and the arithmetic is the list's so that the port's own
 * screens reach the same answer (Duelists_AtCell). */
extern int gFreeDuel_nPage;

static int cell_duelist(int cell)
{
    return Duelists_AtCell(cell);
}

/* How many pages the roster fills, always at least the disc's own. */
static int page_count(void)
{
    return (Duelists_Count() + FREE_DUEL_GRID_ENTRY_COUNT - 1) / FREE_DUEL_GRID_ENTRY_COUNT;
}

/* A duelist portrait record (DuelistPortrait, duelist_portrait.h): a 48x48
 * 8-bit image followed by its CLUT. */
#define FREE_DUEL_PORTRAIT_IMAGE_SIZE 2304
#define FREE_DUEL_PORTRAIT_RECORD_SIZE 2432

extern void *gFreeDuel_apCells[FREE_DUEL_GRID_ENTRY_COUNT];
extern void *gFreeDuel_pPageBox;
extern void *gFreeDuel_apPageArrows[2];
extern void *gFreeDuel_pPortraits;

#endif
#include "../../psyq/libgte.h"
#include "../../psyq/libgpu.h"
#include "../../psyq/libgs.h"
#include "free_duel.h"
#include "../../game/main_mode_state.h"

/* The screen's zero-initialized state. The definitions stay common (the
   unit builds with gcc_2_8_1_g0_split_comm); each layout's
   screen_runtime_commons subsegment places them at the image's addresses. */
u8 gFreeDuel_abGridAvailable[FREE_DUEL_GRID_STATE_CAPACITY];
DisplayObject *G32 gFreeDuel_pThumbWidget;
DisplayObject *G32 gFreeDuel_apSparklePool[FREE_DUEL_SPARKLE_POOL_CAPACITY];
DisplayObject *G32 gFreeDuel_pCursorWidget;
u8 gFreeDuel_bScreenFlags;

/* The Free Duel opponent-select screen in executable order: cursor layout,
   display-object and portrait initialization, sparkle upkeep, input and
   cursor movement, and the overlay entry tick.

   The nine functions are the module's complete text section. They share one
   gcc_2_8_1_g0_split_comm profile and the cursor widgets, target/committed grid
   positions, screen flags and sparkle pool; there is no data or rodata
   boundary between them.

   One unit settles the sparkle path's types from allocation through release:
   FreeDuel_SpawnSparkle returns DisplayObject *, the pool stores those
   pointers, and FreeDuel_GetSparkleSlot returns DisplayObject **. The cursor
   and thumb use the same record; signed coordinate reads are explicit. */

void FreeDuel_UpdateScrollbar(void)
{
    DisplayObject *cursor = gFreeDuel_pCursorWidget;
    s32 relative = cursor->xy.s.y - gGraphics_sViewportY;

    if (relative < 0x28) {
        gGraphics_sViewportY = cursor->xy.s.y - 0x28;
    }
    if (relative >= 0x91) {
        gGraphics_sViewportY = cursor->xy.s.y - 0x90;
    }
    gFreeDuel_pThumbWidget->xy.h.y =
        (cursor->xy.s.y - 0x28) * 72 / 364 + 7;
}

void FreeDuel_PlaceCursor(DisplayObject *w, s32 arm)
{
    s32 col;
    s32 index;
    s32 param;
    s16 trunc;
    DuelEffectChannel *panel;
    SaveDataWorkspace *base;
    u16 *slot;

    col = gFreeDuel_bCursorColumn;
    panel = gText_aChannels;
    w->xy.h.x = col * 56 + 20;
    w->xy.h.y = gFreeDuel_bCursorRow * 52 + 40;
    TextBox_Destroy(panel);
    if (arm == 0) {
        return;
    }
    index = gFreeDuel_bTargetColumn +
            gFreeDuel_bCursorRow * FREE_DUEL_GRID_COLUMN_COUNT;
#ifdef MEMORIES_PC
    if (!Duelists_Available(cell_duelist(index))) {
        return;
    }
#else
    if (gFreeDuel_abGridAvailable[index] == 0) {
        return;
    }
#endif
    slot = &gText_StagedStringId;
#ifdef MEMORIES_PC
    /* The string that names the duelist, which is the duelist's and not the
     * cell's: on a later page they are not the same. An added duelist is named
     * through a range of its own, since 0x8328 + its id is a location name
     * (duelists.h). */
    trunc = (s16)Duelists_NameTextId(cell_duelist(index));
#else
    trunc = index - 31960;
#endif
    *slot = trunc;
    param = trunc;
    /* Deck Build is duelist 0, and only it gets the bare name; everyone else
     * gets the template with the win and loss counts. On a later page cell 0
     * is a duelist, so the test is on the duelist. */
#ifdef MEMORIES_PC
    if (cell_duelist(index) != 0) {
#else
    if (index != 0) {
#endif
        param = 12;
        base = &gSaveData_Workspace;
#ifdef MEMORIES_PC
        /* A duelist a mod added keeps its record beside the save rather than
         * in the block; the slot is the same either way (duelists.h). */
        {
            const u16 *record = Duelists_RecordSlot(&base->state, cell_duelist(index));
            gText_StagedValues[0].pair.lo = (s16)record[0];
            gText_StagedValues[0].pair.hi = (s16)record[1];
        }
#else
        gText_StagedValues[0].pair.lo =
            (s16)base->state.duelist_records[index].result.wins;
        gText_StagedValues[0].pair.hi =
            (s16)base->state.duelist_records[index].result.losses;
#endif
    }
#ifdef VERSION_EUROPE
    TextBox_CreateFlagged(0, param, 16, 204, 320, 32, 2);
#else
#ifdef MEMORIES_PC
    /* Game > Language's European text has the record on a line of its own
     * under the name (string 12, notes/translation.md "Frames"): no language
     * fits its words and the longest names on the US line. The PAL's box is
     * as high as two of its lines, 32, from the same corner; the US one's
     * height stays for English (US) and its one line. */
    TextBox_Create(0, param, 16, 204, 288, Language_Current() != LANGUAGE_US ? 32 : 16);
#else
    TextBox_Create(0, param, 16, 204, 288, 16);
#endif
#endif
    TextBox_BuildBlockingWithGlyphScratch(panel);
}

DisplayObject *FreeDuel_SpawnSparkle(void)
{
    DisplayObject *x;

    x = DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(), 2);
    DisplayObject_ConfigureSpriteAtPositionWithResource(x, 0, 0, 0, 0, 3, 0x11, 3, gDisplay_abResourceBank0);
    x->resource_uv.b.v = 0x80;
    x->field_48.word = 0x180018;
    DisplayObject_SetDepthOffset(x, 5);
    x->flags |= DISPLAY_OBJECT_FLAG_TEXTURE_CELL_OFFSET;
    return x;
}

#ifdef MEMORIES_PC
/* Show a page in the forty cells.
 *
 * A cell's texture slot and palette are fixed by the cell, so the sprites
 * built once in FreeDuel_Init stand for whatever is put in those slots: only
 * the texels change, and a cell the page does not fill is simply not drawn.
 * That is what makes a page cost nothing in video memory over the grid the
 * disc already had, which is the whole reason for paging.
 *
 * The portraits come from the forty records the screen was opened with, taken
 * by base: a duelist a mod added has its base's face until it is given one.
 */
static void FreeDuel_ShowPage(int page)
{
    RECT slot;
    int cell;

    if (page < 0) page = 0;
    if (page >= page_count()) page = page_count() - 1;
    gFreeDuel_nPage = page;

    /* Which page this is, in the game's own letters on the title's row: the
     * one band of the screen the scrolling grid never reaches. */
    FreeDuelPage_Compose(page, page_count());
    if (gFreeDuel_pPageBox) {
        TextBox_Destroy((struct DuelEffectChannel *)gFreeDuel_pPageBox);
        gFreeDuel_pPageBox = 0;
    }
    for (cell = 0; cell < 2; cell++) {
        if (gFreeDuel_apPageArrows[cell]) {
            DisplayObject_ReleaseIfPresent(gFreeDuel_apPageArrows[cell]);
            gFreeDuel_apPageArrows[cell] = 0;
        }
    }
    if (page_count() > 1) {
        /* Channel 2: the screen's own name box is 0 and its "no deck" message
         * is 1, and there are four. Channel 3 is Build Deck's and the
         * Library's, and a box left there by either would be what this screen
         * found, so the whole line goes in one box here. Creating a box only
         * arms it -- it draws once it has been pumped, which is what the name
         * box does too.
         *
         * Along the top of the picture, above the FREE DUEL artwork, which
         * begins around 27 down. The string places its three runs itself
         * (page_box.h). */
        gFreeDuel_pPageBox = TextBox_Create(2, FREE_DUEL_PAGE_TEXT_ID, FREE_DUEL_PAGE_BOX_X, 0x01,
                                            FREE_DUEL_PAGE_BOX_WIDTH, 0x10);
        if (gFreeDuel_pPageBox) {
            TextBox_BuildBlockingWithGlyphScratch((struct DuelEffectChannel *)gFreeDuel_pPageBox);
        }
        /* The red arrow either side, which is the game's own: the card viewer
         * puts the same one at the foot of its page, and the hand's card
         * cycling puts the pair around a card. The last operand before the
         * color is which way it faces. */
        for (cell = 0; cell < 2; cell++) {
            DisplayObject *arrow =
                DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(), 2);
            if (!arrow) break;
            /* The pair duel_scene_hand_actions.c puts either side of a card:
             * it places this one on the left and the other on the right, so
             * they are a matched set and face the way their side wants. The
             * card viewer's arrow is red but has no left-facing sibling in
             * the sheet -- the two ends would not match. */
            DisplayObject_ConfigureSpriteAtPosition(arrow, cell ? 0x120 : 0x1E, 0x01,
                                                    3, 1, cell ? 0 : 2, 0xB, 0x20C);
            DisplayObject_SelectOrderingTable1(arrow);
            DisplayObject_SetDepthOffset(arrow, 0xA);
            arrow->flags |= 0x28;
            gFreeDuel_apPageArrows[cell] = arrow;
        }
    }

    for (cell = 0; cell < FREE_DUEL_GRID_ENTRY_COUNT; cell++) {
        DisplayObject *obj = (DisplayObject *)gFreeDuel_apCells[cell];
        const int duelist = cell_duelist(cell);
        const int shown = Duelists_Valid(duelist) && Duelists_Available(duelist);
        const u8 *record;

        if (obj) {
            if (shown) obj->flags |= DISPLAY_OBJECT_FLAG_RENDERABLE;
            else obj->flags &= ~DISPLAY_OBJECT_FLAG_RENDERABLE;
        }
        if (!shown || !gFreeDuel_pPortraits) continue;

        /* Its own face when it has one, its base's otherwise. A record a mod
         * made is not the disc's bytes, so the texture pack knows it by those
         * bytes alone (Duelists_Portrait) and never puts the pack's picture of
         * whoever it copies over it. */
        record = Duelists_Portrait(duelist);
        if (!record) {
            record = (const u8 *)gFreeDuel_pPortraits +
                     Duelists_BaseId(duelist) * FREE_DUEL_PORTRAIT_RECORD_SIZE;
        }
        /* The image, then its palette, into the slot this cell draws from --
         * the same places FreeDuel_Init put the disc's forty. */
        slot.x = (s16)((cell < 25 ? 128 : 256) +
                       (cell % FREE_DUEL_GRID_COLUMN_COUNT) * 24);
        slot.y = (s16)(256 + ((cell < 25 ? cell : cell - 25) /
                              FREE_DUEL_GRID_COLUMN_COUNT) * 48);
        slot.w = 24;
        slot.h = 48;
        LoadImage2(&slot, (u32 *)record);
        slot.x = (s16)((cell / 16) * 64 + 128);
        slot.y = (s16)((cell & 15) + 496);
        slot.w = 64;
        slot.h = 1;
        LoadImage2(&slot, (u32 *)(record + FREE_DUEL_PORTRAIT_IMAGE_SIZE));
    }
    DrawSync(0);
}
#endif

#ifdef VERSION_EUROPE
#define FREE_DUEL_INIT_DIALOG_X 32
#define FREE_DUEL_INIT_DIALOG_WIDTH 248
#define FREE_DUEL_INIT_DIALOG_TEXT_ID 4178
#define FREE_DUEL_INIT_PORTRAIT_X 192
#define FREE_DUEL_INIT_SECOND_PORTRAIT_X 320
#define FREE_DUEL_INIT_FIRST_ICON_PALETTE_Y 19
#define FREE_DUEL_INIT_SECOND_ICON_PALETTE_Y 21
#else
#define FREE_DUEL_INIT_DIALOG_X 48
#define FREE_DUEL_INIT_DIALOG_WIDTH 224
#define FREE_DUEL_INIT_DIALOG_TEXT_ID 4136
#define FREE_DUEL_INIT_PORTRAIT_X 128
#define FREE_DUEL_INIT_SECOND_PORTRAIT_X 256
#define FREE_DUEL_INIT_FIRST_ICON_PALETTE_Y 18
#define FREE_DUEL_INIT_SECOND_ICON_PALETTE_Y 20
#endif

/* Settles the returning duel's record, resets the grid and uploads the
   portrait blocks; the upload stops as soon as the grid's last entry is
   loaded. */
static inline void FreeDuel_InitRecordsAndPortraits(DuelistPortrait *src)
{
    s32 i;
    s32 one;
    s32 row;
    s32 col;
    s32 count;
    u16 *rec;
    DisplayObject *G32 *slot;
    u8 *cell;
    RECT *clut;

#ifdef MEMORIES_PC
    /* Kept before anything else: the upload loops below walk `src` along the
     * block as they go, so the start of it has to be taken now for a page
     * turn to find the records again. */
    gFreeDuel_pPortraits = src;
    /* The screen's display objects do not outlive it -- the grid's forty are
     * acquired again below, every visit -- so the page line's from the last
     * one are gone, and the pointers kept to them name whatever holds those
     * slots now. FreeDuel_ShowPage releases what it is about to remake, which
     * would take somebody else's object with it: the "select opponent" box's
     * backdrop is the one that shows. They are forgotten here instead, before
     * anything of this visit is acquired. */
    {
        DuelEffectChannel *box = &gText_aChannels[2];
        box->render_object = 0;
        box->aux_object = 0;
        box->prompt_object = 0;
        gFreeDuel_pPageBox = 0;
        gFreeDuel_apPageArrows[0] = 0;
        gFreeDuel_apPageArrows[1] = 0;
    }
#endif
    if (gFreeDuel_bReturnFlags & 0x80) {
#ifdef MEMORIES_PC
        {
            /* The disc's forty through the game's own table, the save block's
             * records at 0x51C (and a name code mods bind to); an added
             * duelist's beside the save (duelists.h). */
            const int duelist = cell_duelist(gFreeDuel_bCursorRow * FREE_DUEL_GRID_COLUMN_COUNT +
                                             gFreeDuel_bCursorColumn);
            rec = duelist < FREE_DUEL_GRID_ENTRY_COUNT
                      ? gFreeDuel_aDuelistRecords[duelist].counts
                      : Duelists_RecordSlot(&gSaveData_Workspace.state, duelist);
        }
#else
        rec = gFreeDuel_aDuelistRecords[
            gFreeDuel_bCursorRow * FREE_DUEL_GRID_COLUMN_COUNT +
            gFreeDuel_bCursorColumn].counts;
#endif
        if (gDuel_bPlayerLost == 1) {
            rec++;
        }
#ifdef MEMORIES_PC
        /* 999, or a mod's "limits" (tables.h); a cap of 32767 must not
           wrap the halfword negative. */
        if ((s16)*rec < Tables_FreeDuelRecordCap()) {
            *rec = *rec + 1;
        } else {
            *rec = Tables_FreeDuelRecordCap();
        }
#else
        *rec = *rec + 1;
        if ((s16)*rec >= FREE_DUEL_RECORD_MAX + 1) {
            *rec = FREE_DUEL_RECORD_MAX;
        }
#endif
    }
    gGraphics_sViewportY = 0;
    gGraphics_sViewportX = 0;
    gFreeDuel_bScreenFlags = 0;
    if (gFreeDuel_bReturnFlags == 0) {
        gFreeDuel_bTargetRow = 0;
        gFreeDuel_bTargetColumn = 0;
        gFreeDuel_bCursorRow = 0;
        gFreeDuel_bCursorColumn = 0;
        TextBox_CreateFlagged(1, 13, FREE_DUEL_INIT_DIALOG_X, 108,
                              FREE_DUEL_INIT_DIALOG_WIDTH, 16,
                              FREE_DUEL_INIT_DIALOG_TEXT_ID);
        TextBox_UpdateChannels();
        gFreeDuel_bScreenFlags |= 0x20;
    }
    i = FREE_DUEL_SPARKLE_POOL_CAPACITY - 1;
    slot = gFreeDuel_apSparklePool + i;
    do {
        *slot = 0;
        i--;
        slot--;
    } while (i >= 0);
    one = 1;
    i = FREE_DUEL_GRID_ENTRY_COUNT - 1;
    cell = gFreeDuel_abGridAvailable + i;
    do {
        *cell = one;
        i--;
        cell--;
    } while (i >= 0);
    for (i = FREE_DUEL_STORY_OPPONENT_FIRST_INDEX;
         i < FREE_DUEL_STORY_OPPONENT_INDEX_END; i++) {
        if (Campaign_TestStoryFlag(FREE_DUEL_UNLOCK_FLAG_BASE + i) == 0) {
            gFreeDuel_abGridAvailable[i] = 0;
        }
    }
#ifdef MEMORIES_PC
    /* A duelist a mod added has no campaign flag to unlock it: it appears when
     * the running save meets the conditions its mod wrote, and from the start
     * when it wrote none. A stock duelist a mod gave conditions to answers to
     * those in place of its flag, which is why this comes after the flags and
     * not before them (duelists.h). Read afresh every time the screen opens,
     * so a win in the duel just left opens up what it was the condition for. */
    for (i = 1; i < Duelists_Count(); i++) {
        if (i < FREE_DUEL_GRID_ENTRY_COUNT && !Duelists_HasUnlock(i)) continue;
        Duelists_SetAvailable(i, Duelists_Unlocked(&gSaveData_Workspace.state, i));
    }
#endif
    do {
    } while (IsIdleGPU(10) != 0);
    count = 0;
    clut = &gGraphics_aImageTransferRects[1];
    clut->x = FREE_DUEL_INIT_PORTRAIT_X;
    clut->y = 496;
    clut->w = 64;
    clut->h = 1;
    for (row = 0; row < 5; row++) {
        gGraphics_aImageTransferRects[0].x = FREE_DUEL_INIT_PORTRAIT_X;
        gGraphics_aImageTransferRects[0].y = row * 48 + 256;
        gGraphics_aImageTransferRects[0].w = 24;
        gGraphics_aImageTransferRects[0].h = 48;
        for (col = 0; col < FREE_DUEL_GRID_COLUMN_COUNT; col++) {
            LoadImage2(&gGraphics_aImageTransferRects[0], src->image);
            LoadImage2(&gGraphics_aImageTransferRects[1], src->clut);
            gGraphics_aImageTransferRects[0].x += 24;
            gGraphics_aImageTransferRects[1].y++;
            if ((s16)gGraphics_aImageTransferRects[1].y >= 512) {
                gGraphics_aImageTransferRects[1].y = 496;
                gGraphics_aImageTransferRects[1].x += 64;
            }
            count++;
            src++;
        }
    }
    for (row = 0; row < 5; row++) {
        gGraphics_aImageTransferRects[0].x = FREE_DUEL_INIT_SECOND_PORTRAIT_X;
        gGraphics_aImageTransferRects[0].y = row * 48 + 256;
        gGraphics_aImageTransferRects[0].w = 24;
        gGraphics_aImageTransferRects[0].h = 48;
        for (col = 0; col < FREE_DUEL_GRID_COLUMN_COUNT; col++) {
            LoadImage2(&gGraphics_aImageTransferRects[0], src->image);
            LoadImage2(&gGraphics_aImageTransferRects[1], src->clut);
            count++;
            if (count >= FREE_DUEL_GRID_ENTRY_COUNT) {
                return;
            }
            gGraphics_aImageTransferRects[0].x += 24;
            gGraphics_aImageTransferRects[1].y++;
            src++;
            if ((s16)gGraphics_aImageTransferRects[1].y >= 512) {
                gGraphics_aImageTransferRects[1].y = 496;
                gGraphics_aImageTransferRects[1].x += 64;
            }
        }
    }
}

void FreeDuel_Init(DuelistPortrait *src)
{
    s32 i;
    s32 k;
    DisplayObject *obj;

    FreeDuel_InitRecordsAndPortraits(src);
    for (i = 0; i < 25; i++) {
#ifdef MEMORIES_PC
        /* Every cell gets its sprite, shown or not: turning the page changes
         * which duelists are there, and a cell with no sprite could not be
         * made to appear without building one. */
        if (1) {
#else
        if (gFreeDuel_abGridAvailable[i] != 0) {
#endif
            obj = DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(), 1);
            DisplayObject_ConfigureScreenSprite(obj,
                          (i % FREE_DUEL_GRID_COLUMN_COUNT) * 56 + 20,
                          (i / FREE_DUEL_GRID_COLUMN_COUNT) * 52 + 40, 48, 48,
                          (i % FREE_DUEL_GRID_COLUMN_COUNT) * 48,
                          (i / FREE_DUEL_GRID_COLUMN_COUNT) * 48,
                          FREE_DUEL_INIT_FIRST_ICON_PALETTE_Y,
                          (i / 16) * 64 + FREE_DUEL_INIT_PORTRAIT_X,
                          (i & 15) + 496);
            obj->attribute |= 0x1000000;
            obj->flags &= ~DISPLAY_OBJECT_FLAG_SCREEN_SPACE;
#ifdef MEMORIES_PC
            gFreeDuel_apCells[i] = obj;
#endif
        }
    }
    for (k = 25, i = 0; i < 15; i++, k++) {
#ifdef MEMORIES_PC
        if (1) {
#else
        if (gFreeDuel_abGridAvailable[k] != 0) {
#endif
            obj = DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(), 1);
            DisplayObject_ConfigureScreenSprite(obj,
                          (i % FREE_DUEL_GRID_COLUMN_COUNT) * 56 + 20,
                          (k / FREE_DUEL_GRID_COLUMN_COUNT) * 52 + 40, 48, 48,
                          (i % FREE_DUEL_GRID_COLUMN_COUNT) * 48,
                          (i / FREE_DUEL_GRID_COLUMN_COUNT) * 48,
                          FREE_DUEL_INIT_SECOND_ICON_PALETTE_Y,
                          (k / 16) * 64 + FREE_DUEL_INIT_PORTRAIT_X,
                          (k & 15) + 496);
            obj->attribute |= 0x1000000;
            obj->flags &= ~DISPLAY_OBJECT_FLAG_SCREEN_SPACE;
#ifdef MEMORIES_PC
            gFreeDuel_apCells[k] = obj;
#endif
        }
    }
#ifdef MEMORIES_PC
    /* The portraits the page wants, and which cells it shows. */
    FreeDuel_ShowPage(gFreeDuel_nPage);
#endif
#ifdef VERSION_EUROPE
    obj = DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(), 2);
    DisplayObject_ConfigureSpriteAtPositionWithResource(
        obj, 0, 0, 0, 1, gText_bLanguageIndex, 16, 0, gDisplay_abResourceBank0);
    DisplayObject_SetDepthOffset(obj, 11);
    obj->attribute |= 0x1000000;
    obj->flags |= DISPLAY_OBJECT_FLAG_SCREEN_SPACE;
#endif
    obj = DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(), 2);
    DisplayObject_ConfigureSpriteAtPositionWithResource(obj, 0, 0, 0, 0, 0, 16, 0, gDisplay_abResourceBank0);
    DisplayObject_SetDepthOffset(obj, 10);
    obj->attribute |= 0x1000000;
    obj->flags |= DISPLAY_OBJECT_FLAG_SCREEN_SPACE;
    obj = DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(), 2);
    DisplayObject_ConfigureSpriteAtPositionWithResource(obj, 0, 0, 0, 0, 1, 16, 0, gDisplay_abResourceBank0);
    DisplayObject_SetDepthOffset(obj, -10);
    obj->attribute |= 0x1000000;
    obj->flags |= DISPLAY_OBJECT_FLAG_TEXTURE_CELL_OFFSET |
                  DISPLAY_OBJECT_FLAG_SCREEN_SPACE;
    obj = DisplayObject_AcquireSlot(DisplayObject_FindFreeGeneralSlot(), 2);
    DisplayObject_ConfigureSpriteAtPositionWithResource(obj, 0, 0, 0, 0, 2, 17, 3, gDisplay_abResourceBank0);
    obj->resource_uv.b.v = 128;
    DisplayObject_SetDepthOffset(obj, 15);
    obj->flags |= DISPLAY_OBJECT_FLAG_TEXTURE_CELL_OFFSET |
                  DISPLAY_OBJECT_FLAG_SCREEN_SPACE;
    gFreeDuel_pThumbWidget = obj;
    obj = FreeDuel_SpawnSparkle();
    gFreeDuel_pCursorWidget = obj;
    obj->attribute &= ~GsROTOFF;
    if (gFreeDuel_bReturnFlags == 0) {
        obj->flags &= ~DISPLAY_OBJECT_FLAG_RENDERABLE;
        FreeDuel_PlaceCursor(obj, 0);
    } else {
        FreeDuel_PlaceCursor(obj, 1);
    }
    FreeDuel_UpdateScrollbar();
    SD_BGMPlay(29376);
}

#undef FREE_DUEL_INIT_DIALOG_X
#undef FREE_DUEL_INIT_DIALOG_WIDTH
#undef FREE_DUEL_INIT_DIALOG_TEXT_ID
#undef FREE_DUEL_INIT_PORTRAIT_X
#undef FREE_DUEL_INIT_SECOND_PORTRAIT_X
#undef FREE_DUEL_INIT_FIRST_ICON_PALETTE_Y
#undef FREE_DUEL_INIT_SECOND_ICON_PALETTE_Y

DisplayObject *G32 *FreeDuel_GetSparkleSlot(void)
{
    s32 i;

    for (i = FREE_DUEL_SPARKLE_POOL_CAPACITY - 1; i >= 0; i--) {
        if (gFreeDuel_apSparklePool[i] == 0) {
            return &gFreeDuel_apSparklePool[i];
        }
    }
    return 0;
}

void FreeDuel_UpdateSparkle(void)
{
    DisplayObject *obj;
    s32 level;
    s16 timer;
    s32 i;

    for (i = FREE_DUEL_SPARKLE_POOL_CAPACITY - 1; i >= 0; i--) {
        obj = gFreeDuel_apSparklePool[i];
        if (obj != 0 && (obj->update_state & 0xF) == 1) {
            if (!(obj->update_state & 0x80)) {
                obj->update_state |= 0x80;
                obj->field_60.frames = 16;
                obj->rgb.word = COLOR_RGB24_DIM_GREY;
                obj->attribute |= (GsALON | GsAONE);
            }
            level = obj->rgb.c.r - 4;
            obj->rgb.c.b = level;
            obj->rgb.c.g = level;
            obj->rgb.c.r = level;
            timer = obj->field_60.frames - 1;
            obj->field_60.frames = timer;
            if (timer == 0) {
#ifdef MEMORIES_PC
                DisplayObject_ReleaseIfPresent(obj); /* retail leaves it in $a0 */
#else
                DisplayObject_ReleaseIfPresent(obj);
#endif
                gFreeDuel_apSparklePool[i] = 0;
            }
        }
    }
}

void FreeDuel_UpdateCursorTween(void)
{
    DisplayObject *widget = gFreeDuel_pCursorWidget;
    DisplayObject *G32 *slot;
    DisplayObject *sparkle;
    s32 tx;
    s32 ty;
    s32 sx;
    s32 d;
    s16 left;

    if ((gFreeDuel_bScreenFlags & 0x40) == 0) {
        if (gFreeDuel_bCursorColumn == gFreeDuel_bTargetColumn && gFreeDuel_bCursorRow == gFreeDuel_bTargetRow) {
            return;
        }
        gFreeDuel_bScreenFlags |= 0x40;
        widget->field_60.frames = 8;
        DisplayObject_ResetVelocity(widget);

        d = gFreeDuel_bTargetColumn;
        tx = d * 56 + 20;
        d = widget->xy.s.x;
        d = tx - d;
        sx = (d << 8) / 8;
        d = gFreeDuel_bTargetRow;
        ty = d * 52 + 40;
        widget->field_34.motion.velocity_x = sx;
        d = widget->xy.s.y;
        d = ty - d;
        widget->field_38.motion.velocity_y = (d << 8) / 8;
    }

    DisplayObject_StepPositionXY(widget);
    left = (u16)widget->field_60.frames - 1;
    widget->field_60.frames = left;
    if (left == 0) {
        gFreeDuel_bCursorColumn = gFreeDuel_bTargetColumn;
        gFreeDuel_bCursorRow = gFreeDuel_bTargetRow;
        FreeDuel_PlaceCursor(widget, 1);
        gFreeDuel_bScreenFlags &= ~0x40;
        SD_SEPlayFull(SD_SE_CHANGE);
    } else {
        slot = FreeDuel_GetSparkleSlot();
        sparkle = FreeDuel_SpawnSparkle();
        if (sparkle != 0 && slot != 0) {
            sparkle->xy.word = widget->xy.word;
            DisplayObject_SetDepthOffset(sparkle, (s8)((u8)widget->depth_offset - 1));
            DisplayObject_UpdateCommandStream(sparkle);
            sparkle->field_4C.word = widget->field_4C.word;
            sparkle->update_state = 1;
            sparkle->flags |= 1;
            *slot = sparkle;
        }
    }
}

#ifdef VERSION_JAPAN
#define FREE_DUEL_CANCEL_BUTTON PAD_BUTTON_CROSS
#define FREE_DUEL_CONFIRM_BUTTONS (PAD_BUTTON_CIRCLE | PAD_BUTTON_SQUARE)
#define FREE_DUEL_PANEL_COMPLETE_FLAG 8
#define FREE_DUEL_EMPTY_DECK_DIALOG_ID 0x1028
#elif defined(VERSION_EUROPE)
#define FREE_DUEL_CANCEL_BUTTON PAD_BUTTON_CANCEL
#define FREE_DUEL_CONFIRM_BUTTONS PAD_BUTTON_CONFIRM_MASK
#define FREE_DUEL_PANEL_COMPLETE_FLAG 0x10
#define FREE_DUEL_EMPTY_DECK_DIALOG_ID 0x1050
#else
#define FREE_DUEL_CANCEL_BUTTON PAD_BUTTON_CANCEL
#define FREE_DUEL_CONFIRM_BUTTONS PAD_BUTTON_CONFIRM_MASK
#define FREE_DUEL_PANEL_COMPLETE_FLAG 8
#define FREE_DUEL_EMPTY_DECK_DIALOG_ID 0x1028
#endif
void FreeDuel_UpdateScreen(void)
{
    DuelEffectChannel *panel;
    u16 *entry;
    s32 index;

    if ((gFreeDuel_bScreenFlags & 0x20) != 0) {
        TextBox_UpdateChannels();
        panel = TEXT_CHANNEL(1);
        if ((panel->status.f.flags & FREE_DUEL_PANEL_COMPLETE_FLAG) == 0) {
            gFreeDuel_bScreenFlags &= 0xDF;
            TextBox_Destroy(panel);
            gFreeDuel_pCursorWidget->flags |=
                DISPLAY_OBJECT_FLAG_RENDERABLE;
            FreeDuel_PlaceCursor(
                gFreeDuel_pCursorWidget, 1
            );
        }
        return;
    }

    FreeDuel_UpdateCursorTween();
    FreeDuel_UpdateScrollbar();
    if ((gFreeDuel_bScreenFlags & 0x40) != 0) {
        return;
    }

#ifdef MEMORIES_PC
    /* The in-game editor changed a face: the page is drawn again. */
    if (Duelists_PortraitsAgain()) FreeDuel_ShowPage(gFreeDuel_nPage);
    /* L1 and R1 turn the page. The screen reads only the pad's directions,
     * Cancel and Confirm, so the shoulder buttons are free here, and they
     * already mean "by a page" on the Library's grid. */
    if (page_count() > 1 && (gInput_awPadPressed[0] & PAD_BUTTON_L1_R1_MASK) != 0) {
        const int want = gFreeDuel_nPage + ((gInput_awPadPressed[0] & PAD_BUTTON_R1) ? 1 : -1);
        if (want >= 0 && want < page_count()) {
            FreeDuel_ShowPage(want);
            /* The name and the win/loss box are only rebuilt when the cursor
             * arrives somewhere, so the page asks for that itself. */
            if (gFreeDuel_pCursorWidget) {
                FreeDuel_PlaceCursor(gFreeDuel_pCursorWidget, 1);
            }
            SD_SEPlayFull(6);
        } else {
            SD_SEPlayFull(9);
        }
        return;
    }
#endif

    if ((gInput_awPadHeld[0] & PAD_DIRECTION_MASK) != 0) {
        if ((gInput_awPadHeld[0] & PAD_DIRECTION_RIGHT) != 0) {
            if (++gFreeDuel_bTargetColumn >= FREE_DUEL_GRID_COLUMN_COUNT) {
                gFreeDuel_bTargetColumn = FREE_DUEL_GRID_COLUMN_COUNT - 1;
            }
        }
        if ((gInput_awPadHeld[0] & PAD_DIRECTION_LEFT) != 0) {
            if (--gFreeDuel_bTargetColumn < 0) {
                gFreeDuel_bTargetColumn = 0;
            }
        }
        if ((gInput_awPadHeld[0] & PAD_DIRECTION_DOWN) != 0) {
            if (++gFreeDuel_bTargetRow >= FREE_DUEL_GRID_ROW_COUNT) {
                gFreeDuel_bTargetRow = FREE_DUEL_GRID_ROW_COUNT - 1;
            }
        }
        if ((gInput_awPadHeld[0] & PAD_DIRECTION_UP) != 0) {
            if (--gFreeDuel_bTargetRow <= 0) {
                gFreeDuel_bTargetRow = 0;
            }
        }
    } else {
        if ((gInput_awPadPressed[0] & FREE_DUEL_CANCEL_BUTTON) != 0) {
            SD_SEPlayFull(SD_SE_CANCEL);
            gMain_bActiveModeState = MAIN_MODE_MENU;
            return;
        }
        if ((gInput_awPadPressed[0] & FREE_DUEL_CONFIRM_BUTTONS) == 0) {
            return;
        }
#ifdef MEMORIES_PC
        if (!Duelists_Available(cell_duelist(gFreeDuel_bCursorRow * FREE_DUEL_GRID_COLUMN_COUNT +
                                             gFreeDuel_bCursorColumn))) {
            return;
        }
        /* Deck Build is duelist 0, which is the top left of the first page
         * only: on a later page that cell is somebody to duel. */
        if (cell_duelist(gFreeDuel_bCursorRow * FREE_DUEL_GRID_COLUMN_COUNT +
                         gFreeDuel_bCursorColumn) == 0) {
#else
        if (gFreeDuel_abGridAvailable[
                gFreeDuel_bCursorRow * FREE_DUEL_GRID_COLUMN_COUNT +
                gFreeDuel_bCursorColumn] == 0) {
            return;
        }
        if ((gFreeDuel_bCursorColumn | gFreeDuel_bCursorRow) == 0) {
#endif
            BuildDeck_EnterNarrowConfirmMode();
            gMain_bReturnMode = MAIN_MODE_FREE_DUEL;
            gFreeDuel_bReturnFlags = 0x40;
            SD_SEPlayFull(SD_SE_COMMIT);
            return;
        }
        entry = gDuel_awPlayerDeck;
        for (index = 0; index < DECK_SIZE; index++) {
            if (*entry == 0) {
                SD_SEPlayFull(SD_SE_BUZZER);
                TextBox_CreateFlagged(
                    1, 8, 0x30, 0x6C, 0xE0, 0x10,
                    FREE_DUEL_EMPTY_DECK_DIALOG_ID
                );
                gFreeDuel_bScreenFlags |= 0x20;
                return;
            }
            entry++;
        }
        SD_SEPlayFull(SD_SE_COMMIT);
        gFreeDuel_bReturnFlags = 0x80;
        Main_StartDuel(
            -1,
#ifdef MEMORIES_PC
            /* The opponent, which is the cell only on the first page. */
            cell_duelist(gFreeDuel_bCursorRow * FREE_DUEL_GRID_COLUMN_COUNT +
                         gFreeDuel_bCursorColumn),
#else
            gFreeDuel_bCursorRow * FREE_DUEL_GRID_COLUMN_COUNT +
                gFreeDuel_bCursorColumn,
#endif
            0x6000, 0x6000);
#ifdef MEMORIES_PC
        /* Audio > Campaign music in Free Duel: the opponent's campaign songs
           -- its duel's and its animated battle's -- in place of the Free
           Duel ones Main_StartDuel just set (pc/free_duel/campaign_music.c).
           The campaign takes them from the story's duel record and the
           opponent id (Text_StartCampaignDuel); a mod's duelist, and one
           without a campaign duel, keeps the Free Duel songs. */
        if (Settings_Get(SET_CAMPAIGN_DUEL_MUSIC)) {
            const int opponent = cell_duelist(gFreeDuel_bCursorRow * FREE_DUEL_GRID_COLUMN_COUNT +
                                              gFreeDuel_bCursorColumn);
            gDuel_wBgmId = (u16)CampaignMusic_ForDuelist(opponent, gDuel_wBgmId);
            gDuel_wAnimatedBattleBgmCommand =
                (u16)CampaignMusic_BattleForDuelist(opponent, gDuel_wAnimatedBattleBgmCommand);
        }
#endif
        gDuel_bPostDuelMainMode = MAIN_MODE_FREE_DUEL;
        gMain_bActiveModeState = MAIN_MODE_DUEL;
    }
}

void FreeDuel_Entry(void)
{
    s32 phase;

    rand();
    FreeDuel_UpdateScreen();
    phase = gGraphics_dwSyncedFrameCount & 0x7F;
    if (phase < 0x10) {
        if (phase >= 8) {
            phase = 0xF - phase;
        }
        gFreeDuel_pCursorWidget->field_44.scale.y =
            phase * 48 + 0x1000;
        gFreeDuel_pCursorWidget->field_44.scale.x =
            phase * 48 + 0x1000;
    }
    FreeDuel_UpdateSparkle();
}
