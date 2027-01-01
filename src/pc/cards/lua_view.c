/* The game's side of what a script reads (src/pc/mods/lua_view.h): copies of the cards and of the duel as they are now. */
#include "pc/mods/lua_view.h"
#include "pc/mods/lua_game.h"
#include "cards.h"
#include "disc_pools.h"
#include "fields.h"
#include "monster_effects_duel.h"
#include "tables.h"
#include "pc/free_duel/duelists.h"
#include "game/card_constants.h"
#include "game/duel_card.h"
#include "game/duel_card_layout.h"
#include "game/duel_scene.h"
#include "pc/sdk/display.h"
#include <stdio.h>
#include <string.h>

extern unsigned char gMain_bActiveModeState, gMain_bModeRunnerStep;
extern u8 gDuel_abCardLevelAttr[];
extern u16 gDuel_awPlayerDeck[];
extern s8 gDuel_bOpponentID;

static int card_count(void)
{
    int id = 0;
    while (Cards_Valid(id + 1)) id++;
    return id;
}

static int read_card(int id, MemoriesLuaCard *out)
{
    static const char *const kinds[] = {"magic", "trap", "ritual", "equip"};
    unsigned stats;
    if (!Cards_Valid(id)) return 0;
    stats = (unsigned)gDuel_adwCardStats[id - 1];
    out->type = (int)(stats >> CARD_STAT_TYPE_SHIFT & CARD_STAT_TYPE_MASK);
    out->kind = out->type >= CARD_TYPE_MAGIC && out->type <= CARD_TYPE_EQUIP ? kinds[out->type - CARD_TYPE_MAGIC] : "monster";
    out->attack = (int)(stats & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE;
    out->defense = (int)(stats >> CARD_STAT_DEFENSE_SHIFT & CARD_STAT_VALUE_MASK) * CARD_STAT_SCALE;
    out->stars[0] = (int)(stats >> CARD_STAT_GUARDIAN_STAR_1_SHIFT & CARD_STAT_GUARDIAN_STAR_MASK);
    out->stars[1] = (int)(stats >> CARD_STAT_GUARDIAN_STAR_2_SHIFT & CARD_STAT_GUARDIAN_STAR_MASK);
    out->level = gDuel_abCardLevelAttr[id] & 0xF;
    out->attribute = gDuel_abCardLevelAttr[id] >> 4 & 0xF;
    if (!Cards_NameUtf8(id, out->name, sizeof(out->name))) out->name[0] = '\0';
    return 1;
}

static void read_place(DuelCardRecord *record, MemoriesLuaDuelCard *out)
{
    const unsigned flags = (unsigned short)record->status.f.flags;
    unsigned stats;
    if (record->card_id <= 0 || !(flags & DUEL_CARD_FLAG_OCCUPIED)) return;
    stats = (unsigned)Duel_CalcCardStats(record);
    out->id = record->card_id;
    out->attack = (int)(stats & 0xFFFF);
    out->defense = (int)(stats >> 16);
    out->face_down = (flags & DUEL_CARD_FLAG_FACE_DOWN) != 0;
    out->defending = (flags & DUEL_CARD_FLAG_DEFENSE_POSITION) != 0;
    out->used = (flags & DUEL_CARD_FLAG_USED_THIS_TURN) != 0;
}

/* Out of a duel the records hold the last one's cards: no duel then. */
static int read_duel(MemoriesLuaDuel *out)
{
    int side, place;
    if ((gMain_bActiveModeState & 31) != 3 || gMain_bModeRunnerStep != 0x81) return 0;
    out->turn = gDuel_bActiveSide & 1;
    out->opponent = gDuel_bOpponentID > 0 ? gDuel_bOpponentID : 0;
    out->field = Fields_Active() > 0 ? Fields_Active() : gDuel_bTerrain; /* a mod's field lies over a retail one */
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        const DuelSideState *state = &gDuel_aSideStates[side];
        DuelCardRecord *records = &gDuel_aCardRecords[side * DUEL_CARD_SIDE_RECORD_COUNT];
        MemoriesLuaDuelSide *to = &out->sides[side];
        to->life = (int)state->life_points.unsigned_value;
        to->deck = state->deck_draw_cursor < DECK_SIZE ? DECK_SIZE - state->deck_draw_cursor : 0;
        for (place = 0; place < HAND_SIZE; place++) {
            if (state->hand[place] >= 0) read_place(&records[place], &to->hand[place]); /* else its record keeps the card it had */
            read_place(&records[HAND_SIZE + place], &to->monsters[place]);
            read_place(&records[2 * HAND_SIZE + place], &to->spells[place]);
        }
    }
    return 1;
}

/* The first is Free Duel's Deck Build entry: no duelist to a script. */
static int duelist_count(void) { return Duelists_Count() - 1; }
/* The six that the disc's AI script lets see face-down cards: Heishin, Pegasus, Heishin 2nd, Seto 3rd, DarkNite, Nitemare. */
static int script_sees(int base) { return base == 8 || base == 15 || (base >= 35 && base <= 38); }
static int read_duelist(int id, MemoriesLuaDuelist *out)
{
    const unsigned short *record;
    if (id < 1 || !Duelists_Valid(id)) return 0;
    record = Duelists_RecordSlot(gDuel_awPlayerDeck, id); /* the save's state begins with the deck */
    snprintf(out->name, sizeof(out->name), "%s", Duelists_Name(id));
    out->base = Duelists_BaseId(id);
    out->sight = !Duelists_HidesFaceDown(id, !script_sees(out->base));
    out->wins = record[0], out->losses = record[1];
    return 1;
}

/* Played on the other side's turn, a card's effect has the turn lent to it (monster_effects_duel.c). */
static int side(void) { return gDuel_bActiveSide & 1; }

/* As Duel_SelectCardDrop and Duel_ShuffleDeck draw: the disc's row of the duelist's base, or this duelist's as the mods'
 * tables have it. */
static const unsigned short *read_pool(int id, int pool, int *count)
{
    const unsigned short *row, *edited;
    if (id < 1 || !Duelists_Valid(id) || !(row = DiscPools_Row(Duelists_BaseId(id), DISC_POOL_DECK + pool))) return NULL;
    edited = Tables_PoolFor(id, TABLES_POOL_DECK + pool, row);
    *count = edited ? gCard_nCount : CARD_COUNT;
    return edited ? edited + 1 : row; /* by card number, by it less one */
}

/* Through the monster effects' queue: made when the field has settled, with the game's own show of it. */
static int do_act(const MemoriesLuaAct *act)
{
    static const unsigned char actions[] = {MONSTER_DO_HEAL, MONSTER_DO_DAMAGE, MONSTER_DO_BOOST, MONSTER_DO_DESTROY,
                                            MONSTER_DO_MAGIC, MONSTER_DO_CHANGE_FIELD};
    MemoriesLuaDuel now;
    int record = act->side * DUEL_CARD_SIDE_RECORD_COUNT, card = 0;
    if (act->what == MEMORIES_ACT_MAGIC && (act->number > CARD_COUNT || !MonsterEffect_MagicUsable(act->number))) return -1;
    if (act->what == MEMORIES_ACT_FIELD && !Fields_Declared(act->number)) return -1;
    memset(&now, 0, sizeof(now));
    if (!read_duel(&now)) return 0;
    if (act->what == MEMORIES_ACT_MAGIC || act->what == MEMORIES_ACT_FIELD) {
        card = act->number;
    } else if (act->what == MEMORIES_ACT_BOOST || act->what == MEMORIES_ACT_DESTROY) {
        card = now.sides[act->side].monsters[act->place].id;
        if (!card) return 0;
        record += HAND_SIZE + act->place;
    }
    return MonsterEffects_Act(actions[act->what], record, card, act->number, act->defense);
}

int Memories_InTick(void); /* libetc.c */
static int script_ready(void) { return !Memories_InTick(); }

void MemoriesLuaView_Install(void)
{
    static const MemoriesLuaView view = {card_count, read_card, Cards_Named, read_duel, duelist_count, read_duelist, Duelists_Named, do_act,
                                         side, read_pool};
    MemoriesLuaView_Set(&view);
    LuaGame_SetReady(script_ready);
    LuaGame_SetPackets(Memories_ScriptPacketsBegin, Memories_ScriptPacketsEnd);
}
