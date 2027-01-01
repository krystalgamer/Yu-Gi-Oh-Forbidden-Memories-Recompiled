/* yfm.model: lua_model.h. Every number a script gives is checked here, before the service or the game sees it. */
#include "lua_model.h"
#include "pc/platform/paths.h"
#include "pc/third_party/lua/lua.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MODELS MODEL_SERVICE_MODELS_EACH
#define PICTURES MODEL_SERVICE_PICTURES_EACH
#define FIRST_PICTURE 33
#define SCENES MODEL_SERVICE_SCENES_EACH
#define FIRST_SCENE 0x10000 /* a .glb file's number comes of its name (scene_number) */
#define SCENE_FILE_MOST (256u << 20) /* as pc/models/glb.h */
#define PICTURE_W 256
#define PICTURE_H 224
#define RECORD_SECTORS 276
#define SECTOR 2048
#define FILE_NAME 64
#define PLACE_MOST 1000000 /* a coordinate, either way */
/* What the calls count as against the script's instructions, which do not see the time they take. */
#define COST_LOAD 12000 /* so all of a script's models can be loaded in one callback, and not many more */
#define COST_DRAW 300

typedef struct {
    int handle; /* the service's, 0 for a free place */
    int feet[3], measured; /* where its body stands from its origin ("stand"), once measured */
    /* A row played once: the service goes on with it as one that repeats once a state is loaded, so its end is seen to here
     * then (`resumed`). `begun`: it was in that row in some frame. */
    int once, percent, begun, resumed;
    char file[FILE_NAME]; /* the mod's own it came from, "" for a card's or one of "models"... */
    int place;            /* ...and where it is among them, to give back */
    int from_mod;         /* its record is in some mod's file, and is read and compared whole each time */
} Model;

typedef struct {
    int handle, w, h, card; /* made again from `card`, or its texels, once a state is loaded */
    unsigned char *texels; /* and 256 colors after them */
} Picture;

/* A .glb file of the mod's. A loaded state takes none away: there is nothing of the game in it. */
typedef struct {
    int handle, number;
    int loose;      /* a loaded state did not have it, and it was not drawn nor loaded since: it makes room for another */
    unsigned drawn; /* when it last was */
    char file[FILE_NAME];
} Scene;

/* A model as a save state has it, 4 bytes each. */
typedef struct {
    int32_t number;
    ModelSaved saved;
    int32_t feet[3], measured, once, percent, begun;
    char file[FILE_NAME];
} Kept;
#define KEPT_MARK "YFMM"
/* And a .glb file, in a block of its own after the models': the name alone, the file is read again. */
typedef struct {
    int32_t number;
    char file[FILE_NAME];
} KeptScene;
#define KEPT_SCENES_MARK "YFMG"

typedef struct Script {
    struct Script *next;
    MemoriesLua *lua; /* NULL once it ended inside a call of the service's: this goes when that is back */
    const MemoriesLuaModels *service;
    int owner, keep_view;
    Model models[MODELS];
    Picture pictures[PICTURES];
    Scene scenes[SCENES];
    Kept kept[MODELS];
    int kept_count;
} Script;

static Script *scripts;
static MemoriesLua *framing; /* whose frame() runs */
static Script *passing;      /* who has a pass of the service open */
/* The service runs functions of the game that a script may have replaced (yfm.game.hook): from in there, where the game's
 * model slot is lent, by a C mod's drawing too, no script asks it for more, and one that ends keeps what it has until the service is back. */
static int inside;
static void leave_service(void);

static const MemoriesLuaModels *service_of(const MemoriesLua *lua)
{
    const MemoriesLuaHost *host = MemoriesLua_Host(lua);
    return host->models ? *host->models : NULL;
}

static Script *script_of(const MemoriesLua *lua)
{
    Script *s = scripts;
    while (s && s->lua != lua) s = s->next;
    return s;
}

/* --- the pass ------------------------------------------------------------- */

static void end_pass(void)
{
    Script *s = passing;
    passing = NULL;
    if (s) s->service->end(s->owner);
}

/* The rows played once that a save state brought back end as they would have: with rest, the frame they come to their end. */
static void rows_end(Script *s, const MemoriesLuaModels *service)
{
    inside++;
    for (int i = 0; i < MODELS; i++) {
        Model *m = &s->models[i];
        ModelAnimation now;
        if (!m->handle || !m->once || !service->animation(s->owner, m->handle, &now)) continue;
        if (now.row == m->once) m->begun = 1;
        else if (m->begun) m->once = 0;
        if (m->once && m->resumed && now.row == m->once && now.length > 0 && now.position >= now.length) {
            service->seek(s->owner, m->handle, MODEL_ROW_REST, 0);
            m->once = 0;
        }
    }
    leave_service();
}

MemoriesLua *MemoriesLuaModel_Enter(MemoriesLua *lua)
{
    MemoriesLua *outer = framing;
    end_pass(); /* a frame inside another script's: the game is not to run with its model slot lent */
    framing = lua;
    return outer;
}

void MemoriesLuaModel_Leave(MemoriesLua *outer)
{
    Script *s = framing ? script_of(framing) : NULL;
    const MemoriesLuaModels *service = s ? service_of(s->lua) : NULL;
    end_pass();
    if (service) rows_end(s, service);
    framing = outer;
}

/* --- what a call begins with ---------------------------------------------- */

static MemoriesLua *lua_of(lua_State *L) { return (MemoriesLua *)lua_touserdata(L, lua_upvalueindex(2)); }

static const MemoriesLuaModels *ready(lua_State *L)
{
    MemoriesLua *lua = lua_of(L);
    const MemoriesLuaModels *service;
    if (!MemoriesLua_State(lua)) luaL_error(L, "the script has ended");
    if (!MemoriesLua_Host(lua)->models) luaL_error(L, "there are no models here");
    if (!(service = service_of(lua))) luaL_error(L, "the models are not there yet as the game starts: load them in frame() or an event");
    if (inside || (!passing && service->lent())) luaL_error(L, "yfm.model is in the middle of a call: this function of the game is a part of it");
    if (MemoriesLua_InOverlay(lua)) luaL_error(L, "yfm.model is for frame() and events, not for overlay(), which a replay may not run");
    return service;
}

/* The script's record, made with its first model or picture. */
static Script *mine(lua_State *L)
{
    MemoriesLua *lua = lua_of(L);
    Script *s = script_of(lua);
    if (s) return s;
    if (!(s = calloc(1, sizeof(*s)))) luaL_error(L, "no memory left for models");
    s->lua = lua;
    s->service = service_of(lua);
    s->owner = MemoriesLua_Host(lua)->owner;
    s->next = scripts;
    return scripts = s;
}

static int whole_at(lua_State *L, int index, const char *name, int low, int high)
{
    lua_Number value;
    if (lua_type(L, index) != LUA_TNUMBER) return luaL_error(L, "\"%s\" is a number, not a %s", name, luaL_typename(L, index));
    value = lua_tonumber(L, index);
    if (!(value >= low && value <= high)) return luaL_error(L, "\"%s\" is %d to %d", name, low, high); /* and no NaN */
    return (int)value; /* towards 0, as the game's own arithmetic */
}
static int optional_at(lua_State *L, int index, const char *name, int low, int high, int fallback)
{
    return lua_isnoneornil(L, index) ? fallback : whole_at(L, index, name, low, high);
}

static Model *model_at(lua_State *L, int index)
{
    Script *s = script_of(lua_of(L));
    const int number = whole_at(L, index, "model", -0x7FFFFFFF, 0x7FFFFFFF);
    if (number >= FIRST_SCENE)
        luaL_error(L, "model %d is a .glb file, which is drawn and nothing else: it has no rows, no parts and no attack", number);
    if (!s || number < 1 || number > MODELS || !s->models[number - 1].handle)
        luaL_error(L, "there is no model %d: it was never loaded, or was freed, or a save state was loaded that did not have it "
                      "(keep the numbers in yfm.state)", number);
    return &s->models[number - 1];
}

static int row_at(lua_State *L, int index)
{
    if (lua_type(L, index) == LUA_TSTRING) {
        const char *word = lua_tostring(L, index);
        if (!strcmp(word, "rest")) return MODEL_ROW_REST;
        if (!strcmp(word, "attack")) return MODEL_ROW_ATTACK;
        return luaL_error(L, "a row is 1 to 9, \"rest\" or \"attack\", not \"%s\"", word);
    }
    return whole_at(L, index, "row", 1, 9);
}

static int view_of(lua_State *L, int index)
{
    const char *word = lua_type(L, index) == LUA_TSTRING ? lua_tostring(L, index) : "";
    if (!strcmp(word, "field")) return MODEL_VIEW_FIELD;
    if (!strcmp(word, "screen")) return MODEL_VIEW_SCREEN;
    return luaL_error(L, "a view is \"field\" or \"screen\"");
}

/* Its pass, begun when there is none: 0 while the game draws no frame, or has no camera for that view. */
static int in_pass(lua_State *L, const MemoriesLuaModels *service, int view)
{
    MemoriesLua *lua = lua_of(L);
    Script *s;
    if (MemoriesLua_InWork(lua)) return luaL_error(L, "models are drawn and measured in frame(), not in a work, which is drawn in one frame and not in the next");
    if (framing != lua) return luaL_error(L, "models are drawn and measured in frame() only");
    MemoriesLua_ChargeBytes(L, COST_DRAW * 16);
    s = mine(L);
    if (passing) return passing == s;
    if (!service->begin(s->owner, view, !s->keep_view)) return 0;
    passing = s;
    return 1;
}

/* --- where ---------------------------------------------------------------- */

static int blend_at(lua_State *L, int index)
{
    static const char *const words[] = {"none", "half", "add", "subtract", "quarter"}; /* MODEL_BLEND_*, in order */
    const char *word = lua_type(L, index) == LUA_TSTRING ? lua_tostring(L, index) : "";
    for (int i = 0; i < 5; i++) if (!strcmp(word, words[i])) return i;
    return luaL_error(L, "a blend is \"none\", \"half\", \"add\", \"subtract\" or \"quarter\"");
}

static int table_at(lua_State *L, int index)
{
    if (lua_type(L, index) == LUA_TSTRING) {
        if (!strcmp(lua_tostring(L, index), "scene")) return MODEL_TABLE_SCENE;
        if (!strcmp(lua_tostring(L, index), "face")) return MODEL_TABLE_FACE;
    }
    return luaL_error(L, "a table is \"scene\" or \"face\"");
}

/* The fields a place on the screen and one in the scene share, with their value on top; 0 for another. */
static int common_field(lua_State *L, const char *key, uint32_t *tint, int *blend, int *fade, int *table, int *depth)
{
    if (!strcmp(key, "tint")) *tint = (uint32_t)whole_at(L, -1, key, 0, 0xFFFFFF);
    else if (!strcmp(key, "blend")) *blend = blend_at(L, -1);
    else if (!strcmp(key, "fade")) *fade = whole_at(L, -1, key, 0, 255);
    else if (!strcmp(key, "table")) *table = table_at(L, -1);
    else if (!strcmp(key, "depth")) *depth = whole_at(L, -1, key, 0, 0xFFFF);
    else return 0;
    return 1;
}

static const char *key_of(lua_State *L)
{
    if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "a place is a table with names, as {x = 0, z = 200}");
    return lua_tostring(L, -2);
}

/* A depth in the unit that `depth` is given in, entries of the drawing order: the service has four to one. */
static void push_depth(lua_State *L, int depth) { lua_pushnumber(L, (lua_Number)depth / 4); }

/* A model's place, as a script says it; whether it asked for it to stand. */
static int pose_at(lua_State *L, int index, ModelPose *pose)
{
    int stand = 0;
    memset(pose, 0, sizeof(*pose)); /* as ModelService_Pose */
    pose->scale = pose->height = MODEL_ONE;
    pose->tint = 0x808080;
    pose->table = MODEL_TABLE_SCENE;
    pose->depth = MODEL_OWN_DEPTH;
    if (lua_isnoneornil(L, index)) return 0;
    luaL_checktype(L, index, LUA_TTABLE);
    for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
        const char *key = key_of(L);
        if (common_field(L, key, &pose->tint, &pose->blend, &pose->fade, &pose->table, &pose->depth)) continue;
        if (!strcmp(key, "x")) pose->x = whole_at(L, -1, key, -PLACE_MOST, PLACE_MOST);
        else if (!strcmp(key, "y")) pose->y = whole_at(L, -1, key, -PLACE_MOST, PLACE_MOST);
        else if (!strcmp(key, "z")) pose->z = whole_at(L, -1, key, -PLACE_MOST, PLACE_MOST);
        else if (!strcmp(key, "yaw")) pose->yaw = whole_at(L, -1, key, -PLACE_MOST, PLACE_MOST) & (MODEL_ONE - 1);
        else if (!strcmp(key, "scale")) pose->scale = whole_at(L, -1, key, 0, 0xFFFF);
        else if (!strcmp(key, "height")) pose->height = whole_at(L, -1, key, 0, 0x7FFF);
        else if (!strcmp(key, "nearer")) pose->nearer = whole_at(L, -1, key, -0xFFFF, 0xFFFF);
        else if (!strcmp(key, "view")) pose->view = view_of(L, -1);
        else if (!strcmp(key, "leave_out")) pose->leave_out = lua_toboolean(L, -1);
        else if (!strcmp(key, "stand")) stand = lua_toboolean(L, -1);
        else luaL_error(L, "a model's place has no \"%s\"", key);
    }
    return stand;
}

/* `pose` moved so that its x, y and z are where the body stands: under its middle, at its feet. What of the body is where was
 * measured the first time, and the parts put back as they were; the parts of a model that moves are elsewhere each frame. */
static void stand(const MemoriesLuaModels *service, const Script *s, Model *m, ModelPose *pose)
{
    int64_t x, y, z, c, sine;
    if (!m->measured) {
        ModelPose origin = *pose;
        ModelBounds bounds;
        ModelBody body;
        origin.x = origin.y = origin.z = origin.yaw = 0;
        origin.scale = origin.height = MODEL_ONE;
        service->bounds(s->owner, m->handle, &origin, &bounds); /* the parts are where they were last drawn: draw them */
        if (!service->body(s->owner, m->handle, 0, &body)) return;
        service->settle(s->owner, m->handle);
        m->feet[0] = body.x, m->feet[1] = body.feet, m->feet[2] = body.z;
        m->measured = 1;
    }
    /* The order 3D Monsters works it out in, each step towards 0. */
    x = (int64_t)m->feet[0] * pose->scale / MODEL_ONE;
    y = (int64_t)m->feet[1] * pose->scale / MODEL_ONE;
    z = (int64_t)m->feet[2] * pose->scale / MODEL_ONE;
    c = service->cosine(pose->yaw), sine = service->sine(pose->yaw);
    pose->x -= (int)((c * x + sine * z) / MODEL_ONE);
    pose->y -= (int)(y * pose->height / MODEL_ONE);
    pose->z -= (int)((c * z - sine * x) / MODEL_ONE);
}

static int push_bounds(lua_State *L, const ModelBounds *b)
{
    if (b->bottom <= b->top || b->right <= b->left) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, b->left);
    lua_pushinteger(L, b->top);
    lua_pushinteger(L, b->right);
    lua_pushinteger(L, b->bottom);
    push_depth(L, b->nearest);
    return 5;
}

/* --- keeping -------------------------------------------------------------- */

static int refused(lua_State *L, const char *why)
{
    lua_pushnil(L);
    lua_pushlstring(L, why, strlen(why)); /* not lua_pushstring: charge_object, lua_runtime.c */
    return 2;
}

/* A model's file is not needed any more. */
static void file_done(const Script *s, const Model *m)
{
    const MemoriesLuaHost *host = s->lua ? MemoriesLua_Host(s->lua) : NULL;
    if (m->file[0] && host && host->model_done) host->model_done(host->context, m->place);
}

/* The place of a name: the mod's own "models" first, so that no other mod changes what a script gets, then its own files,
 * then the others'; "mod-id:name" is that mod's. Below 0 with why; `file`: it is a file's. */
static int named(const MemoriesLuaHost *host, const char *name, int *file, char *why, size_t why_size)
{
    const int others = strchr(name, ':') != NULL;
    int place = host->model_named ? host->model_named(host->context, name, others, why, why_size) : -1;
    if (place == -1 && !others && strlen(name) < FILE_NAME && host->model_file)
        *file = (place = host->model_file(host->context, name, why, why_size)) >= 0;
    if (place == -1 && !others && host->model_named) place = host->model_named(host->context, name, 1, why, why_size);
    if (place == -1)
        snprintf(why, why_size, others ? "that mod has no model %.80s, or is not on" :
                 strlen(name) < FILE_NAME ? "there is no model %.80s: no mod has one of that name, and this one no such file" :
                 "there is no model %.80s: no mod has one of that name, and a file's has up to 63 letters here", name);
    return place;
}

/* --- .glb files ----------------------------------------------------------- */

static int is_scene(const char *name)
{
    const size_t length = strlen(name);
    const char *end = name + (length < 4 ? 0 : length - 4);
    return length > 4 && end[0] == '.' && (end[1] | 32) == 'g' && (end[2] | 32) == 'l' && (end[3] | 32) == 'b';
}

/* The mod's file into the service: its handle there, or 0 and why (-1: giving another back would help). With one, `why` has what of the file is not shown. */
static int read_scene(const Script *s, const char *file, char *why, size_t why_size)
{
    const MemoriesLuaHost *host = MemoriesLua_Host(s->lua);
    size_t size = 0, room = 1u << 20, got = 0;
    unsigned char *bytes, *more;
    void *handle;
    int scene;
    if (strlen(file) >= FILE_NAME || !Paths_Contained(file) || !host->open_asset || !host->read_data || !(handle = host->open_asset(host->context, file))) {
        snprintf(why, why_size, "the mod has no file %.80s%s", file, strlen(file) >= FILE_NAME ? " (a name has up to 63 letters here)" : "");
        return 0;
    }
    bytes = malloc(room);
    while (bytes && size <= SCENE_FILE_MOST && (got = host->read_data(host->context, handle, bytes + size, room - size)) > 0) {
        size += got;
        if (size < room) continue;
        if (!(more = realloc(bytes, room *= 2))) free(bytes);
        bytes = more;
    }
    if (host->close_data) host->close_data(host->context, handle);
    if (!bytes) {
        snprintf(why, why_size, "no memory left for %.80s", file);
        return 0;
    }
    {
        char text[400] = "it is larger than 256 MB";
        scene = size > SCENE_FILE_MOST ? 0 : s->service->load_scene(s->owner, bytes, (uint32_t)size, text, (int)sizeof(text));
        if (scene && !text[0]) why[0] = '\0';
        else snprintf(why, why_size, scene ? "%.80s: left out: %s" : "%.80s: %s", file, text);
        if (!scene && !strncmp(text, "no room", 7)) scene = -1;
    }
    free(bytes);
    return scene;
}

/* A file's number is the same in every load, every state and every run: it comes of the name (FNV-1a). So a number kept in a
 * local and one that a state brings back in yfm.state are the same file's, whichever was loaded first. */
static int scene_number(const char *name)
{
    uint32_t hash = 2166136261u;
    for (; *name; name++) hash = (hash ^ (unsigned char)*name) * 16777619u;
    return FIRST_SCENE + (int)(hash % (0x7FFFFFFFu - FIRST_SCENE));
}

/* The place of the script's scene of that number, or -1. */
static int scene_place(const Script *s, int number)
{
    for (int i = 0; s && i < SCENES; i++) if (s->scenes[i].handle && s->scenes[i].number == number) return i;
    return -1;
}

#define SCENES_FULL "a script has 8 .glb files at once"
/* Lets go of the loose one that was drawn longest ago: 0 when there is none. */
static int make_room(Script *s)
{
    Scene *old = NULL;
    for (Scene *one = s->scenes; one < s->scenes + SCENES; one++)
        if (one->handle && one->loose && (!old || one->drawn < old->drawn)) old = one;
    if (!old) return 0;
    s->service->free(s->owner, old->handle);
    memset(old, 0, sizeof(*old));
    return 1;
}

/* A file that the script does not have into a place of its own, loose ones making room for it: the place, or NULL and why. */
static Scene *scene_in(Script *s, const char *file, char *why, size_t why_size)
{
    for (;;) {
        Scene *place = s->scenes;
        int handle = -1;
        while (place < s->scenes + SCENES && place->handle) place++;
        if (place == s->scenes + SCENES) snprintf(why, why_size, SCENES_FULL);
        else handle = read_scene(s, file, why, why_size);
        if (handle > 0) {
            *place = (Scene){.handle = handle, .number = scene_number(file)};
            memcpy(place->file, file, strlen(file) + 1); /* read_scene has seen to its length */
            return place;
        }
        if (!handle || !make_room(s)) return NULL;
    }
}

static int scene_load(lua_State *L, const char *name)
{
    Script *s = mine(L);
    const MemoriesLuaHost *host = MemoriesLua_Host(s->lua);
    char why[512];
    const int number = scene_number(name);
    const int i = scene_place(s, number);
    int place;
    if (i >= 0) { /* it has it already */
        if (strcmp(s->scenes[i].file, name)) return refused(L, "two files of the script's have names of one number: give one another name");
        s->scenes[i].loose = 0;
        lua_pushinteger(L, number);
        return 1;
    }
    for (place = 0; place < SCENES && s->scenes[place].handle && !s->scenes[place].loose; place++) continue;
    if (place == SCENES) return refused(L, SCENES_FULL);
    MemoriesLua_ChargeBytes(L, COST_LOAD * 16);
    if (!scene_in(s, name, why, sizeof(why))) return refused(L, why);
    if (why[0] && host->log) host->log(host->context, why);
    lua_pushinteger(L, number);
    if (!why[0]) return 1;
    lua_pushlstring(L, why, strlen(why));
    return 2;
}

/* The script's .glb file of that number, NULL for a number of another kind. */
static Scene *scene_of(lua_State *L, int index)
{
    Script *s = script_of(lua_of(L));
    const int number = whole_at(L, index, "model", -0x7FFFFFFF, 0x7FFFFFFF), place = scene_place(s, number);
    if (number < FIRST_SCENE) return NULL;
    if (place < 0)
        luaL_error(L, "the script does not have the .glb file of number %d: it was never loaded, or was freed, or could not be read again "
                      "after a save state (ask yfm.model.has, or load it: that costs nothing for one it has)", number);
    return &s->scenes[place];
}

static void scene_pose_at(lua_State *L, int index, ScenePose *pose)
{
    memset(pose, 0, sizeof(*pose)); /* as ModelService_ScenePose */
    pose->scale = pose->height = MODEL_ONE;
    pose->tint = 0x808080;
    pose->light = 1;
    pose->sky = pose->horizon = pose->edge = -1;
    pose->table = MODEL_TABLE_SCENE;
    pose->depth = MODEL_OWN_DEPTH;
    if (lua_isnoneornil(L, index)) return;
    luaL_checktype(L, index, LUA_TTABLE);
    for (lua_pushnil(L); lua_next(L, index); lua_pop(L, 1)) {
        const char *key = key_of(L);
        if (!strcmp(key, "x")) pose->x = whole_at(L, -1, key, -PLACE_MOST, PLACE_MOST);
        else if (!strcmp(key, "y")) pose->y = whole_at(L, -1, key, -PLACE_MOST, PLACE_MOST);
        else if (!strcmp(key, "z")) pose->z = whole_at(L, -1, key, -PLACE_MOST, PLACE_MOST);
        else if (!strcmp(key, "yaw")) pose->yaw = whole_at(L, -1, key, -PLACE_MOST, PLACE_MOST) & (MODEL_ONE - 1);
        else if (!strcmp(key, "scale")) pose->scale = whole_at(L, -1, key, 0, 0xFFFF);
        else if (!strcmp(key, "height")) pose->height = whole_at(L, -1, key, 0, 0x7FFF);
        else if (!strcmp(key, "tint")) pose->tint = (uint32_t)whole_at(L, -1, key, 0, 0xFFFFFF);
        else if (!strcmp(key, "fade")) pose->fade = whole_at(L, -1, key, 0, 255);
        else if (!strcmp(key, "view")) pose->view = view_of(L, -1);
        else if (!strcmp(key, "table")) pose->table = table_at(L, -1);
        else if (!strcmp(key, "depth")) pose->depth = whole_at(L, -1, key, 0, 0xFFFF);
        else if (!strcmp(key, "edge")) pose->edge = whole_at(L, -1, key, 0, 100);
        else if (!strcmp(key, "over")) pose->over = lua_toboolean(L, -1);
        else if (!strcmp(key, "behind")) pose->behind = lua_toboolean(L, -1);
        else if (!strcmp(key, "light")) pose->light = lua_toboolean(L, -1);
        else if (strcmp(key, "sky")) luaL_error(L, "the place of a .glb file has no \"%s\"", key);
        else if (!lua_istable(L, -1)) pose->sky = whole_at(L, -1, key, 0, 0xFFFFFF);
        else { /* {above, at the horizon} */
            lua_rawgeti(L, -1, 1);
            pose->sky = whole_at(L, -1, key, 0, 0xFFFFFF);
            lua_rawgeti(L, -2, 2);
            pose->horizon = whole_at(L, -1, key, 0, 0xFFFFFF);
            lua_pop(L, 2);
        }
    }
    if ((pose->behind || pose->sky >= 0) && (pose->view != MODEL_VIEW_FIELD || pose->table != MODEL_TABLE_SCENE || pose->depth != MODEL_OWN_DEPTH))
        luaL_error(L, "\"sky\" and \"behind\" are for a scene in its own place, before all of the 3D scene: not with \"table\", \"depth\" or view = \"screen\"");
}

/* yfm.model.draw(a .glb file's number[, where]): whether it has its place in this frame. */
static int scene_draw(lua_State *L, const MemoriesLuaModels *service, Scene *scene)
{
    static unsigned drawings;
    ScenePose pose;
    int drawn;
    scene_pose_at(L, 2, &pose);
    scene->loose = 0;
    scene->drawn = ++drawings;
    drawn = in_pass(L, service, pose.view);
    if (drawn) {
        inside++;
        drawn = service->draw_scene(script_of(lua_of(L))->owner, scene->handle, &pose);
        leave_service();
    }
    lua_pushboolean(L, drawn);
    return 1;
}

/* yfm.model.shown(): whether the picture draws .glb files as it is now; else false and why not. */
static int model_shown(lua_State *L)
{
    char why[160] = "";
    const int shown = ready(L)->scene_shown(why, (int)sizeof(why));
    lua_pushboolean(L, shown);
    if (shown) return 1;
    lua_pushlstring(L, why, strlen(why));
    return 2;
}

/* yfm.model.load(card, a "models" name or a file of the mod's[, star]): a model, or nil and why. The star is 1 or 2;
 * "attack" and "defense" are 1 and 2, as the argument was first named. */
static int model_load(lua_State *L)
{
    static const char *const first_names[] = {"attack", "defense", NULL};
    const MemoriesLuaModels *service = ready(L);
    const char *name = lua_type(L, 1) == LUA_TSTRING ? lua_tostring(L, 1) : NULL;
    const int card = name ? 0 : whole_at(L, 1, "card", 1, 0x7FFFFFFF);
    const int star = lua_type(L, 2) == LUA_TSTRING ? luaL_checkoption(L, 2, NULL, first_names) : optional_at(L, 2, "star", 1, 2, 1) - 1;
    Script *s = mine(L);
    Model *m = s->models;
    int model, handle, number;
    if (name && is_scene(name)) return scene_load(L, name);
    while (m < s->models + MODELS && m->handle) m++;
    if (m == s->models + MODELS) return refused(L, "a script has 12 models at once");
    MemoriesLua_ChargeBytes(L, COST_LOAD * 16);
    number = (int)(m - s->models) + 1;
    memset(m, 0, sizeof(*m));
    if (name) {
        char why[256] = "";
        int file = 0;
        const int place = named(MemoriesLua_Host(s->lua), name, &file, why, sizeof(why));
        if (place < 0) return refused(L, why);
        if (file) memcpy(m->file, name, strlen(name) + 1), m->place = place;
        model = service->of_mod(place);
    } else if (!(model = service->find(card))) {
        return refused(L, "that card has no model");
    }
    inside++;
    m->from_mod = model >= service->of_mod(0);
    if (!(handle = m->handle = service->load(s->owner, model, star))) file_done(s, m), m->file[0] = '\0';
    leave_service();
    if (!handle)
        return refused(L, "the model could not be loaded: it cannot be read, or the mods have too many");
    lua_pushinteger(L, number);
    return 1;
}

static Picture *picture_at(lua_State *L, int index)
{
    Script *s = script_of(lua_of(L));
    const int number = whole_at(L, index, "picture", -0x7FFFFFFF, 0x7FFFFFFF);
    if (!s || number < FIRST_PICTURE || number >= FIRST_PICTURE + PICTURES || !s->pictures[number - FIRST_PICTURE].handle)
        luaL_error(L, "there is no picture %d of yfm.model: it was never made, or was freed", number);
    return &s->pictures[number - FIRST_PICTURE];
}

static int free_picture_place(const Script *s)
{
    int i = 0;
    while (i < PICTURES && s->pictures[i].handle) i++;
    return i;
}
#define PICTURES_FULL "a script has 24 pictures among its models at once"

/* yfm.model.picture(w, h, texels, colors): a byte for each texel, row by row, and 256 colors of two bytes, the low one first,
 * as the PlayStation has them. */
static int model_picture(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    const int w = whole_at(L, 1, "w", 1, PICTURE_W), h = whole_at(L, 2, "h", 1, PICTURE_H);
    const size_t wide = ((size_t)w + 1) & ~(size_t)1, size = wide * (size_t)h;
    size_t texels_size, colors_size;
    const char *texels = luaL_checklstring(L, 3, &texels_size), *colors = luaL_checklstring(L, 4, &colors_size);
    Script *s = mine(L);
    const int i = free_picture_place(s);
    unsigned char *own;
    uint16_t *words;
    if (texels_size != (size_t)w * (size_t)h) return luaL_error(L, "%d by %d texels are %d bytes, not %I", w, h, w * h, (LUAI_UACINT)texels_size);
    if (colors_size != 512) return luaL_error(L, "the 256 colors are 512 bytes, not %I", (LUAI_UACINT)colors_size);
    if (i == PICTURES) return refused(L, PICTURES_FULL);
    MemoriesLua_ChargeBytes(L, texels_size + colors_size);
    if (!(own = calloc(1, size + 512))) return refused(L, "no memory left for the picture");
    for (int y = 0; y < h; y++) memcpy(own + (size_t)y * wide, texels + (size_t)y * (size_t)w, (size_t)w);
    words = (uint16_t *)(void *)(own + size); /* size is even */
    for (int k = 0; k < 256; k++) words[k] = (uint16_t)((unsigned char)colors[2 * k] | (unsigned)(unsigned char)colors[2 * k + 1] << 8);
    s->pictures[i] = (Picture){service->picture(s->owner, own, words, w, h), w, h, 0, own};
    if (!s->pictures[i].handle) {
        free(own);
        memset(&s->pictures[i], 0, sizeof(s->pictures[i]));
        return refused(L, "the mods have too many pictures among their models");
    }
    lua_pushinteger(L, FIRST_PICTURE + i);
    return 1;
}

/* yfm.model.card_picture(card): the picture of its art, its width and its height. */
static int model_card_picture(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    const int card = whole_at(L, 1, "card", 1, 0x7FFFFFFF);
    Script *s = mine(L);
    const int i = free_picture_place(s);
    Picture *p = &s->pictures[i];
    if (i == PICTURES) return refused(L, PICTURES_FULL);
    MemoriesLua_ChargeBytes(L, 8 * SECTOR);
    memset(p, 0, sizeof(*p));
    if (!(p->handle = service->card_picture(s->owner, card, &p->w, &p->h)))
        return refused(L, "there is no such card, its art cannot be read, or the mods have too many pictures among their models");
    p->card = card;
    lua_pushinteger(L, FIRST_PICTURE + i);
    lua_pushinteger(L, p->w);
    lua_pushinteger(L, p->h);
    return 3;
}

static int model_free(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Scene *scene = scene_of(L, 1);
    if (scene) {
        service->free(script_of(lua_of(L))->owner, scene->handle);
        memset(scene, 0, sizeof(*scene));
    } else if (whole_at(L, 1, "model", -0x7FFFFFFF, 0x7FFFFFFF) >= FIRST_PICTURE) {
        Picture *p = picture_at(L, 1);
        service->free(script_of(lua_of(L))->owner, p->handle);
        free(p->texels);
        memset(p, 0, sizeof(*p));
    } else {
        Model *m = model_at(L, 1);
        const Script *s = script_of(lua_of(L));
        service->free(s->owner, m->handle);
        file_done(s, m);
        memset(m, 0, sizeof(*m));
    }
    return 0;
}

/* yfm.model.has(number): whether a model or a picture of the script's has it; after a load it may not have come back. */
static int model_has(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    const Script *s = script_of(lua_of(L));
    const int number = whole_at(L, 1, "model", -0x7FFFFFFF, 0x7FFFFFFF), picture = number >= FIRST_PICTURE;
    const int place = number - (picture ? FIRST_PICTURE : 1);
    (void)service;
    if (number >= FIRST_SCENE) lua_pushboolean(L, scene_place(s, number) >= 0);
    else lua_pushboolean(L, s && place >= 0 && (picture ? place < PICTURES && s->pictures[place].handle : place < MODELS && s->models[place].handle));
    return 1;
}

static void let_go(Script *s)
{
    Script **at = &scripts;
    if (passing == s) end_pass();
    s->service->free_owner(s->owner);
    for (int i = 0; i < PICTURES; i++) free(s->pictures[i].texels);
    while (*at != s) at = &(*at)->next;
    *at = s->next;
    free(s);
}

/* The service is back: those that ended meanwhile go. */
static void leave_service(void)
{
    if (--inside) return;
    for (Script *s = scripts, *next; s; s = next) {
        next = s->next;
        if (!s->lua) let_go(s);
    }
}

void MemoriesLuaModel_Close(MemoriesLua *lua)
{
    Script *s = script_of(lua);
    if (framing == lua) framing = NULL;
    if (!s) return;
    if (inside) s->lua = NULL;
    else let_go(s);
}

/* --- animation ------------------------------------------------------------ */

/* yfm.model.play(model, row[, percent[, once]]): whether it has that row. */
static int model_play(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    const Script *s = script_of(lua_of(L));
    const int row = row_at(L, 2), percent = optional_at(L, 3, "percent", 0, 10000, 100), once = lua_toboolean(L, 4);
    int plays;
    inside++;
    plays = service->play(s->owner, m->handle, row, percent, once);
    if (plays) {
        ModelAnimation now;
        m->once = once && row != MODEL_ROW_REST ? row : 0;
        if (m->once == MODEL_ROW_ATTACK) m->once = service->animation(s->owner, m->handle, &now) ? now.attack : 0;
        m->percent = percent;
        m->begun = m->resumed = 0;
    }
    leave_service();
    lua_pushboolean(L, plays);
    return 1;
}

static int model_seek(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    const int row = row_at(L, 2), frame = whole_at(L, 3, "frame", 0, 0xFFFF);
    int found;
    inside++;
    found = service->row_frames(script_of(lua_of(L))->owner, m->handle, row) > 0 && service->seek(script_of(lua_of(L))->owner, m->handle, row, frame);
    leave_service();
    lua_pushboolean(L, found);
    return 1;
}

static int model_speed(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    service->speed(script_of(lua_of(L))->owner, m->handle, whole_at(L, 2, "percent", 0, 10000));
    return 0;
}

static int model_frames(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    lua_pushinteger(L, service->row_frames(script_of(lua_of(L))->owner, m->handle, row_at(L, 2)));
    return 1;
}

/* A place in a row, in frames as `seek` takes them: the service has sixteenths. */
static lua_Number frames_of(int position) { return (lua_Number)position / 16; }

/* yfm.model.at(model): the row, where in it and how long it is in frames, whether it stopped, its attack's row. */
static int model_at_row(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    ModelAnimation now = {0};
    service->animation(script_of(lua_of(L))->owner, m->handle, &now);
    lua_pushinteger(L, now.row);
    lua_pushnumber(L, frames_of(now.position));
    lua_pushnumber(L, frames_of(now.length));
    lua_pushboolean(L, now.stopped);
    lua_pushinteger(L, now.attack);
    return 5;
}

static void number_field(lua_State *L, const char *name, int value)
{
    lua_pushinteger(L, value);
    lua_setfield(L, -2, name);
}

/* yfm.model.sounds(model): {row, note, when, voice} of each sound of its rows. */
static int model_sounds(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    ModelSound sounds[64];
    const int count = service->sounds(script_of(lua_of(L))->owner, m->handle, sounds, 64);
    lua_createtable(L, count, 0);
    for (int i = 0; i < count; i++) {
        lua_createtable(L, 0, 4);
        number_field(L, "row", sounds[i].row);
        number_field(L, "note", sounds[i].note);
        lua_pushnumber(L, frames_of(sounds[i].when));
        lua_setfield(L, -2, "when");
        lua_pushboolean(L, sounds[i].voice);
        lua_setfield(L, -2, "voice");
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

/* yfm.model.record(model, first, sectors): bytes of the record it came from, nil when they cannot be read. */
static int model_record(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    const int first = whole_at(L, 2, "first", 0, RECORD_SECTORS - 1), sectors = whole_at(L, 3, "sectors", 1, RECORD_SECTORS - first);
    const size_t size = (size_t)sectors * SECTOR;
    void *bytes;
    MemoriesLua_ChargeBytes(L, m->from_mod ? RECORD_SECTORS * SECTOR : size);
    bytes = lua_newuserdatauv(L, size, 0);
    if (service->read_record(script_of(lua_of(L))->owner, m->handle, first, sectors, bytes) != sectors) return refused(L, "the record cannot be read");
    lua_pushlstring(L, bytes, size);
    return 1;
}

/* --- drawing -------------------------------------------------------------- */

/* yfm.model.draw(model[, where]): what it covered, left, top, right and bottom, and its nearest depth; nil for nothing. */
static int draw_or_measure(lua_State *L, int draws)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    ModelBounds bounds = {0};
    ModelPose pose;
    const int stands = pose_at(L, 2, &pose);
    const Script *s;
    if (!in_pass(L, service, pose.view)) return push_bounds(L, &bounds);
    s = script_of(lua_of(L));
    inside++;
    if (stands) stand(service, s, m, &pose);
    if (draws) service->draw(s->owner, m->handle, &pose, &bounds);
    else service->bounds(s->owner, m->handle, &pose, &bounds);
    leave_service();
    return push_bounds(L, &bounds);
}
/* yfm.model.field(): whether the duel's field is on the screen, whatever its camera: where a model in "field" belongs. */
static int model_field(lua_State *L)
{
    lua_pushboolean(L, ready(L)->field());
    return 1;
}
static int model_draw(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Scene *scene = scene_of(L, 1);
    return scene ? scene_draw(L, service, scene) : draw_or_measure(L, 1);
}
static int model_bounds(lua_State *L) { return draw_or_measure(L, 0); }

static int model_settle(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    service->settle(script_of(lua_of(L))->owner, m->handle);
    return 0;
}

/* yfm.model.body(model[, yaw]): the middle of its parts, x, y and z, and how far down the lowest is. */
static int model_body(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    const int yaw = optional_at(L, 2, "yaw", -PLACE_MOST, PLACE_MOST, 0) & (MODEL_ONE - 1);
    ModelBody body = {0};
    int there = in_pass(L, service, MODEL_VIEW_SCREEN);
    if (there) {
        inside++;
        there = service->body(script_of(lua_of(L))->owner, m->handle, yaw, &body);
        leave_service();
    }
    if (!there) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, body.x);
    lua_pushinteger(L, body.y);
    lua_pushinteger(L, body.z);
    lua_pushinteger(L, body.feet);
    return 4;
}

/* yfm.model.parts(model[, where]): {x, y, z} of each part, so placed. */
static int model_parts(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    ModelPlace places[64];
    ModelPose pose;
    const int stands = pose_at(L, 2, &pose);
    int count = 0;
    if (in_pass(L, service, pose.view)) {
        const Script *s = script_of(lua_of(L));
        inside++;
        if (stands) stand(service, s, m, &pose);
        count = service->parts(s->owner, m->handle, &pose, places, 64);
        leave_service();
    }
    lua_createtable(L, count, 0);
    for (int i = 0; i < count; i++) {
        lua_createtable(L, 0, 3);
        number_field(L, "x", places[i].x);
        number_field(L, "y", places[i].y);
        number_field(L, "z", places[i].z);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

/* yfm.model.project(view, x, y, z): where that is on the screen, and its depth. */
static int model_project(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    const int view = view_of(L, 1), x = whole_at(L, 2, "x", -0x8000, 0x7FFF), y = whole_at(L, 3, "y", -0x8000, 0x7FFF);
    const int z = whole_at(L, 4, "z", -0x8000, 0x7FFF);
    int sx = 0, sy = 0, depth = 0, there = in_pass(L, service, view);
    if (there) {
        inside++;
        there = service->project(script_of(lua_of(L))->owner, view, x, y, z, &sx, &sy, &depth);
        leave_service();
    }
    if (!there) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, sx);
    lua_pushinteger(L, sy);
    push_depth(L, depth);
    return 3;
}

/* yfm.model.quad(picture, where): the picture over a rectangle of the screen, among the models; whether it is drawn. */
static int model_quad(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Picture *p = picture_at(L, 1);
    ModelQuad quad = {0};
    int given = 0, drawn;
    quad.tint = 0x808080;
    quad.table = MODEL_TABLE_SCENE;
    quad.depth = -1;
    luaL_checktype(L, 2, LUA_TTABLE);
    for (lua_pushnil(L); lua_next(L, 2); lua_pop(L, 1)) {
        const char *key = key_of(L);
        if (common_field(L, key, &quad.tint, &quad.blend, &quad.fade, &quad.table, &quad.depth)) continue;
        if (!strcmp(key, "left")) quad.left = whole_at(L, -1, key, -0x8000, 0x7FFF), given |= 1;
        else if (!strcmp(key, "top")) quad.top = whole_at(L, -1, key, -0x8000, 0x7FFF), given |= 2;
        else if (!strcmp(key, "right")) quad.right = whole_at(L, -1, key, -0x8000, 0x7FFF), given |= 4;
        else if (!strcmp(key, "bottom")) quad.bottom = whole_at(L, -1, key, -0x8000, 0x7FFF), given |= 8;
        else luaL_error(L, "a picture's place has no \"%s\"", key);
    }
    if (given != 15 || quad.depth < 0) return luaL_error(L, "a picture's place has left, top, right, bottom and depth");
    if ((drawn = in_pass(L, service, MODEL_VIEW_SCREEN)) != 0) {
        inside++;
        drawn = service->draw_picture(script_of(lua_of(L))->owner, p->handle, &quad);
        leave_service();
    }
    lua_pushboolean(L, drawn);
    return 1;
}

/* yfm.model.keep_view(on): what the script draws leaves the geometry set for its view, as the field's own drawing does. */
static int model_keep_view(lua_State *L)
{
    (void)ready(L);
    luaL_checktype(L, 1, LUA_TBOOLEAN);
    mine(L)->keep_view = lua_toboolean(L, 1);
    return 0;
}

/* --- an attack's effects -------------------------------------------------- */

/* yfm.model.effect(model, target) or (model, x, z): whether they start. */
static int model_effect(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    const int owner = script_of(lua_of(L))->owner;
    int target = 0, x = 0, z = 0, started;
    if (m->file[0]) { /* the attack's code in a file is the PlayStation's, and nothing can look that over */
        lua_pushboolean(L, 0);
        return 1;
    }
    if (lua_isnoneornil(L, 3)) target = model_at(L, 2)->handle;
    else x = whole_at(L, 2, "x", -0x8000, 0x7FFF), z = whole_at(L, 3, "z", -0x8000, 0x7FFF);
    inside++;
    started = service->effect(owner, m->handle, target, x, z);
    leave_service();
    lua_pushboolean(L, started);
    return 1;
}

/* yfm.model.effect_state(model): {started, hit, done, frames}, nil when it has none on. */
static int model_effect_state(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    Model *m = model_at(L, 1);
    ModelEffect now = {0};
    if (!service->effect_state(script_of(lua_of(L))->owner, m->handle, &now) || !now.on) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 4);
    lua_pushboolean(L, now.started);
    lua_setfield(L, -2, "started");
    lua_pushboolean(L, now.hit);
    lua_setfield(L, -2, "hit");
    lua_pushboolean(L, now.done);
    lua_setfield(L, -2, "done");
    number_field(L, "frames", now.frames);
    return 1;
}

static int model_effect_end(lua_State *L)
{
    const MemoriesLuaModels *service = ready(L);
    const Script *s = script_of(lua_of(L));
    if (s) service->effect_end(s->owner);
    return 0;
}

/* --- save states ---------------------------------------------------------- */

_Static_assert(sizeof(Kept) == 17 * 4 + FILE_NAME, "a kept model has padding");

static int keep(const Script *s, Kept *out)
{
    const MemoriesLuaModels *service = service_of(s->lua);
    int count = 0;
    for (int i = 0; service && i < MODELS; i++) {
        const Model *m = &s->models[i];
        Kept *to = &out[count];
        if (!m->handle) continue;
        memset(to, 0, sizeof(*to));
        if (!service->save(s->owner, m->handle, &to->saved)) continue;
        to->number = i + 1;
        for (int k = 0; k < 3; k++) to->feet[k] = m->feet[k];
        memcpy(to->file, m->file, sizeof(to->file));
        to->measured = m->measured, to->once = m->once, to->percent = m->percent, to->begun = m->begun;
        count++;
    }
    return count;
}

int MemoriesLuaModel_Pack(MemoriesLua *lua, unsigned char *out, size_t room)
{
    const Script *s = script_of(lua);
    Kept kept[MODELS];
    const int32_t count = s ? keep(s, kept) : 0;
    int32_t scenes = 0;
    for (int i = 0; s && i < SCENES; i++) scenes += s->scenes[i].handle != 0;
    if (!count && !scenes) return 1;
    if (room < 8 + (size_t)count * sizeof(*kept) + (scenes ? 8 + (size_t)scenes * sizeof(KeptScene) : 0)) return 0;
    memcpy(out, KEPT_MARK, 4);
    memcpy(out + 4, &count, 4);
    memcpy(out + 8, kept, (size_t)count * sizeof(*kept));
    if (!scenes) return 1;
    out += 8 + (size_t)count * sizeof(*kept);
    memcpy(out, KEPT_SCENES_MARK, 4);
    memcpy(out + 4, &scenes, 4);
    out += 8;
    for (int i = 0; i < SCENES; i++) {
        KeptScene one = {s->scenes[i].number, ""};
        if (!s->scenes[i].handle) continue;
        memcpy(one.file, s->scenes[i].file, sizeof(one.file));
        memcpy(out, &one, sizeof(one));
        out += sizeof(one);
    }
    return 1;
}

void MemoriesLuaModel_Keep(MemoriesLua *lua)
{
    Script *s = script_of(lua);
    if (s) s->kept_count = keep(s, s->kept);
}

/* In the service's place it had, or in `any`: 0 when it could not. */
static int bring_back(Script *s, const MemoriesLuaModels *service, const Kept *from, int any, char *why, size_t why_size)
{
    Model *m;
    ModelSaved saved = from->saved;
    if (from->number < 1 || from->number > MODELS || (m = &s->models[from->number - 1])->handle || !memchr(from->file, 0, FILE_NAME)) return 1;
    if (from->file[0]) { /* its place among the files may be another by now */
        const MemoriesLuaHost *host = MemoriesLua_Host(s->lua);
        m->place = host->model_file ? host->model_file(host->context, from->file, why, why_size) : -1;
        if (m->place < 0) return 0;
        memcpy(m->file, from->file, FILE_NAME);
        saved.model = service->of_mod(m->place);
    }
    if (any) saved.handle = 0; /* its place is another's by now */
    if (!(m->handle = service->restore(s->owner, &saved))) {
        file_done(s, m);
        m->file[0] = '\0';
        return 0;
    }
    m->from_mod = saved.model >= service->of_mod(0);
    for (int k = 0; k < 3; k++) m->feet[k] = from->feet[k];
    m->measured = from->measured != 0;
    m->percent = from->percent < 0 ? 0 : from->percent > 10000 ? 10000 : from->percent;
    m->begun = from->begun != 0;
    if (from->once < 1 || from->once > 9) return 1;
    if (m->begun) m->once = from->once, m->resumed = 1;
    else if (service->play(s->owner, m->handle, from->once, m->percent, 1)) m->once = from->once; /* it was yet to start */
    return 1;
}

/* The .glb files that the script had when the state was made. One that only the state has is read again, under its number. Those
 * it has now stay, but what the state does not have is loose until the script draws or loads it again: its yfm.state may know it no
 * more, and a script that has one at a time would come to its eighth. */
static void scenes_back(Script *s, const KeptScene *kept, int count)
{
    const MemoriesLuaHost *host = MemoriesLua_Host(s->lua);
    for (int i = 0; i < SCENES; i++) {
        s->scenes[i].loose = 1;
        for (int k = 0; k < count; k++) if (kept[k].number == s->scenes[i].number) s->scenes[i].loose = 0;
    }
    for (int k = 0; k < count; k++) {
        char why[512], text[640];
        if (!memchr(kept[k].file, 0, FILE_NAME) || kept[k].number != scene_number(kept[k].file) || scene_place(s, kept[k].number) >= 0) continue;
        if (scene_in(s, kept[k].file, why, sizeof(why))) continue;
        snprintf(text, sizeof(text), "%.63s of the save state could not be loaded again: %s", kept[k].file, why);
        if (host->log) host->log(host->context, text);
    }
}

void MemoriesLuaModel_Restore(MemoriesLua *lua, const unsigned char *from, size_t size)
{
    KeptScene kept_scenes[SCENES];
    int32_t scenes = 0;
    const MemoriesLuaModels *service = service_of(lua);
    int32_t count = 0;
    char why[256];
    Script *s = script_of(lua);
    if (from && size >= 8 && !memcmp(from, KEPT_MARK, 4)) memcpy(&count, from + 4, 4);
    if (count < 0 || count > MODELS || (size_t)count * sizeof(Kept) > (size > 8 ? size - 8 : 0)) count = 0;
    if (from && size >= 8 && !memcmp(from, KEPT_MARK, 4)) {
        const size_t at = 8 + (size_t)count * sizeof(Kept);
        if (size - at >= 8 && !memcmp(from + at, KEPT_SCENES_MARK, 4)) memcpy(&scenes, from + at + 4, 4);
        if (scenes < 0 || scenes > SCENES || (size_t)scenes * sizeof(KeptScene) > (scenes ? size - at - 8 : 0)) scenes = 0;
        if (scenes) memcpy(kept_scenes, from + at + 8, (size_t)scenes * sizeof(KeptScene));
    }
    if (!service || (!s && !count && !scenes)) return;
    if (!s) { /* a new process: the script has loaded none yet */
        if (!(s = calloc(1, sizeof(*s)))) return;
        s->lua = lua;
        s->service = service;
        s->owner = MemoriesLua_Host(lua)->owner;
        s->next = scripts;
        scripts = s;
    }
    if (from) {
        s->kept_count = count;
        if (count) memcpy(s->kept, from + 8, (size_t)count * sizeof(Kept));
        scenes_back(s, kept_scenes, scenes);
    }
    if (passing == s) passing = NULL;
    for (int i = 0; i < MODELS; i++) file_done(s, &s->models[i]);
    memset(s->models, 0, sizeof(s->models));
    inside++;
    for (int i = 0; i < s->kept_count && s->lua; i++) if (bring_back(s, service, &s->kept[i], 0, why, sizeof(why))) s->kept[i].number = 0;
    for (int i = 0; i < PICTURES; i++) {
        Picture *p = &s->pictures[i];
        int w, h;
        if (!p->handle) continue;
        p->handle = p->card ? service->card_picture(s->owner, p->card, &w, &h)
                            : service->picture(s->owner, p->texels, (const uint16_t *)(const void *)(p->texels + (((size_t)p->w + 1) & ~(size_t)1) * (size_t)p->h), p->w, p->h);
        if (p->handle) continue;
        free(p->texels);
        memset(p, 0, sizeof(*p));
    }
    leave_service();
}

void MemoriesLuaModel_RestoreRest(MemoriesLua *lua)
{
    const MemoriesLuaModels *service = service_of(lua);
    Script *s = script_of(lua);
    if (!service || !s) return;
    inside++;
    for (int i = 0; i < s->kept_count && s->lua; i++) {
        const MemoriesLuaHost *host = MemoriesLua_Host(s->lua);
        char why[256] = "it cannot be read, or the mods have too many", text[320];
        if (!s->kept[i].number || bring_back(s, service, &s->kept[i], 1, why, sizeof(why))) continue;
        snprintf(text, sizeof(text), "model %d of the save state could not be loaded again: %s", (int)s->kept[i].number, why);
        if (host->log) host->log(host->context, text);
    }
    s->kept_count = 0;
    leave_service();
}

const luaL_Reg MemoriesLuaModel_Functions[] = {
    {"at", model_at_row},
    {"body", model_body},
    {"bounds", model_bounds},
    {"card_picture", model_card_picture},
    {"draw", model_draw},
    {"effect", model_effect},
    {"effect_end", model_effect_end},
    {"effect_state", model_effect_state},
    {"field", model_field},
    {"frames", model_frames},
    {"free", model_free},
    {"has", model_has},
    {"keep_view", model_keep_view},
    {"load", model_load},
    {"parts", model_parts},
    {"picture", model_picture},
    {"play", model_play},
    {"project", model_project},
    {"quad", model_quad},
    {"record", model_record},
    {"seek", model_seek},
    {"settle", model_settle},
    {"shown", model_shown},
    {"sounds", model_sounds},
    {"speed", model_speed},
    {NULL, NULL}
};
