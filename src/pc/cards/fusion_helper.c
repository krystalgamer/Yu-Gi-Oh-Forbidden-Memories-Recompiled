/* The static recomp's in-duel helper, adapted to native game records and
 * shared mod-aware rules. No fixed 722-card database or guest-pixel canvas. */
#include "fusion_helper.h"
#include "fusion.h"
#include "cards.h"
#include "fields.h"
#include "pc/tower/tower.h"
#include "rules.h"
#include "tables.h"
#include "pc/platform/settings.h"
#include "pc/platform/platform.h"
#include "pc/mods/events.h"
#include "pc/mods/hooks.h"
#include "pc/mods/mods.h"
#include "pc/rng.h"
#include "pc/text/overlay_text.h"
#include "game/duel_card.h"
#include "game/ai_script.h"
#include "game/duel_scene.h"
#include "game/display_object.h"
#include "game/duel_effect_states.h"
#define D_8009B360_AS_SIDE_ARRAY
#include <stdio.h>
#include <string.h>

extern unsigned char gMain_bActiveModeState, gMain_bModeRunnerStep, gDuel_bSceneSubStep;
/* The card types a terrain bonus can be for: retail's and a mod's (tables.c). */
#define FUSION_HELPER_TYPES 256
/* The glow breathes over GLOW_STEPS steps of 3 VBlanks: 90 frames a breath,
 * the 3D Monsters mod's field glow's (mods/3d-monsters/field_art.c). */
#define GLOW_STEPS 30
/* The most rows the panel shows: the hand's line, the field's, and what the
 * picks make in each place. */
#define FUSION_HELPER_ROWS 4
static struct { int x, y, w, h; } viewport;
static struct {
    int visible, picked, status;
    int other; /* a mod whose code may make it otherwise, and 1; 0 for none */
    FusionLine target, route, current; /* the hand's best; the way to it; the picks' own */
    /* Played onto a monster of the player's field (Fusion_PlanOnto): the
     * best such line, the monster it goes onto, and what the picks make
     * onto it. `onto` says there is one; it is shown beside the hand's,
     * whichever gives more ATK, with badges of its own. */
    int onto, field_status;
    FusionLine field_target, field_route, field_current;
    FusionCard field_base;
    /* What goes with the card being chosen (the picks', else the one under
     * the cursor): per hand card FUSION_FITS_FUSION, FUSION_FITS_EQUIP or 0,
     * and a bit per zone of the field whose monster the same cards go onto
     * with no failed step. */
    int glow[FUSION_HAND], fits;
    int pulse; /* where the glow's breath is, 0 to GLOW_STEPS - 1 */
    int card_x[FUSION_HAND], card_y[FUSION_HAND];
    char name[256], current_name[256], field_name[256], base_name[256], field_current_name[256];
    char fits_names[512];
    int field_zone; /* the zone of the field line's monster */
} view;

void FusionHelper_Viewport(int x, int y, int w, int h)
{ viewport.x = x; viewport.y = y; viewport.w = w; viewport.h = h; }

void FusionHelper_GetViewport(int *x, int *y, int *w, int *h)
{ *x = viewport.x; *y = viewport.y; *w = viewport.w; *h = viewport.h; }

/* A card of the hand shown, while a mod hooks Duel_CalcCardStats; else NULL. */
static DuelCardRecord *lent;

/* What the mod's code makes of a card's ATK and DEF, put into the card's own:
 * the duel asks by a record of its table, so the hand's card lends its own for
 * the question, with this card in it, and has it back as it was. */
static void ask_stats(FusionCard *of)
{
    DuelCardRecord kept;
    unsigned stats;
    if (!lent || !of->id || of->type >= 20) return;
    kept = *lent;
    lent->card_id = (s16)of->id;
    lent->attack = (STAT16)of->attack;
    lent->defense = (STAT16)of->defense;
    lent->stat_modifier = (s16)of->modifier;
    lent->defense_modifier = (s16)of->defense_modifier;
    lent->status.f.terrain_modifier = (s16)of->terrain;
    stats = (unsigned)Duel_CalcCardStats(lent);
    *lent = kept;
    of->attack += (int)(stats & 0xFFFF) - Fusion_Attack(*of);
    of->defense += (int)(stats >> 16) - Fusion_Defense(*of);
}

static FusionCard card(int id)
{
    FusionCard result = {0};
    unsigned stats;
    if (!Cards_Valid(id)) return result;
    stats = (unsigned)gDuel_adwCardStats[id - 1];
    result.id = id;
    result.type = Cards_Type(id);
    result.attack = (int)(stats & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE;
    result.defense = (int)(stats >> CARD_STAT_DEFENSE_SHIFT & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE;
    result.terrain = Duel_GetTerrainBoost(result.type);
    ask_stats(&result);
    return result;
}

/* Not the duel's own `gText_GlobalStringOffsets & 0xFFFF0000` bank arithmetic: clang can
 * fold that to 0 for the pinned symbol (it did in the Windows build, leaving
 * a blank name). Cards_NameUtf8 uses the bank's address. */
static void name(int id, char out[256])
{
    out[0] = 0;
    if (Cards_Valid(id) && Cards_NameUtf8(id, out, 256) && out[0]) return;
    if (Cards_Valid(id)) snprintf(out, 256, "Card %d", id);
}

/* What placement gives (duel_scene_card_placement.c): a mod's bonuses for
 * the equip and monster, kept where the 16-bit modifiers hold them. */
static void bonuses(int equipment, int monster, int modifier, int defense_modifier, int *attack, int *defense)
{
    int value, guard, had;
    int room = 2 * Tables_StatCapEither();
    Tables_EquipBoost(equipment, monster, &value, &guard);
    if (room > TABLES_LIMIT_BONUS_MAX) room = TABLES_LIMIT_BONUS_MAX;
    if (modifier + value > room) value = room - modifier;
    if (modifier + value < -room) value = -room - modifier;
    had = modifier + defense_modifier;
    if (had + guard > room) guard = room - had;
    if (had + guard < -room) guard = -room - had;
    if (defense_modifier + guard - value > TABLES_LIMIT_BONUS_MAX) guard = TABLES_LIMIT_BONUS_MAX - defense_modifier + value;
    if (defense_modifier + guard - value < -TABLES_LIMIT_BONUS_MAX) guard = -TABLES_LIMIT_BONUS_MAX - defense_modifier + value;
    *attack = value;
    *defense = guard;
}

/* An applied mod with code over the placement of a card, and 1; 0 for none:
 * the whole of that screen, and no question the helper can ask. It says whose
 * code may make the card otherwise. */
static int other_code(void)
{
    const void *function;
    int i, owner;
    for (i = 0; Hooks_At(i, &owner, &function); i++)
        if (function == (const void *)DuelScene_UpdateCardPlacement && Mods_Active(owner)) return owner + 1;
    return 0;
}

/* A mod's code answers what fuses or equips. */
static int answered(void)
{
    return Mods_HasSubscribers(MEMORIES_EVENT_FUSION) || Mods_HasSubscribers(MEMORIES_EVENT_EQUIP) ||
        Hooks_IsHooked((const void *)Duel_CheckFusion) || Hooks_IsHooked((const void *)Duel_CheckEquip);
}

/* What the duel itself asks when a card is placed (duel_scene.c), and the
 * CPU's search (ai_script.c) and AI Hard Mode's while they only look. */
static int ask_fusion(int a, int b) { return Duel_CheckFusion(a, b); }
static int ask_equip(int equipment, int monster) { return Duel_CheckEquip(equipment, monster); }

/* The rules as the duel has them, for fusion.h's planner: a mod's code where one answers, else the tables. */
static const FusionRules *duel_rules(void)
{
    static const FusionRules tables = {card, CardRules_Fusion, CardRules_Equip, NULL, bonuses},
                             code = {card, ask_fusion, ask_equip, NULL, bonuses};
    return answered() ? &code : &tables;
}

int FusionHelper_Step(const FusionCard *first, const FusionCard *second, FusionCard *out)
{
    return Fusion_Step(duel_rules(), *first, *second, out);
}

static void look(void)
{
    const FusionRules *rules = duel_rules();
    FusionCard hand[FUSION_HAND] = {{0}}, field[DUEL_FIELD_ROW_SIZE] = {{0}};
    int prefix[FUSION_HAND] = {-1, -1, -1, -1, -1};
    int slot, picked = 0, count = 0, side = gDuel_bActiveSide, cursor;
    memset(&view, 0, sizeof(view));
    if (!Settings_Get(SET_FUSION_HELPER) || (gMain_bActiveModeState & 31) != 3 || gMain_bModeRunnerStep != 0x81 ||
        (gDuel_wSceneStateFlags & DUEL_SCENE_PHASE_MASK) != 4 ||
        (gDuel_bSceneSubStep & 15) != 1 || side > 1 || gDuel_bSide0ControllerSelector[side] >= 0 || gDuel_bEffectState ||
        gDuel_wCardEffectFlags || gDuel_bQuitDialogState) return;
    for (slot = 0; slot < FUSION_HAND; slot++) {
        const DuelHandSlot *pick = &gDuelHand_aSlots[slot];
        const DisplayObject *object = (const DisplayObject *)pick->object;
        const DuelCardRecord *record;
        int index;
        if (!object) continue;
        /* The object's actual record also works for side 2 and moved hands. */
        index = object->kind_index.card_record_index;
        if (index < 0 || index >= DUEL_CARD_RECORD_COUNT) return;
        record = &gDuel_aCardRecords[index];
        if (!Cards_Valid(record->card_id) || !(record->status.f.flags & DUEL_CARD_FLAG_OCCUPIED)) return;
        hand[slot] = (FusionCard){record->card_id, Cards_Type(record->card_id),
            record->attack, record->defense, record->stat_modifier, record->status.f.terrain_modifier,
            record->defense_modifier};
        view.card_x[slot] = (short)object->xy.h.x;
        view.card_y[slot] = (short)object->xy.h.y;
        count++;
        if (pick->order_marker) {
            int order = pick->selection_order;
            if (order < 1 || order > FUSION_HAND || prefix[order - 1] >= 0) return;
            prefix[order - 1] = slot;
            picked++;
        }
    }
    if (!count) return;
    for (slot = 0; slot < picked; slot++) if (prefix[slot] < 0) return;
    /* The hand's record of the side (DuelScene_UpdateHandActions). */
    cursor = (s8)gDuel_abSelectionSides[side].records[0].hand_cursor_slot;
    if (cursor < 0 || cursor >= FUSION_HAND || !hand[cursor].id) cursor = -1;
    /* The monster zones of the side playing: row 2 of its block of the
     * field grid, whose bytes are the record of each zone's card (as
     * ai_guard.c and DuelScene_UpdateFieldActions read it). */
    for (slot = 0; slot < DUEL_FIELD_ROW_SIZE; slot++) {
        int index = gDuel_abFieldGridCardRecordIndices.flat[
            side * DUEL_FIELD_SIDE_GRID_SLOT_COUNT + 2 * DUEL_FIELD_ROW_SIZE + slot];
        const DuelCardRecord *record;
        if (index >= DUEL_CARD_RECORD_COUNT) continue;
        record = &gDuel_aCardRecords[index];
        if (!(record->status.f.flags & DUEL_CARD_FLAG_OCCUPIED) || !Cards_Valid(record->card_id) ||
            Cards_Type(record->card_id) >= 20) continue;
        field[slot] = (FusionCard){record->card_id, Cards_Type(record->card_id),
            record->attack, record->defense, record->stat_modifier, record->status.f.terrain_modifier,
            record->defense_modifier};
    }
    view.visible = 1;
    view.other = other_code();
    view.picked = picked;
    Fusion_SetCaps(Tables_StatCap(0), Tables_StatCap(1)); /* Draw's describe and ask_stats read them too */
    if (Hooks_IsHooked((const void *)Duel_CalcCardStats)) {
        for (slot = 0; !hand[slot].id; slot++) {}
        lent = &gDuel_aCardRecords[((const DisplayObject *)gDuelHand_aSlots[slot].object)->kind_index.card_record_index];
        for (slot = 0; slot < FUSION_HAND; slot++) ask_stats(&hand[slot]);
        for (slot = 0; slot < DUEL_FIELD_ROW_SIZE; slot++) ask_stats(&field[slot]);
    }
    {
        /* The search is asked for at every frame shown (Signature, then
         * Draw), and with a mod's thousands of rules it costs milliseconds
         * on a phone: its answer is kept while what it reads is the same.
         * That is the hand and the picks, the caps, the field (a fused
         * card's terrain bonus, for every type a mod may add), the tower
         * floor's rules, the mods' tables, the cards' numbers (the result's
         * may change by a Save of the editor), their hooks and subscriptions
         * (one on the rules may come or go with the hand open) and their
         * options. The glow and the monsters it fits onto also read the
         * cursor, so they are kept apart, under the search's own answer and
         * the cursor: a move of the cursor redoes them alone. */
        static struct {
            FusionCard hand[FUSION_HAND], monsters[DUEL_FIELD_ROW_SIZE];
            int prefix[FUSION_HAND], picked, caps[2], field, tower, boosts[FUSION_HELPER_TYPES];
            unsigned tables, cards, hooks, events;
            int code;
        } key, kept;
        static int have, searches, glow_search = -1, glow_cursor;
        static FusionLine target, current, route, field_target, field_current, field_route;
        static FusionCard field_base;
        static int status, field_status, field_zone, glow[FUSION_HAND], fits;
        int type;
        memset(&key, 0, sizeof(key));
        memcpy(key.hand, hand, sizeof(key.hand));
        memcpy(key.monsters, field, sizeof(key.monsters));
        memcpy(key.prefix, prefix, sizeof(key.prefix));
        key.picked = picked;
        key.caps[0] = Tables_StatCap(0);
        key.caps[1] = Tables_StatCap(1);
        key.field = Fields_Active();
        key.tower = Tower_DuelRules();
        for (type = 0; type < FUSION_HELPER_TYPES; type++) key.boosts[type] = Duel_GetTerrainBoost(type);
        key.tables = Tables_Generation();
        key.cards = Cards_Refreshes();
        key.hooks = Hooks_Generation();
        key.events = Mods_EventsGeneration();
        key.code = answered();
        if (!have || memcmp(&key, &kept, sizeof(key))) {
            FusionLine none, ahead;
            Fusion_Plan(rules, hand, NULL, 0, 0, &none, &target);
            Fusion_Plan(rules, hand, prefix, picked, 0, &current, &ahead);
            status = Fusion_Toward(rules, hand, prefix, picked, target.card, &route);
            /* The best line onto each monster of the field; the first
             * zone wins a tie. */
            memset(&field_target, 0, sizeof(field_target));
            memset(&field_current, 0, sizeof(field_current));
            memset(&field_route, 0, sizeof(field_route));
            memset(&field_base, 0, sizeof(field_base));
            field_status = 0;
            field_zone = -1;
            for (slot = 0; slot < DUEL_FIELD_ROW_SIZE; slot++) {
                FusionLine mine, onto;
                if (!field[slot].id) continue;
                Fusion_PlanOnto(rules, field[slot], hand, NULL, 0, 0, &mine, &onto);
                if (onto.count && (!field_target.count || Fusion_Attack(onto.card) > Fusion_Attack(field_target.card))) {
                    field_target = onto;
                    field_base = field[slot];
                    field_zone = slot;
                }
            }
            if (field_target.count) {
                FusionLine none_onto;
                Fusion_PlanOnto(rules, field_base, hand, prefix, picked, 0, &field_current, &none_onto);
                field_status = Fusion_TowardOnto(rules, field_base, hand, prefix, picked, field_target.card, &field_route);
            }
            memcpy(&kept, &key, sizeof(kept)); /* every byte, as memcmp reads them */
            have = 1;
            searches++;
        }
        if (glow_search != searches || (!picked && glow_cursor != cursor)) {
            /* What goes with the card being chosen: the picks' card once
             * there are picks, else the one under the cursor (played alone).
             * Each other hand card that fuses with it or equips it (or that
             * it equips), and each monster of the field that the same cards
             * go onto with no failed step. */
            memset(glow, 0, sizeof(glow));
            fits = 0;
            {
                FusionCard from = {0};
                int alone[1], plays = picked, *play = prefix;
                if (picked) from = current.card;
                else if (cursor >= 0) {
                    from = hand[cursor];
                    alone[0] = cursor;
                    play = alone;
                    plays = 1;
                }
                for (slot = 0; from.id && slot < FUSION_HAND; slot++) {
                    int i, chosen = !picked && slot == cursor;
                    for (i = 0; i < picked; i++) chosen |= prefix[i] == slot;
                    if (!chosen) glow[slot] = Fusion_Fits(rules, from, hand[slot]);
                }
                for (slot = 0; from.id && slot < DUEL_FIELD_ROW_SIZE; slot++) {
                    FusionLine mine, onto;
                    if (!field[slot].id) continue;
                    Fusion_PlanOnto(rules, field[slot], hand, play, plays, 0, &mine, &onto);
                    if (mine.count == plays && !mine.failed) fits |= 1 << slot;
                }
            }
            glow_search = searches;
            glow_cursor = cursor;
        }
        view.target = target;
        view.current = current;
        view.route = route;
        view.status = status;
        memcpy(view.glow, glow, sizeof(view.glow));
        view.fits = fits;
        for (slot = 0; slot < FUSION_HAND; slot++)
            if (glow[slot]) view.pulse = (int)(Platform_VBlankCount() / 3 % GLOW_STEPS);
        /* Shown with the hand's whenever there is one: the most ATK is not
         * always the play that makes sense (an equip onto the field beside
         * a fusion in the hand). */
        if (field_target.count) {
            view.onto = 1;
            view.field_target = field_target;
            view.field_current = field_current;
            view.field_route = field_route;
            view.field_status = field_status;
            view.field_base = field_base;
            view.field_zone = field_zone;
        }
    }
    lent = NULL;
    name(view.target.card.id, view.name);
    name(view.current.card.id, view.current_name);
    if (view.onto) {
        name(view.field_target.card.id, view.field_name);
        name(view.field_base.id, view.base_name);
        name(view.field_current.card.id, view.field_current_name);
    }
    for (slot = 0; slot < DUEL_FIELD_ROW_SIZE; slot++) {
        char monster[256];
        size_t used = strlen(view.fits_names);
        /* The field line names its own monster already. */
        if (!(view.fits & 1 << slot) || (view.onto && slot == view.field_zone)) continue;
        name(field[slot].id, monster);
        snprintf(view.fits_names + used, sizeof(view.fits_names) - used, "%s%s", used ? ", " : "", monster);
    }
}

/* A mod's code may draw a random number for its answer, the game's or the
 * mods' own: looking at the hand takes none, and tells no mod of a fusion. */
static void update(void)
{
    unsigned char kept[16];
    uint32_t game = gRand_dwSeed;
    unsigned size;
    void *seed = Mods_RandSeed(&size);
    if (size > sizeof(kept)) size = sizeof(kept);
    memcpy(kept, seed, size);
    Mods_Asking(1);
    look();
    Mods_Asking(0);
    memcpy(seed, kept, size);
    gRand_dwSeed = game;
}

unsigned FusionHelper_Signature(void)
{
    const unsigned char *bytes = (const unsigned char *)&view;
    unsigned hash = 2166136261u;
    size_t i;
    update();
    for (i = 0; i < sizeof(view); i++) hash = (hash ^ bytes[i]) * 16777619u;
    return view.visible ? hash : 0;
}

static void fill(MenuCanvas *canvas, int x, int y, int w, int h, uint32_t color, unsigned alpha)
{
    int row, col;
    for (row = y; row < y + h; row++)
        for (col = x; col < x + w; col++) OverlayText_Blend(canvas, col, row, color, alpha);
}

/* Grows the bounds by a rectangle (left/top inclusive, right/bottom not). */
static void include(int *x, int *y, int *w, int *h, int left, int top, int right, int bottom)
{
    if (*w <= 0 || *h <= 0) { *x = left; *y = top; *w = right - left; *h = bottom - top; return; }
    if (left < *x) { *w += *x - left; *x = left; }
    if (top < *y) { *h += *y - top; *y = top; }
    if (right > *x + *w) *w = right - *x;
    if (bottom > *y + *h) *h = bottom - *y;
}

/* A frame `thick` pixels wide inside the rectangle. */
static void ring(MenuCanvas *canvas, int x, int y, int w, int h, int thick, uint32_t color, unsigned alpha)
{
    fill(canvas, x, y, w, thick, color, alpha);
    fill(canvas, x, y + h - thick, w, thick, color, alpha);
    fill(canvas, x, y + thick, thick, h - 2 * thick, color, alpha);
    fill(canvas, x + w - thick, y + thick, thick, h - 2 * thick, color, alpha);
}

/* Game picture coordinates (320x240; 2D stays centred when widened) to window pixels. */
/* A hand card's picture starts HAND_CARD_INSET right of and below its
 * object's position (measured on the presented frame). */
enum { FIELD_BOX_LEFT = 13, FIELD_BOX_TOP = 24, HAND_CARD_WIDTH = 47, HAND_CARD_HEIGHT = 56, HAND_CARD_INSET = 2 };
static int screen_x(int x)
{ return viewport.x + viewport.w / 2 + (x - 160) * viewport.w / (Platform_Widescreen() ? 426 : 320); }
static int screen_y(int y) { return viewport.y + y * viewport.h / 240; }

static void describe(char *out, size_t size, const char *label, const char *card_name, FusionCard card)
{
    if (card.type >= 20) snprintf(out, size, "%s%s   Spell / trap", label, card_name);
    else snprintf(out, size, "%s%s   ATK %d  DEF %d", label, card_name, Fusion_Attack(card), Fusion_Defense(card));
}

/* The best card the hand can make and its stats: white before a real
 * choice is made, green when the picks make it, red when they make
 * anything else or cannot get there. Under it, from two picks on, what
 * going ahead now gives. */
void FusionHelper_Draw(MenuCanvas *canvas, int *x, int *y, int *w, int *h)
{
    char lines[5][512] = {"", "", "", "", ""};
    uint32_t color = 0xf2f6f8u, field_color = 0xf2f6f8u;
    int i, pass, rows = 1, fits_row = -1, font, badge, pad, row, width, height, margin, gap;
    *x = *y = *w = *h = 0;
    update();
    if (!view.visible || viewport.w <= 0 || viewport.h <= 0) return;
    font = badge = viewport.h / 42 < 8 ? 8 : viewport.h / 42 > 40 ? 40 : viewport.h / 42;
    if (!view.target.count)
        snprintf(lines[0], sizeof(lines[0]), "No fusions in hand");
    else {
        describe(lines[0], sizeof(lines[0]), view.onto ? "Hand: " : "", view.name, view.target.card);
        /* Green only when going ahead now gives it. Two or more picks that
         * give anything else (even on the way) are red; so is a first pick
         * that is not one of its materials. */
        if (view.picked >= 2) color = view.status == 2 ? 0x8fd6a0u : 0xe8867cu;
        else if (view.picked && !view.status) color = 0xe8867cu;
    }
    if (view.onto) {
        /* Onto a monster of the field, which goes first: one pick is
         * already a fusion, so green or red from the first. */
        char label[300];
        size_t used;
        snprintf(label, sizeof(label), "Field (blue): ");
        describe(lines[rows], sizeof(lines[rows]), label, view.field_name, view.field_target.card);
        used = strlen(lines[rows]);
        snprintf(lines[rows] + used, sizeof(lines[rows]) - used, "   onto %s", view.base_name);
        rows++;
        if (view.picked) field_color = view.field_status == 2 ? 0x8fd6a0u : view.field_status ? 0xf2f6f8u : 0xe8867cu;
    }
    /* What the picks make in the hand (played onto an empty zone), and,
     * with a monster to go onto, what they make onto it: where they go is
     * only chosen after the picks, so both are shown. */
    if (view.target.count && view.picked >= 2)
        describe(lines[rows++], sizeof(lines[0]), view.onto ? "Result in hand: " : "Result: ",
                 view.current_name, view.current.card);
    if (view.onto && view.picked) {
        char label[300];
        snprintf(label, sizeof(label), "Result onto %s: ", view.base_name);
        describe(lines[rows++], sizeof(lines[0]), label, view.field_current_name, view.field_current.card);
    }
    /* The other monsters of the field the card being chosen goes onto,
     * last and only while there is room: past FUSION_HELPER_ROWS the font
     * shrinks until the panel covers the FIELD box. */
    if (view.fits_names[0] && rows < FUSION_HELPER_ROWS) {
        fits_row = rows;
        snprintf(lines[rows++], sizeof(lines[0]), "Fits onto: %s", view.fits_names);
    }
    if (view.other) {
        size_t used = strlen(lines[0]);
        snprintf(lines[0] + used, sizeof(lines[0]) - used, "   (%s may change it)", Mods_Name(view.other - 1));
    }
    if (lines[0][0]) {
        /* A see-through strip above the FIELD box (game lines 0-23),
         * left-aligned with it, clear of the zones and the hand. The font
         * shrinks until every row fits there. */
        margin = viewport.h / 240 > 1 ? viewport.h / 240 : 1;
        gap = screen_y(FIELD_BOX_TOP) - viewport.y - 2 * margin;
        if (font > gap * 4 / (rows * 5 + 2)) font = gap * 4 / (rows * 5 + 2);
        if (font < 8) font = 8;
        pad = font / 2;
        row = font + font / 4;
        width = OverlayText_Width(lines[0], font);
        for (i = 1; i < rows; i++)
            if (OverlayText_Width(lines[i], font) > width) width = OverlayText_Width(lines[i], font);
        width += 2 * pad;
        height = rows * row + font / 2;
        *x = screen_x(FIELD_BOX_LEFT);
        *y = viewport.y + margin + (gap - height) / 2;
        if (*y < viewport.y) *y = viewport.y;
        if (width > viewport.x + viewport.w - margin - *x) width = viewport.x + viewport.w - margin - *x;
        if (width <= 0) return;
        *w = width; *h = height;
        fill(canvas, *x, *y, width, height, 0x0b0f18u, 150);
        for (i = 0; i < rows; i++)
            OverlayText_Draw(canvas, *x + pad, *y + font / 4 + row * i + row / 2, *x + width - pad, lines[i], font,
                             !i ? color : view.onto && i == 1 ? field_color :
                             i == fits_row ? 0xffff5au : 0xc4ccd2u);
    }
    /* A thin glow just outside each hand card that goes with the card being
     * chosen, breathing as the 3D Monsters mod's field glow does and in its
     * light yellow (255, 255, 90) for a fusion; light green, the equip
     * cards' own, for an equip. A strong ring and a faint one round it,
     * never fully off at the dimmest. */
    for (i = 0; i < FUSION_HAND; i++) {
        static const unsigned char breath[GLOW_STEPS] = {
            89, 91, 96, 105, 117, 131, 147, 163, 181, 198, 214, 228, 239, 248, 253,
            255, 253, 248, 239, 228, 214, 198, 181, 163, 147, 131, 117, 105, 96, 91};
        int left, top, right, bottom, thick = viewport.h / 200 > 2 ? viewport.h / 200 : 2;
        unsigned level = breath[view.pulse % GLOW_STEPS];
        uint32_t tint;
        if (!view.glow[i]) continue;
        tint = view.glow[i] == FUSION_FITS_FUSION ? 0xffff5au : 0x8cffa8u;
        left = screen_x(view.card_x[i] + HAND_CARD_INSET) - thick;
        top = screen_y(view.card_y[i] + HAND_CARD_INSET) - thick;
        right = screen_x(view.card_x[i] + HAND_CARD_INSET + HAND_CARD_WIDTH) + thick;
        bottom = screen_y(view.card_y[i] + HAND_CARD_INSET + HAND_CARD_HEIGHT) + thick;
        ring(canvas, left, top, right - left, bottom - top, thick, tint, 120 + 135 * level / 255);
        ring(canvas, left - thick, top - thick, right - left + 2 * thick, bottom - top + 2 * thick, thick, tint,
             90 * level / 255);
        include(x, y, w, h, left - thick, top - thick, right + thick, bottom + thick);
    }
    /* Pick-order badges in each hand card's top-right corner (the game's
     * own selection tags take the top-left one) while the card can still be
     * made; picks made are skipped. Both routes have the same small dark
     * badges: the hand's numbered in white, the one onto the field monster
     * (the hand's cards after the monster) in light blue, just under them,
     * so both plays can be read at once. */
    for (pass = 0; pass < 2; pass++) {
        const FusionLine *route = pass ? &view.field_route : &view.route;
        if (pass && !view.onto) break;
        if ((pass ? view.field_status : view.status) != 1) continue;
        for (i = view.picked; i < route->count; i++) {
            char number[8];
            int slot = route->slots[i], size = badge + badge / 2;
            int by = screen_y(view.card_y[slot] + 5) + (pass ? size + size / 6 : 0);
            int bx;
            snprintf(number, sizeof(number), "%d", i + 1);
            bx = screen_x(view.card_x[slot] + HAND_CARD_WIDTH - 3) - size;
            fill(canvas, bx, by, size, size, 0x0b0f18u, 170);
            OverlayText_Draw(canvas, bx + (size - OverlayText_Width(number, badge)) / 2, by + size / 2,
                             bx + size, number, badge, pass ? 0x8cc8ffu : 0xf2f6f8u);
            include(x, y, w, h, bx, by, bx + size, by + size);
        }
    }
    /* Bounds are consumed by the platform's partial upload/clear path. */
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*w > canvas->width - *x) *w = canvas->width - *x;
    if (*h > canvas->height - *y) *h = canvas->height - *y;
}
