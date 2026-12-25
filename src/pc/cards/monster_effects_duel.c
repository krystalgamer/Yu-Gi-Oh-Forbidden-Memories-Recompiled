/* Monster effects in a duel (monster_effects_duel.h). */
#include "monster_effects_duel.h"
#include "cards.h"
#include "fields.h"
#include "tables.h"
#include "damage_number.h"
#include "pc/mods/mods.h"
#include "pc/mods/events.h"
#include "pc/debug/log.h"
#include "game/card_constants.h"
#include "pc/duel_view/duel_view.h"
#include "game/duel_card.h"
#include "game/duel_scene.h"
#include "game/duel_grid.h"
#include "game/duel_effect_states.h"
#include "game/duel_effect_object_pool.h"
#include "game/display_object.h"
#include "game/display_object_work_slots.h"
#include "game/display_object_system.h"
#include "game/sound.h"
#include "game/ai_constants.h"
#include <string.h>

/* The mods' event numbers what happened as the cards' "when" does. */
typedef char MonsterEffects_events_match[MEMORIES_MONSTER_SUMMON == MONSTER_WHEN_SUMMON &&
    MEMORIES_MONSTER_FLIP == MONSTER_WHEN_FLIP && MEMORIES_MONSTER_DRAW == MONSTER_WHEN_DRAW &&
    MEMORIES_MONSTER_COMBAT == MONSTER_WHEN_COMBAT && MEMORIES_MONSTER_DESTROYED == MONSTER_WHEN_DESTROYED &&
    MEMORIES_MONSTER_DESTROY_OPPONENT == MONSTER_WHEN_DESTROY_OPPONENT ? 1 : -1];

/* The record of the trap that sprang; the field phase's frame timer (src/unmatched.h). */
extern u8 gDuel_bSelectedTrapSlot;
extern u16 gDuel_wDisplayTransitionFlags;

#define S gMonsterEffects
#define PHASE_STARTUP 1
#define PHASE_HAND 4
#define PHASE_FIELD 5
#define PHASE_BATTLE 9
#define PHASE_RESUME 11 /* back from the 3D battle: removes gDuel_bBattleRemovalSlot0 and 1 */
#define PAUSE_FRAMES 24
#define CHAIN_MAX 200           /* a guard: no field settles after this many in a row */
#define SE_HEAL 0x14            /* the LP recovery cards' sound */
#define SE_DAMAGE 0x1C          /* the direct damage cards' */
#define SE_BOOST 0x0C           /* a card put down */
#define SE_FLIP 0x0B            /* a card turned over */
#define CRUSH_CARD 661          /* whose removal a "destroy" plays */
#define SPLASH_HEAL 5           /* the LP recovery cards' effect request */
#define SPLASH_DAMAGE 6         /* the direct damage cards' */

/* The splashes' configs in the WA effect bank (src/overlays/duel_effects
 * effect_5.c, effect_6.c: gDuelEffect_LifePointRecoveryConfigs and gDuelEffect_DirectDamageConfigs, at these addresses in
 * the NA bank), one per card in their families. The number each shows is
 * a word of its own entry (DuelEffect5Config.number, an s32 at +0x1C;
 * DuelEffect6Config.column_value, an s16 at +0x1C). */
#define HEAL_CONFIGS 0x8015B4BCu
#define HEAL_CONFIG_SIZE 0x24
#define DAMAGE_CONFIGS 0x8015B3D8u
#define DAMAGE_CONFIG_SIZE 0x1E
#define CONFIG_NUMBER 0x1C
static const short heal_steps[] = {DUEL_MOOYAN_CURRY_RECOVERY, DUEL_RED_MEDICINE_RECOVERY,
                                   DUEL_GOBLINS_SECRET_REMEDY_RECOVERY, DUEL_SOUL_OF_THE_PURE_RECOVERY,
                                   DUEL_DIAN_KETO_RECOVERY};
static const short damage_steps[] = {DUEL_SPARKS_DAMAGE, DUEL_HINOTAMA_DAMAGE, DUEL_FINAL_FLAME_DAMAGE,
                                     DUEL_OOKAZI_DAMAGE, DUEL_TREMENDOUS_FIRE_DAMAGE};

static int monster_zone(int record)
{
    return record >= 0 && record < MONSTER_RECORDS && record % 15 >= 5 && record % 15 < 10;
}
static int owner(int record) { return record / 15; }
int MonsterEffects_DuelCardAttacks(int side, int card_id)
{
    int i;
    if (side < 0 || card_id <= 0) return 0;
    for (i = 0; i < S.duel_attack_total; i++) {
        if (S.duel_attack_side[i] == (unsigned char)side && S.duel_attack_card[i] == (short)card_id)
            return S.duel_attack_count[i];
    }
    return 0;
}
/* Whether the card has a battle_immunity whose count lasts the duel: only
 * those cards take a slot in the table, so 64 slots never run out. */
static int duel_counted(int card_id)
{
    const MonsterEffect *effects;
    const MonsterEffectEx *effects_ex = NULL;
    int n, e;
    n = Cards_MonsterEffects(card_id, &effects);
    Cards_MonsterEffectsEx(card_id, &effects_ex);
    if (!effects_ex) return 0;
    for (e = 0; e < n; e++) {
        if (effects[e].when == MONSTER_WHEN_FACE_UP &&
            effects[e].action == MONSTER_DO_BATTLE_IMMUNITY &&
            effects_ex[e].battle_modifier >= MONSTER_BATTLE_MOD_FIRST_ATTACKED &&
            effects_ex[e].battle_modifier <= MONSTER_BATTLE_MOD_AFTER_3_ATTACKS &&
            effects_ex[e].battle_reset == MONSTER_RESET_DUEL)
            return 1;
    }
    return 0;
}
static void add_duel_card_attack(int side, int card_id)
{
    int i;
    if (side < 0 || card_id <= 0 || !duel_counted(card_id)) return;
    for (i = 0; i < S.duel_attack_total; i++) {
        if (S.duel_attack_side[i] == (unsigned char)side && S.duel_attack_card[i] == (short)card_id) {
            if (S.duel_attack_count[i] < 255) S.duel_attack_count[i]++;
            return;
        }
    }
    if (S.duel_attack_total < MONSTER_DUEL_ATTACKS_MAX) {
        i = S.duel_attack_total++;
        S.duel_attack_side[i] = (unsigned char)side;
        S.duel_attack_card[i] = (short)card_id;
        S.duel_attack_count[i] = 1;
    }
}
static int phase(void) { return gDuel_wSceneStateFlags & DUEL_SCENE_PHASE_MASK; }

static void trace(const char *what, int card, int record, const MonsterEffect *effect)
{
    LOG(LOG_DUEL_EFFECTS, "monster effects: %s card %d record %d side %d: %s %s", what, card, record, owner(record),
        MonsterEffect_WhenNames[effect->when], MonsterEffect_DoNames[effect->action]);
}

static void queue(int card, int record, int when)
{
    const MonsterEffect *effects;
    int n = Cards_MonsterEffects(card, &effects), i;
    for (i = 0; i < n; i++) {
        if (effects[i].when != when) continue;
        if (S.count == MONSTER_QUEUE_MAX) {
            LOG(LOG_DUEL_EFFECTS, "monster effects: queue full: card %d's %s effect dropped", card,
                MonsterEffect_WhenNames[when]);
            return;
        }
        S.queue[S.count].card = (short)card;
        S.queue[S.count].record = (unsigned char)record;
        S.queue[S.count].effect = (unsigned char)i;
        S.count++;
        trace("queued", card, record, &effects[i]);
    }
}

void MonsterEffects_CardPlayed(int card, int side)
{
    const MonsterEffect *effects;
    int n = Cards_CardEffects(card, &effects), i;
    /* The first monster-zone record of the owner's side (records are 15 a
     * side: owner()) stands in as the source, giving the shared target and
     * LP helpers the owning side. CardEffects_Read rejects the targets that
     * would take this made-up source for a real monster. */
    int record = side * 15 + 5;
    for (i = 0; i < n; i++) {
        if (S.count == MONSTER_QUEUE_MAX) {
            LOG(LOG_DUEL_EFFECTS, "card effects: queue full: card %d's effect dropped", card);
            return;
        }
        S.queue[S.count].card = (short)card;
        S.queue[S.count].record = (unsigned char)record;
        S.queue[S.count].effect = (unsigned char)(i | MONSTER_TRIGGER_CARD_EFFECT);
        S.count++;
    }
}

void MonsterEffects_TrapPlayed(int card, int side)
{
    MonsterEffects_CardPlayed(card, side);
}

void MonsterEffects_AttackTrapPlayed(int card, int side)
{
    const MonsterEffect *effects;
    /* Its effects run within the battle: hold the battle's own triggers
     * until they are done, and cancel it if they took a participant. */
    if (Cards_CardEffects(card, &effects)) S.trap_pending = 1;
    MonsterEffects_CardPlayed(card, side);
}

void MonsterEffects_TrapPresented(int card, int side)
{
    /* The same presentation serves the battle's attack traps and the
     * traps that answer a card put down or a magic card. */
    if (phase() == PHASE_BATTLE) MonsterEffects_AttackTrapPlayed(card, side);
    else MonsterEffects_CardPlayed(card, side);
}

void MonsterEffects_TrackBattleParticipants(int attacker, int defender)
{
    S.trap_battle_record[0] = (short)attacker;
    S.trap_battle_record[1] = (short)defender;
}

int MonsterEffects_BattleAbortMask(void)
{
    int aborted = S.battle_abort;
    S.battle_abort = 0;
    return aborted;
}

void MonsterEffects_Removed(int record)
{
    int i;
    if (!S.trap_pending || phase() != PHASE_BATTLE) return;
    for (i = 0; i < 2; i++) {
        if (record == S.trap_battle_record[i]) S.battle_abort |= 1 << i;
    }
}

static int trap_participant(int record)
{
    int i;
    if (!S.trap_pending || phase() != PHASE_BATTLE) return 0;
    for (i = 0; i < 2; i++) {
        if (record == S.trap_battle_record[i] && !(S.battle_abort & (1 << i))) return 1;
    }
    return 0;
}

static int battle_participant(int record)
{
    int i, now = phase();
    if (now != PHASE_BATTLE && now != PHASE_RESUME) return 0;
    for (i = 0; i < 2; i++) {
        if (record == S.trap_battle_record[i] && !(S.battle_abort & (1 << i))) return 1;
    }
    return 0;
}

static int finish_attack_trap(void)
{
    if (!S.trap_pending) return 0;
    /* Battle setup deactivates both field records while their separate
     * battle objects are shown. Only an explicit removal cancels combat. */
    S.trap_pending = 0;
    if (!S.battle_abort) MonsterEffects_Battle();
    return S.count || S.battle_life_count;
}

/* MEMORIES_EVENT_MONSTER, before: whether a code mod took the occasion
 * (the card's own effects are then skipped). */
static int announce(int card, int record, int when, unsigned phase)
{
    MemoriesModEvent event = {MEMORIES_EVENT_MONSTER, 0, 0, 0, 0, 0, 0};
    event.phase = phase;
    event.a = card;
    event.b = record;
    event.c = when;
    Mods_Dispatch(&event);
    return event.handled;
}

/* Something happened to the monster `card` at `record`: the mods hear of
 * it, then its own effects for it are queued. */
static void occur(int card, int record, int when)
{
    int taken = announce(card, record, when, MEMORIES_BEFORE);
    if (!taken) queue(card, record, when);
    announce(card, record, when, MEMORIES_AFTER);
}

/* Whether `effect` of the card at `source` reaches the monster `card` at `target`. */
static int reaches(const MonsterEffect *effect, int source, int target, int card)
{
    switch (effect->target) {
    case MONSTER_TARGET_SELF: if (target != source) return 0; break;
    case MONSTER_TARGET_OWN: if (owner(target) != owner(source)) return 0; break;
    case MONSTER_TARGET_OTHERS: if (owner(target) != owner(source) || target == source) return 0; break;
    case MONSTER_TARGET_OPPONENT: if (owner(target) == owner(source)) return 0; break;
    case MONSTER_TARGET_ALL: break;
    case MONSTER_TARGET_BATTLE:
        /* The monster that attacked the flipped one, if it is still there. */
        if (source != S.defender || target != S.attacker || gDuel_aCardRecords[target].card_id != S.attacker_card) return 0;
        break;
    default: return 0;
    }
    /* A type past 127 is stored as a negative byte; only -1 (0xFF) is "any". */
    if (effect->type != -1 && Cards_Type(card) != (unsigned char)effect->type) return 0;
    if (effect->attribute >= 0 && Cards_Attribute(card) != effect->attribute) return 0;
    return 1;
}

/* How many times `effect` of the card at `source` is made: 1, or with a
 * "for_each" the face-up monsters it counts as the field was last looked
 * at (the battle's two as face up once it begins), the card too;
 * `fighter` and `foe` (-1 none) count face up, as a battle's two will. */
static int counted(const MonsterEffect *effect, int source, int fighter, int foe)
{
    int record, n = 0;
    if (effect->each == MONSTER_EACH_NONE) return 1;
    for (record = 0; record < MONSTER_RECORDS; record++) {
        if (!monster_zone(record) || !S.card[record] ||
            !(S.face_up[record] || record == fighter || record == foe)) continue;
        if (effect->each == MONSTER_EACH_OWN && owner(record) != owner(source)) continue;
        if (effect->each == MONSTER_EACH_OPPONENT && owner(record) == owner(source)) continue;
        if (effect->each_type != -1 && Cards_Type(S.card[record]) != (unsigned char)effect->each_type) continue;
        if (effect->each_attribute >= 0 && Cards_Attribute(S.card[record]) != effect->each_attribute) continue;
        n++;
    }
    return n;
}
static int times(const MonsterEffect *effect, int source) { return counted(effect, source, -1, -1); }

static int clamp(int value, int low, int high) { return value < low ? low : value > high ? high : value; }

/* A spell/trap has no source monster. Its supported LP targets name the
 * owner or the other duelist explicitly; monster effects retain their
 * original owner/heal and opponent/damage meanings. */
static int life_side(const MonsterEffect *effect, int side, int card_effect)
{
    if (!card_effect) return effect->action == MONSTER_DO_HEAL ? side : side ^ 1;
    return effect->target == MONSTER_TARGET_OPPONENT ? side ^ 1 : side;
}

/* A lasting boost: the modifiers equips use (both stats share
 * stat_modifier; defense_modifier is DEF's own on top), kept within what
 * their 16 bits and the stat cap leave room for. */
static void boost(DuelCardRecord *card, int attack, int defense)
{
    int room = 2 * Tables_StatCapEither(), had_defense;
    if (room > TABLES_LIMIT_BONUS_MAX) room = TABLES_LIMIT_BONUS_MAX;
    had_defense = card->stat_modifier + card->defense_modifier;
    card->stat_modifier = (s16)clamp(card->stat_modifier + attack, -room, room);
    card->defense_modifier = (s16)clamp(clamp(had_defense + defense, -room, room) - card->stat_modifier,
                                        -TABLES_LIMIT_BONUS_MAX, TABLES_LIMIT_BONUS_MAX);
}

static void lend_turn(int side)
{
    gDuel_bActiveSide = (u8)side;
    gDuel_pActiveSideState = &gDuel_aSideStates[side];
    gDuel_pActiveFieldGrid = gDuel_abFieldGridCardRecordIndices.flat + side * DUEL_FIELD_SIDE_GRID_SLOT_COUNT;
}

static void change_life(int side, int amount, int sound)
{
    DuelSideState *state = &gDuel_aSideStates[side];
    int life = state->life_points.unsigned_value;
    if (amount > 0) {
        int ceiling = state->max_life_points > life ? state->max_life_points : life;
        state->life_points.unsigned_value = (u16)(life + amount > ceiling ? ceiling : life + amount);
        if (sound) SD_SEPlayFull(SE_HEAL);
    } else {
        life = Mods_DamageLife(side, life, -amount, 1);
        state->life_points.unsigned_value = (u16)(life < 0 ? 0 : life);
        if (sound) SD_SEPlayFull(SE_DAMAGE);
    }
}

/* A data-defined field has no physical card id, but its render carrier does.
 * The terrain byte Forest..Yami is 1..6, and their actual card IDs are
 * 330..335.  The terrain routine derives the former from the low byte of
 * that real card ID (0x14A..0x14F); 0x4A itself is not a valid dispatcher
 * card ID.  Start that field card's two-step effect instead of copying its
 * final state here.  The terrain
 * handler then owns the swirl, sound, delayed package transfer, board swap
 * and stat refresh exactly as it does for a card played from the hand. */
static int change_field(int field, int side)
{
    int carrier;
    const int before = Fields_Active();
    if (!Fields_Declared(field)) return 0;
    carrier = Fields_Carrier(field);
    Fields_Activate(field);
    if (side != gDuel_bActiveSide) {
        S.swapped = 1;
        S.saved_turn = gDuel_bActiveSide;
        lend_turn(side);
    }
    S.running = 1;
    S.magic_card = 329 + carrier;
    DuelEffect_StartRetailCardEffect(S.magic_card, 0);
    if (Mods_EffectLeftOut() > 0) Fields_Start(before); /* a script left it out: the field stays the one it was */
    return 1;
}

static unsigned char *splash_number(int id, int config)
{
    return (unsigned char *)(uintptr_t)(id == SPLASH_HEAL ? HEAL_CONFIGS + config * HEAL_CONFIG_SIZE
                                                          : DAMAGE_CONFIGS + config * DAMAGE_CONFIG_SIZE) +
           CONFIG_NUMBER;
}

static int read_number(int id, const unsigned char *number)
{
    if (id == SPLASH_HEAL) {
        int value;
        memcpy(&value, number, sizeof(value));
        return value;
    } else {
        short value;
        memcpy(&value, number, sizeof(value));
        return value;
    }
}

static void write_number(int id, unsigned char *number, int value)
{
    if (id == SPLASH_HEAL) {
        memcpy(number, &value, sizeof(value));
    } else {
        short narrow = (short)value;
        memcpy(number, &narrow, sizeof(narrow));
    }
}

/* The borrowed config gets its own number back (unless the bank was
 * delivered again since, with its own). */
static void end_splash(void)
{
    unsigned char *number;
    if (!S.splash_id) return;
    number = splash_number(S.splash_id, S.splash_config);
    if (read_number(S.splash_id, number) == S.splash_shown) write_number(S.splash_id, number, S.splash_saved);
    S.splash_id = 0;
}

/* The splash Dian Keto or Hinotama shows, with `amount` (a heal above 0,
 * damage below) for its number: the config of the family's card with the
 * largest amount up to it, as the size of the burst. The scene waits for
 * it (DuelScene_Update). 0 when no request was free. */
static int start_splash(int amount)
{
    int id = amount > 0 ? SPLASH_HEAL : SPLASH_DAMAGE, size = amount > 0 ? amount : -amount, config = 0, saved;
    const short *steps = id == SPLASH_HEAL ? heal_steps : damage_steps;
    unsigned char *number;
    DuelEffectRequest *request;
    end_splash();
    while (config + 1 < 5 && steps[config + 1] <= size) config++;
    number = splash_number(id, config);
    saved = read_number(id, number);
    /* Not the retail bank's table (a mod's bank): no splash. */
    if (saved != steps[config] && saved != -steps[config]) return 0;
    request = DuelEffect_CreateRequest(id);
    if (!request) return 0;
    request->x = 0xA0;
    request->y = 0x78;
    request->phase = (s16)config;
    if (size > 32767) size = 32767;
    S.splash_id = (unsigned char)id;
    S.splash_config = (unsigned char)config;
    S.splash_saved = saved;
    S.splash_shown = saved < 0 ? -size : size;
    write_number(id, number, S.splash_shown);
    SD_SEPlayFull(id == SPLASH_HEAL ? SE_HEAL : SE_DAMAGE);
    return 1;
}

/* A heal or damage effect: its splash first, then the LP change, as the
 * retail cards make it. */
static int life_effect(int side, int amount)
{
    if (!start_splash(amount)) {
        change_life(side, amount, 1);
        S.pause = PAUSE_FRAMES;
        return 1;
    }
    S.life_pending = 1;
    S.life_side = (unsigned char)side;
    S.life_amount = amount;
    return 1;
}

/* A retail card's two handlers as `side` would play it: on the other side's turn, the turn lent to it. */
static int start_magic(int card, int side)
{
    if (side != gDuel_bActiveSide) {
        S.swapped = 1;
        S.saved_turn = gDuel_bActiveSide;
        lend_turn(side);
    }
    S.running = 1;
    S.magic_card = (short)card;
    DuelEffect_StartRetailCardEffect(card, 0);
    return 1;
}

int MonsterEffects_Act(int action, int record, int card, int attack, int defense)
{
    if (S.act_count >= MONSTER_ACTS_MAX) return 0;
    S.acts[S.act_count++] = (MonsterAct){(unsigned char)action, (unsigned char)record, (short)card, attack, defense};
    return 1;
}

/* One of those off its queue: 1 when the duel waits for it. A monster that is there no more is passed over. */
static int act(void)
{
    const MonsterAct asked = S.acts[0];
    const int side = owner(asked.record);
    DuelCardRecord *card = &gDuel_aCardRecords[asked.record];
    memmove(S.acts, S.acts + 1, (size_t)(--S.act_count) * sizeof(S.acts[0]));
    S.chain++;
    LOG(LOG_DUEL_EFFECTS, "monster effects: a script's: action %d record %d card %d %d/%d", asked.action, asked.record,
        asked.card, asked.attack, asked.defense);
    switch (asked.action) {
    case MONSTER_DO_CHANGE_FIELD: return change_field(asked.card, side);
    case MONSTER_DO_MAGIC: return start_magic(asked.card, side);
    case MONSTER_DO_HEAL: return life_effect(side, asked.attack);
    case MONSTER_DO_DAMAGE: return life_effect(side, -asked.attack);
    default: break;
    }
    if (!monster_zone(asked.record) || !(card->status.f.flags & DUEL_CARD_FLAG_OCCUPIED) || card->card_id != asked.card) return 0;
    if (asked.action == MONSTER_DO_DESTROY) {
        S.destroy_mask = 1u << asked.record;
        return start_magic(CRUSH_CARD, side ^ 1); /* it takes the monsters across from who plays it */
    }
    boost(card, asked.attack, asked.defense);
    SD_SEPlayFull(SE_BOOST);
    S.pause = PAUSE_FRAMES;
    return 1;
}

/* One effect off the queue: 1 when the duel waits for it. */
static int resolve(void)
{
    MonsterTrigger trigger = S.queue[0];
    const MonsterEffect *effects, *effect;
    int card_effect = trigger.effect & MONSTER_TRIGGER_CARD_EFFECT, index = trigger.effect & ~MONSTER_TRIGGER_CARD_EFFECT;
    int n = card_effect ? Cards_CardEffects(trigger.card, &effects) : Cards_MonsterEffects(trigger.card, &effects);
    int side = owner(trigger.record), record, hit = 0, count;
    memmove(S.queue, S.queue + 1, (size_t)(--S.count) * sizeof(S.queue[0]));
    if (index >= n) return 0;
    effect = &effects[index];
    trace(card_effect ? "resolving card" : "resolving", trigger.card, trigger.record, effect);
    CardInfo_Announce(trigger.card, side, card_effect ? -1 : trigger.record);   /* the card info panel opens on the card whose effect this is */
    S.chain++;
    count = times(effect, trigger.record);
    if (effect->each) LOG(LOG_DUEL_EFFECTS, "monster effects: for each: %d counted", count);
    switch (effect->action) {
    case MONSTER_DO_CHANGE_FIELD:
        return change_field(effect->card, side);
    case MONSTER_DO_MAGIC:
        /* Played as its owner would play it: on the other side's turn the
         * turn is lent to the owner for as long as the effect runs. */
        if (side != gDuel_bActiveSide) {
            S.swapped = 1;
            S.saved_turn = gDuel_bActiveSide;
            lend_turn(side);
        }
        S.running = 1;
        S.magic_card = effect->card;
        DuelEffect_StartRetailCardEffect(effect->card, 0);
        return 1;
    case MONSTER_DO_BOOST:
        if (!count) return 0;
        for (record = 0; record < MONSTER_RECORDS; record++) {
            DuelCardRecord *card = &gDuel_aCardRecords[record];
            if (!monster_zone(record) || !(card->status.f.flags & DUEL_CARD_FLAG_OCCUPIED)) continue;
            if (!reaches(effect, trigger.record, record, card->card_id)) continue;
            boost(card, effect->attack * count, effect->defense * count);
            hit = 1;
        }
        if (!hit) return 0;
        SD_SEPlayFull(SE_BOOST);
        break;
    case MONSTER_DO_HEAL:
        return count ? life_effect(life_side(effect, side, card_effect), effect->amount * count) : 0;
    case MONSTER_DO_DAMAGE:
        return count ? life_effect(life_side(effect, side, card_effect), -effect->amount * count) : 0;
    case MONSTER_DO_DESTROY:
        /* Crush Card's removal, on the monsters chosen here
         * (MonsterEffects_RemovalTakes): it takes the other side's, as
         * its owner plays it. */
        S.destroy_mask = 0;
        for (record = 0; record < MONSTER_RECORDS; record++) {
            DuelCardRecord *card = &gDuel_aCardRecords[record];
            if (!monster_zone(record) ||
                (!(card->status.f.flags & DUEL_CARD_FLAG_OCCUPIED) && !trap_participant(record))) continue;
            if (!reaches(effect, trigger.record, record, card->card_id)) continue;
            /* Crush Card only walks the opposing physical row.  A data
             * effect which explicitly names its owner (or all monsters)
             * removes that row here. Lifted battle participants have no
             * field object for Crush Card to walk, so remove them here too;
             * the retail sequencer still presents the opposing row below. */
            if (trap_participant(record) || (card_effect && owner(record) == side)) {
                DuelCard_RemoveFromField(card);
                hit = 1;
            } else {
                S.destroy_mask |= 1u << record;
            }
        }
        if (!S.destroy_mask) {
            if (!hit) return 0;
            SD_SEPlayFull(SE_BOOST);
            S.pause = PAUSE_FRAMES;
            return 1;
        }
        if (side != gDuel_bActiveSide) {
            S.swapped = 1;
            S.saved_turn = gDuel_bActiveSide;
            lend_turn(side);
        }
        S.running = 1;
        S.magic_card = CRUSH_CARD;
        DuelEffect_StartRetailCardEffect(CRUSH_CARD, 0);
        return 1;
    }
    S.pause = PAUSE_FRAMES;
    return 1;
}

/* The field as it is now, against the last look: what happened since. */
static int fighting(int record, int action);

static void look(void)
{
    int record, side = gDuel_bActiveSide, turns = gDuel_aSideStates[side].rank.turns_taken;
    if (S.flipped) {
        /* Flipped by the battle just over: its flip resolves first,
         * whether or not the battle destroyed it. */
        occur(S.flipped, S.defender, MONSTER_WHEN_FLIP);
        S.flipped = 0;
    }
    for (record = 0; record < MONSTER_RECORDS; record++) {
        const DuelCardRecord *card = &gDuel_aCardRecords[record];
        int now = 0, up = 0, before = S.card[record];
        if (!monster_zone(record)) continue;
        if (card->status.f.flags & DUEL_CARD_FLAG_OCCUPIED && Cards_Valid(card->card_id)) {
            now = card->card_id;
            up = !(card->status.f.flags & DUEL_CARD_FLAG_FACE_DOWN);
        }
        if (before && now != before && !S.placed[record] && !S.ritual) {
            occur(before, record, MONSTER_WHEN_DESTROYED);
        }
        if (now && up && (now != before || S.placed[record])) {
            /* A face-down play is no summon: the card's "flip" fires
             * when it is attacked instead (MonsterEffects_Battle). One
             * turned face up any other way -- attacking, Swords -- fires
             * nothing. */
            occur(now, record, MONSTER_WHEN_SUMMON);
        }
        if (now != before || S.placed[record]) {
            S.attacked_summon[record] = 0;
            S.attacked_duel[record] = (unsigned char)MonsterEffects_DuelCardAttacks(owner(record), now);
            if (!now) S.attacked_turn[record] = 0;
            S.attacks_made[record] = S.attacked_now[record] = 0;
        }
        S.card[record] = (short)now;
        S.face_up[record] = (unsigned char)up;
        S.placed[record] = 0;
        S.battle_attack[record] = S.battle_defense[record] = 0;
    }
    S.ritual = 0;
    /* Back from its attack, with more of them to make: asked once an attack, so that what the player does with the
     * monster next (its position, say) uses it up as ever. */
    for (record = 0; record < MONSTER_RECORDS; record++) {
        DuelCardRecord *card = &gDuel_aCardRecords[record];
        if (!monster_zone(record) || !S.attacked_now[record]) continue;
        S.attacked_now[record] = 0;
        if (S.attacks_made[record] < fighting(record, MONSTER_DO_MULTIPLE_ATTACKS) &&
            (card->status.f.flags & DUEL_CARD_FLAG_USED_THIS_TURN)) {
            card->status.f.flags &= ~DUEL_CARD_FLAG_USED_THIS_TURN;
            Duel_ApplyCardObjectFlags(card->object);
        }
    }
    /* A battle's winner, still there, whose foe it destroyed. */
    for (record = 0; record < 2; record++) {
        int winner = S.fight[record], loser = S.fight[record ^ 1];
        if (monster_zone(winner) && monster_zone(loser) && S.card[winner] == S.fight_card[record] &&
            S.card[loser] != S.fight_card[record ^ 1])
            occur(S.fight_card[record], winner, MONSTER_WHEN_DESTROY_OPPONENT);
    }
    S.fight[0] = S.fight[1] = 0;
    S.trap_battle_record[0] = -1;
    S.trap_battle_record[1] = -1;
    if (side != S.turn_side || turns != S.turn_count) {
        S.turn_side = (unsigned char)side;
        S.turn_count = (unsigned char)turns;
        memset(S.attacked_turn, 0, sizeof(S.attacked_turn));
        memset(S.attacks_made, 0, sizeof(S.attacks_made));
        memset(S.attacked_now, 0, sizeof(S.attacked_now));
        for (record = 15 * side + 5; record < 15 * side + 10; record++) {
            if (S.card[record] && S.face_up[record]) occur(S.card[record], record, MONSTER_WHEN_DRAW);
        }
    }
}

static void reset(void)
{
    end_splash();
    memset(&S, 0, sizeof(S));
    S.trap_battle_record[0] = -1;
    S.trap_battle_record[1] = -1;
}

/* The face-up monster's own effect of this kind, its conditions met: its amount, or 1; 0 for none. */
static int fighting(int record, int action)
{
    const MonsterEffect *effects;
    const MonsterEffectEx *effects_ex = NULL;
    int n, e;
    if (!monster_zone(record) || !S.card[record] || !S.face_up[record]) return 0;
    n = Cards_MonsterEffects(S.card[record], &effects);
    if (!n) return 0;
    Cards_MonsterEffectsEx(S.card[record], &effects_ex);
    for (e = 0; e < n; e++) {
        if (effects[e].when == MONSTER_WHEN_FACE_UP && effects[e].action == action &&
            MonsterEffects_ConditionsMet(record, effects_ex ? &effects_ex[e] : NULL))
            return effects[e].amount > 0 ? effects[e].amount : 1;
    }
    return 0;
}

int MonsterEffects_DestroysBoth(int record)
{
    if (record < 0) {
        const MonsterEffect *effects;
        const MonsterEffectEx *effects_ex = NULL;
        int n = Cards_Valid(-record) ? Cards_MonsterEffects(-record, &effects) : 0, e, found = 0;
        if (n) Cards_MonsterEffectsEx(-record, &effects_ex);
        for (e = 0; e < n; e++) {
            if (effects[e].when != MONSTER_WHEN_FACE_UP || (effects_ex && effects_ex[e].cond_count)) continue;
            if (effects[e].action == MONSTER_DO_DESTROY_BOTH) return MONSTER_DO_DESTROY_BOTH;
            if (effects[e].action == MONSTER_DO_DESTROY_BOTH_EXCEPT_IMMUNE) found = effects[e].action;
        }
        return found;
    }
    if (fighting(record, MONSTER_DO_DESTROY_BOTH)) return MONSTER_DO_DESTROY_BOTH;
    return fighting(record, MONSTER_DO_DESTROY_BOTH_EXCEPT_IMMUNE) ? MONSTER_DO_DESTROY_BOTH_EXCEPT_IMMUNE : 0;
}

/* Whether the battle of these two removes the one at `record` whatever its result. */
static int doomed(int record, int foe)
{
    int own, other;
    if (S.battle_abort || !monster_zone(record) || !monster_zone(foe)) return 0;
    own = MonsterEffects_DestroysBoth(record);
    other = MonsterEffects_DestroysBoth(foe);
    if (own == MONSTER_DO_DESTROY_BOTH || other == MONSTER_DO_DESTROY_BOTH) return 1;
    return (own || other) && !MonsterEffects_HasBattleImmunity(record);
}

/* Whether battle immunity keeps the fighter at `record` on the field: not from a "destroy_both". */
static int spared(int record)
{
    int foe = S.trap_battle_record[record == S.trap_battle_record[0]];
    return monster_zone(record) && MonsterEffects_HasBattleImmunity(record) && !doomed(record, foe);
}

int MonsterEffects_Update(void)
{
    int now = phase(), waiting;
    if (now == PHASE_STARTUP) {
        if (S.ready) reset();
        S.act_count = 0; /* the last duel's; the first turn's come as this phase ends */
        return 0;
    }
    if (S.running == 1) {
        /* Let the retail first handler finish before scheduling the actual
         * effect handler.  In particular, changing the field used to queue
         * the terrain handler on the very next monster-effects tick, then
         * restore its owner's turn while the terrain animation was still
         * using that state. */
        if (gDuel_wCardEffectFlags) return 1;
        S.running = 2;
        DuelEffect_StartRetailCardEffect(S.magic_card, 1);
        return 1;
    }
    if (S.running == 2) {
        /* Terrain effects remain live for several frames while their board
         * request and animation run.  Do not put a temporarily lent turn
         * back until their retail handler has completed. */
        if (gDuel_wCardEffectFlags) return 1;
        S.running = 0;
        S.destroy_mask = 0;
        if (S.swapped) {
            S.swapped = 0;
            lend_turn(S.saved_turn);
        }
    }
    /* Past a splash: the scene ran no step while it was on screen. */
    end_splash();
    if (S.life_pending) {
        S.life_pending = 0;
        change_life(S.life_side, S.life_amount, 0);
    }
    /* A replacement trap only suppresses the battle where it sprang.  Do
     * not leave that marker behind after its queue, magic handler, splash or
     * pause has drained. */
    if (!S.count && !S.running && !S.life_pending && !S.pause) finish_attack_trap();
    if (S.pause) {
        S.pause--;
        return 1;
    }
    /* The battle that just began waits for them (MonsterEffects_Battle). */
    if (S.battle_life_count) {
        int side = S.battle_life_side[0], amount = S.battle_life[0];
        S.battle_life_count--;
        memmove(S.battle_life, S.battle_life + 1, S.battle_life_count * sizeof(S.battle_life[0]));
        memmove(S.battle_life_side, S.battle_life_side + 1, S.battle_life_count);
        return life_effect(side, amount);
    }
    /* The 3D battle's losers (gDuel_bBattleRemovalSlot0/9, set as it starts) are removed by
     * the resume phase on the way back (DuelScene_UpdateResume), not by the
     * battle phase: spare an immune one there too. */
    if (now == PHASE_RESUME) {
        if (spared(gDuel_bBattleRemovalSlot0)) gDuel_bBattleRemovalSlot0 = -1;
        if (spared(gDuel_bBattleRemovalSlot1)) gDuel_bBattleRemovalSlot1 = -1;
        if (!S.doomed_removals) {
            int fighter = S.trap_battle_record[0], foe = S.trap_battle_record[1];
            int first = doomed(fighter, foe), second = doomed(foe, fighter);
            S.doomed_removals = 1;
            if (first && gDuel_bBattleRemovalSlot0 != fighter && gDuel_bBattleRemovalSlot1 != fighter) {
                if (gDuel_bBattleRemovalSlot0 < 0) gDuel_bBattleRemovalSlot0 = (s8)fighter;
                else gDuel_bBattleRemovalSlot1 = (s8)fighter;
            }
            if (second && gDuel_bBattleRemovalSlot0 != foe && gDuel_bBattleRemovalSlot1 != foe) {
                if (gDuel_bBattleRemovalSlot0 < 0) gDuel_bBattleRemovalSlot0 = (s8)foe;
                else gDuel_bBattleRemovalSlot1 = (s8)foe;
            }
        }
    }
    if (now == PHASE_BATTLE) {
        int att_rec = S.trap_battle_record[0];
        int def_rec = S.trap_battle_record[1];
        if (monster_zone(att_rec) && gDuel_abBattleOutcome[0] == -1 && MonsterEffects_HasBattleImmunity(att_rec)) {
            gDuel_abBattleOutcome[0] = 1;
        }
        if (monster_zone(def_rec) && gDuel_abBattleOutcome[1] == -1 && MonsterEffects_HasBattleImmunity(def_rec)) {
            gDuel_abBattleOutcome[1] = 1;
        }
        if (monster_zone(gDuel_bBattleRemovalSlot0) && MonsterEffects_HasBattleImmunity(gDuel_bBattleRemovalSlot0)) {
            gDuel_bBattleRemovalSlot0 = -1;
        }
        if (monster_zone(gDuel_bBattleRemovalSlot1) && MonsterEffects_HasBattleImmunity(gDuel_bBattleRemovalSlot1)) {
            gDuel_bBattleRemovalSlot1 = -1;
        }

        int battle_step = gDuel_bSceneSubStep & 0xF;
        /* The result is in and not yet played: -1 burns the card and takes it off the field. */
        if (battle_step >= 4 && battle_step <= 8) {
            int first = doomed(att_rec, def_rec), second = doomed(def_rec, att_rec);
            if (first) gDuel_abBattleOutcome[0] = -1;
            if (second) gDuel_abBattleOutcome[1] = -1;
        }
        if (!S.battle_abort && monster_zone(att_rec) && monster_zone(def_rec) && !S.piercing_applied &&
            ((gDuel_awSavedRecordFlags[1] & 0x800) || (gDuel_aCardRecords[def_rec].status.f.flags & DUEL_CARD_FLAG_DEFENSE_POSITION)) &&
            battle_step >= 4 && battle_step <= 8) {
            if (MonsterEffects_HasPiercingDamage(att_rec, def_rec)) {
                int diff = 0;
                if (gDisplayObject_apWorkSlots.slots[0] && gDisplayObject_apWorkSlots.slots[1] &&
                    (gDuel_aCardRecords[def_rec].status.f.flags & DUEL_CARD_FLAG_DEFENSE_POSITION)) {
                    diff = Duel_CompareBattleStrength(gDisplayObject_apWorkSlots.slots[0],
                                                      gDisplayObject_apWorkSlots.slots[1]);
                } else {
                    int att_atk = Duel_CalcBattleAttack(&gDuel_aCardRecords[att_rec], &gDuel_aCardRecords[def_rec]);
                    int def_def = (unsigned int)Duel_CalcCardStats(&gDuel_aCardRecords[def_rec]) >> 16;
                    diff = att_atk - def_def;
                }
                if (diff > 0) {
                    int opp_side = gDuel_bActiveSide ^ 1;
                    DuelSideState *opp_state = &gDuel_aSideStates[opp_side];
                    /* Unsigned halfwords: a mod's "limits" take the damage and life points past 32767. */
                    opp_state->life_points.unsigned_value =
                        (u16)Mods_DamageLife(opp_side, opp_state->life_points.unsigned_value, diff, 0);
                    if (diff > 65535) diff = 65535;
                    gDuel_awBattleDamage[1] = (u16)diff;
                    S.piercing_damage = (u16)diff;
                }
            }
            S.piercing_applied = 1;
        }
        if (S.piercing_applied && S.piercing_damage > 0) {
            if (battle_step >= 4 && battle_step <= 8) {
                gDuel_awBattleDamage[1] = S.piercing_damage;
            }
            if (battle_step == 8 && gDuel_bPresentationCursor == 1 && gDuelEffect_pTrackedRequest) {
                DuelEffectRequest *req = gDuelEffect_pTrackedRequest;
                if (req->number == 0) {
                    int tier = S.piercing_damage / 1000;
                    if (tier >= 3) tier = 2;
                    req->number = DamageNumber_Pack(S.piercing_damage, &req->number_magnitude);
                    req->phase = tier;
                }
            }
        }
    } else {
        S.piercing_applied = 0;
        S.piercing_damage = 0;
    }
    /* Only as a hand or field phase begins, before its first step: within
     * one the field is not settled (the hand lifts a field monster for a
     * fusion frames before placement takes it). Every way back to them --
     * a card put down, a battle, a card's effect, a new turn -- starts one. */
    if (((now != PHASE_HAND && now != PHASE_FIELD) && !S.count) ||
        ((gDuel_wSceneStateFlags & DUEL_SCENE_FLAG_INITIALIZED) && !(now == PHASE_BATTLE && S.count)) ||
        gDuel_bEffectState || gDuel_wCardEffectFlags || gDuel_bQuitDialogState)
        return 0;
    /* A side out of LP: the field phase ends the duel; no more effects. */
    if (!gDuel_aSideStates[0].life_points.unsigned_value || !gDuel_aSideStates[1].life_points.unsigned_value) {
        S.count = S.act_count = 0;
        if (now == PHASE_HAND) gDuel_wSceneStateFlags = PHASE_FIELD;
        return 0;
    }
    if (!S.ready) {
        /* What the first turn's handlers asked for came before this look. */
        const int asked = S.act_count;
        MonsterAct acts[MONSTER_ACTS_MAX];
        memcpy(acts, S.acts, sizeof(acts));
        reset();
        memcpy(S.acts, acts, sizeof(acts));
        S.act_count = (unsigned char)asked;
        S.ready = 1;
        S.turn_side = (unsigned char)gDuel_bActiveSide;
        S.turn_count = gDuel_aSideStates[gDuel_bActiveSide].rank.turns_taken;
        look();
        S.count = 0;
        waiting = 0;
        while (S.act_count && !waiting) waiting = act();
        return waiting;
    }
    /* A trap springs in battle. Its queued card effects may run there, but
     * that is not a stable field boundary, so do not infer summons,
     * destruction or draw triggers from this intermediate board. */
    if (now != PHASE_HAND && now != PHASE_FIELD) {
        waiting = 0;
        while (S.count && !waiting) waiting = resolve();
        if (!waiting && !S.count && finish_attack_trap()) return 1;
        return waiting;
    }
    look();
    /* A code mod may have started a card effect of its own for what it
     * heard: the duel waits for it, and the field is looked at again. */
    if (gDuel_wCardEffectFlags) return 1;
    if ((S.count || S.act_count) && S.chain >= CHAIN_MAX) {
        LOG(LOG_DUEL_EFFECTS, "monster effects: %d effects in a row: the rest are dropped", S.chain);
        S.count = S.act_count = 0;
    }
    /* One that finds nothing to do (a boost or destroy with no monster
     * left) gives way to the next at once: past this look the phase goes
     * on, and the rest would wait for the player's next move. */
    waiting = 0;
    while (S.count && !waiting) waiting = resolve();
    while (S.act_count && !waiting) waiting = act();
    if (!waiting && !S.count) S.chain = 0;
    return waiting;
}

int MonsterEffects_PlayFaceUp(int card)
{
    const MonsterEffect *effects;
    int n = Cards_MonsterEffects(card, &effects), i, summon = 0, flip = 0, seen = 0;
    for (i = 0; i < n; i++) {
        summon |= effects[i].when == MONSTER_WHEN_SUMMON;
        flip |= effects[i].when == MONSTER_WHEN_FLIP;
        seen |= effects[i].when == MONSTER_WHEN_DRAW || effects[i].when == MONSTER_WHEN_FACE_UP;
    }
    return summon || (seen && !flip);
}

int MonsterEffects_RemovalTakes(int record)
{
    if (!S.destroy_mask) return -1;
    return record >= 0 && record < MONSTER_RECORDS && (S.destroy_mask >> record & 1);
}

void MonsterEffects_FilterTargets(unsigned *objects)
{
    int i, n = 0;
    if (!S.destroy_mask) return;
    for (i = 0; objects[i]; i++) {
        const DisplayObject *object = (const DisplayObject *)(uintptr_t)objects[i];
        if (object->kind_index.card_record_index < MONSTER_RECORDS && (S.destroy_mask >> object->kind_index.card_record_index & 1)) objects[n++] = objects[i];
    }
    objects[n] = 0;
}

void MonsterEffects_Placed(int record, int equip)
{
    /* A card put back on its own zone (the 0x4000 placement, which an equip
     * and a fusion onto a field monster both take) is a new card only when
     * it is another card: the fusion's result, not the equipped monster. */
    if (monster_zone(record) && (!equip || gDuel_aCardRecords[record].card_id != S.card[record])) S.placed[record] = 1;
}

void MonsterEffects_EffectStarted(int ritual)
{
    if (ritual) S.ritual = 1;
}

void MonsterEffects_Battle(void)
{
    const DisplayObject *attacker = (const DisplayObject *)gDisplayObject_apWorkSlots.slots[0];
    const DisplayObject *defender = (const DisplayObject *)gDisplayObject_apWorkSlots.slots[1];
    int records[2], i, played = 0;
    if (!S.ready || gDuel_wSelectedTrapCardId || S.trap_pending || !attacker) return;
    records[0] = attacker->kind_index.card_record_index;
    records[1] = defender ? defender->kind_index.card_record_index : -1;
    S.trap_battle_record[0] = (short)records[0];
    S.trap_battle_record[1] = (short)records[1];
    S.piercing_applied = 0;
    S.piercing_damage = 0;
    S.doomed_removals = 0;
    if (monster_zone(records[0])) {
        if (S.attacks_made[records[0]] < 255) S.attacks_made[records[0]]++;
        S.attacked_now[records[0]] = 1;
    }
    if (monster_zone(records[1])) {
        int def_rec = records[1];
        int def_card = gDuel_aCardRecords[def_rec].card_id;
        int def_owner = owner(def_rec);
        if (!def_card && S.card[def_rec]) def_card = S.card[def_rec];
        if (S.attacked_summon[def_rec] < 255) S.attacked_summon[def_rec]++;
        if (S.attacked_turn[def_rec] < 255) S.attacked_turn[def_rec]++;
        add_duel_card_attack(def_owner, def_card);
        S.attacked_duel[def_rec] = (unsigned char)MonsterEffects_DuelCardAttacks(def_owner, def_card);
        for (i = 15 * def_owner + 5; i < 15 * def_owner + 10; i++) {
            if (S.card[i] == def_card) {
                S.attacked_duel[i] = (unsigned char)MonsterEffects_DuelCardAttacks(def_owner, def_card);
            }
        }
    }
    /* A face-down defender is flipped by the battle: as Yu-Gi-Oh! has it,
     * its flip resolves after the damage is worked out (with the card as
     * it is), at the next look, before what the battle destroyed. */
    S.flipped = 0;
    if (monster_zone(records[1]) && monster_zone(records[0]) && (gDuel_awSavedRecordFlags[1] & DUEL_CARD_FLAG_FACE_DOWN)) {
        S.flipped = gDuel_aCardRecords[records[1]].card_id;
        S.defender = (unsigned char)records[1];
        S.attacker = (unsigned char)records[0];
        S.attacker_card = gDuel_aCardRecords[records[0]].card_id;
    }
    /* Who won it is seen at the next look (DESTROY_OPPONENT). */
    for (i = 0; i < 2; i++) {
        S.fight[i] = (unsigned char)(monster_zone(records[i]) ? records[i] : 0);
        S.fight_card[i] = (short)(monster_zone(records[i]) ? gDuel_aCardRecords[records[i]].card_id : 0);
    }
    /* Face up from here: their face_up boosts count in the battle, and
     * they are counted for a "for_each". */
    for (i = 0; i < 2; i++)
        if (monster_zone(records[i]) && gDuel_aCardRecords[records[i]].card_id == S.card[records[i]])
            S.face_up[records[i]] = 1;
    for (i = 0; i < 2; i++) {
        const MonsterEffect *effects;
        int record = records[i], other = records[i ^ 1], card, n, e, count;
        if (!monster_zone(record)) continue;
        card = gDuel_aCardRecords[record].card_id;
        n = announce(card, record, MONSTER_WHEN_COMBAT, MEMORIES_BEFORE) ? 0 : Cards_MonsterEffects(card, &effects);
        for (e = 0; e < n; e++) {
            const MonsterEffect *effect = &effects[e];
            if (effect->when != MONSTER_WHEN_COMBAT) continue;
            trace("battle", card, record, effect);
            count = times(effect, record);
            if (!count) continue;
            played = 1;
            if (effect->action == MONSTER_DO_HEAL || effect->action == MONSTER_DO_DAMAGE) {
                /* Made with its splash at the next frames, before the
                 * battle goes on (MonsterEffects_Update). */
                int amount = (effect->action == MONSTER_DO_HEAL ? effect->amount : -effect->amount) * count;
                int side = effect->action == MONSTER_DO_HEAL ? owner(record) : owner(record) ^ 1;
                if (S.battle_life_count < (int)(sizeof(S.battle_life) / sizeof(S.battle_life[0]))) {
                    S.battle_life_side[S.battle_life_count] = (unsigned char)side;
                    S.battle_life[S.battle_life_count++] = (short)clamp(amount, -32767, 32767);
                } else {
                    change_life(side, amount, 0);
                }
            } else if (effect->action == MONSTER_DO_BOOST) {
                int to = effect->target == MONSTER_TARGET_BATTLE ? other : record;
                if (!monster_zone(to) || !reaches(&(MonsterEffect){.target = MONSTER_TARGET_ALL, .type = effect->type,
                                                                  .attribute = effect->attribute},
                                                  record, to, gDuel_aCardRecords[to].card_id))
                    continue;
                S.battle_attack[to] = (short)clamp(S.battle_attack[to] + effect->attack * count,
                                                   -TABLES_LIMIT_BONUS_MAX, TABLES_LIMIT_BONUS_MAX);
                S.battle_defense[to] = (short)clamp(S.battle_defense[to] + effect->defense * count,
                                                    -TABLES_LIMIT_BONUS_MAX, TABLES_LIMIT_BONUS_MAX);
            }
        }
        announce(card, record, MONSTER_WHEN_COMBAT, MEMORIES_AFTER);
    }
    if (played) SD_SEPlayFull(SE_BOOST);
}

static int s_evaluating_stats = 0;

static int slot_has_monster(int r)
{
    if (!monster_zone(r)) return 0;
    if (battle_participant(r)) {
        int card = gDuel_aCardRecords[r].card_id;
        if (!Cards_Valid(card)) card = S.card[r];
        return Cards_Valid(card);
    }
    if (trap_participant(r)) return 1;
    if (gDuel_aCardRecords[r].status.f.flags & DUEL_CARD_FLAG_OCCUPIED) return Cards_Valid(gDuel_aCardRecords[r].card_id);
    return 0;
}

static int compare_op(int a, unsigned char op, int b)
{
    switch (op) {
        case MONSTER_OP_LT: return a < b;
        case MONSTER_OP_LE: return a <= b;
        case MONSTER_OP_GT: return a > b;
        case MONSTER_OP_GE: return a >= b;
        case MONSTER_OP_EQ: return a == b;
        default: return a > b;
    }
}

static int evaluate_condition(int record, const MonsterCondition *cond)
{
    int r;
    switch (cond->type) {
        case MONSTER_COND_NAMED_CARD: {
            int count = 0;
            for (r = 0; r < MONSTER_RECORDS; r++) {
                int card_id;
                if (!slot_has_monster(r) || !S.face_up[r]) continue;
                if (cond->whose == MONSTER_EACH_OWN && owner(r) != owner(record)) continue;
                if (cond->whose == MONSTER_EACH_OPPONENT && owner(r) == owner(record)) continue;
                card_id = gDuel_aCardRecords[r].card_id;
                if (!Cards_Valid(card_id)) card_id = S.card[r];
                if (card_id == cond->card) count++;
            }
            return count > 0;
        }
        case MONSTER_COND_STAT_THRESHOLD: {
            int attack, defense, val, packed, saved = s_evaluating_stats;
            DuelCardRecord *card = &gDuel_aCardRecords[record];

            s_evaluating_stats = 1;
            packed = Duel_CalcCardStats(card);
            s_evaluating_stats = saved;
            attack = packed & 0xFFFF;
            defense = (unsigned int)packed >> 16;
            val = (cond->stat == MONSTER_STAT_DEF) ? defense : attack;
            return compare_op(val, cond->op, cond->value);
        }
        case MONSTER_COND_LOWEST_ATK: {
            int my_atk, saved = s_evaluating_stats;
            s_evaluating_stats = 1;
            my_atk = Duel_CalcCardStats(&gDuel_aCardRecords[record]) & 0xFFFF;
            for (r = 0; r < MONSTER_RECORDS; r++) {
                int other_atk;
                if (r == record || !slot_has_monster(r) || !S.face_up[r]) continue;
                other_atk = Duel_CalcCardStats(&gDuel_aCardRecords[r]) & 0xFFFF;
                if (other_atk <= my_atk) {
                    s_evaluating_stats = saved;
                    return 0;
                }
            }
            s_evaluating_stats = saved;
            return 1;
        }
        case MONSTER_COND_HIGHEST_ATK: {
            int my_atk, saved = s_evaluating_stats;
            s_evaluating_stats = 1;
            my_atk = Duel_CalcCardStats(&gDuel_aCardRecords[record]) & 0xFFFF;
            for (r = 0; r < MONSTER_RECORDS; r++) {
                int other_atk;
                if (r == record || !slot_has_monster(r) || !S.face_up[r]) continue;
                other_atk = Duel_CalcCardStats(&gDuel_aCardRecords[r]) & 0xFFFF;
                if (other_atk >= my_atk) {
                    s_evaluating_stats = saved;
                    return 0;
                }
            }
            s_evaluating_stats = saved;
            return 1;
        }
        case MONSTER_COND_FEWER_MONSTERS:
        case MONSTER_COND_MORE_MONSTERS: {
            int own_count = 0, opp_count = 0;
            for (r = 0; r < MONSTER_RECORDS; r++) {
                if (!slot_has_monster(r)) continue;
                if (owner(r) == owner(record))
                    own_count++;
                else
                    opp_count++;
            }
            /* Having 0 monsters is explicitly accounted for (e.g. 1 > 0 is true, 0 < 1 is true).
             * If both players control an equal number of monsters (including 0 == 0 or 1 == 1),
             * it is a tie and neither condition is satisfied (evaluates to 0). */
            if (cond->type == MONSTER_COND_FEWER_MONSTERS)
                return own_count < opp_count;
            else
                return own_count > opp_count;
        }
        case MONSTER_COND_CONTROL_STAT: {
            int found = 0;
            for (r = 0; r < MONSTER_RECORDS; r++) {
                int attack, defense, val, packed, match, saved;
                if (!slot_has_monster(r)) continue;
                if (owner(r) != owner(record)) continue;
                if (cond->scope && r == record) continue;
                if (!S.face_up[r] || (!battle_participant(r) && (gDuel_aCardRecords[r].status.f.flags & DUEL_CARD_FLAG_FACE_DOWN))) continue;
                saved = s_evaluating_stats;
                s_evaluating_stats = 1;
                packed = Duel_CalcCardStats(&gDuel_aCardRecords[r]);
                s_evaluating_stats = saved;
                attack = packed & 0xFFFF;
                defense = (unsigned int)packed >> 16;
                val = (cond->stat == MONSTER_STAT_DEF) ? defense : attack;
                match = 0;
                switch (cond->op) {
                    case MONSTER_OP_LT: match = (val < cond->value); break;
                    case MONSTER_OP_LE: match = (val <= cond->value); break;
                    case MONSTER_OP_GT: match = (val > cond->value); break;
                    case MONSTER_OP_GE: match = (val >= cond->value); break;
                    case MONSTER_OP_EQ: match = (val == cond->value); break;
                }
                if (match) {
                    found = 1;
                    break;
                }
            }
            return cond->presence ? found : !found;
        }
        case MONSTER_COND_CONTROL_LEVEL: {
            int found = 0;
            for (r = 0; r < MONSTER_RECORDS; r++) {
                int card_id, level, match;
                if (!slot_has_monster(r)) continue;
                if (owner(r) != owner(record)) continue;
                if (cond->scope && r == record) continue;
                if (!S.face_up[r] || (!battle_participant(r) && (gDuel_aCardRecords[r].status.f.flags & DUEL_CARD_FLAG_FACE_DOWN))) continue;
                card_id = gDuel_aCardRecords[r].card_id;
                if (!Cards_Valid(card_id)) card_id = S.card[r];
                level = Cards_Level(card_id);
                if (level < 1) continue;
                match = 0;
                switch (cond->op) {
                    case MONSTER_OP_LT: match = (level < cond->value); break;
                    case MONSTER_OP_LE: match = (level <= cond->value); break;
                    case MONSTER_OP_GT: match = (level > cond->value); break;
                    case MONSTER_OP_GE: match = (level >= cond->value); break;
                    case MONSTER_OP_EQ: match = (level == cond->value); break;
                }
                if (match) {
                    found = 1;
                    break;
                }
            }
            return cond->presence ? found : !found;
        }
        case MONSTER_COND_CONTROL_TYPE: {
            int total_monsters = 0;
            int type_monsters = 0;
            int satisfied = 0;
            for (r = 0; r < MONSTER_RECORDS; r++) {
                int card_id;
                if (!slot_has_monster(r)) continue;
                if (cond->whose == MONSTER_EACH_OPPONENT && owner(r) == owner(record)) continue;
                if ((cond->whose == MONSTER_EACH_OWN || cond->whose == MONSTER_EACH_NONE) &&
                    owner(r) != owner(record))
                    continue;
                if (cond->scope && r == record) continue;
                if (!S.face_up[r] || (!battle_participant(r) && (gDuel_aCardRecords[r].status.f.flags & DUEL_CARD_FLAG_FACE_DOWN))) continue;
                card_id = gDuel_aCardRecords[r].card_id;
                if (!Cards_Valid(card_id)) card_id = S.card[r];
                total_monsters++;
                if (cond->card_type < 0 || Cards_Type(card_id) == cond->card_type)
                    type_monsters++;
            }
            if (cond->type_mode == MONSTER_COND_TYPE_ONLY)
                satisfied = (total_monsters > 0 && type_monsters == total_monsters);
            else
                satisfied = (type_monsters > 0);
            return cond->presence ? satisfied : !satisfied;
        }
        case MONSTER_COND_CONTROL_ATTRIBUTE: {
            int total_monsters = 0;
            int attr_monsters = 0;
            int satisfied = 0;
            for (r = 0; r < MONSTER_RECORDS; r++) {
                int card_id;
                if (!slot_has_monster(r)) continue;
                if (cond->whose == MONSTER_EACH_OPPONENT && owner(r) == owner(record)) continue;
                if ((cond->whose == MONSTER_EACH_OWN || cond->whose == MONSTER_EACH_NONE) &&
                    owner(r) != owner(record))
                    continue;
                if (cond->scope && r == record) continue;
                if (!S.face_up[r] || (!battle_participant(r) && (gDuel_aCardRecords[r].status.f.flags & DUEL_CARD_FLAG_FACE_DOWN))) continue;
                card_id = gDuel_aCardRecords[r].card_id;
                if (!Cards_Valid(card_id)) card_id = S.card[r];
                total_monsters++;
                if (cond->attribute < 0 || Cards_Attribute(card_id) == cond->attribute)
                    attr_monsters++;
            }
            if (cond->type_mode == MONSTER_COND_TYPE_ONLY)
                satisfied = (total_monsters > 0 && attr_monsters == total_monsters);
            else
                satisfied = (attr_monsters > 0);
            return cond->presence ? satisfied : !satisfied;
        }
        case MONSTER_COND_FIELD_SPELL: {
            /* gDuel_bTerrain holds 0 (normal/none), 1 (Forest) .. 6 (Yami); a mod's field borrows one of those for
             * its board, so the field itself is asked first. */
            int current_terrain = Fields_Active() >= 0 ? Fields_Active() : (int)gDuel_bTerrain;
            int is_match = 0;
            if (cond->field_spell == MONSTER_FIELD_ANY) {
                /* Any field spell is active (terrain != 0) */
                is_match = current_terrain >= 1;
            } else {
                /* Specific field spell is active */
                is_match = (current_terrain == cond->field_spell);
            }
            /* presence: 1 = is active (default), 0 = is not active */
            return cond->presence ? is_match : !is_match;
        }
        case MONSTER_COND_LOWER_LP:
        case MONSTER_COND_HIGHER_LP: {
            int my_side = owner(record);
            int opp_side = my_side ^ 1;
            int my_lp = gDuel_aSideStates[my_side].life_points.signed_value;
            int opp_lp = gDuel_aSideStates[opp_side].life_points.signed_value;
            if (cond->type == MONSTER_COND_LOWER_LP)
                return my_lp < opp_lp;
            else
                return my_lp > opp_lp;
        }
        default:
            return 1;
    }
}

int MonsterEffects_ConditionsMet(int record, const MonsterEffectEx *effect_ex)
{
    int i;
    if (!effect_ex || !effect_ex->cond_count) return 1;
    if (effect_ex->cond_mode == MONSTER_COND_MODE_ANY) {
        for (i = 0; i < effect_ex->cond_count; i++) {
            if (evaluate_condition(record, &effect_ex->conditions[i]))
                return 1;
        }
        return 0;
    }
    for (i = 0; i < effect_ex->cond_count; i++) {
        if (!evaluate_condition(record, &effect_ex->conditions[i]))
            return 0;
    }
    return 1;
}

int MonsterEffects_HasBattleImmunity(int record)
{
    const MonsterEffect *effects;
    const MonsterEffectEx *effects_ex = NULL;
    int n, e;
    if (!monster_zone(record) || !S.card[record] || !S.face_up[record]) return 0;
    n = Cards_MonsterEffects(S.card[record], &effects);
    Cards_MonsterEffectsEx(S.card[record], &effects_ex);
    for (e = 0; e < n; e++) {
        const MonsterEffectEx *ex = effects_ex ? &effects_ex[e] : NULL;
        if (effects[e].when != MONSTER_WHEN_FACE_UP) continue;
        if (effects[e].action != MONSTER_DO_BATTLE_IMMUNITY) continue;
        if (!MonsterEffects_ConditionsMet(record, ex)) continue;

        /* Battle immunity modifiers (API 34) */
        if (ex && ex->battle_modifier != MONSTER_BATTLE_MOD_ALWAYS) {
            int now = phase(), in_battle;
            int target_count = 1;
            int count = 0;

            if (ex->battle_modifier == MONSTER_BATTLE_MOD_AFTER_2_ATTACKS)
                target_count = 2;
            else if (ex->battle_modifier == MONSTER_BATTLE_MOD_AFTER_3_ATTACKS)
                target_count = 3;

            /* Must be in combat and the monster must be the defender being attacked.
             * If the monster attacks, it does not get battle immunity. */
            in_battle = (now == PHASE_BATTLE || now == PHASE_RESUME);
            if (!in_battle) continue;

            if (record != S.trap_battle_record[1]) continue;

            if (ex->battle_modifier <= MONSTER_BATTLE_MOD_AFTER_3_ATTACKS) {
                if (ex->battle_reset == MONSTER_RESET_SUMMON)
                    count = S.attacked_summon[record];
                else if (ex->battle_reset == MONSTER_RESET_TURN)
                    count = S.attacked_turn[record];
                else if (ex->battle_reset == MONSTER_RESET_DUEL)
                    count = S.attacked_duel[record];

                if (count <= 0 || count > target_count) continue;
            } else {
                /* Attacker criteria modifiers:
                 * MONSTER_BATTLE_MOD_ATTACKED_BY_TYPE,
                 * MONSTER_BATTLE_MOD_ATTACKED_BY_ATTRIBUTE,
                 * MONSTER_BATTLE_MOD_ATTACKED_BY_STAT,
                 * MONSTER_BATTLE_MOD_ATTACKED_BY_LEVEL,
                 * MONSTER_BATTLE_MOD_ATTACKED_BY_MONSTER */
                int att_rec = S.trap_battle_record[0];
                int att_card;
                if (!monster_zone(att_rec)) continue;
                att_card = gDuel_aCardRecords[att_rec].card_id;
                if (!att_card && S.card[att_rec]) att_card = S.card[att_rec];
                if (!att_card) continue;

                if (ex->battle_modifier == MONSTER_BATTLE_MOD_ATTACKED_BY_TYPE) {
                    int t = Cards_Type(att_card);
                    if (t != ex->attacker_type) continue;
                } else if (ex->battle_modifier == MONSTER_BATTLE_MOD_ATTACKED_BY_ATTRIBUTE) {
                    int a = Cards_Attribute(att_card);
                    if (a != ex->attacker_attribute) continue;
                } else if (ex->battle_modifier == MONSTER_BATTLE_MOD_ATTACKED_BY_STAT) {
                    int packed = Duel_CalcCardStats(&gDuel_aCardRecords[att_rec]), att_val;
                    if (ex->attacker_stat == 2)
                        att_val = (unsigned int)packed >> 16; /* DEF */
                    else
                        att_val = packed & 0xFFFF;            /* ATK */
                    if (!compare_op(att_val, ex->attacker_stat_op, ex->attacker_amount))
                        continue;
                } else if (ex->battle_modifier == MONSTER_BATTLE_MOD_ATTACKED_BY_LEVEL) {
                    int lvl = Cards_Level(att_card);
                    if (!compare_op(lvl, ex->attacker_level_op, ex->attacker_level))
                        continue;
                } else if (ex->battle_modifier == MONSTER_BATTLE_MOD_ATTACKED_BY_MONSTER) {
                    /* Combined criteria: check each criteria if configured */
                    if (ex->attacker_type >= 0) {
                        int t = Cards_Type(att_card);
                        if (t != ex->attacker_type) continue;
                    }
                    if (ex->attacker_attribute >= 0) {
                        int a = Cards_Attribute(att_card);
                        if (a != ex->attacker_attribute) continue;
                    }
                    if (ex->attacker_stat > 0 || ex->attacker_amount > 0) {
                        int packed = Duel_CalcCardStats(&gDuel_aCardRecords[att_rec]), att_val;
                        if (ex->attacker_stat == 2)
                            att_val = (unsigned int)packed >> 16; /* DEF */
                        else
                            att_val = packed & 0xFFFF;            /* ATK */
                        if (!compare_op(att_val, ex->attacker_stat_op, ex->attacker_amount))
                            continue;
                    }
                    if (ex->attacker_level > 0) {
                        int lvl = Cards_Level(att_card);
                        if (!compare_op(lvl, ex->attacker_level_op, ex->attacker_level))
                            continue;
                    }
                }
            }
        }

        return 1;
    }
    return 0;
}

static int attacker_matches_immunity(int att_rec, const MonsterEffectEx *ex)
{
    int att_card;
    if (!monster_zone(att_rec)) return 0;
    att_card = gDuel_aCardRecords[att_rec].card_id;
    if (!att_card && S.card[att_rec]) att_card = S.card[att_rec];
    if (!att_card) return 0;

    if (ex->battle_modifier == MONSTER_BATTLE_MOD_ATTACKED_BY_TYPE) {
        return Cards_Type(att_card) == ex->attacker_type;
    } else if (ex->battle_modifier == MONSTER_BATTLE_MOD_ATTACKED_BY_ATTRIBUTE) {
        return Cards_Attribute(att_card) == ex->attacker_attribute;
    } else if (ex->battle_modifier == MONSTER_BATTLE_MOD_ATTACKED_BY_STAT) {
        int packed = Duel_CalcCardStats(&gDuel_aCardRecords[att_rec]), att_val;
        att_val = (ex->attacker_stat == 2) ? ((unsigned int)packed >> 16) : (packed & 0xFFFF);
        return compare_op(att_val, ex->attacker_stat_op, ex->attacker_amount);
    } else if (ex->battle_modifier == MONSTER_BATTLE_MOD_ATTACKED_BY_LEVEL) {
        return compare_op(Cards_Level(att_card), ex->attacker_level_op, ex->attacker_level);
    } else if (ex->battle_modifier == MONSTER_BATTLE_MOD_ATTACKED_BY_MONSTER) {
        if (ex->attacker_type >= 0 && Cards_Type(att_card) != ex->attacker_type) return 0;
        if (ex->attacker_attribute >= 0 && Cards_Attribute(att_card) != ex->attacker_attribute) return 0;
        if (ex->attacker_stat > 0 || ex->attacker_amount > 0) {
            int packed = Duel_CalcCardStats(&gDuel_aCardRecords[att_rec]), att_val;
            att_val = (ex->attacker_stat == 2) ? ((unsigned int)packed >> 16) : (packed & 0xFFFF);
            if (!compare_op(att_val, ex->attacker_stat_op, ex->attacker_amount)) return 0;
        }
        if (ex->attacker_level > 0) {
            if (!compare_op(Cards_Level(att_card), ex->attacker_level_op, ex->attacker_level)) return 0;
        }
        return 1;
    }
    return 0;
}

int MonsterEffects_BattleImmunity(int attacker_record, int defender_record)
{
    const MonsterEffect *effects;
    const MonsterEffectEx *effects_ex = NULL;
    int card, n, e, shields = 0;
    if (defender_record < 0) {
        card = -defender_record;
        if (!Cards_Valid(card)) return 0;
        n = Cards_MonsterEffects(card, &effects);
        Cards_MonsterEffectsEx(card, &effects_ex);
        for (e = 0; e < n; e++) {
            const MonsterEffectEx *ex = effects_ex ? &effects_ex[e] : NULL;
            if (effects[e].when != MONSTER_WHEN_FACE_UP) continue;
            if (effects[e].action != MONSTER_DO_BATTLE_IMMUNITY) continue;
            if (ex && ex->cond_count > 0) continue;
            if (!ex || ex->battle_modifier == MONSTER_BATTLE_MOD_ALWAYS) return -1;
            if (ex->battle_modifier > MONSTER_BATTLE_MOD_AFTER_3_ATTACKS) continue;   /* it takes the attacker to tell */
            int target_count = 1;
            if (ex->battle_modifier == MONSTER_BATTLE_MOD_AFTER_2_ATTACKS) target_count = 2;
            else if (ex->battle_modifier == MONSTER_BATTLE_MOD_AFTER_3_ATTACKS) target_count = 3;
            if (ex->battle_reset == MONSTER_RESET_DUEL) {
                int count = MonsterEffects_DuelCardAttacks(gDuel_bActiveSide, card);
                if (target_count - count > shields) shields = target_count - count;
            } else {
                if (target_count > shields) shields = target_count;
            }
        }
        return shields;
    }
    if (!monster_zone(defender_record) || !S.card[defender_record] || !S.face_up[defender_record]) return 0;
    n = Cards_MonsterEffects(S.card[defender_record], &effects);
    Cards_MonsterEffectsEx(S.card[defender_record], &effects_ex);
    for (e = 0; e < n; e++) {
        const MonsterEffectEx *ex = effects_ex ? &effects_ex[e] : NULL;
        if (effects[e].when != MONSTER_WHEN_FACE_UP) continue;
        if (effects[e].action != MONSTER_DO_BATTLE_IMMUNITY) continue;
        if (!MonsterEffects_ConditionsMet(defender_record, ex)) continue;
        if (!ex || ex->battle_modifier == MONSTER_BATTLE_MOD_ALWAYS) return -1;
        if (ex->battle_modifier <= MONSTER_BATTLE_MOD_AFTER_3_ATTACKS) {
            int target_count = 1, count = 0;
            if (ex->battle_modifier == MONSTER_BATTLE_MOD_AFTER_2_ATTACKS) target_count = 2;
            else if (ex->battle_modifier == MONSTER_BATTLE_MOD_AFTER_3_ATTACKS) target_count = 3;
            if (ex->battle_reset == MONSTER_RESET_SUMMON) count = S.attacked_summon[defender_record];
            else if (ex->battle_reset == MONSTER_RESET_TURN) count = S.attacked_turn[defender_record];
            else if (ex->battle_reset == MONSTER_RESET_DUEL) count = S.attacked_duel[defender_record];
            if (target_count - count > shields) shields = target_count - count;
        } else if (attacker_record >= 0 && attacker_matches_immunity(attacker_record, ex)) {
            return -1;
        }
    }
    return shields;
}

int MonsterEffects_HasPiercingDamage(int attacker_record, int defender_record)
{
    const MonsterEffect *effects;
    const MonsterEffectEx *effects_ex = NULL;
    int n, e;
    if (S.battle_abort) return 0;
    if (attacker_record < 0 && defender_record < 0) {
        int card = -attacker_record;
        if (!Cards_Valid(card)) return 0;
        n = Cards_MonsterEffects(card, &effects);
        Cards_MonsterEffectsEx(card, &effects_ex);
        for (e = 0; e < n; e++) {
            const MonsterEffectEx *ex = effects_ex ? &effects_ex[e] : NULL;
            if (effects[e].when != MONSTER_WHEN_FACE_UP) continue;
            if (effects[e].action != MONSTER_DO_PIERCING) continue;
            if (ex && ex->cond_count > 0) continue;
            if (!ex || ex->battle_modifier == MONSTER_PIERCING_MOD_ALWAYS) return 1;
        }
        return 0;
    }
    if (!monster_zone(attacker_record) || !S.card[attacker_record] ||
        !S.face_up[attacker_record])
        return 0;
    if (defender_record >= 0 && (!monster_zone(defender_record) || !S.card[defender_record]))
        return 0;
    n = Cards_MonsterEffects(S.card[attacker_record], &effects);
    Cards_MonsterEffectsEx(S.card[attacker_record], &effects_ex);
    for (e = 0; e < n; e++) {
        const MonsterEffectEx *ex = effects_ex ? &effects_ex[e] : NULL;
        if (effects[e].when != MONSTER_WHEN_FACE_UP) continue;
        if (effects[e].action != MONSTER_DO_PIERCING) continue;
        if (!MonsterEffects_ConditionsMet(attacker_record, ex)) continue;

        /* Check modifier (target criteria for defending monster) */
        if (ex && ex->battle_modifier != MONSTER_PIERCING_MOD_ALWAYS) {
            int def_card;
            if (defender_record < 0) continue;
            def_card = gDuel_aCardRecords[defender_record].card_id;
            if (!def_card && S.card[defender_record]) def_card = S.card[defender_record];
            if (!def_card) continue;

            if (ex->battle_modifier == MONSTER_PIERCING_MOD_ATTACKS_TYPE) {
                int t = Cards_Type(def_card);
                if (t != ex->attacker_type) continue;
            } else if (ex->battle_modifier == MONSTER_PIERCING_MOD_ATTACKS_ATTRIBUTE) {
                int a = Cards_Attribute(def_card);
                if (a != ex->attacker_attribute) continue;
            } else if (ex->battle_modifier == MONSTER_PIERCING_MOD_ATTACKS_STAT) {
                int packed = Duel_CalcCardStats(&gDuel_aCardRecords[defender_record]), def_val;
                if (ex->attacker_stat == 2)
                    def_val = (unsigned int)packed >> 16; /* DEF */
                else
                    def_val = packed & 0xFFFF;            /* ATK */
                if (!compare_op(def_val, ex->attacker_stat_op, ex->attacker_amount))
                    continue;
            } else if (ex->battle_modifier == MONSTER_PIERCING_MOD_ATTACKS_LEVEL) {
                int lvl = Cards_Level(def_card);
                if (!compare_op(lvl, ex->attacker_level_op, ex->attacker_level))
                    continue;
            } else if (ex->battle_modifier == MONSTER_PIERCING_MOD_ATTACKS_MONSTER) {
                /* Combined criteria: check each criteria if configured */
                if (ex->attacker_type >= 0) {
                    int t = Cards_Type(def_card);
                    if (t != ex->attacker_type) continue;
                }
                if (ex->attacker_attribute >= 0) {
                    int a = Cards_Attribute(def_card);
                    if (a != ex->attacker_attribute) continue;
                }
                if (ex->attacker_stat > 0 || ex->attacker_amount > 0) {
                    int packed = Duel_CalcCardStats(&gDuel_aCardRecords[defender_record]), def_val;
                    if (ex->attacker_stat == 2)
                        def_val = (unsigned int)packed >> 16; /* DEF */
                    else
                        def_val = packed & 0xFFFF;            /* ATK */
                    if (!compare_op(def_val, ex->attacker_stat_op, ex->attacker_amount))
                        continue;
                }
                if (ex->attacker_level > 0) {
                    int lvl = Cards_Level(def_card);
                    if (!compare_op(lvl, ex->attacker_level_op, ex->attacker_level))
                        continue;
                }
            }
        }

        return 1;
    }
    return 0;
}

/* What the "combat" boosts of the monster at `source` give the one at
 * `target` in a battle not yet begun, as MonsterEffects_Battle will make
 * them: its own (`source` is `target`), or those on the monster it battles
 * (`target` the other). The two monsters count face up for a "for_each",
 * `foe` being the battle's other one (-1: not known). A code mod that takes
 * the occasion (MEMORIES_EVENT_MONSTER, before) is not foreseen. */
static void foresee(int source, int target, int foe, int *attack, int *defense)
{
    const MonsterEffect *effects;
    int n, e, card;
    if (!monster_zone(source) || !monster_zone(target) || !(gDuel_aCardRecords[source].status.f.flags & DUEL_CARD_FLAG_OCCUPIED) ||
        !(gDuel_aCardRecords[target].status.f.flags & DUEL_CARD_FLAG_OCCUPIED))
        return;
    card = gDuel_aCardRecords[target].card_id;
    n = Cards_MonsterEffects(gDuel_aCardRecords[source].card_id, &effects);
    for (e = 0; e < n; e++) {
        const MonsterEffect *effect = &effects[e];
        int count;
        if (effect->when != MONSTER_WHEN_COMBAT || effect->action != MONSTER_DO_BOOST ||
            (effect->target == MONSTER_TARGET_BATTLE) != (source != target))
            continue;
        /* The type and attribute only, as the battle asks them: `target` is
           settled, and reaches() takes MONSTER_TARGET_BATTLE for a flip's. */
        if (!reaches(&(MonsterEffect){.target = MONSTER_TARGET_ALL, .type = effect->type, .attribute = effect->attribute},
                     source, target, card))
            continue;
        count = counted(effect, source, target, foe);
        *attack += effect->attack * count;
        *defense += effect->defense * count;
    }
}

int MonsterEffects_AiStats(const void *pointer, int stats)
{
    const DuelCardRecord *card = pointer;
    int record = (int)(card - gDuel_aCardRecords), attack = 0, defense = 0;
    if (!S.ready || !monster_zone(record)) return stats;
    foresee(record, record, -1, &attack, &defense);
    if (!attack && !defense) return stats;
    attack = clamp((stats & 0xFFFF) + attack, 0, Tables_StatCap(0));
    defense = clamp((int)((unsigned)stats >> 16) + defense, 0, Tables_StatCap(1));
    return defense << 16 | attack;
}

/* The monster record of an AI snapshot slot (Ai_ExportSideSnapshot.c: the side
 * whose turn it is first, its monsters from slot 1), -1 for another slot. */
static int ai_record(int slot)
{
    int side = gDuel_bActiveSide;
    if (slot >= AI_SLOT_OPPONENT_MONSTER_FIRST) {
        slot -= AI_SLOT_OPPONENT_MONSTER_FIRST;
        side ^= 1;
    } else {
        slot -= AI_SLOT_OWN_MONSTER_FIRST;
    }
    return side < 2 && slot >= 0 && slot < DUEL_FIELD_ROW_SIZE ? side * 15 + 5 + slot : -1;
}

/* What the battle with `foe` gives the monster at `record` past what the AI
 * snapshot has for it: the foe's boosts on it, and its own "for_each" with
 * the foe counted face up too (the snapshot counts only the monster). */
static void foresee_battle(int record, int foe, int *attack, int *defense)
{
    int own_attack = 0, own_defense = 0;
    foresee(foe, record, foe, attack, defense);
    foresee(record, record, foe, attack, defense);
    foresee(record, record, -1, &own_attack, &own_defense);
    *attack -= own_attack;
    *defense -= own_defense;
}

int MonsterEffects_AiBattleEdge(int attacker_slot, int target_slot, int against_defense)
{
    int attacker = ai_record(attacker_slot), target = ai_record(target_slot);
    int attack = 0, attacker_defense = 0, target_attack = 0, target_defense = 0;
    if (!S.ready || attacker < 0 || target < 0 || attacker == target) return 0;
    foresee_battle(attacker, target, &attack, &attacker_defense);
    foresee_battle(target, attacker, &target_attack, &target_defense);
    return attack - (against_defense ? target_defense : target_attack);
}

/* What the monster at `record` does with a "combat" effect of `action`:
 * the damage it would deal there, every entry of it with its count (a
 * "for_each" damage of 200 counting three monsters is 600), for the AI's
 * look ahead. */
static int ai_combat_action(int record, int action)
{
    const MonsterEffect *effects;
    int n, e, total = 0;
    if (record < 0 || !monster_zone(record) || !S.card[record] || !S.face_up[record]) return 0;
    n = Cards_MonsterEffects(S.card[record], &effects);
    for (e = 0; e < n; e++) {
        int count;
        if (effects[e].when != MONSTER_WHEN_COMBAT || effects[e].action != action) continue;
        count = counted(&effects[e], record, -1, -1);
        total += effects[e].amount * count;
    }
    return total;
}

/* The "combat" damage the monster at `record` does, if it would hit this
 * side (a damage effect takes the owner's opponent's life points). */
static int ai_incoming_damage(int record)
{
    if (record < 0 || owner(record) == gDuel_bActiveSide) return 0;
    return ai_combat_action(record, MONSTER_DO_DAMAGE);
}

int MonsterEffects_AiAttackWorth(int attacker_slot, int target_slot, int against_defense, int margin)
{
    int attacker = ai_record(attacker_slot), target = ai_record(target_slot), damage, immune, piercing, both;
    if (!S.ready || attacker < 0 || target < 0 || attacker == target) return margin;
    /* A face-down target is hidden: its effects are not known to the AI
       until the battle flips it (as AiBattleEdge leaves them out). */
    if (!S.face_up[target] || gDuel_aCardRecords[target].status.f.flags & DUEL_CARD_FLAG_FACE_DOWN) return margin;
    if (margin <= 0) return margin;
    /* This side's life points after the battle's "combat" damages. */
    damage = ai_incoming_damage(target) + ai_incoming_damage(attacker);
    if (damage && (int)gDuel_aSideStates[gDuel_bActiveSide].life_points.unsigned_value - damage <= 0) return 0;
    immune = MonsterEffects_BattleImmunity(attacker, target) != 0;
    piercing = MonsterEffects_HasPiercingDamage(attacker, target);
    both = MonsterEffects_DestroysBoth(target) || MonsterEffects_DestroysBoth(attacker);
    /* Nothing gained: an immune target in defense, which no piercing reaches. */
    if (immune && against_defense && !piercing) return 0;
    /* It stays, but there is damage still (attack position, or defense with
       piercing): some gain, the last choice. Piercing alone is no loss. */
    if (immune) return 1;
    /* The battle takes both monsters: the attacker goes too, so it is no
       gain over a battle it would win (the plain one beside it), and only
       worth something when nothing else is. */
    if (both && !MonsterEffects_HasBattleImmunity(attacker)) return 1;
    return margin;
}

void MonsterEffects_Stats(const void *pointer, int *attack, int *defense)
{
    const DuelCardRecord *card = pointer;
    int target = (int)(card - gDuel_aCardRecords), source, saved;
    if (!S.ready || !monster_zone(target) || s_evaluating_stats) return;
    saved = s_evaluating_stats;
    s_evaluating_stats = 1;
    if (phase() == PHASE_BATTLE) {
        *attack += S.battle_attack[target];
        *defense += S.battle_defense[target];
    }
    for (source = 0; source < MONSTER_RECORDS; source++) {
        const MonsterEffect *effects;
        const MonsterEffectEx *effects_ex = NULL;
        int n, e;
        if (!S.card[source] || !S.face_up[source]) continue;
        n = Cards_MonsterEffects(S.card[source], &effects);
        Cards_MonsterEffectsEx(S.card[source], &effects_ex);
        for (e = 0; e < n; e++) {
            int count;
            if (effects[e].when != MONSTER_WHEN_FACE_UP || !reaches(&effects[e], source, target, card->card_id))
                continue;
            if (effects_ex && !MonsterEffects_ConditionsMet(source, &effects_ex[e])) continue;
            /* Counted as it is asked: the boost follows the field. */
            count = times(&effects[e], source);
            *attack += effects[e].attack * count;
            *defense += effects[e].defense * count;
        }
    }
    s_evaluating_stats = saved;
}
