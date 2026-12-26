/* The 3D Monsters mod (mod.json beside this file; notes/modding.md): the
 * face-up monsters on the duel field stand on their
 * cards as the models the battle presentation uses, animating on the spot,
 * floating just above them, the player's turned to face the opponent and the
 * opponent's to face the player, whichever way the camera is round. When one
 * monster attacks another, the two also stand on the big cards of the battle
 * presentation, turned towards each other (draw_battle).
 *
 * The models are the port's model service's (src/pc/models/model_service.h):
 * loading them, keeping them, moving them and drawing them, their attack's
 * effects and what they cover on the screen are its. What is here is which
 * monster stands where, how big, and what it does. They are drawn into the
 * game's own model ordering table, the one the battle presentation draws its
 * two duellists into, so they are layered where the game would layer them:
 * over the field, under the hand and the rest of the interface, and against
 * each other by depth. With the mod off nothing here runs at all.
 *
 * A monster stands at the card's own field coordinates
 * (`gDuel_aCardSlotGroundPositions`, the table the duel projects its card
 * sprites from).
 */
#include "types.h"
#include "psyq/libgte.h"
#include "psyq/libgpu.h"
#include "psyq/libgs.h"
#include "ygo_types.h"
#include "game/model.h"
#include "game/duel_card.h"
#include "game/duel_card_layout.h"
#define DUEL_SCREEN_TABLES_TYPED_POSITIONS
#include "game/duel_scene.h"
#include "game/main_services.h"
#include "game/ordering_tables.h"
#include "game/view_state_orbit.h"
#include "game/main.h"
#include "game/display_object.h"
#include "game/display_object_layout.h"
#include "game/display_object_work_slots.h"
#include "game/duel_effect_object_pool.h"
#include "game/fade.h"
#include "pc/models/model_service.h"
#include "pc/mods/modapi.h"
#include "pc/cards/cards.h"
#include "pc/cards/damage_number.h"
#include "field_art.h"
#include "fight_sounds.h"
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern u8 gDuel_bActiveSide;          /* the side the view belongs to */

/* The size a monster is drawn at: the middle one stands TALL_PIXELS high in
 * the middle of the field, on a 240-line picture, and the rest spread around
 * that (fit() explains how). MEMORIES_MODS_SCALE scales all of them. */
#define TALL_PIXELS 32
/* How tall a middling monster is at 1:1 in the middle of the field, measured
 * across the models this way; only the spread around it depends on this. */
#define MIDDLING_PIXELS 110
/* How many ordering-table entries a monster is moved towards the camera so
 * that it is drawn over the card it stands on (ModelPose.nearer). */
#define DEPTH_STEPS 3
#define SCALE_SMALLEST 0x100
#define SCALE_LARGEST 0x1800

/* fit() sizes a monster by its height alone: one whose arms or wings reach
 * far out to the sides comes out too wide for its card. These are drawn at
 * a share of the fitted size (MODEL_FIXED_ONE is the whole). */
static const struct {
    int card;
    int share;
} WIDE_MONSTERS[] = {
    {458, MODEL_FIXED_ONE * 3 / 5}, /* Kaminari Attack */
};

/* Models kept loaded, least recently drawn replaced first: as many as the
 * service gives one mod. The field has ten monster zones, and with fewer
 * entries than that a field of nine or ten different monsters missed on every
 * draw: all of them were loaded again from the disc every frame (about 40 ms
 * at ten), and each came back at the first frame of its animation, standing
 * still. acquire() marks an entry used the moment a zone takes it, so every
 * model a frame asks for (ten at most) stays put until that frame is drawn. */
#define CACHE MODEL_SERVICE_MODELS_EACH

typedef struct {
    int card;      /* one-based card id; 0 when the entry is free */
    int position;  /* 0 face-up attack, 1 face-up defence */
    int tag;       /* 0 on the field; side + 1 on a big card the attack plays on */
    unsigned used; /* frame number of the last draw, for replacement */
    int model;     /* the service's handle, 0 none */
    /* Where the body sits around the model's own origin, and the scale it is
     * drawn at; both from fit(), once, when it is loaded. */
    int raw_x, raw_y, raw_z;    /* where its body sits around its origin */
    int body_x, body_y, body_z; /* the same, at the scale it is drawn */
    int scale;
    int natural;   /* its height in pixels at 1:1 in the middle of the field */
    /* How it stands on a card of the battle presentation (battle_pose). */
    int battle_scale, battle_yaw, battle_pixels;
    int battle_x, battle_y, battle_z;
    int battle_ox, battle_oy; /* its outline's middle and foot on the screen */
} Monster;

static const MemoriesModHost *host;
static int self = -1; /* this mod, as the service's owner */
static Monster cache[CACHE];
static unsigned frame;
static int view; /* the camera of the pass under way, which fit measures a new monster through */
static DisplayObject *dimmed[DUEL_SIDE_COUNT]; /* the big cards draw_battle dimmed */

/* The summon (summon_on), per monster zone, side * 5 + zone: the card id it
 * last saw stand there, whether its card has come down onto the zone (a card
 * put down drops from above for about 25 frames; it has landed once its
 * height has held for SETTLE_FRAMES), and how many frames the monster has
 * been drawn since. A new id starts it again; an emptied, face-down or magic
 * zone forgets it. */
#define SUMMON_ZONES 10
typedef struct {
    int card;
    int landed;
    int y;            /* the card's height last frame, while it may be falling */
    unsigned settled; /* frames that height has held */
    unsigned elapsed;
} Summon;
static Summon summons[SUMMON_ZONES];
static void attack_finish(void);
/* The field fight has the duel camera, which was as in fight_view
 * (draw_fighters). */
static int fight_moved;
static ViewState fight_view;

/* What a save state keeps of the mod (register_state): the monsters standing
 * on the field, the summons under way and the counters the glow and the cache
 * go by. A load puts them back (restore), models and all, so that its first
 * frame draws what the game that saved it drew next; before, the models were
 * read again at that frame, which took it a VBlank each, and a replay parted
 * there from its recording (notes/replays.md). A fight is not in it: a load
 * into one drops it, as reset does. No pointers, and the same layout in every
 * build: a state's bytes are the file's. */
#define SAVED_VERSION 2
typedef struct {
    s32 card, position;          /* 0 for a free entry */
    s32 model;                   /* its handle, which its polygons in the state go by */
    u32 used, packet_bytes;
    s32 scale, natural, raw[3], body[3];
} SavedMonster;
typedef struct {
    u32 made;                    /* 1 once a save filled it */
    u32 frame, art_frame;
    SavedMonster monsters[CACHE]; /* by cache entry */
    struct { s32 card, landed, y; u32 settled, elapsed; } summons[SUMMON_ZONES];
} Saved;
static Saved saved;
_Static_assert(sizeof(Saved) == 12 + CACHE * 52 + SUMMON_ZONES * 20, "the saved state has padding");

static void reset(void)
{
    /* The models go, and the state brought its own RAM where a module ran. */
    ModelService_Forget(self);
    memset(cache, 0, sizeof(cache));
    dimmed[0] = dimmed[1] = NULL; /* a state was loaded over them */
    memset(summons, 0, sizeof(summons));
    fight_moved = 0; /* the state brought its own camera */
    attack_finish();
    FieldArt_Reset();
}

static void say(const char *format, ...)
{
    char message[512];
    va_list arguments;
    if (!host->log_enabled(host)) return;
    va_start(arguments, format);
    vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    host->log(host, "%s", message);
}

/* Knobs for tuning the look, kept as the mod's settings (mod.3d-monsters.<key>
 * in the settings file) and tried for one run from the environment:
 * MEMORIES_MOD_3D_MONSTERS_DEPTH=... (modapi.h). */
static int tunable(const char *key, int fallback)
{
    return host->setting(host, key, fallback);
}

/* The whole part of the square root of `value`. Where a monster is drawn and
 * how big is worked out in whole numbers: the Linux and Windows objects do
 * floating point on the x87 (build_mod.py builds them -mno-sse), which keeps
 * a product to 64 bits where the macOS one rounds it to 53, and the two came
 * out a pixel apart -- 150 times a share of 0.7 is 105 on one and 104 on the
 * other -- and their frames with them. */
static u32 isqrt(u64 value)
{
    u64 root = 0, bit = (u64)1 << 62;
    while (bit > value) {
        bit >>= 2;
    }
    while (bit) {
        if (value >= root + bit) {
            value -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return (u32)root;
}

static void fit(Monster *monster);

static void forget(Monster *monster)
{
    if (monster->model) {
        ModelService_Free(self, monster->model);
    }
    monster->model = 0;
    monster->card = 0;
}

static Monster *acquire(int card, int position, int tag)
{
    Monster *monster = NULL;
    int i;
    for (i = 0; i < CACHE; i++) {
        if (cache[i].card == card && cache[i].position == position && cache[i].tag == tag) {
            cache[i].used = frame;
            return &cache[i];
        }
    }
    for (i = 0; i < CACHE; i++) {
        if (!cache[i].card) {
            monster = &cache[i];
            break;
        }
        if (!monster || cache[i].used < monster->used) {
            monster = &cache[i];
        }
    }
    forget(monster);
    monster->tag = tag;
    monster->battle_scale = 0;
    monster->model = ModelService_Load(self, card, position);
    if (!monster->model) {
        return NULL;
    }
    monster->card = card;
    monster->position = position;
    fit(monster);
    /* Taken for this frame: another zone missing before the draws must not
     * pick this entry again and leave the first zone the later monster. */
    monster->used = frame;
    return monster;
}

static ModelPose pose_at(int view, int x, int y, int z, int yaw, int scale)
{
    ModelPose pose;
    ModelService_Pose(&pose);
    pose.view = view;
    pose.x = x;
    pose.y = y;
    pose.z = z;
    pose.yaw = yaw;
    pose.scale = scale;
    /* Its own depth, but this much nearer: over the card it stands on. */
    pose.nearer = tunable("depth", DEPTH_STEPS);
    pose.leave_out = 1; /* a full frame goes without it, as it always has */
    return pose;
}

/* The body around the model's own origin turned by `yaw`, at 1:1: the x and z
 * of its parts on average, and its feet. */
static void measure_turned(const Monster *monster, int yaw, int *x, int *y, int *z)
{
    ModelBody body;
    ModelService_Body(self, monster->model, yaw, &body);
    *x = body.x;
    *y = body.feet;
    *z = body.z;
}

static void scale_body(Monster *monster)
{
    monster->body_x = monster->raw_x * monster->scale / MODEL_FIXED_ONE;
    monster->body_y = monster->raw_y * monster->scale / MODEL_FIXED_ONE;
    monster->body_z = monster->raw_z * monster->scale / MODEL_FIXED_ONE;
}

/* Pick the scale this monster is drawn at, once, when it is loaded: one
 * monster is several times another end to end, and at a single scale either
 * the small ones are specks or the big ones cover the field. Each is sized
 * until it is about TALL_PIXELS high in the middle of the field, then the
 * square root of that answer is taken against the middle size, which keeps
 * the order -- a dragon still towers over Sangan -- while bringing the range
 * in. The monster is measured but never drawn; one first seen on a big card
 * is measured through that camera, and keeps the size. */
static void fit(Monster *monster)
{
    ModelBounds bounds;
    ModelSaved size;
    int target = tunable("pixels", TALL_PIXELS), attempt, wide, height = 0;

    monster->scale = MODEL_FIXED_ONE / 2;
    monster->natural = MIDDLING_PIXELS;
    measure_turned(monster, 0, &monster->raw_x, &monster->raw_y, &monster->raw_z);
    for (attempt = 0; attempt < 5; attempt++) {
        ModelPose pose;
        int wanted;
        scale_body(monster);
        pose = pose_at(view, -monster->body_x, -monster->body_y, -monster->body_z, 0, monster->scale);
        ModelService_Bounds(self, monster->model, &pose, &bounds);
        height = bounds.bottom - bounds.top;
        if (height <= 0) {
            break;
        }
        wanted = monster->scale * target / height;
        if (wanted > monster->scale * 15 / 16 && wanted < monster->scale * 17 / 16) {
            break;
        }
        monster->scale = wanted < SCALE_SMALLEST ? SCALE_SMALLEST
                       : wanted > SCALE_LARGEST ? SCALE_LARGEST : wanted;
    }
    if (height > 0 && monster->scale > 0) {
        /* The size that would make it TALL_PIXELS high says how big the
         * monster is in itself; drawing it at the square root of that against
         * a middling monster keeps the order -- a dragon still towers over
         * Sangan -- while bringing a sevenfold range down to about two and a
         * half. */
        monster->natural = target * MODEL_FIXED_ONE / monster->scale;
        /* MODEL_FIXED_ONE * target / sqrt(natural * MIDDLING_PIXELS), with
         * natural before it is rounded down, is the square root of this. */
        monster->scale = (int)isqrt((u64)target * MODEL_FIXED_ONE * monster->scale / MIDDLING_PIXELS);
        monster->scale = monster->scale < SCALE_SMALLEST ? SCALE_SMALLEST
                       : monster->scale > SCALE_LARGEST ? SCALE_LARGEST : monster->scale;
    }
    for (wide = 0; wide < (int)(sizeof(WIDE_MONSTERS) / sizeof(WIDE_MONSTERS[0])); wide++) {
        if (WIDE_MONSTERS[wide].card == monster->card) {
            monster->scale = monster->scale * WIDE_MONSTERS[wide].share / MODEL_FIXED_ONE;
        }
    }
    monster->scale = monster->scale * tunable("scale", MODEL_FIXED_ONE) / MODEL_FIXED_ONE;
    scale_body(monster);
    ModelService_Save(self, monster->model, &size);
    say("card %d fits %d pixels at %d/4096, body at %d,%d,%d, %u bytes of packets\n", monster->card, height,
        monster->scale, monster->body_x, monster->body_y, monster->body_z, (unsigned)size.packets);
}

/* How far above its card a monster floats, in field units (y is down).
 * LIFT_PIXELS is what that comes to on the 240-line picture from the view the
 * duel is played from; MEMORIES_MODS_LIFT overrides the units directly. */
#define LIFT_PIXELS 8
#define LIFT_UNITS_PER_PIXEL 2
static int lift(void)
{
    return tunable("lift", LIFT_PIXELS * LIFT_UNITS_PER_PIXEL);
}

/* `share` of its fitted size (MODEL_FIXED_ONE is the whole), faded by `fade`
 * (0 opaque to 255 gone) and `lifted` field units above the card: the summon
 * grows it from its card; whole, opaque and at lift() it is drawn as ever.
 * Sorted at its own depth, or at entry `at` when that is not negative (over a
 * flat card on the overhead field). */
static void draw_monster(Monster *monster, int x, int z, int yaw, int share, int fade, int lifted, int at,
                         int height)
{
    ModelPose pose;
    int turned = yaw == MODEL_ANGLE_HALF_TURN;
    int body_x = monster->body_x * share / MODEL_FIXED_ONE;
    int body_y = monster->body_y * share / MODEL_FIXED_ONE * height / MODEL_FIXED_ONE;
    int body_z = monster->body_z * share / MODEL_FIXED_ONE;

    /* The body offset was measured facing up the field, so turning the
     * monster turns it too. */
    pose = pose_at(MODEL_VIEW_FIELD, turned ? x + body_x : x - body_x, -body_y - lifted,
                   turned ? z + body_z : z - body_z, yaw, monster->scale * share / MODEL_FIXED_ONE);
    pose.height = height;
    pose.fade = fade;
    pose.depth = at;
    ModelService_Draw(self, monster->model, &pose, NULL);
    monster->used = frame;
}

/* The duel field seen from above is the one place this draws. Its own
 * card-drawing service is installed only while the field is up and the arena
 * model has to be loaded; the rest is the camera. Choosing a zone, using a
 * card and the fusion presentations all fly it down to eye level with the
 * mat (pitch 1022 of a 4096-unit turn, against 256 for the view the duel is
 * played from) and put their own panels on the screen, and a monster
 * standing on a card has nothing to stand on there. */
#define FIELD_PITCH 512

/* With `board` the monsters stay on past FIELD_PITCH, through the tilt up to
 * the field seen from overhead, where a zone or an attack is chosen and the
 * cards are drawn flat on the screen (record flag 0x400, Duel_DrawProjectedFieldCardFrame), and
 * there too: through the same camera, so each is seen from above facing the
 * way it faces on the field, and it stands on its flat card, which the duel
 * projects to that very spot. That camera comes much nearer, so from
 * FIELD_PITCH each monster shrinks with the pitch, to `board_size` percent
 * looking straight down (TILT_PITCH), which keeps it over its own card. */
#define TILT_PITCH 1024
#define BOARD_SIZE 50
/* Seen from above, the parts of a tall monster nearest the camera fall
 * outwards from the middle of the screen, off its card at the field's edges;
 * its height is flattened with the pitch, to BOARD_HEIGHT looking straight
 * down, where height does not show. */
#define BOARD_HEIGHT (MODEL_FIXED_ONE / 2)
#define DUEL_CARD_FLAG_SPRITE 0x400
/* When the overhead view slides from one side's cards to the other's, a card
 * goes under the panel across the foot of the screen (its top at
 * BOARD_PANEL_TOP), and its monster, bigger than the card, would stick out
 * above it: one whose flat card is that far down (its corner, kept in the
 * record at 0x08 and 0x0A, plus BOARD_CARD_FEET) is left out. */
#define BOARD_CARD_FEET 0x26
#define BOARD_PANEL_TOP 0xAC
/* A flat card goes into the model table at its display object's priority
 * (Duel_DrawCardFrame, GsSortFastSprite); its monster goes BOARD_DEPTH_STEPS
 * nearer, over it, as draw_battle puts one over a big card. */
#define BOARD_DEPTH_STEPS 2

static int duel_field_up(void)
{
    static int phase = -1, distance = -1, pitch = -1, angle = -1;
    if (host->log_enabled(host) && (phase != (gDuel_wSceneStateFlags & DUEL_SCENE_PHASE_MASK) ||
                      distance != gViewState_Current.distance || pitch != gViewState_Current.orbit_angle ||
                      angle != gViewState_Current.angle)) {
        phase = gDuel_wSceneStateFlags & DUEL_SCENE_PHASE_MASK;
        distance = gViewState_Current.distance;
        pitch = gViewState_Current.orbit_angle;
        angle = gViewState_Current.angle;
        say("duel scene phase %d, camera %d away, pitch %d, angle %d, side %d, projection %d\n",
            phase, distance, pitch, angle, gDuel_bActiveSide, gViewState_Current.projection);
    }
    return gMain_apFrameServiceCallbacks[3] == Duel_DrawFieldCards && gModel_aSlots[2].is_active != 0 &&
           gViewState_Current.orbit_angle < tunable("pitch", FIELD_PITCH);
}

typedef struct {
    Monster *monster;
    int x, z, yaw;
    int summon; /* its zone in summons[] */
    int at;     /* its ordering-table entry, or -1 for its own depth */
} Standing;

/* The five monster zones of a side, in card-record order. */
#define MONSTER_ZONES 5
#define SIDE_ZONE(side, zone) ((side) ? 20 + (zone) : 5 + (zone))
/* Records 0-14 are the player's, whose view is the quarter-turn camera. */
#define DUEL_SIDE_PLAYER 0

/* The battle presentation (DuelScene_UpdateBattle, scene state 9) lays the
 * attacker's card and the defender's side by side, big, over the faded field:
 * gDisplayObject_apWorkSlots[2] on the left and [3] on the right, made from the field cards
 * gDisplayObject_apWorkSlots[0] and [1]. Each monster stands on its big card here, the two
 * turned towards each other, and the cards are dimmed under them.
 *
 * The big cards are sprites in ordering table 1, the interface's, sorted
 * DisplayObject_SetDepthOffset(-10) behind its usual depth, with the picture
 * and the print one entry nearer (CardPreview_DrawDetailPanel). The model table is not
 * drawn at all once the field has faded out behind them
 * (Fade_StartOutKeepOverlayAndHideSecondaryTables), so a monster goes into
 * table 1 whole, BATTLE_DEPTH_STEPS nearer than its card: over the picture,
 * under the damage numbers and the flashes.
 *
 * The dimming is the card's own colour word, the one the battle's last step
 * turns down to fade the cards out: the card and everything printed on it go
 * darker together, and that fade simply starts from where the dimming left
 * it. The colour goes back to retail's whenever this lets go of a card that is
 * still up. */
#define DUEL_SCENE_BATTLE 9
#define BATTLE_STEP_TO_ARENA 5    /* fading out to the 3D battle in the arena */
#define BATTLE_STEP_DESTROY 10    /* the losing card burns */
#define BATTLE_STEP_END 11        /* the cards fade out */
#define BATTLE_OUTRO 16           /* frames the monsters fade out and the cards light up over */
#define BATTLE_CARD_WIDTH 0x8C
#define BATTLE_CARD_FEET 0xAC     /* the feet, down from the card's top edge */
#define BATTLE_BOX_WIDTH 0x96     /* the widest a monster stands on its card */
#define BATTLE_BACK 8             /* each stands this far back from the middle of its card */
#define BATTLE_SMALLEST 7         /* tenths: the least share of that box it gets */
#define BATTLE_LARGEST 16         /* and the most */
#define BATTLE_TALLEST 188        /* from the card's feet line to the top of the screen */
#define BATTLE_DEPTH_STEPS 2
#define BATTLE_PIXELS 160         /* a middling monster's height on its card */
#define BATTLE_DIM 50             /* percent */
#define CARD_COLOUR 0x808080u
/* The screen the pass projects through: a camera looking straight at the
 * cards (MODEL_VIEW_SCREEN), BATTLE_DISTANCE units in front of them. */
#define BATTLE_PROJECTION MODEL_SCREEN_PROJECTION
#define BATTLE_DISTANCE MODEL_SCREEN_DISTANCE
#define BATTLE_SCALE_LARGEST 0x6000
/* How far each monster is turned from facing the camera towards the other
 * card: a little short of a quarter turn, so the two face each other and the
 * camera still sees their faces. */
#define BATTLE_TURN (MODEL_ANGLE_QUARTER_TURN * 2 / 3)

extern u8 gDuel_bSceneSubStep;          /* the battle's step, in the low nibble */
extern u16 gDuel_awSavedRecordFlags[2];      /* the two cards' saved flags */
extern s8 gDuel_bPresentationCursor;          /* the side whose card is destroyed */
extern u8 gDuel_bAnimatedBattleRequested;          /* the battle goes on to the 3D arena */
extern s16 gDuel_wSelectedTrapCardId;         /* the trap that springs, 0 none */
/* What the field fight needs to end the battle itself (fight_conclude). */
extern u16 gDuel_awSavedStatModifiers[2];      /* the two cards' saved stat modifiers */
extern s16 gDuel_awSavedDefenseModifier[2];

extern DisplayObject *G32 gDuel_pTerrainIcon; /* the two panels slid off for the battle */
extern DisplayObject *G32 gDuel_pLifePointsPanel;
void SD_SEPlayFull(u32 sound);

/* `attack` is a choice: off, on the attack cards, on the field, or both, one
 * bit each; the 1 stored when it was a bool on or off is the cards. */
#define ATTACK_CARDS 1
#define ATTACK_FIELD 2

/* The attack on the big cards (attack_begin and the rest, before
 * draw_battle): with `battle`. */
static int attack_on(void)
{
    return tunable("attack", 0) & ATTACK_CARDS;
}

/* The attack on the field (fight_begin and the rest, before draw_frame). */
static int fight_on(void)
{
    return (tunable("attack", 0) & ATTACK_FIELD) && !tunable("style", 0);
}

/* On the field alone: the fight ends the battle itself, with no attack
 * cards after it (fight_conclude). */
static int fight_alone(void)
{
    return (tunable("attack", 0) & (ATTACK_CARDS | ATTACK_FIELD)) == ATTACK_FIELD;
}

static u32 dim_colour(void)
{
    int dim = tunable("battle_dim", BATTLE_DIM), level;
    dim = dim < 0 ? 0 : dim > 100 ? 100 : dim;
    level = 0x80 * (100 - dim) / 100;
    return (u32)level * 0x010101u;
}

static void undim(int side)
{
    DisplayObject *card = dimmed[side];
    dimmed[side] = NULL;
    if (card && gDisplayObject_apWorkSlots.slots[side + 2] == card && (card->rgb.word & 0xFFFFFFu) == dim_colour()) {
        card->rgb.word = (card->rgb.word & ~0xFFFFFFu) | CARD_COLOUR;
    }
}

static void dim(int side, DisplayObject *card)
{
    if (dimmed[side] != card) {
        undim(side);
    }
    dimmed[side] = card;
    card->rgb.word = (card->rgb.word & ~0xFFFFFFu) | dim_colour();
}

static void screen_to_world(int x, int y, int *wx, int *wy)
{
    *wx = (x - 0xA0) * BATTLE_DISTANCE / BATTLE_PROJECTION;
    *wy = (y - 0x78) * BATTLE_DISTANCE / BATTLE_PROJECTION;
}

/* `size` times the square root of natural / MIDDLING_PIXELS, from
 * BATTLE_SMALLEST to BATTLE_LARGEST tenths of `size`. */
static int battle_box(int size, int natural)
{
    int least = size * BATTLE_SMALLEST / 10, most = size * BATTLE_LARGEST / 10;
    int box = (int)isqrt((u64)size * size * (natural > 0 ? natural : 0) / MIDDLING_PIXELS);
    return box < least ? least : box > most ? most : box;
}

/* The scale a monster stands on its big card at, once per facing, and where
 * its outline sits: it is fitted into a box the size of the card's picture
 * and print, BATTLE_BOX_WIDTH wide and `battle_pixels` high, whichever of the
 * two it meets first -- a dragon's wings or a vine's reach count as much as
 * its height, which is what kept them on the card. The box follows the
 * monster's size on the field (monster->natural), from BATTLE_SMALLEST to
 * BATTLE_LARGEST of it and never taller than BATTLE_TALLEST, so a dragon
 * still towers over an elf. Measured as fit() measures, from the packets,
 * and then placed by the outline rather than by the body: its middle over
 * the card's middle, its lowest point on the card's feet line. */
static void battle_pose(Monster *monster, int yaw)
{
    ModelBounds bounds;
    int pixels = tunable("battle_pixels", BATTLE_PIXELS), raw_x, raw_y, raw_z, scale = monster->scale,
        attempt, wx, wy, box_w, box_h;

    if (monster->battle_scale && monster->battle_yaw == yaw && monster->battle_pixels == pixels) {
        return;
    }
    box_w = battle_box(BATTLE_BOX_WIDTH, monster->natural);
    box_h = battle_box(pixels, monster->natural);
    box_h = box_h > BATTLE_TALLEST ? BATTLE_TALLEST : box_h;
    measure_turned(monster, yaw, &raw_x, &raw_y, &raw_z);
    screen_to_world(0xA0, 0x78, &wx, &wy);
    memset(&bounds, 0, sizeof(bounds));
    for (attempt = 0; attempt < 6; attempt++) {
        int height, width, wanted;
        ModelPose pose = pose_at(MODEL_VIEW_SCREEN, wx - raw_x * scale / MODEL_FIXED_ONE,
                                 wy - raw_y * scale / MODEL_FIXED_ONE, -raw_z * scale / MODEL_FIXED_ONE, yaw, scale);
        ModelService_Bounds(self, monster->model, &pose, &bounds);
        height = bounds.bottom - bounds.top;
        width = bounds.right - bounds.left;
        if (height <= 0) {
            break;
        }
        wanted = scale * box_h / height;
        if (scale * box_w / width < wanted) {
            wanted = scale * box_w / width;
        }
        if (wanted > scale * 31 / 32 && wanted < scale * 33 / 32) {
            break;
        }
        scale = wanted < SCALE_SMALLEST ? SCALE_SMALLEST
              : wanted > BATTLE_SCALE_LARGEST ? BATTLE_SCALE_LARGEST : wanted;
    }
    monster->battle_scale = scale;
    monster->battle_yaw = yaw;
    monster->battle_pixels = pixels;
    monster->battle_x = raw_x * scale / MODEL_FIXED_ONE;
    monster->battle_y = raw_y * scale / MODEL_FIXED_ONE;
    monster->battle_z = raw_z * scale / MODEL_FIXED_ONE;
    /* Where the outline's foot and middle came out, from the point placed. */
    monster->battle_ox = (bounds.left + bounds.right) / 2 - 0xA0;
    monster->battle_oy = bounds.bottom - 0x78;
    say("card %d (natural %d) fits %dx%d on its battle card at %d/4096\n", monster->card, monster->natural,
        bounds.right - bounds.left, bounds.bottom - bounds.top, scale);
}

/* The monster a big card shows, or NULL: the card the presentation loaded
 * for it, in the stance its field card was in. While the attack is on it is
 * an entry of its own (tag side + 1), so the rows the attack plays never
 * reach the monster standing on the field, nor the other big card when both
 * show the same one. */
static Monster *battle_monster(int side)
{
    int id = (s16)gCardPreview_Resources[side].card_id, tag = attack_on() ? side + 1 : 0;
    /* For measuring, as `test` is on the field: any two monsters. */
    if (tunable("battle_test", 0)) {
        return acquire(tunable("battle_test", 0) + side * tunable("battle_test_step", 1), 0, tag);
    }
    if (id <= 0 || ((gDuel_adwCardStats[id - 1] >> 0x1A) & 0x1F) >= 0x14) {
        return NULL;
    }
    return acquire(Cards_ModelId(id), (gDuel_awSavedRecordFlags[side] & DUEL_CARD_FLAG_DEFENSE_POSITION) ? 1 : 0, tag);
}

/* Whether a side's big card is up, settled and showing a monster. */
static DisplayObject *battle_card(int side)
{
    DisplayObject *card = gDisplayObject_apWorkSlots.slots[side + 2];
    int step = gDuel_bSceneSubStep & 0xF;
    /* The last step releases the field cards first thing; the big ones stay
     * until they have faded out. */
    if ((gDuel_wSceneStateFlags & DUEL_SCENE_PHASE_MASK) != DUEL_SCENE_BATTLE ||
        (!gDisplayObject_apWorkSlots.slots[side] && step != BATTLE_STEP_END) ||
        !card || (card->flags & DISPLAY_OBJECT_RENDERABLE_MASK) != DISPLAY_OBJECT_RENDERABLE_MASK ||
        (card->flags & 4)) {
        return NULL; /* not the battle, no such card, or still fading in */
    }
    /* When the battle goes on to the arena the cards are up only a few
     * frames before the fade, and the arena has the monsters anyway. */
    if (gDuel_bAnimatedBattleRequested || step < 3 || step == BATTLE_STEP_TO_ARENA || step > BATTLE_STEP_END) {
        return NULL;
    }
    return card;
}

/* Whether the monster on a side's big card has gone: its card is burning.
 * The card stays dimmed until it is released, or it would light up for the
 * frames before the flames cover it. */
static int battle_lost(int side)
{
    return (gDuel_bSceneSubStep & 0xF) == BATTLE_STEP_DESTROY && gDuel_bPresentationCursor == side;
}

/* The attack (attack_on, with `battle`): when the battle reaches step 7, before
 * any damage number, the monsters on the big cards play the rows the arena
 * plays (Model_UpdateAnimatedBattle): the attacker its attack row, field_DFE + 3, and the
 * defender a reaction at that row's midpoint, which is when the arena's path
 * for a monster with no control module starts one (Model_UpdateSlotControl). Meanwhile
 * update_battle holds the battle at step 7 until the last blow lands; then the
 * game shows its flash, numbers and flames as ever, over the reactions. The
 * case is the exchange step 3 resolved: gDuel_abBattleOutcome[side] is -1 for a card
 * destroyed and 1 for one hit that stays. A weaker attacker is answered with
 * the defender's own attack, as in the arena. The monsters played on are
 * entries of their own (tag side + 1), dropped when the presentation ends.
 * Only the models' own rows play: the arena's particles and sounds come from
 * each monster's control module and sound bank, which are never loaded here. */
#define BATTLE_STEP_PRESENT 2     /* the big cards are made (held here for the field) */
#define BATTLE_STEP_EXCHANGE 7    /* the damage numbers start from here */
#define ROW_ATTACK (-1)           /* field_DFE + 3 of the slot it is played on */
#define ROW_IDLE 1
#define ROW_WITHSTAND 5
#define ROW_HIT 6
#define ROW_GUARD 8
#define ATTACK_HOLD_LIMIT 1200    /* the most frames the battle is held */
/* Percent of the arena's own speed (8 units of a row a VBlank there and
 * here alike). The arena's blows take 1.3 to 4.5 seconds to land and a
 * counter-attack up to 10; twice as fast reads as one exchange. */
#define ATTACK_SPEED 200
#define ATTACK_DRIFT 35           /* percent of the body's shift kept */

enum { CASE_DESTROYED = 1, CASE_BLOCKED, CASE_COUNTER, CASE_TIE, CASE_DIRECT };
enum { ATTACK_IDLE, ATTACK_FIRST, ATTACK_COUNTER, ATTACK_OVER };
/* Where it is played: the field at step 2, then the big cards at step 7. */
enum { STAGE_CARDS = 1, STAGE_FIELD };

typedef struct {
    int stage;
    int phase, outcome, frames;
    int holding;                    /* update_battle waits */
    int held;                       /* the calls it has waited through */
    int landed;                     /* the blow being struck has landed */
    int struck;                     /* the last blow has landed */
    int still[DUEL_SIDE_COUNT];     /* destroyed: held on its hit row's last frame */
    int measured[DUEL_SIDE_COUNT];  /* rest and speed taken */
    int rest[DUEL_SIDE_COUNT][3];   /* the body's mean at rest, 1:1 */
    int row[DUEL_SIDE_COUNT];       /* the row it plays, 0 none */
    int want[DUEL_SIDE_COUNT];      /* the row to start next, 0 none */
    int last[DUEL_SIDE_COUNT];      /* its place in it last frame, -1 before the row has begun */
    /* On the field: */
    int record[DUEL_SIDE_COUNT];    /* the card's record, -1 none */
    int home[DUEL_SIDE_COUNT][2];   /* its zone's x and z */
    int yaw[DUEL_SIDE_COUNT];       /* turned to face the other */
    int strike[2];                  /* where the attacker strikes from */
    int back;                       /* frames into the attacker's way home */
    int closing;                    /* frames into the camera's way back */
    int at[2];                      /* where the attacker was drawn */
    int gap;                        /* field units from body to body when it strikes */
    int turn;                       /* the camera's swing, all the way in */
    /* On the field alone (fight_alone), with no attack cards after it: */
    int wins[DUEL_SIDE_COUNT];      /* gDuel_abBattleOutcome as step 3 will store it */
    int damage[DUEL_SIDE_COUNT];    /* gDuel_awBattleDamage as step 3 will store it */
    int due[DUEL_SIDE_COUNT];       /* its blow has landed: its number shows */
    int shown[DUEL_SIDE_COUNT];     /* its number has been asked for */
    DuelEffectRequest *number[DUEL_SIDE_COUNT]; /* the number's effect, while it runs */
    int gone[DUEL_SIDE_COUNT];      /* frames a destroyed one has been going */
    int head[DUEL_SIDE_COUNT][2];   /* the top middle of its outline on the screen, last drawn */
    int headed[DUEL_SIDE_COUNT];    /* head has been measured */
    int conclude;                   /* update_battle ends the battle at its next call */
    /* The attacker's effects, while they are on (ModelService_Effect, with
     * `effects`): */
    int effect;                     /* its model's handle, 0 none */
} Attack;
static Attack attack;

static int attack_outcome(void)
{
    int forced = tunable("attack_test", 0);
    if (!gDisplayObject_apWorkSlots.slots[1]) {
        return CASE_DIRECT;
    }
    if (forced >= CASE_DESTROYED && forced <= CASE_TIE) {
        return forced;
    }
    if (gDuel_abBattleOutcome[0] == -1) {
        return gDuel_abBattleOutcome[1] == -1 ? CASE_TIE : CASE_COUNTER;
    }
    return gDuel_abBattleOutcome[1] == -1 ? CASE_DESTROYED : CASE_BLOCKED;
}

/* The mean place of the model's parts, at the origin at 1:1 turned by `yaw`:
 * where its body is in the animation's current frame. */
static void body_mean(const Monster *monster, int yaw, int mean[3])
{
    ModelBody body;
    ModelService_Body(self, monster->model, yaw, &body);
    mean[0] = body.x;
    mean[1] = body.y;
    mean[2] = body.z;
}

/* The row of the monster's own attack, in its stance. */
static int attack_row(const Monster *monster)
{
    ModelAnimation now;
    ModelService_Animation(self, monster->model, &now);
    return now.attack;
}

/* The last blow has landed, and no other is coming (a monster that was hit
 * may never finish the row it was striking with): the hold on the big cards
 * lets go at once, the one on the field once the attacker is home
 * (draw_fighters). */
static void attack_struck(void)
{
    attack.struck = 1;
    attack.phase = ATTACK_OVER;
    if (attack.stage == STAGE_CARDS) {
        attack.holding = 0;
    } else {
        attack.due[0] = attack.due[1] = 1; /* every number still to show */
    }
}

/* Start `row` for side `side`. */
static void attack_play(int side, const Monster *monster, int row)
{
    int speed = tunable("attack_speed", ATTACK_SPEED);
    speed = speed < 25 ? 25 : speed > 400 ? 400 : speed;
    if (row == ROW_IDLE) {
        ModelService_Play(self, monster->model, ROW_IDLE, 100, 0);
        attack.row[side] = 0;
        say("attack: side %d back to rest\n", side);
        return;
    }
    if (row == ROW_ATTACK) {
        row = attack_row(monster);
    }
    if (!ModelService_Play(self, monster->model, row, speed, 1)) {
        attack.row[side] = 0;
        if (attack.phase == ATTACK_COUNTER && side == 1) {
            attack_struck(); /* no attack row to answer with */
            attack.phase = ATTACK_OVER;
        }
        return;
    }
    attack.row[side] = row;
    attack.last[side] = -1;
    say("attack: side %d plays row %d (%d frames)\n", side, row, ModelService_RowFrames(self, monster->model, row));
}

/* How far the row a side plays has got: 0 not yet half way, 1 past its
 * midpoint, 2 over (it ran to its end, wrapped round, or the model left it). */
static int attack_progress(int side, const Monster *monster)
{
    int row = attack.row[side], progress;
    ModelAnimation now;
    if (!row) {
        return 0;
    }
    ModelService_Animation(self, monster->model, &now);
    if (now.row != row) {
        return attack.last[side] >= 0 ? 2 : 0;
    }
    /* The hit row stops itself a step short of its end (Model_UpdateSlotAnimation). */
    progress = now.position >= now.length || now.stopped || (attack.last[side] >= 0 && now.position < attack.last[side])
                   ? 2
               : now.position >= now.length / 2 ? 1
                                                : 0;
    attack.last[side] = now.position;
    return progress;
}

/* The blow struck by side `side` lands. */
static void attack_landed(int side)
{
    if (attack.stage == STAGE_FIELD) {
        attack.due[!side] = 1; /* the struck one's number */
    }
    switch (attack.outcome) {
    case CASE_DESTROYED:
        attack.want[1] = ROW_HIT;
        attack_struck();
        break;
    case CASE_BLOCKED:
        attack.want[1] = ROW_GUARD;
        attack_struck();
        break;
    case CASE_TIE:
        attack.want[0] = attack.want[1] = ROW_HIT;
        attack_struck();
        break;
    case CASE_COUNTER:
        if (side == 0) {
            attack.want[1] = ROW_WITHSTAND;
        } else {
            attack.want[0] = ROW_HIT;
            attack_struck();
        }
        break;
    default: /* direct */
        attack_struck();
        break;
    }
    say("attack: side %d's blow lands (case %d) after %d frames\n", side, attack.outcome, attack.frames);
}

/* The defender strikes back: as soon as it has withstood the blow, where the
 * arena waits for the attacker's whole row to end first. */
static void attack_counter(void)
{
    attack.phase = ATTACK_COUNTER;
    attack.landed = 0;
    attack.want[1] = ROW_ATTACK;
}

/* The fighters' own sounds (fight_sounds.c), with `sounds`: their records
 * are read again for the bank and the samples the quiet load leaves out,
 * for the rows a fight plays, its attack and the reactions. */
static void sounds_begin(Monster *const fighters[DUEL_SIDE_COUNT])
{
    int side;
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        const Monster *monster = fighters[side];
        unsigned rows = 1u << ROW_WITHSTAND | 1u << ROW_HIT | 1u << ROW_GUARD;
        if (monster) {
            rows |= 1u << attack_row(monster);
        }
        FightSounds_Load(side, self, monster && tunable("sounds", 1) ? monster->model : 0, rows);
    }
}

/* Once the big cards are up at step 7 with the attacker drawn. */
static void attack_begin(Monster *const monsters[DUEL_SIDE_COUNT])
{
    if (attack.phase != ATTACK_IDLE || !attack_on() || (gDuel_bSceneSubStep & 0xF) != BATTLE_STEP_EXCHANGE ||
        !monsters[0] || (gDisplayObject_apWorkSlots.slots[1] && !monsters[1])) {
        return;
    }
    if (!ModelService_RowFrames(self, monsters[0]->model, MODEL_ROW_ATTACK)) {
        return; /* no attack row: the battle goes on as ever */
    }
    memset(&attack, 0, sizeof(attack));
    attack.stage = STAGE_CARDS;
    attack.phase = ATTACK_FIRST;
    attack.outcome = attack_outcome();
    attack.holding = 1;
    attack.want[0] = ROW_ATTACK;
    sounds_begin(monsters);
    say("attack: case %d\n", attack.outcome);
}

/* One side's turn in the pass, before it is drawn. */
static void attack_side(int side, const Monster *monster, int yaw)
{
    int progress, striking;
    ModelAnimation now;
    if (attack.phase == ATTACK_IDLE) {
        return;
    }
    if (!attack.measured[side]) {
        body_mean(monster, yaw, attack.rest[side]);
        attack.measured[side] = 1;
    }
    if (attack.want[side]) {
        attack_play(side, monster, attack.want[side]);
        attack.want[side] = 0;
    }
    progress = attack_progress(side, monster);
    striking = ((attack.phase == ATTACK_FIRST && side == 0) || (attack.phase == ATTACK_COUNTER && side == 1)) &&
               attack.row[side] == attack_row(monster);
    if (striking) {
        /* With the attacker's module playing, its first blow lands when the
         * module says so, or at the end of the row if it never does. */
        int due = progress >= 1;
        if (side == 0 && attack.phase == ATTACK_FIRST && attack.stage == STAGE_FIELD && attack.effect) {
            ModelEffect effect;
            ModelService_EffectState(self, attack.effect, &effect);
            due = effect.hit || progress == 2;
        }
        if (due && !attack.landed) {
            attack.landed = 1;
            attack_landed(side);
        }
        if (progress == 2) {
            if (attack.phase == ATTACK_FIRST && attack.outcome == CASE_COUNTER) {
                attack_counter(); /* it had no row to withstand the blow with */
            } else {
                attack.phase = ATTACK_OVER;
            }
            if (!attack.want[side]) {
                attack.want[side] = ROW_IDLE;
            }
        }
    } else if (progress == 2 && attack.row[side] == ROW_HIT) {
        /* A monster that was hit is destroyed: it holds its last frame until
         * its card burns and it goes. */
        ModelService_Seek(self, monster->model, ROW_HIT, ModelService_RowFrames(self, monster->model, ROW_HIT) - 1);
        ModelService_Speed(self, monster->model, 0);
        attack.still[side] = 1;
    } else if (progress == 2 && side == 1 && attack.phase == ATTACK_FIRST && attack.outcome == CASE_COUNTER) {
        attack_counter();
    } else if (progress == 2 && !attack.want[side]) {
        attack.want[side] = ROW_IDLE;
    }
    ModelService_Animation(self, monster->model, &now);
    FightSounds_Update(side, &now, attack.row[side] && now.row == attack.row[side]);
}

/* What to add to a side's placement so that only `attack_drift` percent of
 * its body's shift from the animation shows, and no more than half a card's
 * width of it: the arena's rows carry a monster across a wide floor, and a
 * small monster stands on its card several times enlarged, so a reaction
 * threw it off the screen. The attacker still lunges towards the other card
 * and the one hit still recoils, both near their own. */
static void attack_drift(int side, const Monster *monster, int yaw, int scale, int keep, int limit, int drift[3])
{
    int now[3], axis;
    drift[0] = drift[1] = drift[2] = 0;
    if (attack.phase == ATTACK_IDLE || !attack.measured[side]) {
        return;
    }
    keep = keep < 0 ? 0 : keep > 100 ? 100 : keep;
    body_mean(monster, yaw, now);
    for (axis = 0; axis < 3; axis++) {
        int full = (now[axis] - attack.rest[side][axis]) * scale / MODEL_FIXED_ONE;
        int kept = full * keep / 100;
        kept = kept < -limit ? -limit : kept > limit ? limit : kept;
        drift[axis] = kept - full;
    }
}

/* The duel camera back where the field fight found it. */
static void fight_restore(void)
{
    if (fight_moved) {
        gViewState_Current.distance = fight_view.distance;
        gViewState_Current.angle = fight_view.angle;
        gViewState_Current.view.vrx = fight_view.view.vrx;
        gViewState_Current.view.vry = fight_view.view.vry;
        gViewState_Current.view.vrz = fight_view.view.vrz;
        ViewState_ApplyOrbit();
        fight_moved = 0;
    }
}

/* When the presentation is over, or the big cards take over from the field:
 * the fighters' entries go, and the next fight starts afresh. */
static void attack_finish(void)
{
    int i;
    ModelService_EffectEnd(self);
    fight_restore();
    FightSounds_Release();
    for (i = 0; i < CACHE; i++) {
        if (cache[i].tag) {
            forget(&cache[i]);
        }
    }
    memset(&attack, 0, sizeof(attack));
}

/* DuelScene_UpdateBattle, held while a fight is on: at step 7 while a blow is
 * on its way to a big card, or at step 2, before the big cards are made, while
 * the two fight on the field. Each held call counts towards the limit, so the
 * battle goes on whatever the drawing does. */
static void *original_battle;

static int battle_held(void)
{
    if (!attack.holding || attack.held >= ATTACK_HOLD_LIMIT || tunable("style", 0)) {
        return 0;
    }
    if (attack.stage == STAGE_FIELD) {
        return gDuel_bSceneSubStep == BATTLE_STEP_PRESENT && fight_on();
    }
    return (gDuel_bSceneSubStep & 0xF) == BATTLE_STEP_EXCHANGE && attack_on() && tunable("battle", 0);
}

/* On the field alone, at the call step 2 would make the big cards in: the
 * battle ends here. Step 3 runs as the game's own, its fade-out marked begun
 * so the field stays up: it takes the life points and counts the ranks. Then
 * what step 11 does first: each card not destroyed goes back on its zone, as
 * it was, the attacker used for the turn; the two lifted cards are let go;
 * the two panels slide back in. A destroyed card's record stays empty, as it
 * does once its card has burnt. A card back on its zone stands its monster
 * at once (the summon is marked done), where the fighter stood. */
#define BATTLE_STEP_RESOLVE 3     /* the exchange is worked out and the life points taken */
#define BATTLE_STEP_STARTED 0x80  /* a step's first call has been */
#define DUEL_SCENE_AFTER_BATTLE 5 /* where step 11 leaves the scene */
#define PANEL_LEFT 0xC            /* where step 11 slides the panels back to */
#define PANEL_RIGHT 0x118

static void fight_panel(DisplayObject *panel, int x)
{
    panel->position.target.x = (s16)x;
    panel->field_2C.slide.frames = 0x10;
    panel->update_state = 1;
    panel->update = (DisplayObjectCallback)DisplayObject_UpdateCosineSlideWithRollReset;
    panel->position.target.y = panel->xy.h.y;
}

static void fight_conclude(void)
{
    int side;

    attack.conclude = 0;
    gDuel_bSceneSubStep = BATTLE_STEP_RESOLVE | BATTLE_STEP_STARTED;
    ((void (*)(void))original_battle)();
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        DisplayObject *card = gDisplayObject_apWorkSlots.slots[side];
        DuelCardRecord *record;
        int index;
        if (!card || gDuel_abBattleOutcome[side] < 0) {
            continue;
        }
        index = card->kind_index.card_record_index;
        Duel_SetupFieldCardFromDeck(index, card->kind_arg.deck_index);
        record = &gDuel_aCardRecords[index];
        record->status.f.flags |= (gDuel_awSavedRecordFlags[side] & (DUEL_CARD_FLAG_DEFENSE_POSITION | DUEL_CARD_FLAG_USE_GUARDIAN_STAR_2)) |
                         (side ? 0 : DUEL_CARD_FLAG_USED_THIS_TURN);
        record->stat_modifier = (s16)gDuel_awSavedStatModifiers[side];
        record->defense_modifier = gDuel_awSavedDefenseModifier[side];
        Duel_ApplyCardObjectFlags((DisplayObject *)record->object);
        if ((index >= SIDE_ZONE(0, 0) && index < SIDE_ZONE(0, MONSTER_ZONES)) ||
            (index >= SIDE_ZONE(1, 0) && index < SIDE_ZONE(1, MONSTER_ZONES))) {
            Summon *summon = &summons[(index >= SIDE_ZONE(1, 0)) * MONSTER_ZONES +
                                      index - SIDE_ZONE(index >= SIDE_ZONE(1, 0), 0)];
            summon->card = record->card_id;
            summon->landed = 1;
            summon->y = record->object ? (s16)((DisplayObject *)record->object)->xy.h.y : 0;
            summon->elapsed = 0xFFFFu;
        }
    }
    DisplayObject_ReleaseIfPresent(gDisplayObject_apWorkSlots.slots[0]);
    DisplayObject_ReleaseIfPresent(gDisplayObject_apWorkSlots.slots[1]);
    fight_panel(gDuel_pTerrainIcon, PANEL_LEFT);
    fight_panel(gDuel_pLifePointsPanel, PANEL_RIGHT);
    gDuel_wSceneStateFlags = DUEL_SCENE_AFTER_BATTLE;
    say("fight: the battle ends on the field (exchange %d, %d; life %d, %d)\n", gDuel_abBattleOutcome[0], gDuel_abBattleOutcome[1],
        gDuel_aSideStates[0].life_points.unsigned_value, gDuel_aSideStates[1].life_points.unsigned_value);
}

static void update_battle(void)
{
    if (battle_held()) {
        attack.held++;
        return;
    }
    if (attack.stage == STAGE_FIELD && attack.holding) {
        fight_restore(); /* let go early: the limit, or the setting changed */
        attack.holding = 0;
    }
    if (attack.stage == STAGE_FIELD && attack.conclude && original_battle && fight_alone() &&
        gDuel_bSceneSubStep == BATTLE_STEP_PRESENT &&
        (gDuel_wSceneStateFlags & DUEL_SCENE_PHASE_MASK) == DUEL_SCENE_BATTLE) {
        /* Step 3 waits for any screen fade to end; so does this, or it would
         * take no life points. */
        if (!(gFade_State.flags & 0x80)) {   /* the screen fade: bit 7 while one runs */
            fight_conclude();
            return;
        }
        if (++attack.held < ATTACK_HOLD_LIMIT) {
            return;
        }
        attack.conclude = 0; /* the big cards after all */
    }
    if (original_battle) {
        ((void (*)(void))original_battle)();
    }
}

/* The pass for the battle presentation; 0 when it is not up. */
static int draw_battle(void)
{
    DisplayObject *cards[DUEL_SIDE_COUNT];
    Monster *monsters[DUEL_SIDE_COUNT];
    static int outro = -1; /* frames into the last step */
    int side, count = 0, fade = 0;

    /* The battle's last step fades the cards out, each from its colour, by 8
     * a frame (DuelScene_UpdateBattle, case 11). Before that the monsters
     * fade out over BATTLE_OUTRO frames and the cards light up again: the
     * pass sets the colour the step will take 8 off next frame, which holds
     * the cards up that long, then lets the step fade them from full. */
    if ((gDuel_bSceneSubStep & 0xF) != BATTLE_STEP_END || !tunable("battle", 0)) {
        outro = -1;
    } else if (++outro >= BATTLE_OUTRO) {
        attack_finish();
        return 0;
    } else {
        int from = (int)(dim_colour() & 0xFF), level;
        dimmed[0] = dimmed[1] = NULL; /* the colour is the outro's now */
        level = from + (0x80 - from) * (outro + 1) / BATTLE_OUTRO;
        fade = 255 * (outro + 1) / BATTLE_OUTRO;
        for (side = 0; side < DUEL_SIDE_COUNT; side++) {
            DisplayObject *card = battle_card(side);
            if (card) {
                card->rgb.word = (card->rgb.word & ~0xFFFFFFu) | (u32)(level + 8) * 0x010101u;
            }
        }
    }

    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        cards[side] = tunable("battle", 0) ? battle_card(side) : NULL;
        monsters[side] = NULL;
        if (!cards[side]) {
            undim(side);
        } else {
            count++;
        }
    }
    if (!count) {
        if (attack.stage != STAGE_FIELD) {
            attack_finish();
        }
        return 0;
    }
    /* The big cards take over from the fight on the field. */
    if (attack.stage == STAGE_FIELD) {
        attack_finish();
    }
    frame++;
    view = MODEL_VIEW_SCREEN;
    if (!ModelService_Begin(self, view, 1)) {
        return 1;
    }
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        if (cards[side] && battle_lost(side)) {
            dim(side, cards[side]);
        } else if (cards[side] && (monsters[side] = battle_monster(side)) != NULL) {
            if (outro < 0) {
                dim(side, cards[side]);
            }
        } else if (outro < 0) {
            undim(side);
        }
    }
    attack_begin(monsters);
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        Monster *monster = monsters[side];
        ModelPose pose;
        /* The attacker is on the left and turns right; the defender turns left. */
        int yaw = side == 0 ? MODEL_ANGLE_FULL_TURN - BATTLE_TURN : BATTLE_TURN, wx, wy, at, drift[3];
        GsOT *table;
        if (!monster) {
            continue;
        }
        table = gGraphics_apOrderingTables[cards[side]->ot_index];
        battle_pose(monster, yaw);
        screen_to_world(cards[side]->xy.h.x + BATTLE_CARD_WIDTH / 2 - monster->battle_ox +
                            (side == 0 ? -BATTLE_BACK : BATTLE_BACK),
                        cards[side]->xy.h.y + BATTLE_CARD_FEET - monster->battle_oy, &wx, &wy);
        attack_side(side, monster, yaw);
        attack_drift(side, monster, yaw, monster->battle_scale, tunable("attack_drift", ATTACK_DRIFT),
                     BATTLE_CARD_WIDTH / 2 * BATTLE_DISTANCE / BATTLE_PROJECTION, drift);
        pose = pose_at(MODEL_VIEW_SCREEN, wx - monster->battle_x + drift[0], wy - monster->battle_y + drift[1],
                       -monster->battle_z + drift[2], yaw, monster->battle_scale);
        at = cards[side]->ot_depth - (int)table->offset - BATTLE_DEPTH_STEPS;
        pose.fade = fade;
        pose.table = cards[side]->ot_index;
        pose.depth = at < 0 ? 0 : at;
        ModelService_Draw(self, monster->model, &pose, NULL);
        monster->used = frame;
    }
    if (attack.phase != ATTACK_IDLE) {
        attack.frames++;
    }
    ModelService_End(self);
    return 1;
}

static void applied(int on)
{
    if (!on) {
        undim(0);
        undim(1);
        memset(summons, 0, sizeof(summons));
        attack_finish();
        /* Its places go to other mods, and no state loaded meanwhile leaves
         * it a model it does not know of. */
        ModelService_FreeOwner(self);
        memset(cache, 0, sizeof(cache));
        FieldArt_Reset();
    }
}

/* The summon: a monster put face up grows out of its card, from SUMMON_FROM
 * of its size, fading in and rising to lift() over summon_frames frames,
 * eased out; meanwhile draw_card flashes its card for FLASH_FRAMES frames and
 * then leaves it out. The frames are those it is drawn in, so one put down
 * while the camera is away (choosing its zone) is summoned when the field
 * comes back. Off, or in the Card art style, nothing here runs. */
#define SUMMON_FROM (MODEL_FIXED_ONE / 5)
#define SUMMON_FRAMES 30
#define FLASH_FRAMES 8
#define SETTLE_FRAMES 3

static int summon_on(void)
{
    return tunable("summon", 0) && !tunable("style", 0);
}

static int summon_frames(void)
{
    int frames = tunable("summon_frames", SUMMON_FRAMES);
    return frames < 1 ? 1 : frames > 240 ? 240 : frames;
}

/* 1 - (1 - p)^2, all in MODEL_FIXED_ONE units: fast at first, settling. */
static int eased(int progress)
{
    int rest = MODEL_FIXED_ONE - progress;
    return MODEL_FIXED_ONE - rest * rest / MODEL_FIXED_ONE;
}

/* The attack on the field (`attack` 2 or 3, fight_on). The quick battle lifts
 * both field cards in its first call (their records lose
 * DUEL_CARD_FLAG_OCCUPIED, and each card's display object becomes
 * gDisplayObject_apWorkSlots[side], field_6A its record) and flies them up to the screen while
 * its own camera comes back from overhead to the view the duel is played
 * from. Step 1 ends there, and the next call makes the big cards: the battle
 * is held at that call while the two fight on the field. The cards in the air
 * are hidden, as step 2 hides them itself a little later; both monsters grow
 * on their zones, face to face, a face-down one shown as it is about to be;
 * the attacker crosses to just short of the defender, strikes as on the big
 * cards (attack_side), and goes home again unless it was destroyed. Once both
 * have done the battle goes on, and the two stay where they are until the
 * field fades out behind the big cards. The outcome is not stored until step
 * 3, but it is Duel_CompareBattleStrength's, which only reads (the CPU calls it for its
 * field scans). */
#define FIELD_TAG 3      /* the fighters' entries: side + FIELD_TAG */
#define FIGHT_APPEAR 12  /* frames the two take to grow on their zones */
#define FIGHT_CHARGE 20  /* frames the attacker takes to cross, and to go home */
#define FIGHT_DRIFT 35   /* field units of the body's shift at most: half a zone */
/* The arena stands both models on one point facing each other, each body
 * its own way from it (raw_z), and an attack row is made to reach across that
 * gap: the attacker strikes from as far from the defender as the two bodies
 * would be in the arena at its own scale (fight_reach percent of it), and
 * while it plays an attack row all of its body's shift shows, up to that
 * gap, so one that runs in reaches the other and one that stretches out does
 * not overshoot it. */
#define FIGHT_REACH 100
/* The duel's camera comes in on the two over FIGHT_CAMERA frames, to
 * FIGHT_ZOOM percent of its distance, aimed between the attacker, wherever it
 * is, and the defender, FIGHT_RISE field units over the mat, and swung
 * FIGHT_TURN percent of the way round to seeing the two side on; it goes back
 * the same way while the attacker goes home. Nothing of the game moves the
 * camera then: it only re-applies the orbit while one of its own camera
 * moves runs, and the last one ended with step 1. */
#define FIGHT_ZOOM 60
#define FIGHT_TURN 60
#define FIGHT_RISE 48
#define FIGHT_CAMERA 24
/* On the field alone the big cards never come up, so what they would show
 * shows on the field: the number step 8 puts on a card (step 9's for a direct
 * attack, there as the plain one rather than the burst), the game's own
 * effect with its sound, over the monster struck as the blow lands; and a
 * destroyed monster goes over FIGHT_VANISH frames, the summon run backwards,
 * with the sound of a card burning. */
#define FIGHT_VANISH 16
#define EFFECT_DAMAGE 2           /* the duel effect step 8 shows a number with */
#define DIRECT_X 0xA0             /* a direct attack's number: the screen's middle, */
#define DIRECT_Y 0x78             /* no lower than its middle */
#define NUMBER_HALF 16            /* each of the effect's characters is 32 pixels square */
#define NUMBER_ABOVE 8            /* pixels between a number and the head under it */
#define SCREEN_WIDTH 320
#define SOUND_DAMAGE 0x10         /* + the number's size; the attacker's 0xD + it */
#define SOUND_DAMAGE_ATTACKER 0xD
#define SOUND_DESTROY 0x1B

static int fight_outcome(void)
{
    int forced = tunable("attack_test", 0), result;
    if (!gDisplayObject_apWorkSlots.slots[1]) {
        return CASE_DIRECT;
    }
    if (forced >= CASE_DESTROYED && forced <= CASE_TIE) {
        return forced;
    }
    /* As step 3 reads it into gDuel_abBattleOutcome. */
    result = Duel_CompareBattleStrength(gDisplayObject_apWorkSlots.slots[0], gDisplayObject_apWorkSlots.slots[1]);
    if (result > 0) {
        return CASE_DESTROYED;
    }
    if (result == 0) {
        return CASE_BLOCKED;
    }
    if (result == -1) {
        return CASE_TIE;
    }
    return (gDuel_awSavedRecordFlags[1] & DUEL_CARD_FLAG_DEFENSE_POSITION) ? CASE_BLOCKED : CASE_COUNTER;
}

/* What step 3 will store, gDuel_abBattleOutcome (-1 destroyed, 1 struck and stays, 0
 * untouched) and gDuel_awBattleDamage (the number on its card), from the same
 * Duel_CompareBattleStrength result. */
static void fight_tally(void)
{
    int defence = gDisplayObject_apWorkSlots.slots[1] && (gDuel_awSavedRecordFlags[1] & DUEL_CARD_FLAG_DEFENSE_POSITION);
    int result = Duel_CompareBattleStrength(gDisplayObject_apWorkSlots.slots[0], gDisplayObject_apWorkSlots.slots[1]);

    attack.wins[0] = attack.wins[1] = 0;
    attack.damage[0] = attack.damage[1] = 0;
    if (result >= 0) {
        attack.wins[1] = 1;
        if (result) {
            attack.wins[1] = -1;
            attack.damage[1] = defence ? 0 : result;
        }
    } else {
        attack.wins[0] = attack.wins[1] = -1;
        if (result < -1) {
            attack.damage[0] = result;
            attack.wins[1] = 1;
            if (defence) {
                attack.wins[0] = 1;
            }
        }
    }
}

/* The yaw that faces a model along (dx, dz) on the mat: at 0 it faces the
 * player's edge, -z. The fight's angles use the game's own fixed-point
 * trigonometry (ratan2, rsin, rcos) rather than the C library's, whose last
 * bits differ between systems: a frame is the same on every one. */
static int yaw_towards(int dx, int dz)
{
    int yaw = (int)ratan2(-dx, -dz);
    return yaw < 0 ? yaw + MODEL_ANGLE_FULL_TURN : yaw;
}

/* The monster a fighter's card shows, in its stance, or NULL. */
static Monster *fighter(int side)
{
    int index = attack.record[side], id;
    const DuelCardRecord *card;
    if (index < 0) {
        return NULL;
    }
    if (tunable("battle_test", 0)) {
        return acquire(tunable("battle_test", 0) + side * tunable("battle_test_step", 1), 0, side + FIELD_TAG);
    }
    card = &gDuel_aCardRecords[index];
    id = card->card_id;
    if (id <= 0 || ((gDuel_adwCardStats[id - 1] >> 0x1A) & 0x1F) >= 0x14) {
        return NULL;
    }
    return acquire(Cards_ModelId(id), (card->status.f.flags & DUEL_CARD_FLAG_DEFENSE_POSITION) ? 1 : 0, side + FIELD_TAG);
}

/* The camera's swing towards seeing a fight along (dx, dz) side on. It looks
 * along (cos angle, sin angle) on the mat (ViewState_ApplyOrbit), so side on
 * is the line's own angle a quarter turn either way: the nearer of the two. */
static int fight_turn(int dx, int dz)
{
    int line = (int)ratan2(dz, dx), turn, share;
    turn = (line + MODEL_ANGLE_QUARTER_TURN - gViewState_Current.angle) & (MODEL_ANGLE_FULL_TURN - 1);
    /* Either side on is a half turn from the other: the nearer is within a
     * quarter turn of where the camera is. */
    turn = (turn + MODEL_ANGLE_QUARTER_TURN) % MODEL_ANGLE_HALF_TURN - MODEL_ANGLE_QUARTER_TURN;
    share = tunable("fight_turn", FIGHT_TURN);
    share = share < 0 ? 0 : share > 100 ? 100 : share;
    return turn * share / 100;
}

/* At fight_begin: the attacker's own effects (`effects`, on the field fight),
 * the arena's beams, flashes and particles, aimed at the defender or at the
 * zone across. The reactions they would start in the defender are dropped:
 * the fight plays the defender's own. */
#define EFFECT_LIMIT 900              /* the most frames the fight waits for them */

static void effect_begin(const Monster *attacker, const Monster *defender)
{
    if (tunable("effects", 1) && ModelService_Effect(self, attacker->model, defender ? defender->model : 0,
                                                     attack.home[1][0], attack.home[1][1])) {
        attack.effect = attacker->model;
    }
}

/* The fight waits for the attacker's effects: until they are over, they have
 * run EFFECT_LIMIT frames, or the attack row ended without them ever
 * starting. */
static int effect_busy(void)
{
    ModelEffect effect;
    return attack.effect && attack.stage == STAGE_FIELD && ModelService_EffectState(self, attack.effect, &effect) &&
           !effect.done && effect.frames < EFFECT_LIMIT && (effect.started || attack.phase != ATTACK_OVER);
}

/* At the call step 2 makes the big cards in, with the field up. */
static void fight_begin(void)
{
    Monster *attacker, *defender, *fighters[DUEL_SIDE_COUNT];
    int side, dx, dz, length, reach;

    if (attack.phase != ATTACK_IDLE || !fight_on() || gDuel_bAnimatedBattleRequested || gDuel_wSelectedTrapCardId || !gDisplayObject_apWorkSlots.slots[0] ||
        (gDuel_wSceneStateFlags & DUEL_SCENE_PHASE_MASK) != DUEL_SCENE_BATTLE ||
        gDuel_bSceneSubStep != BATTLE_STEP_PRESENT) {
        return;
    }
    memset(&attack, 0, sizeof(attack));
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        DisplayObject *card = gDisplayObject_apWorkSlots.slots[side];
        attack.record[side] = card ? card->kind_index.card_record_index : -1;
        if (card) {
            attack.home[side][0] = gDuel_aCardSlotGroundPositions[card->kind_index.card_record_index].x;
            attack.home[side][1] = gDuel_aCardSlotGroundPositions[card->kind_index.card_record_index].y;
        }
    }
    attacker = fighter(0);
    defender = attack.record[1] >= 0 ? fighter(1) : NULL;
    if (!attacker || !ModelService_RowFrames(self, attacker->model, MODEL_ROW_ATTACK) || (gDisplayObject_apWorkSlots.slots[1] && !defender)) {
        memset(&attack, 0, sizeof(attack));
        attack.stage = STAGE_FIELD; /* not this battle: the cards go on as ever */
        attack.phase = ATTACK_OVER;
        attack.record[0] = attack.record[1] = -1;
        return;
    }
    /* With no defender it goes for the zone straight across. */
    if (attack.record[1] < 0) {
        attack.home[1][0] = attack.home[0][0];
        attack.home[1][1] = -attack.home[0][1];
    }
    dx = attack.home[1][0] - attack.home[0][0];
    dz = attack.home[1][1] - attack.home[0][1];
    length = (int)isqrt((u64)((s64)dx * dx + (s64)dz * dz));
    reach = abs(attacker->raw_z) + abs(defender ? defender->raw_z : attacker->raw_z);
    reach = reach * attacker->scale / MODEL_FIXED_ONE * tunable("fight_reach", FIGHT_REACH) / 100;
    reach = reach < 0 ? 0 : reach > length ? length : reach;
    attack.gap = reach;
    attack.strike[0] = length ? attack.home[1][0] - dx * reach / length : attack.home[0][0];
    attack.strike[1] = length ? attack.home[1][1] - dz * reach / length : attack.home[0][1];
    attack.yaw[0] = yaw_towards(dx, dz);
    attack.yaw[1] = yaw_towards(-dx, -dz);
    attack.turn = fight_turn(dx, dz);
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        if (gDisplayObject_apWorkSlots.slots[side]) {
            gDisplayObject_apWorkSlots.slots[side]->flags &= ~DISPLAY_OBJECT_FLAG_RENDERABLE;
        }
    }
    fight_view = gViewState_Current;
    attack.stage = STAGE_FIELD;
    attack.phase = ATTACK_FIRST;
    attack.outcome = fight_outcome();
    fight_tally();
    effect_begin(attacker, defender);
    fighters[0] = attacker;
    fighters[1] = defender;
    sounds_begin(fighters);
    attack.holding = 1;
    say("fight: case %d, record %d against %d, from %d,%d to %d,%d, %d short\n", attack.outcome,
        attack.record[0], attack.record[1], attack.home[0][0], attack.home[0][1], attack.strike[0], attack.strike[1],
        attack.gap);
}

/* p^2 (3 - 2p), in MODEL_FIXED_ONE units: slow, fast, slow. */
static int smooth(int progress)
{
    return progress * progress / MODEL_FIXED_ONE * (3 * MODEL_FIXED_ONE - 2 * progress) / MODEL_FIXED_ONE;
}

/* Where the attacker is along its way, from its zone (0) to its strike
 * (MODEL_FIXED_ONE). */
static int fight_along(void)
{
    int t = attack.frames - FIGHT_APPEAR;
    if (attack.back) {
        return MODEL_FIXED_ONE - smooth(attack.back * MODEL_FIXED_ONE / FIGHT_CHARGE);
    }
    return t <= 0 ? 0 : t >= FIGHT_CHARGE ? MODEL_FIXED_ONE : smooth(t * MODEL_FIXED_ONE / FIGHT_CHARGE);
}

/* The camera for the next frame: the mat is drawn before this pass, so the
 * monsters this frame have to be seen as the mat was. */
static void fight_camera(void)
{
    int zoom = tunable("fight_zoom", FIGHT_ZOOM), share;
    int mid_x = (attack.at[0] + attack.home[1][0]) / 2, mid_z = (attack.at[1] + attack.home[1][1]) / 2;
    zoom = zoom < 20 ? 20 : zoom > 100 ? 100 : zoom;
    if (attack.closing) {
        share = MODEL_FIXED_ONE - smooth((attack.closing < FIGHT_CAMERA ? attack.closing : FIGHT_CAMERA) *
                                         MODEL_FIXED_ONE / FIGHT_CAMERA);
    } else {
        share = smooth((attack.frames < FIGHT_CAMERA ? attack.frames : FIGHT_CAMERA) * MODEL_FIXED_ONE /
                       FIGHT_CAMERA);
    }
    gViewState_Current.distance =
        (s16)(fight_view.distance - fight_view.distance * (100 - zoom) / 100 * share / MODEL_FIXED_ONE);
    gViewState_Current.angle = (s16)((fight_view.angle + attack.turn * share / MODEL_FIXED_ONE) & (MODEL_ANGLE_FULL_TURN - 1));
    gViewState_Current.view.vrx = fight_view.view.vrx + (mid_x - fight_view.view.vrx) * share / MODEL_FIXED_ONE;
    gViewState_Current.view.vry = fight_view.view.vry - FIGHT_RISE * share / MODEL_FIXED_ONE;
    gViewState_Current.view.vrz = fight_view.view.vrz + (mid_z - fight_view.view.vrz) * share / MODEL_FIXED_ONE;
    ViewState_ApplyOrbit();
    fight_moved = 1;
}

/* draw_monster, with the fight's rows and drift, turned to `facing`. The rows
 * and drift are measured at the yaw it fights at. On the field alone, where
 * its outline's top came out on the screen is kept, for its number. */
static void draw_fighter(int side, Monster *monster, int x, int z, int share, int fade, int lifted, int facing)
{
    ModelBounds bounds;
    ModelPose pose;
    int yaw = attack.yaw[side], scale = monster->scale * share / MODEL_FIXED_ONE, drift[3];
    int c = rcos(facing), s = rsin(facing);
    int body_x = monster->body_x * share / MODEL_FIXED_ONE;
    int body_y = monster->body_y * share / MODEL_FIXED_ONE;
    int body_z = monster->body_z * share / MODEL_FIXED_ONE;

    attack_side(side, monster, yaw);
    if (attack.row[side] && attack.row[side] == attack_row(monster)) {
        attack_drift(side, monster, yaw, scale, 100, attack.gap, drift);
    } else {
        attack_drift(side, monster, yaw, scale, tunable("attack_drift", ATTACK_DRIFT), FIGHT_DRIFT, drift);
    }
    /* The body offset was measured facing the player's edge; it turns with
     * the monster. */
    pose = pose_at(MODEL_VIEW_FIELD, x - (c * body_x + s * body_z) / MODEL_FIXED_ONE + drift[0],
                   -body_y - lifted + drift[1], z - (c * body_z - s * body_x) / MODEL_FIXED_ONE + drift[2], facing,
                   scale);
    pose.fade = fade;
    ModelService_Draw(self, monster->model, &pose, fight_alone() ? &bounds : NULL);
    if (fight_alone() && bounds.bottom > bounds.top) {
        attack.head[side][0] = (bounds.left + bounds.right) / 2;
        attack.head[side][1] = bounds.top;
        attack.headed[side] = 1;
    }
    monster->used = frame;
}

/* Where a fighter's body is on the screen, through the frame's own
 * world-screen matrix (the camera the mat was drawn with). */
static void fight_screen(int side, int *sx, int *sy)
{
    *sx = *sy = 0;
    ModelService_Project(self, MODEL_VIEW_FIELD, side ? attack.home[1][0] : attack.at[0], -lift(),
                         side ? attack.home[1][1] : attack.at[1], sx, sy, NULL);
}

/* Where a number goes: over the head of the monster it is for, all of it on
 * the screen. The effect adds its color to what is under it, so over the
 * monster, a pale one above all, it all but went; the dark behind the fight
 * shows it whole. A direct attack's is over the middle of the screen, above
 * the attacker. */
static void fight_place(int side, int value, int *x, int *y)
{
    int owner = side == 1 && attack.record[1] < 0 ? 0 : side, glyphs = 2, rest, half;
    for (rest = abs(value); rest >= 10; rest /= 10) {
        glyphs++; /* the sign and each digit */
    }
    half = glyphs * NUMBER_HALF;
    if (attack.headed[owner]) {
        *x = attack.head[owner][0];
        *y = attack.head[owner][1] - NUMBER_ABOVE - NUMBER_HALF;
    } else {
        fight_screen(owner, x, y);
    }
    if (owner != side) {
        *x = DIRECT_X;
        *y = *y > DIRECT_Y ? DIRECT_Y : *y;
    }
    *x = *x < half ? half : *x > SCREEN_WIDTH - half ? SCREEN_WIDTH - half : *x;
    *y = *y < NUMBER_HALF ? NUMBER_HALF : *y;
}

/* The numbers whose blows have landed, as step 8 shows them on the cards: a
 * side step 3 leaves untouched shows none, one struck for nothing the flash
 * alone (the effect's own way with 0). */
static void fight_numbers(void)
{
    int side;
    if (!fight_alone()) {
        return;
    }
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        DuelEffectRequest *request;
        int size, x, y;
        if (!attack.due[side] || attack.shown[side]) {
            continue;
        }
        attack.shown[side] = 1;
        if (!attack.wins[side] ||
            !(request = (DuelEffectRequest *)DuelEffect_AllocateRequest(EFFECT_DAMAGE))) {
            continue;
        }
        size = abs(attack.damage[side]) / 1000;
        size = size > 2 ? 2 : size;
        fight_place(side, attack.damage[side], &x, &y);
        request->x = (s16)x;
        request->y = (s16)y;
        request->number = DamageNumber_Pack(attack.damage[side], &request->number_magnitude);
        request->phase = (s16)size;
        attack.number[side] = request;
        SD_SEPlayFull((side ? SOUND_DAMAGE : SOUND_DAMAGE_ATTACKER) + size);
        say("fight: side %d's number %d at %d,%d\n", side, attack.damage[side], x, y);
    }
}

/* A monster that was hit is still falling or going. */
static int fight_going(void)
{
    int side;
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        if (attack.row[side] == ROW_HIT && (!attack.still[side] || attack.gone[side] < FIGHT_VANISH)) {
            return 1;
        }
    }
    return 0;
}

/* On the field alone: every number has been shown and is over, and every
 * destroyed monster has gone. */
static int fight_settled(void)
{
    int side;
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        if (attack.number[side] && (attack.number[side]->flags & DUEL_EFFECT_REQUEST_FLAG_ACTIVE)) {
            return 0;
        }
        attack.number[side] = NULL;
        if ((attack.due[side] && !attack.shown[side]) || (attack.still[side] && attack.gone[side] < FIGHT_VANISH)) {
            return 0;
        }
    }
    return 1;
}

/* The way a fighter faces. On the field alone, while the camera goes back,
 * it turns to the way its zone faces (draw_frame), where it will stand once
 * the battle is over. */
static int fight_facing(int side)
{
    int yaw = attack.yaw[side], stand, turn, share;
    if (!fight_alone() || !attack.closing) {
        return yaw;
    }
    stand = attack.record[side] < SIDE_ZONE(1, 0) ? MODEL_ANGLE_HALF_TURN : 0;
    turn = ((stand - yaw + MODEL_ANGLE_HALF_TURN) & (MODEL_ANGLE_FULL_TURN - 1)) - MODEL_ANGLE_HALF_TURN;
    share = smooth((attack.closing < FIGHT_CAMERA ? attack.closing : FIGHT_CAMERA) * MODEL_FIXED_ONE / FIGHT_CAMERA);
    return (yaw + turn * share / MODEL_FIXED_ONE) & (MODEL_ANGLE_FULL_TURN - 1);
}

/* The fight's frame, in draw_frame's pass for the field; how many it drew. */
static int draw_fighters(void)
{
    Monster *monsters[DUEL_SIDE_COUNT];
    int side, count = 0, along, share = MODEL_FIXED_ONE, fade = 0, lifted = lift(), alone = fight_alone();

    if (attack.stage != STAGE_FIELD || attack.phase == ATTACK_IDLE) {
        return 0;
    }
    if (attack.frames < FIGHT_APPEAR) {
        int progress = attack.frames * MODEL_FIXED_ONE / FIGHT_APPEAR, grown = eased(progress);
        share = SUMMON_FROM + (MODEL_FIXED_ONE - SUMMON_FROM) * grown / MODEL_FIXED_ONE;
        fade = 255 - 255 * progress / MODEL_FIXED_ONE;
        lifted = lifted * grown / MODEL_FIXED_ONE;
    }
    if (attack.frames == FIGHT_APPEAR + FIGHT_CHARGE && attack.phase == ATTACK_FIRST) {
        attack.want[0] = ROW_ATTACK; /* arrived */
    }
    along = fight_along();
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        monsters[side] = attack.record[side] >= 0 ? fighter(side) : NULL;
    }
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        int x = attack.home[side][0], z = attack.home[side][1], its_share = share, its_fade = fade;
        if (!monsters[side]) {
            continue;
        }
        if (side == 0) {
            x += (attack.strike[0] - x) * along / MODEL_FIXED_ONE;
            z += (attack.strike[1] - z) * along / MODEL_FIXED_ONE;
            attack.at[0] = x;
            attack.at[1] = z;
        }
        if (alone && attack.still[side]) {
            int progress;
            if (attack.gone[side] >= FIGHT_VANISH) {
                continue; /* gone */
            }
            if (!attack.gone[side]) {
                SD_SEPlayFull(SOUND_DESTROY);
            }
            progress = attack.gone[side]++ * MODEL_FIXED_ONE / FIGHT_VANISH;
            its_share = MODEL_FIXED_ONE - (MODEL_FIXED_ONE - SUMMON_FROM) * eased(progress) / MODEL_FIXED_ONE;
            its_fade = 255 * progress / MODEL_FIXED_ONE;
        }
        draw_fighter(side, monsters[side], x, z, its_share, its_fade, lifted, fight_facing(side));
        count++;
    }
    fight_numbers();
    attack.frames++;
    if (!attack.holding) {
        return count;
    }
    /* Once the blows are over and its row has ended the attacker goes home,
     * unless it was destroyed, and the camera goes back; the battle goes on
     * when both have done. */
    if (attack.phase == ATTACK_OVER) {
        int fell = attack.outcome == CASE_COUNTER || attack.outcome == CASE_TIE;
        int home = fell || attack.back >= FIGHT_CHARGE;
        /* On the field alone the camera stays in, and the attacker where it
         * struck, until the destroyed have gone. */
        int waiting = (alone && fight_going()) || effect_busy();
        if (!home && !attack.row[0] && !waiting) {
            attack.back++;
        }
        if (attack.closing < FIGHT_CAMERA && (fell || !attack.row[0]) && !waiting) {
            attack.closing++;
        }
        if (home && attack.closing >= FIGHT_CAMERA && (!attack.row[0] || attack.still[0]) &&
            (!attack.row[1] || attack.still[1]) && (!alone || fight_settled()) && !effect_busy()) {
            fight_restore();
            attack.holding = 0;
            attack.conclude = alone;
            say("fight: over after %d frames\n", attack.frames);
            return count;
        }
    }
    fight_camera();
    return count;
}

static void draw_frame(void)
{
    Standing standing[DUEL_SIDE_COUNT * MONSTER_ZONES];
    int count = 0, i, side, zone, summoning, frames, field, overhead, board_share = MODEL_FIXED_ONE;
    int height = MODEL_FIXED_ONE;

    if (attack.stage == STAGE_FIELD &&
        (gDuel_wSceneStateFlags & DUEL_SCENE_PHASE_MASK) != DUEL_SCENE_BATTLE) {
        attack_finish(); /* the battle is over */
    }
    /* Card art has no battle-presentation equivalent (draw_battle, the
     * models standing on the attack cards): style gates it out here,
     * before it can run at all, the same way every other 3D-only setting
     * (scale, battle, battle_pixels, battle_dim) only ever gets read from
     * inside 3D-only code below -- none of it should have any effect while
     * Card art is showing, the same standard Card art's own settings are
     * held to the other way round. */
    if (tunable("style", 0)) {
        FieldArt_DrawFrame();
        return;
    }
    if (draw_battle()) {
        return;
    }
    field = duel_field_up();
    overhead = !field && tunable("board", 0) && gMain_apFrameServiceCallbacks[3] == Duel_DrawFieldCards &&
               gModel_aSlots[2].is_active != 0;
    if (!field && !overhead) {
        return;
    }
    frame++;
    if (overhead) {
        int from = tunable("pitch", FIELD_PITCH), pitch = gViewState_Current.orbit_angle;
        int size = tunable("board_size", BOARD_SIZE), toward;
        size = size < 10 ? 10 : size > 100 ? 100 : size;
        toward = pitch <= from ? 0 : pitch >= TILT_PITCH ? MODEL_FIXED_ONE
                                                         : (pitch - from) * MODEL_FIXED_ONE / (TILT_PITCH - from);
        board_share = MODEL_FIXED_ONE - (MODEL_FIXED_ONE - size * MODEL_FIXED_ONE / 100) * toward / MODEL_FIXED_ONE;
        height = MODEL_FIXED_ONE - (MODEL_FIXED_ONE - BOARD_HEIGHT) * toward / MODEL_FIXED_ONE;
    }
    /* The pass never used to draw on the overhead field: the geometry
     * registers are left there as found. */
    view = MODEL_VIEW_FIELD;
    if (!ModelService_Begin(self, view, overhead)) {
        return;
    }

    summoning = summon_on();
    frames = summon_frames();
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        for (zone = 0; zone < MONSTER_ZONES; zone++) {
            int index = SIDE_ZONE(side, zone);
            DuelCardRecord *card = &gDuel_aCardRecords[index];
            Summon *summon = &summons[side * MONSTER_ZONES + zone];
            Monster *monster;
            int id = card->card_id;

            /* A field full of monsters, for measuring: every zone stands a
             * different one, which exercises the cache, the arenas and the
             * texture banks at once. */
            if (tunable("test", 0)) {
                id = tunable("test", 0) + zone * 2 + side;
            } else if (!(card->status.f.flags & DUEL_CARD_FLAG_OCCUPIED) ||
                (card->status.f.flags & DUEL_CARD_FLAG_FACE_DOWN) || id <= 0 ||
                ((gDuel_adwCardStats[id - 1] >> 0x1A) & 0x1F) >= 0x14) {
                summon->card = 0;
                continue; /* empty, face down, or a magic or trap card */
            }
            if (summon->card != card->card_id) {
                summon->card = card->card_id; /* put down, turned up or replaced */
                summon->landed = 0;
                summon->settled = 0;
                summon->y = card->object ? (s16)((DisplayObject *)card->object)->xy.h.y : 0;
                summon->elapsed = 0;
            }
            if (overhead && (card->status.f.flags & DUEL_CARD_FLAG_SPRITE) &&
                card->screen_y + BOARD_CARD_FEET > BOARD_PANEL_TOP) {
                continue; /* its card has gone under the panel */
            }
            /* A card a card mod added stands as the model it names, else
             * as the retail card it is a copy of. */
            if (!tunable("test", 0)) {
                id = Cards_ModelId(id);
            }
            /* The record carries a stance of its own for a monster in
             * defence, which is the one the battle presentation would use. */
            monster = acquire(id, (card->status.f.flags & DUEL_CARD_FLAG_DEFENSE_POSITION) ? 1 : 0, 0);
            if (!monster) {
                continue;
            }
            /* Loaded while its card comes down, so landing costs nothing;
             * summoned once it has landed. */
            if (summoning && !summon->landed) {
                DisplayObject *object = card->object;
                int y = object ? (s16)object->xy.h.y : 0;
                summon->settled = y == summon->y ? summon->settled + 1 : 0;
                summon->y = y;
                if (object && summon->settled < SETTLE_FRAMES) {
                    continue;
                }
                summon->landed = 1;
                say("zone %d: card %d landed at height %d, summoned\n", side * MONSTER_ZONES + zone, summon->card, y);
            }
            standing[count].monster = monster;
            standing[count].x = gDuel_aCardSlotGroundPositions[index].x;
            standing[count].z = gDuel_aCardSlotGroundPositions[index].y;
            /* A duel model faces the player's edge of the mat at yaw 0 --
             * that is slot 0 of the battle presentation, which stands
             * up-field looking back -- so the player's own monsters turn
             * round to face the opponent. The facing is fixed to the side
             * that owns the zone, not to whose turn it is: the turn switch
             * swings the camera a half turn round the mat over 48 frames
             * and flips gDuel_bActiveSide a third of the way through, and choosing
             * by that snapped every monster round mid-swing and left the
             * player's showing their backs for the opponent's turn. */
            standing[count].yaw = side == DUEL_SIDE_PLAYER ? MODEL_ANGLE_HALF_TURN : 0;
            standing[count].summon = side * MONSTER_ZONES + zone;
            standing[count].at = -1;
            if (overhead && (card->status.f.flags & DUEL_CARD_FLAG_SPRITE) && card->object) {
                int at = (int)((DisplayObject *)card->object)->ot_depth - (int)(gGraphics_apOrderingTables[2])->offset -
                         BOARD_DEPTH_STEPS;
                standing[count].at = at < 0 ? 0 : at;
            }
            count++;
        }
    }

    for (i = 0; i < count; i++) {
        Summon *summon = &summons[standing[i].summon];
        int share = MODEL_FIXED_ONE, fade = 0, lifted = lift();
        if (summoning && summon->elapsed < (unsigned)frames) {
            int progress = (int)(summon->elapsed * MODEL_FIXED_ONE / (unsigned)frames);
            int grown = eased(progress);
            share = SUMMON_FROM + (MODEL_FIXED_ONE - SUMMON_FROM) * grown / MODEL_FIXED_ONE;
            fade = 255 - 255 * progress / MODEL_FIXED_ONE;
            lifted = lifted * grown / MODEL_FIXED_ONE;
        }
        share = share * board_share / MODEL_FIXED_ONE;
        lifted = lifted * board_share / MODEL_FIXED_ONE;
        draw_monster(standing[i].monster, standing[i].x, standing[i].z, standing[i].yaw, share, fade, lifted,
                     standing[i].at, height);
        if (summon->elapsed < 0xFFFFu) {
            summon->elapsed++;
        }
    }
    if (field) {
        fight_begin();
        draw_fighters();
    }

    ModelService_End(self);
}

/* The card under a summoned monster. Duel_DrawFieldCards draws each field
 * card through Duel_RenderFieldCard3D, which takes its color from the card's display
 * object: for FLASH_FRAMES frames after the card has landed that color rises
 * to full, then the card is not drawn at all while the monster stands on it.
 * This runs in the game's frame, before draw_frame (GsDrawOt), so it reads
 * what the last frame left in summons[]. A card drawn the other way (flag
 * 0x400, Duel_DrawProjectedFieldCardFrame: the field seen from overhead, where no monster is
 * drawn) stays as it is. */
static void *original_card;

static int summon_zone(const void *record)
{
    u32 at = (u32)(uintptr_t)record;
    int side, zone;
    for (side = 0; side < DUEL_SIDE_COUNT; side++) {
        for (zone = 0; zone < MONSTER_ZONES; zone++) {
            if (at == (u32)(uintptr_t)&gDuel_aCardRecords[SIDE_ZONE(side, zone)]) {
                return side * MONSTER_ZONES + zone;
            }
        }
    }
    return -1;
}

static void draw_card(void *record, POLY_GT4 *prim, POLY_FT4 *sprite, s32 *color)
{
    void (*original)(void *, POLY_GT4 *, POLY_FT4 *, s32 *) =
        (void (*)(void *, POLY_GT4 *, POLY_FT4 *, s32 *))original_card;
    DuelCardRecord *card = record;
    int zone = summon_zone(record);
    const Summon *summon = zone >= 0 ? &summons[zone] : NULL;

    if (summon && summon->landed && summon->card && summon->card == card->card_id &&
        (card->status.f.flags & (DUEL_CARD_FLAG_OCCUPIED | DUEL_CARD_FLAG_FACE_DOWN)) == DUEL_CARD_FLAG_OCCUPIED &&
        summon_on() && duel_field_up()) {
        DisplayObject *object = card->object;
        if (summon->elapsed >= FLASH_FRAMES) {
            return;
        }
        if (object) {
            u32 kept = object->rgb.word;
            u32 level = 0x80u + 0x7Fu * (summon->elapsed + 1) / FLASH_FRAMES;
            object->rgb.word = (kept & ~0xFFFFFFu) | level * 0x010101u;
            original(record, prim, sprite, color);
            object->rgb.word = kept;
            return;
        }
    }
    original(record, prim, sprite, color);
}

static void keep(void)
{
    int i;
    memset(&saved, 0, sizeof(saved));
    saved.made = 1;
    saved.frame = frame;
    saved.art_frame = FieldArt_Frame();
    for (i = 0; i < CACHE; i++) {
        const Monster *monster = &cache[i];
        SavedMonster *to = &saved.monsters[i];
        ModelSaved model;
        if (!monster->card || monster->tag) continue;   /* a fighter's goes with its fight */
        if (!ModelService_Save(self, monster->model, &model)) continue;
        to->card = monster->card;
        to->position = monster->position;
        to->model = monster->model;
        to->used = monster->used;
        to->packet_bytes = model.packets;
        to->scale = monster->scale;
        to->natural = monster->natural;
        to->raw[0] = monster->raw_x, to->raw[1] = monster->raw_y, to->raw[2] = monster->raw_z;
        to->body[0] = monster->body_x, to->body[1] = monster->body_y, to->body[2] = monster->body_z;
    }
    for (i = 0; i < SUMMON_ZONES; i++) {
        saved.summons[i].card = summons[i].card;
        saved.summons[i].landed = summons[i].landed;
        saved.summons[i].y = summons[i].y;
        saved.summons[i].settled = summons[i].settled;
        saved.summons[i].elapsed = summons[i].elapsed;
    }
}

/* After reset, which emptied the cache. The host holds the clock meanwhile
 * (Platform_ClockHold), so the loader's waits take no time of the game. fit is
 * not run: it measures by sorting the monster into the frame's packets, and
 * those are the state's, drawn by its next frame. */
static void restore(void)
{
    int i, any;
    if (!saved.made) return;
    /* Each with the handle it had, then those whose own another mod holds: none takes one a later one had. */
    for (any = 0; any < 2; any++) {
        for (i = 0; i < CACHE; i++) {
            const SavedMonster *from = &saved.monsters[i];
            ModelSaved model = {.handle = any ? 0 : from->model, .model = from->card, .stance = from->position != 0,
                                .packets = from->packet_bytes};
            if (from->card > 0 && from->scale > 0 && !cache[i].model && (any || from->model > 0)) {
                cache[i].model = ModelService_Restore(self, &model);
            }
        }
    }
    for (i = 0; i < CACHE; i++) {
        const SavedMonster *from = &saved.monsters[i];
        Monster *monster = &cache[i];
        if (!monster->model) {
            continue;   /* drawn again, it is read then, as it always was */
        }
        monster->card = from->card;
        monster->position = from->position != 0;
        monster->tag = 0;
        monster->battle_scale = 0;
        monster->used = from->used;
        monster->scale = from->scale;
        monster->natural = from->natural;
        monster->raw_x = from->raw[0], monster->raw_y = from->raw[1], monster->raw_z = from->raw[2];
        monster->body_x = from->body[0], monster->body_y = from->body[1], monster->body_z = from->body[2];
    }
    for (i = 0; i < SUMMON_ZONES; i++) {
        summons[i].card = saved.summons[i].card;
        summons[i].landed = saved.summons[i].landed;
        summons[i].y = saved.summons[i].y;
        summons[i].settled = saved.summons[i].settled;
        summons[i].elapsed = saved.summons[i].elapsed;
    }
    frame = saved.frame;
    FieldArt_SetFrame(saved.art_frame);
}

static void state_event(MemoriesModEvent *event)
{
    if (event->type == MEMORIES_EVENT_SAVE && event->phase == MEMORIES_BEFORE) keep();
    if (event->type == MEMORIES_EVENT_LOAD && event->phase == MEMORIES_AFTER) restore();
}

int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod)
{
    if (from->api < 2) {
        return 0;   /* now_us arrived in mod API 2 */
    }
    host = from;
    self = ModelService_Owner(from->id);
    mod->api = MEMORIES_MOD_API;
    mod->frame = draw_frame;
    mod->reset = reset;
    mod->applied = applied;
    FieldArt_Init(from, self);
    FightSounds_Init(from);
    if (from->api >= 3 && (!from->register_state(from, &saved, sizeof(saved), SAVED_VERSION) ||
                           !from->subscribe(from, MEMORIES_EVENT_SAVE, 0, state_event) ||
                           !from->subscribe(from, MEMORIES_EVENT_LOAD, 0, state_event))) {
        say("the save states will not keep the field's monsters\n");
    }
    /* Hooks arrived in mod API 4; without one the summon still grows the
     * monster, over its card. */
    if (from->api >= 4 && !original_card &&
        !host->hook(host, (void *)Duel_RenderFieldCard3D, (void *)draw_card, &original_card)) {
        say("the summon cannot hide cards: Duel_RenderFieldCard3D could not be hooked\n");
    }
    /* Without this hook the rows still play; the battle only does not wait
     * for the blow. */
    if (from->api >= 4 && !original_battle &&
        !host->hook(host, (void *)DuelScene_UpdateBattle, (void *)update_battle, &original_battle)) {
        say("the attack cannot hold the battle: DuelScene_UpdateBattle could not be hooked\n");
    }
    return 1;
}
