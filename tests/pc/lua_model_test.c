/* yfm.model (src/pc/mods/lua_model.c) in the mod system: what a script may ask, what reaches the model service, and what
 * comes back after a save state. The service is a stand-in below: it keeps who holds which place with the real one's own
 * code (model_handles.c), and stops the test at a number that the header does not allow. */
#define main original_mods_test
#include "mods_test.c"
#undef main
#include "pc/mods/lua_model.h"
#include "pc/mods/lua_yfm.h"
#include "pc/models/model_handles.h"
#include "pc/platform/menu.h"

#define SCRIPT_OWNER(mod) (MODS_MAX + (mod))

/* --- the stand-in ---------------------------------------------------------- */

static ModelHandles pool = {1, MODEL_SERVICE_MODELS, MODEL_SERVICE_MODELS_EACH, {0}};
static ModelHandles scene_pool = {81, MODEL_SERVICE_SCENES, MODEL_SERVICE_SCENES_EACH, {0}};
static ModelHandles picture_pool = {33, MODEL_SERVICE_PICTURES, MODEL_SERVICE_PICTURES_EACH, {0}};
static struct {
    int model, stance, row, position, speed, queued; /* a row played once goes back to `queued`; one that begins waits in `next` */
    int next, moved;
} held[MODEL_SERVICE_MODELS];
static struct { int w, h, first, last; unsigned colors; } pictures[MODEL_SERVICE_PICTURES];
static int open_owner = -1, open_view, open_restore, passes;
static ModelPose posed;    /* the last drawn or measured */
static ModelQuad quad_seen;
static char calls[4096];   /* a letter for each call, as the tests read them */
static int reads, body_inside; /* as from_inside, of its_body */
static int from_inside; /* the drawing runs something of the game's that calls a script */
static int body_of[4] = {-101, 77, 250, 0}, no_frame, unreadable, nested, effect_on, effect_target, effect_x, effect_z;

static void call(char letter)
{
    const size_t length = strlen(calls);
    if (length < sizeof(calls) - 1) calls[length] = letter, calls[length + 1] = '\0';
}
static int entry(int owner, int handle) { return ModelHandles_Entry(&pool, owner, handle); }
static int row_length(int row) { return row == 9 ? 0 : 8 * row; } /* in frames; it has no row 9 */

static int its_find(int card) { return card < 723 ? card : 0; }
static int its_of_mod(int place) { return 0x8001 + place; }
static int its_load(int owner, int model, int stance)
{
    const int handle = unreadable || model < 1 ? 0 : ModelHandles_Take(&pool, owner, 0);
    assert(stance == 0 || stance == 1);
    call('L');
    if (!handle) return 0;
    memset(&held[handle - 1], 0, sizeof(held[0]));
    held[handle - 1].model = model, held[handle - 1].stance = stance;
    held[handle - 1].row = held[handle - 1].queued = 1, held[handle - 1].speed = 8;
    return handle;
}
static int its_picture(int owner, const uint8_t *texels, const uint16_t *colors, int w, int h)
{
    const int handle = ModelHandles_Take(&picture_pool, owner, 0), wide = (w + 1) & ~1;
    assert(texels && colors && w >= 1 && w <= 256 && h >= 1 && h <= 224);
    if (!handle) return 0;
    pictures[handle - 33].w = w, pictures[handle - 33].h = h;
    pictures[handle - 33].first = texels[0], pictures[handle - 33].last = texels[wide * (h - 1) + w - 1];
    pictures[handle - 33].colors = colors[0] | (unsigned)colors[255] << 16;
    return handle;
}
static int its_card_picture(int owner, int card, int *w, int *h)
{
    static const uint16_t colors[256] = {0};
    static const uint8_t texels[102 * 96] = {9};
    if (card > 722) return 0;
    *w = 102, *h = 96;
    return its_picture(owner, texels, colors, 102, 96);
}
static int its_free(int owner, int handle)
{
    call('F');
    if (handle >= 81) return ModelHandles_Release(&scene_pool, owner, handle) >= 0;
    return handle >= 33 ? ModelHandles_Release(&picture_pool, owner, handle) >= 0 : ModelHandles_Release(&pool, owner, handle) >= 0;
}
static void its_free_owner(int owner)
{
    call('O');
    assert(open_owner != owner); /* its pass is over before */
    for (int i = 0; i < MODEL_SERVICE_MODELS; i++) ModelHandles_Release(&pool, owner, 1 + i);
    for (int i = 0; i < MODEL_SERVICE_PICTURES; i++) ModelHandles_Release(&picture_pool, owner, 33 + i);
    for (int i = 0; i < MODEL_SERVICE_SCENES; i++) ModelHandles_Release(&scene_pool, owner, 81 + i);
}
static int forgot, no_camera;
/* Mods_ModelsForget: the service's own, for every owner there is. */
static void forget_all(void)
{
    call('O');
    for (int i = 0; i < MODEL_SERVICE_MODELS; i++) if (pool.holder[i] > 0) pool.holder[i] = 0; /* not one that is no one's to have */
    memset(picture_pool.holder, 0, sizeof(picture_pool.holder));
    forgot++;
}
static int its_save(int owner, int handle, ModelSaved *out)
{
    const int i = entry(owner, handle);
    if (i < 0) return 0;
    *out = (ModelSaved){handle, held[i].model, held[i].stance, held[i].row, held[i].position, held[i].speed, 0, 0, 4000};
    return 1;
}
static int its_restore(int owner, const ModelSaved *from)
{
    int handle;
    call('R');
    assert(forgot); /* everyone let go before */
    if (unreadable || !(handle = ModelHandles_Take(&pool, owner, from->handle))) return 0;
    memset(&held[handle - 1], 0, sizeof(held[0]));
    held[handle - 1].model = from->model, held[handle - 1].stance = from->stance, held[handle - 1].row = from->row;
    held[handle - 1].queued = from->row; /* it repeats now */
    held[handle - 1].position = from->position, held[handle - 1].speed = from->speed;
    return handle;
}
static int its_play(int owner, int handle, int row, int percent, int once)
{
    const int i = entry(owner, handle);
    assert(i >= 0 && percent >= 0 && percent <= 10000 && (row == -1 || (row >= 1 && row <= 9)));
    if (row == -1) row = 3 + held[i].stance;
    if (!row_length(row)) return 0;
    held[i].speed = 8 * percent / 100;
    if (once && row != 1) held[i].next = row, held[i].queued = 1;
    else held[i].row = held[i].queued = row, held[i].position = 0, held[i].next = 0;
    return 1;
}
static int its_seek(int owner, int handle, int row, int frame)
{
    const int i = entry(owner, handle);
    assert(i >= 0 && (row == -1 || (row >= 1 && row <= 9)) && frame >= 0);
    if (row == -1) row = 3 + held[i].stance;
    if (frame > row_length(row)) return 0;
    held[i].row = held[i].queued = row, held[i].position = frame * 16;
    return 1;
}
static int its_speed(int owner, int handle, int percent)
{
    assert(entry(owner, handle) >= 0 && percent >= 0 && percent <= 10000);
    held[entry(owner, handle)].speed = 8 * percent / 100;
    if (nested) {
        nested = 0;
        Mods_DrawFrame();
    }
    return 1;
}
static int its_row_frames(int owner, int handle, int row)
{
    assert(entry(owner, handle) >= 0);
    return row_length(row == -1 ? 3 + held[entry(owner, handle)].stance : row);
}
static int its_animation(int owner, int handle, ModelAnimation *out)
{
    const int i = entry(owner, handle);
    assert(i >= 0);
    *out = (ModelAnimation){held[i].row, held[i].position, row_length(held[i].row) * 16, 0, 3 + held[i].stance};
    return 1;
}
static int its_sounds(int owner, int handle, ModelSound *out, int most)
{
    assert(entry(owner, handle) >= 0 && most == 64);
    out[0] = (ModelSound){3, 60, 0, 0, 40, 0}, out[1] = (ModelSound){3, 2, 1, 0, 90, 0};
    return 2;
}
static int its_read_record(int owner, int handle, int first, int sectors, void *out)
{
    reads++;
    assert(entry(owner, handle) >= 0 && first >= 0 && sectors > 0 && first + sectors <= 276);
    memset(out, first, (size_t)sectors * 2048);
    return sectors;
}
static int its_begin(int owner, int view, int restore)
{
    assert(open_owner < 0 && (view == 0 || view == 1));
    if (no_frame || (view == 0 && no_camera)) return 0;
    call('(');
    passes++;
    open_owner = owner, open_view = view, open_restore = restore;
    return 1;
}
static void its_end(int owner)
{
    if (open_owner != owner) return;
    call(')');
    open_owner = -1;
}
static void check_pose(const ModelPose *p)
{
    assert(p->view == 0 || p->view == 1);
    assert(abs(p->x) <= 40000000 && abs(p->y) <= 40000000 && abs(p->z) <= 40000000);
    assert(p->yaw >= 0 && p->yaw < 4096 && p->scale >= 0 && p->scale <= 0xFFFF && p->height >= 0 && p->height <= 0x7FFF);
    assert(p->tint <= 0xFFFFFF && p->blend >= 0 && p->blend <= 4 && p->fade >= 0 && p->fade <= 255);
    assert(p->table >= 0 && p->table <= 3 && p->depth >= -1 && p->depth <= 0xFFFF && abs(p->nearer) <= 0xFFFF);
    posed = *p;
}
static int its_draw(int owner, int handle, const ModelPose *pose, ModelBounds *drawn)
{
    const int i = entry(owner, handle);
    assert(i >= 0 && open_owner == owner); /* never a pass of the call's own: the model would move on twice */
    check_pose(pose);
    if (pose->view == 0 && no_camera) return 0; /* and with it nothing in `drawn` */
    call('D');
    if (from_inside) Mods_DamageLife(1, 8000, from_inside, 0);
    assert(entry(owner, handle) == i); /* still there, whatever that did */
    if (held[i].moved != passes) { /* as the game's: to the row's end, and from it back to the queued one */
        held[i].moved = passes;
        if (held[i].next) held[i].row = held[i].next, held[i].next = held[i].position = 0;
        else if ((held[i].position += 16) >= row_length(held[i].row) * 16)
            held[i].position = held[i].queued == held[i].row ? held[i].position > row_length(held[i].row) * 16 ? 16 : held[i].position : 0,
            held[i].row = held[i].queued;
    }
    *drawn = pose->x == 9999 ? (ModelBounds){0, 0, 0, 0, 0} : (ModelBounds){10, 20, 30, 45, 800};
    return 1;
}
static int its_bounds(int owner, int handle, const ModelPose *pose, ModelBounds *out)
{
    assert(entry(owner, handle) >= 0 && open_owner == owner);
    check_pose(pose);
    call('B');
    *out = (ModelBounds){1, 2, 3, 4, 5};
    return 1;
}
static int its_settle(int owner, int handle)
{
    assert(entry(owner, handle) >= 0);
    call('S');
    return 1;
}
static int its_body(int owner, int handle, int yaw, ModelBody *out)
{
    assert(entry(owner, handle) >= 0 && open_owner == owner && yaw >= 0 && yaw < 4096);
    call('Y');
    if (body_inside) Mods_DamageLife(1, 8000, body_inside, 0);
    assert(entry(owner, handle) >= 0);
    *out = (ModelBody){body_of[0], -5, body_of[2], body_of[1], 2};
    return 1;
}
static int its_parts(int owner, int handle, const ModelPose *pose, ModelPlace *out, int most)
{
    assert(entry(owner, handle) >= 0 && open_owner == owner && most >= 60);
    check_pose(pose);
    out[0] = (ModelPlace){1, 2, 3}, out[1] = (ModelPlace){4, 5, 6};
    return 2;
}
static int its_project(int owner, int view, int x, int y, int z, int *sx, int *sy, int *depth)
{
    assert(open_owner == owner && (view == 0 || view == 1));
    assert(x == (short)x && y == (short)y && z == (short)z);
    *sx = 160 + x, *sy = 120 + y, *depth = z;
    return 1;
}
static int its_draw_picture(int owner, int handle, const ModelQuad *q)
{
    assert(ModelHandles_Entry(&picture_pool, owner, handle) >= 0 && open_owner == owner);
    assert(q->tint <= 0xFFFFFF && q->blend >= 0 && q->blend <= 4 && q->fade >= 0 && q->fade <= 255 && q->table >= 0 && q->table <= 3);
    assert(q->depth >= 0 && q->depth <= 0xFFFF && q->left == (int16_t)q->left && q->right == (int16_t)q->right && q->top == (int16_t)q->top && q->bottom == (int16_t)q->bottom);
    call('Q');
    quad_seen = *q;
    return 1;
}
static int its_effect(int owner, int handle, int target, int x, int z)
{
    assert(entry(owner, handle) >= 0 && (!target || entry(owner, target) >= 0) && x == (short)x && z == (short)z);
    effect_on = handle, effect_target = target, effect_x = x, effect_z = z;
    return 1;
}
static int its_effect_state(int owner, int handle, ModelEffect *out)
{
    assert(entry(owner, handle) >= 0);
    *out = (ModelEffect){effect_on == handle, 1, 1, 0, 33};
    return effect_on == handle;
}
static void its_effect_end(int owner) { (void)owner; effect_on = 0; }
/* A quarter turn at a time, and the game's for the rest does not matter here. */
static int lent_to_another;
static int its_lent(void) { return lent_to_another || open_owner >= 0; }
static int its_field(void) { return !no_frame; }
static int its_sine(int a) { return a == 1024 ? 4096 : a == 3072 ? -4096 : a == 512 ? 2896 : 0; }
static int its_cosine(int a) { return a == 0 ? 4096 : a == 2048 ? -4096 : a == 512 ? 2896 : 0; }
/* .glb files: one begins with "glb", and what follows is what of it is left out. */
static ScenePose scene_posed;
static uint32_t scene_size;
static int scene_loads, scene_drawn, not_shown;
static int scene_room = MODEL_SERVICE_SCENES; /* how many of all the mods' fit in their memory */
static int its_load_scene(int owner, const void *bytes, uint32_t size, char *why, int why_size)
{
    const char *text = bytes;
    const int good = size >= 3 && !memcmp(text, "glb", 3), full = ModelHandles_Held(&scene_pool, owner) >= scene_room;
    const int handle = good && !full ? ModelHandles_Take(&scene_pool, owner, 0) : 0;
    call('G');
    scene_loads++;
    scene_size = size;
    if (good && !handle) snprintf(why, (size_t)why_size, "no room: they take too much together");
    else snprintf(why, (size_t)why_size, "%.*s", good ? (size > 40 ? 0 : (int)size - 3) : 20, good ? text + 3 : "it is no .glb file");
    return handle;
}
static int its_draw_scene(int owner, int handle, const ScenePose *pose)
{
    assert(open_owner == owner && ModelHandles_Entry(&scene_pool, owner, handle) >= 0);
    assert(pose->table == MODEL_TABLE_SCENE || pose->table == MODEL_TABLE_FACE);
    call('S');
    scene_drawn = handle;
    scene_posed = *pose;
    return !no_frame;
}
static int its_scene_shown(char *why, int why_size)
{
    snprintf(why, (size_t)why_size, "%s", not_shown ? "Internal resolution is 1x" : "");
    return !not_shown;
}
static const MemoriesLuaModels service = {
    its_find, its_of_mod, its_load, its_picture, its_card_picture, its_free, its_free_owner, its_save, its_restore, its_play,
    its_seek, its_speed, its_row_frames, its_animation, its_sounds, its_read_record, its_begin, its_end, its_draw,
    its_bounds, its_settle, its_body, its_parts, its_project, its_draw_picture, its_effect, its_effect_state,
    its_effect_end, its_lent, its_field, its_sine, its_cosine,
    its_load_scene, its_draw_scene, its_scene_shown};

static void overlay_text(MenuCanvas *canvas, int x, int middle, const char *text, uint32_t rgb, int scale)
{
    (void)canvas, (void)x, (void)middle, (void)text, (void)rgb, (void)scale;
}
static int overlay_width(const char *text, int scale) { return (int)strlen(text) * 6 * scale; }

/* --- the scripts ----------------------------------------------------------- */

static void script_of_mod(const char *id, const char *text)
{
    char path[128];
    const int mod = find(id);
    snprintf(path, sizeof(path), "mods/%s/main.lua", id);
    Mods_SetEnabled(mod, 0);
    write_text(path, text);
    Mods_SetEnabled(mod, 1);
}
static void script(const char *text) { script_of_mod("one", text); }
static void well(void)
{
    static const char *const ids[] = {"one", "two"};
    for (int i = 0; i < 2; i++) {
        if (Mods_Failed(find(ids[i]))) fprintf(stderr, "%s\n", Mods_Status(find(ids[i])));
        assert(!Mods_Failed(find(ids[i])));
    }
    assert(open_owner < 0);
}
static void frames(int n) { while (n--) Mods_DrawFrame(); }
/* `text` in one frame() of a script that has the model `m`. */
static void in_frame(const char *text)
{
    static char all[8192];
    assert(snprintf(all, sizeof(all), "local M = yfm.model local m, done\nlocal function no(f, ...) local ok, why = pcall(f, ...) assert(not ok, 'taken') return why end\n"
                                      "function frame() if done then return end done = true m = M.load(5)\n%s\nend", text) < (int)sizeof(all));
    script(all);
    well();
    calls[0] = '\0';
    frames(1);
    well();
}

/* Nothing before the game is there, nothing in overlay(), and drawing in frame() alone. */
static void moments(void)
{
    static uint32_t pixels[64 * 64];
    MenuCanvas canvas = {pixels, 64, 64, 64, 1};
    int box[4];
    MemoriesLuaModels_Set(NULL);
    script("local ok, why = pcall(yfm.model.load, 5) assert(not ok and why:find('not there yet'), why)");
    well();
    MemoriesLuaModels_Set(&service);
    Mods_ModelsForget = forget_all;
    script("local ok, why = pcall(yfm.model.draw, 1) assert(not ok and why:find('no model 1'), why)\n"
           "function overlay() local ok, why = pcall(yfm.model.load, 5) assert(not ok and why:find('overlay'), why) seen = true end\n"
           "function frame() assert(seen) yfm.log('seen') end");
    Mods_DrawOverlay(&canvas, 1, overlay_text, overlay_width, &box[0], &box[1], &box[2], &box[3]);
    frames(1);
    well();
    /* Loading, playing and asking in an event; not drawing. */
    script("local M = yfm.model\nyfm.on('damage', function() m = M.load(7, 'defense') assert(m == 1 and M.play(m, 'attack') and M.frames(m, 'attack') == 32)\n"
           "for _, f in ipairs{M.draw, M.bounds, M.body, M.parts} do local ok, why = pcall(f, m) assert(not ok and why:find('frame'), why) end\n"
           "local ok, why = pcall(M.project, 'field', 0, 0, 0) assert(not ok and why:find('frame'), why) end)\n"
           "function frame() assert(M.draw(m) == 10) end");
    Mods_DamageLife(1, 8000, 1, 0);
    well();
    assert(held[0].stance == 1);
    frames(1);
    well();
    /* The star: 1 without it. */
    script("local M = yfm.model\nyfm.on('damage', function() a, b, c, d = M.load(7), M.load(7, 1), M.load(7, 2), M.load(7, 'attack')\n"
           "local function row(m) return (select(5, M.at(m))) end\n"
           "assert(row(a) == 3 and row(b) == 3 and row(c) == 4 and row(d) == 3)\n"
           "for _, bad in ipairs{0, 3, -1, 'star', true} do local ok, why = pcall(M.load, 7, bad) assert(not ok, tostring(bad)) end\n"
           "local ok, why = pcall(M.load, 7, 3) assert(why:find('\"star\" is 1 to 2'), why) end)");
    Mods_DamageLife(1, 8000, 1, 0);
    well();
    assert(held[0].stance == 0 && held[1].stance == 0 && held[2].stance == 1 && held[3].stance == 0);
}

/* One pass a frame, whatever is drawn, and it ends with the frame. */
static void one_pass(void)
{
    in_frame("local p = M.picture(3, 2, 'abcdef', ('\\1\\2'):rep(256)) assert(p == 33)\n"
             "M.bounds(m, {view = 'field'}) M.draw(m) M.draw(m, {view = 'screen'}) M.body(m)\n"
             "M.quad(p, {left = 1, top = 2, right = 3, bottom = 4, depth = 5})");
    assert(!strcmp(calls, "L(BDDYQ)") && open_view == 0 && open_restore == 1);
    in_frame("M.keep_view(true) M.draw(m, {view = 'screen'})");
    assert(!strcmp(calls, "L(D)") && open_view == 1 && open_restore == 0);
    in_frame("assert(M.at(m) == 1)"); /* nothing drawn, no pass */
    assert(!strcmp(calls, "L"));
    no_frame = 1; /* the game draws none now */
    in_frame("assert(M.draw(m) == nil and M.bounds(m) == nil and M.body(m) == nil and #M.parts(m) == 0 and M.project('field', 1, 2, 3) == nil)");
    no_frame = 0;
    no_camera = 1; /* before the first duel: the screen's view alone */
    in_frame("assert(M.draw(m) == nil and M.bounds(m) == nil and M.project('field', 1, 2, 3) == nil and M.body(m) and M.draw(m) == nil and M.draw(m, {view = 'screen'}))");
    assert(!strcmp(calls, "L(YD)"));
    no_camera = 0;
    /* A frame inside that of another, as when a script calls what runs the game on: the outer pass is over before, and the outer script may go on. */
    script_of_mod("two", "local m function frame() m = m or yfm.model.load(8) yfm.model.draw(m) end");
    script("local M, n = yfm.model, 0 local m function frame() n = n + 1 if n == 1 then m = M.load(5) M.draw(m) M.speed(m, 100) M.draw(m) else M.draw(m) end end");
    calls[0] = '\0';
    nested = 1;
    frames(1);
    well();
    assert(!strcmp(calls, "L(D)(D)L(D)(D)(D)")); /* one draws; then inside it one's own frame and two's; one again; two's */
    script_of_mod("two", "");
}

/* What a place says is what the service gets, and what it cannot say. */
static void places(void)
{
    in_frame("local l, t, r, b, near = M.draw(m, {x = -1.9, y = 2, z = 1000000, yaw = -1024, scale = 0, height = 32767, tint = 0x102030,\n"
             " blend = 'subtract', fade = 255, table = 'face', depth = 65535, nearer = 4, view = 'screen', leave_out = true})\n"
             "assert(l == 10 and t == 20 and r == 30 and b == 45 and near == 200)");
    assert(posed.x == -1 && posed.y == 2 && posed.z == 1000000 && posed.yaw == 3072 && posed.scale == 0 && posed.height == 32767);
    assert(posed.tint == 0x102030 && posed.blend == MODEL_BLEND_SUBTRACT && posed.fade == 255 && posed.table == MODEL_TABLE_FACE);
    assert(posed.depth == 65535 && posed.nearer == 4 && posed.leave_out == 1 && posed.view == MODEL_VIEW_SCREEN);
    in_frame("M.draw(m)");
    assert(!posed.x && !posed.y && !posed.z && !posed.yaw && posed.scale == 4096 && posed.height == 4096 && posed.tint == 0x808080);
    assert(!posed.blend && !posed.fade && posed.table == MODEL_TABLE_SCENE && posed.depth == MODEL_OWN_DEPTH && !posed.nearer && !posed.leave_out && !posed.view);
    in_frame("assert(M.draw(m, {x = 9999}) == nil)\n"
             "local bad = {{x = 0/0}, {x = 1/0}, {x = -1/0}, {x = 1000001}, {x = 1e300}, {x = math.mininteger}, {x = '1'}, {x = true}, {y = {}},\n"
             " {scale = -1}, {scale = 65536}, {height = 32768}, {height = -1}, {tint = -1}, {tint = 0x1000000}, {fade = 256}, {fade = -1}, {blend = 2},\n"
             " {blend = 'added'}, {table = 4}, {table = -1}, {table = 'sky'}, {table = 1}, {depth = -1}, {depth = 65536}, {nearer = 1 << 40}, {view = 'side'},\n"
             " {view = 0}, {yaw = 0/0}, {colour = 1}, {1, 2, 3}, {[true] = 1}, 5, 'x', {left = 1}}\n"
             "for i, w in ipairs(bad) do for _, f in ipairs{M.draw, M.bounds, M.parts} do no(f, m, w) end end\n"
             "assert(no(M.draw, m, {colour = 1}):find('no \"colour\"') and no(M.draw, m, {x = 0/0}):find('\"x\" is %-1000000 to 1000000'))\n"
             "for _, n in ipairs{0, -1, 13, 33, 2, 0/0, 1/0, 1 << 60, 'x', {}, print} do for _, f in ipairs{M.draw, M.bounds, M.body, M.parts, M.at,\n"
             " M.settle, M.sounds, M.effect_state, M.free} do no(f, n) end no(M.play, n, 1) no(M.seek, n, 1, 1) no(M.speed, n, 1) no(M.effect, m, n) end\n"
             "for _, f in pairs(M) do if f ~= M.effect_end and f ~= M.field and f ~= M.shown then no(f) end end assert(M.field() == true)\n"
             "for _, r in ipairs{0, 10, -1, 'walk', 0/0, {}} do no(M.play, m, r) no(M.frames, m, r) no(M.seek, m, r, 0) end\n"
             "no(M.play, m, 1, -1) no(M.play, m, 1, 10001) no(M.seek, m, 1, -1) no(M.seek, m, 1, 65536) no(M.speed, m, -1) no(M.speed, m, 1 << 33)\n"
             "no(M.project, 'field', 32768, 0, 0) no(M.project, 'field', 0, 0/0, 0) no(M.project, 1, 0, 0, 0) no(M.load, 0) no(M.load, 5, 'both')\n"
             "no(M.effect, m, 40000, 0) no(M.effect, m, 0, -40000) no(M.keep_view, 1) no(M.body, m, 1/0)\n"
             "no(M.record, m, 276, 1) no(M.record, m, 0, 277) no(M.record, m, 275, 2) no(M.record, m, -1, 1) no(M.record, m, 0, 0)");
}

/* "stand": its body over the place, worked out as 3D Monsters does, from one measure. */
static void standing(void)
{
    static const int yaws[] = {0, 2048, 1024, 512};
    char text[256];
    for (int i = 0; i < 4; i++) {
        const int c = its_cosine(yaws[i]), s = its_sine(yaws[i]), scale = 1111, height = 2000;
        const int x = -101 * scale / 4096, y = 77 * scale / 4096, z = 250 * scale / 4096;
        snprintf(text, sizeof(text), "M.draw(m, {stand = true, x = 100, y = -7, z = 30, yaw = %d, scale = 1111, height = 2000}) M.draw(m, {stand = true})", yaws[i]);
        in_frame(text);
        assert(!strcmp(calls, "L(BYSDD)")); /* measured once, and put back */
        assert(posed.x == 101 && posed.y == -77 && posed.z == -250);
        snprintf(text, sizeof(text), "M.draw(m, {stand = true, x = 100, y = -7, z = 30, yaw = %d, scale = 1111, height = 2000})", yaws[i]);
        in_frame(text);
        assert(posed.x == 100 - (c * x + s * z) / 4096 && posed.y == -7 - y * height / 4096 && posed.z == 30 - (c * z - s * x) / 4096);
    }
    in_frame("M.draw(m, {stand = false, x = 5})");
    assert(!strcmp(calls, "L(D)") && posed.x == 5);
    in_frame("body = M.parts(m, {stand = true}) assert(#body == 2 and body[2].x == 4 and body[2].y == 5 and body[2].z == 6)");
}

/* The rest of what it gives, and the pictures. */
static void answers(void)
{
    in_frame("local row, at, length, stopped, attack = M.at(m) assert(row == 1 and at == 0 and length == 8 and stopped == false and attack == 3)\n"
             "assert(M.play(m, 2, 50) and M.at(m) == 2 and not M.play(m, 9) and M.seek(m, 2, 16) and not M.seek(m, 2, 17) and select(2, M.at(m)) == 16 and M.seek(m, 2, 5.75) and select(2, M.at(m)) == 5 and M.frames(m, 9) == 0 and not M.seek(m, 9, 0))\n"
             "local x, y, z, feet = M.body(m, 4096) assert(x == -101 and y == -5 and z == 250 and feet == 77)\n"
             "local sx, sy, d = M.project('screen', 5, -6, 7) assert(sx == 165 and sy == 114 and d == 1.75)\n"
             "local s = M.sounds(m) assert(#s == 2 and s[1].row == 3 and s[1].note == 60 and s[1].when == 2.5 and not s[1].voice and s[2].voice)\n"
             "local r = M.record(m, 7, 2) assert(#r == 4096 and r:byte() == 7 and r:byte(-1) == 7 and #M.record(m, 0, 276) == 565248)\n"
             "assert(M.effect(m, -30, 40) and M.effect_state(m).started and M.effect_state(m).frames == 33) M.effect_end() assert(M.effect_state(m) == nil)\n"
             "assert(M.load('own') == 2 and select(2, M.load('other')):find('no model other') and select(2, M.load(5000)):find('no model'))\n"
             "assert(M.effect(m, 2))");
    assert(held[0].speed == 4 && held[1].model == 0x8001 + 3 && effect_target == 2 && !effect_x);
    in_frame("local colors = {} for i = 1, 256 do colors[i] = string.pack('<I2', i == 256 and 0x8001 or 0x1234) end colors = table.concat(colors)\n"
             "local p = M.picture(3, 2, 'abcdef', colors) assert(p == 33)\n"
             "local q, w, h = M.card_picture(9) assert(q == 34 and w == 102 and h == 96 and M.card_picture(5000) == nil)\n"
             "M.quad(p, {left = -10, top = 0, right = 20, bottom = 30, depth = 100, tint = 1, blend = 'add', fade = 9, table = 'face'})\n"
             "for _, w in ipairs{{left = 1, top = 1, right = 1, depth = 1}, {left = 1, top = 1, right = 1, bottom = 1}, {left = 32768, top = 1, right = 1, bottom = 1, depth = 1}, {left = 1, top = -32769, right = 1, bottom = 1, depth = 1},\n"
             " {left = 1, top = 1, right = 1, bottom = 1, depth = 1, x = 1}, {}} do no(M.quad, p, w) end\n"
             "no(M.quad, m, {}) no(M.draw, p) no(M.quad, 35, {left = 1, top = 1, right = 1, bottom = 1, depth = 1}) no(M.quad, p)\n"
             "for _, a in ipairs{{0, 2, '', colors}, {257, 1, ('x'):rep(257), colors}, {1, 225, ('x'):rep(225), colors}, {3, 2, 'abcde', colors}, {3, 2, 'abcdefg', colors},\n"
             " {3, 2, 'abcdef', 'x'}, {3, 2, 'abcdef'}, {3, 0/0, 'abcdef', colors}} do no(M.picture, table.unpack(a)) end\n"
             "M.free(p) no(M.free, p) assert(M.picture(256, 224, ('x'):rep(57344), colors) == 33)");
    assert(quad_seen.left == -10 && quad_seen.right == 20 && quad_seen.bottom == 30 && quad_seen.depth == 100 && quad_seen.tint == 1);
    assert(quad_seen.blend == MODEL_BLEND_ADD && quad_seen.fade == 9 && quad_seen.table == MODEL_TABLE_FACE);
    assert(pictures[1].first == 9 && pictures[0].w == 256);
    in_frame("local colors = ('\\1\\2'):rep(256) assert(M.picture(3, 2, 'abcdef', colors) == 33)");
    assert(pictures[0].first == 'a' && pictures[0].last == 'f' && pictures[0].colors == 0x02010201);
    /* Past the screen's edges, as far as a corner goes. */
    in_frame("local p = M.card_picture(9) M.quad(p, {left = -32768, top = -1500, right = 32767, bottom = 1500, depth = 1}) M.free(p)");
    assert(quad_seen.left == -32768 && quad_seen.top == -1500 && quad_seen.right == 32767 && quad_seen.bottom == 1500);
    /* Whether a number is still one. */
    in_frame("local p = M.card_picture(9) assert(M.has(m) and M.has(p) and not M.has(2) and not M.has(p + 1))\n"
             "for _, n in ipairs{0, -1, 13, 32, 57, 1 << 30, -(1 << 30)} do assert(M.has(n) == false) end no(M.has, 0/0) no(M.has, 'x') no(M.has)\n"
             "M.free(m) M.free(p) assert(not M.has(m) and not M.has(p))");
    /* A depth goes from one call into another. */
    in_frame("local p = M.card_picture(9) M.quad(p, {left = 0, top = 0, right = 9, bottom = 9, depth = select(3, M.project('screen', 0, 0, 402))}) M.free(p)");
    assert(quad_seen.depth == 100);
    /* As many as there are, and no more; a place given back is used again. */
    in_frame("for i = 2, 12 do assert(M.load(i) == i) end local none, why = M.load(5) assert(not none and why:find('12'))\n"
             "M.free(4) no(M.draw, 4) assert(M.load(9) == 4)");
    in_frame("for i = 1, 24 do assert(M.card_picture(i) == 32 + i) end local none, why = M.card_picture(1) assert(not none and why:find('24'))");
    unreadable = 1;
    in_frame("assert(m == nil and select(2, M.load(5)):find('could not')) no(M.draw, 1)");
    unreadable = 0;
    in_frame("assert(m == 1)"); /* what failed left no place taken */
}

static void save_state(void);
static void load_state(void);
/* What the calls take counts: a script cannot hold a frame for seconds. */
static void budget(void)
{
    script("local m function frame() m = m or yfm.model.load(5) while true do pcall(yfm.model.draw, m) end end");
    calls[0] = '\0';
    frames(1);
    assert(Mods_Failed(find("one")) && strstr(Mods_Status(find("one")), "instructions") && open_owner < 0);
    assert(strlen(calls) < 800 && strlen(calls) > 300);
    script("function frame() while true do pcall(function() yfm.model.free(yfm.model.load(5)) end) end end");
    calls[0] = '\0';
    frames(1);
    assert(Mods_Failed(find("one")) && strlen(calls) < 100);
    script("local M = yfm.model function frame() for i = 1, 12 do assert(M.load(i)) end end"); /* all it can have, in one */
    frames(1);
    well();
    /* A mod's record is read whole, whatever is asked for, the disc's by its sectors. */
    script("function frame() local m = yfm.model.load('own') while true do pcall(yfm.model.record, m, 275, 1) end end");
    reads = 0;
    frames(1);
    assert(Mods_Failed(find("one")) && reads > 2 && reads < 8);
    script("function frame() local m, n = yfm.model.load(5), yfm.model.load(6) for _ = 1, 20 do yfm.model.record(m, 224, 51) end end");
    reads = 0;
    frames(1);
    assert(!Mods_Failed(find("one")) && reads == 20);
    script("yfm.state = {} function frame() local s = yfm.state if not s.m then s.m = yfm.model.load('own') end while again do pcall(yfm.model.record, s.m, 275, 1) end end\n"
           "function reset() again = true end");
    frames(1);
    save_state();
    load_state();
    reads = 0;
    frames(1);
    assert(Mods_Failed(find("one")) && reads > 2 && reads < 8); /* after a load too */
}

/* A long work (yfm.work): it loads and asks, a few models in each frame, and draws nothing. */
static void in_a_work(void)
{
    int loads = 0, most = 0;
    script("local M = yfm.model yfm.state = {got = {}}\n"
           "function frame() local got = yfm.state.got if not begun then begun = true\n"
           " yfm.work(function() for i = 1, 12 do got[i] = assert(M.load(i)) end\n"
           "  for _, name in ipairs{'draw', 'bounds', 'body', 'parts'} do local ok, why = pcall(M[name], got[1]) assert(not ok and why:find('not in a work'), why) end\n"
           "  local p = M.card_picture(9) for _, f in ipairs{function() M.project('field', 0, 0, 0) end, function() M.quad(p, {left = 0, top = 0, right = 9, bottom = 9, depth = 1}) end} do\n"
           "   local ok, why = pcall(f) assert(not ok and why:find('not in a work'), why) end\n"
           "  assert(M.play(got[2], 2) and M.at(got[2]) == 2 and M.seek(got[2], 2, 5) and M.frames(got[2], 2) == 16 and #M.sounds(got[2]) == 2 and M.has(got[12]))\n"
           "  assert(#M.record(got[3], 0, 2) == 4096 and M.effect(got[1], got[2])) M.effect_end() M.free(p) M.free(got[12]) got[12] = nil return 11\n"
           " end, function(n) assert(n == 11 and not pcall(M.draw, got[1])) all = true end) end\n"
           " if got[1] then M.draw(got[1]) end if all then yfm.share('all', #got) end end\n"
           "function reset() again = true for i, n in pairs(yfm.state.got) do assert(M.has(n)) end end");
    for (int f = 0; f < 12; f++) {
        int here = 0;
        calls[0] = '\0';
        frames(1);
        well();
        for (const char *c = calls; *c; c++) here += *c == 'L';
        loads += here;
        if (here > most) most = here;
        if (f == 1) { /* in the middle of it: the ones that are there come back, and the work does not go on */
            save_state();
            load_state();
            well();
            loads = ModelHandles_Held(&pool, SCRIPT_OWNER(find("one")));
            assert(loads > 2 && loads < 9 && Mods_WorksUnderWay() == 0);
            frames(3);
            well();
            assert(ModelHandles_Held(&pool, SCRIPT_OWNER(find("one"))) == loads);
            script("yfm.state = {got = {}} local M = yfm.model function frame() if begun then return end begun = true yfm.work(function() for i = 1, 12 do yfm.state.got[i] = assert(M.load(i)) end end,\n"
                   " function() done = true end) end yfm.on('turn', function() assert(done) end)");
            loads = most = 0;
        }
    }
    assert(loads == 12 && most >= 1 && most <= 3); /* 25,000 instructions a frame, 12,000 a load */
    Mods_TurnBegan(0);
    well();
    /* A mod's record, read whole each time, holds the work back and no frame: a debt for the next ones. */
    script("local M = yfm.model function frame() if begun then return end begun = true yfm.work(function() local m = M.load('own') for i = 1, 8 do M.record(m, 275, 1) end over = true end) end\n"
           "yfm.on('turn', function() assert(over) end)");
    reads = most = 0;
    for (int f = 0; f < 16; f++) {
        const int before = reads;
        frames(1);
        if (reads - before > most) most = reads - before;
    }
    assert(reads == 8 && most == 1);
    Mods_TurnBegan(0);
    well();
    script("");
}

/* All of it goes back however the script ends, and another's stays. */
static void endings(void)
{
    static const char *const how[] = {"error('over')", "while true do end", ""};
    const int one = find("one"), two = find("two");
    script_of_mod("two", "local m function frame() m = m or yfm.model.load(8) assert(m == 1) yfm.model.draw(m) end");
    for (int i = 0; i < 3; i++) {
        char text[512];
        snprintf(text, sizeof(text), "local M, n = yfm.model, 0 function frame() n = n + 1 if n == 1 then a, b, p = M.load(5), M.load(6), M.card_picture(1) assert(a == 1 and b == 2) end\n"
                                     "M.draw(b) if n == 3 then %s end end", how[i]);
        script(text);
        frames(2);
        well();
        assert(ModelHandles_Held(&pool, SCRIPT_OWNER(one)) == 2 && ModelHandles_Held(&picture_pool, SCRIPT_OWNER(one)) == 1);
        calls[0] = '\0';
        frames(1);
        assert(Mods_Failed(one) == (i < 2) && open_owner < 0);
        if (i < 2) assert(!strncmp(calls, "(D)O", 4)); /* the pass first */
        if (i == 2) Mods_SetEnabled(one, 0);
        assert(!ModelHandles_Held(&pool, SCRIPT_OWNER(one)) && !ModelHandles_Held(&picture_pool, SCRIPT_OWNER(one)));
        assert(ModelHandles_Held(&pool, SCRIPT_OWNER(two)) == 1 && !Mods_Failed(two));
        frames(1);
        assert(!Mods_Failed(two));
        Mods_SetEnabled(one, 0);
    }
    /* Another's number is its own: "one" frees its model 1, and the other's stays. */
    script("function frame() if not d then d = yfm.model.load(5) yfm.model.free(d) assert(not pcall(yfm.model.free, d)) end end");
    frames(2);
    well();
    assert(ModelHandles_Held(&pool, SCRIPT_OWNER(two)) == 1);
    script_of_mod("two", "");
    /* Out of a script that ended inside its own call: nothing more is taken. */
    script("function frame() yfm.model.load(5) yfm.act.heal(0, 1) end");
}

/* A function of the game that drawing runs may be a script's: it gets nothing of yfm.model there, and one that fails there ends
 * once the drawing is done. */
static void inside_a_call(void)
{
    const int one = find("one");
    script("local M, m = yfm.model function frame() m = m or M.load(5) M.draw(m, {stand = true}) end\n"
           "yfm.on('damage', function(e) if e.amount == 2 then error('in there') end\n"
           " for _, f in ipairs{M.draw, M.bounds, M.free, M.at} do local ok, why = pcall(f, m) assert(not ok and why:find('middle'), why) end\n"
           " assert(not pcall(M.load, 6)) end)");
    from_inside = 1;
    frames(2);
    well();
    assert(ModelHandles_Held(&pool, SCRIPT_OWNER(one)) == 1);
    from_inside = 2;
    calls[0] = '\0';
    frames(1);
    from_inside = 0;
    assert(Mods_Failed(one) && !strcmp(calls, "(D)O") && open_owner < 0 && !ModelHandles_Held(&pool, SCRIPT_OWNER(one)));
    /* The same out of what only measures: the place that body works in is the game's own as soon as the pass is over. */
    script("local M, m = yfm.model function frame() m = m or M.load(5) M.draw(m) if bodies then M.body(m) end bodies = true end\n"
           "yfm.on('damage', function(e) if e.amount == 2 then error('in there') end end)");
    frames(1);
    body_inside = 2;
    calls[0] = '\0';
    frames(1);
    body_inside = 0;
    assert(Mods_Failed(one) && !strcmp(calls, "(DY)O") && open_owner < 0 && !ModelHandles_Held(&pool, SCRIPT_OWNER(one)));
    script("function frame() if not m then m = yfm.model.load(5) assert(m == 1) end end\n"
           "yfm.on('damage', function(e) local ok, why = pcall(yfm.model.free, m) assert(ok or why:find('middle'), why) freed = ok end) yfm.on('turn', function() assert(not freed) end)");
    frames(2);
    lent_to_another = 1; /* in the middle of a C mod's drawing */
    Mods_DamageLife(1, 8000, 1, 0);
    lent_to_another = 0;
    Mods_TurnBegan(0);
    well();
}

/* --- save states ----------------------------------------------------------- */

static unsigned char kept[MEMORIES_LUA_STATE_SIZE];
static const char *whose = "one"; /* the state that is in it */
static void copy_state(int owner, void *data, size_t size, unsigned version, void *back)
{
    (void)version;
    if (owner != find(whose)) return;
    assert(size == sizeof(kept));
    memcpy(back ? data : kept, back ? kept : data, size);
}
static void save_state(void)
{
    MemoriesModEvent event = {MEMORIES_EVENT_SAVE, MEMORIES_BEFORE, 0, 0, 0, 0, 0};
    Mods_Dispatch(&event);
    Mods_VisitState(copy_state, NULL);
}
static void load_state(void)
{
    Mods_VisitState(copy_state, kept);
    forgot = 0;
    Mods_Reset();
    assert(forgot == 1);
}

static void states(void)
{
    static const char keeps[] =
        "yfm.state = {} local M = yfm.model\n"
        "function reset() resets = (resets or 0) + 1 if yfm.state.b then row, at = M.at(yfm.state.b) end end\n"
        "function frame() local s = yfm.state if not s.a then s.a, s.b = M.load(5), M.load(6, 'defense') M.play(s.b, 2) end\n"
        "M.draw(s.a) M.draw(s.b, {stand = true}) end";
    const int one = find("one"), two = find("two");
    int row = 0, position = 0;
    script_of_mod("two", "local m function frame() m = m or yfm.model.load(8) yfm.model.draw(m) end"); /* with no yfm.state */
    script(keeps);
    frames(5);
    well();
    save_state();
    for (int i = 0; i < MODEL_SERVICE_MODELS; i++)
        if (pool.holder[i] == SCRIPT_OWNER(one) + 1 && held[i].model == 6) row = held[i].row, position = held[i].position;
    assert(row == 2 && position == 5 * 16);
    frames(7);
    calls[0] = '\0';
    load_state();
    well();
    /* Every owner let go before the first came back, and the two scripts have what they had. */
    assert(!strcmp(calls, "ORRR"));
    assert(ModelHandles_Held(&pool, SCRIPT_OWNER(one)) == 2 && ModelHandles_Held(&pool, SCRIPT_OWNER(two)) == 1);
    for (int i = 0; i < MODEL_SERVICE_MODELS; i++)
        if (pool.holder[i] == SCRIPT_OWNER(one) + 1 && held[i].model == 6) assert(held[i].row == 2 && held[i].position == position && held[i].stance == 1);
    calls[0] = '\0';
    frames(1);
    well();
    assert(!strchr(calls, 'B')); /* where it stands is in the state */

    /* The same in a new process: the script begun again, and other places given out: its numbers stay 1 and 2. */
    script_of_mod("two", "");
    script("yfm.state = {} assert(yfm.model)");
    script(keeps);
    assert(!ModelHandles_Held(&pool, SCRIPT_OWNER(one)));
    for (int i = 0; i < 3; i++) ModelHandles_Refuse(&pool, i); /* the very places the state names, not to be had any more */
    load_state();
    assert(ModelHandles_Held(&pool, SCRIPT_OWNER(one)) == 2);
    frames(3);
    well();
    save_state(); /* now in places another will have */
    for (int i = 0; i < 3; i++) pool.holder[i] = 0;
    script(keeps);
    load_state();
    frames(1);
    well();

    /* A place that another script has now goes to none that asks for its own: only the first of these three moves. */
    whose = "two";
    script("");
    script_of_mod("two", "yfm.state = {} local M = yfm.model function frame() local s = yfm.state if not s.a then s.a, s.b, s.c = M.load(5), M.load(6), M.load(7) end end");
    frames(1);
    well();
    assert(held[0].model == 5 && held[1].model == 6 && held[2].model == 7);
    save_state();
    script_of_mod("two", "yfm.state = {} assert(yfm.model)");
    script("local m function frame() m = m or yfm.model.load(8) end");
    frames(1);
    assert(held[0].model == 8);
    load_state();
    well();
    assert(ModelHandles_Held(&pool, SCRIPT_OWNER(two)) == 3 && ModelHandles_Held(&pool, SCRIPT_OWNER(one)) == 1);
    assert(held[0].model == 8 && held[1].model == 6 && held[2].model == 7 && held[3].model == 5);
    script_of_mod("two", "");
    whose = "one";

    /* Its pictures are the run's: the same after a load, by the same numbers. */
    script("yfm.state = {} local M, p, q = yfm.model function frame() if not p then p, q = M.picture(3, 2, 'abcdef', ('\\1\\2'):rep(256)), M.card_picture(9) end\n"
           "assert(p == 33 and q == 34 and M.quad(p, {left = 1, top = 1, right = 2, bottom = 2, depth = 1}) and M.quad(q, {left = 1, top = 1, right = 2, bottom = 2, depth = 1})) end");
    frames(1);
    save_state();
    memset(pictures, 0, sizeof(pictures));
    load_state();
    frames(1);
    well();
    assert(pictures[0].first == 'a' && pictures[0].last == 'f' && pictures[0].colors == 0x02010201 && pictures[1].first == 9);

    /* A script that took its yfm.state away has them all the same. */
    script("yfm.state = {} local M, m = yfm.model function frame() if not m then m = M.load(5) yfm.state = nil end M.draw(m) end");
    frames(2);
    save_state();
    load_state();
    frames(1);
    well();

    /* A model the script did not have as the state was made is gone, and is said to be. */
    script("yfm.state = {} local M, c = yfm.model function reset() ok, why = pcall(M.at, c) assert(not ok and why:find('yfm.state'), why) assert(not M.has(c) and M.has(1) and M.at(1)) M.free(1) end\n"
           "function frame() if not yfm.state.a then yfm.state.a = M.load(5) elseif late and not c then c = M.load(6) end end\nyfm.on('damage', function() late = true end)");
    frames(1);
    save_state();
    Mods_DamageLife(1, 8000, 1, 0);
    frames(1);
    assert(ModelHandles_Held(&pool, SCRIPT_OWNER(one)) == 2);
    load_state();
    well();
    assert(!ModelHandles_Held(&pool, SCRIPT_OWNER(one)));

    script_of_mod("two", "");
    /* One that cannot be read again: said in the log, its number is no model's. */
    script(keeps);
    frames(1);
    save_state();
    script("yfm.state = {} function reset() assert(yfm.state.a == 1 and not pcall(yfm.model.at, 1)) end");
    unreadable = 1;
    load_state();
    unreadable = 0;
    well();
    /* A damaged list brings nothing back, and hurts nothing. */
    for (int i = 0; i < 6; i++) {
        uint32_t length;
        int32_t bad[] = {13, -1, 0x7FFFFFFF, 1, 1, 1};
        int32_t odd[] = {0, 0, 0, 0, 13, -4};
        script("yfm.state = {} function frame() if not yfm.state.a then yfm.state.a = yfm.model.load(5) end end");
        frames(1);
        save_state();
        memcpy(&length, kept + 4, 4);
        assert(!memcmp(kept + 8 + length, "YFMM", 4));
        memcpy(kept + 8 + length + 4, &bad[i], 4);
        if (i >= 3) memcpy(kept + 8 + length + 8, &odd[i], 4);
        load_state();
        well();
        assert(!ModelHandles_Held(&pool, SCRIPT_OWNER(one)));
    }
    /* No room beside a full table: said, not cut. */
    script("yfm.state = {} yfm.on('damage', function() yfm.model.load(5) yfm.state.s = ('x'):rep(65500) end)");
    save_state();
    well();
    Mods_DamageLife(1, 8000, 1, 0);
    save_state();
    assert(Mods_Failed(one) && strstr(Mods_Status(one), "models"));
}

/* A file of the mod's own folder: looked over before the service hears of it, read again after a state, and with no effects. */
static int looked_over;
static int look(const unsigned char *data, size_t bytes, size_t room, int pages, char *why, size_t why_size)
{
    looked_over++;
    assert(bytes == 96 * 2048 && room == 0x35000 && !pages && !data[bytes - 1]); /* a short file has zeros after it */
    if (memcmp(data, "good", 4)) snprintf(why, why_size, "not good");
    return !memcmp(data, "good", 4);
}
static void files(void)
{
    Mods_SetModelCheck(look);
    make_dir("mods/one/models");
    write_text("mods/one/models/a.mrg", "good, the first");
    write_text("mods/one/models/b.mrg", "good, the second");
    write_text("mods/one/bad.mrg", "bad");
    write_text("mods/two/two.mrg", "good, but another's");
    /* Names: the script's own first, then its file, then another's, the later mod's of two. */
    in_frame("assert(M.load('own') == 2 and M.load('others:own') == 3) yfm.share('names', 1)");
    assert(held[1].model == 0x8001 + 3 && held[2].model == 0x8001);
    Mods_TurnBegan(0);
    assert(!Mods_Failed(find("others")) && ModelHandles_Held(&pool, SCRIPT_OWNER(find("others"))) == 6);
    {
        static const int expected[6] = {0x8001, 0x8001 + 3, 0x8001 + 4, 0x8001 + MODS_MODEL_FILE_FIRST, 0x8001 + 2, 0x8001};
        int k = 0;
        for (int i = 0; i < MODEL_SERVICE_MODELS; i++)
            if (pool.holder[i] == SCRIPT_OWNER(find("others")) + 1) assert(held[i].model == expected[k++]);
        its_free_owner(SCRIPT_OWNER(find("others")));
        Mods_ModelFileDone(MODS_MODEL_FILE_FIRST);
    }
    looked_over = 0;
    in_frame("local a, b, c = M.load('models/a.mrg'), M.load('models/b.mrg', 'defense'), M.load('models/a.mrg') assert(a == 2 and b == 3 and c == 4)\n"
             "local function why(...) local none, w = M.load(...) assert(none == nil) return w end\n"
             "assert(why('bad.mrg') == 'not good' and why('none.mrg'):find('no model none.mrg') and why('../two/two.mrg'):find('no such file') and why(('x'):rep(64)):find('63'))\n"
             "for _, f in ipairs{'', 'models', '/etc/passwd', 'models/../../two/two.mrg', '..\\\\two\\\\two.mrg', 'C:/x.mrg'} do assert(why(f), f) end\n"
             "assert(M.effect(a, m) == false and M.effect(m, a) and M.load('own') == 5)\n"
             "M.play(a, 2)");
    assert(held[1].model == 0x8001 + MODS_MODEL_FILE_FIRST && held[2].model == held[1].model + 1 && held[3].model == held[1].model && held[2].stance == 1);
    assert(looked_over == 3); /* each once */
    assert(Mods_ModelSector(MODS_MODEL_FILE_FIRST) > 0 && Mods_ModelSector(MODS_MODEL_FILE_FIRST + 63) < 0 && Mods_ModelSector(MODS_MODEL_FILE_FIRST + 64) < 0);
    {
        static unsigned char sector[2048];
        assert(Mods_ModelRead(Mods_ModelSector(MODS_MODEL_FILE_FIRST), 1, sector) == 1 && !strcmp((char *)sector, "good, the first"));
        write_text("mods/one/models/a.mrg", "good, but not as it was");
        assert(!Mods_ModelRead(Mods_ModelSector(MODS_MODEL_FILE_FIRST), 1, sector) && Mods_ModelSector(MODS_MODEL_FILE_FIRST) < 0); /* never one that was not looked over */
    }
    script("");
    assert(Mods_ModelSector(MODS_MODEL_FILE_FIRST + 1) < 0); /* they go with the script */
    /* Changed as the game runs, to one as long: loaded again it is the new one. */
    script("local M = yfm.model function frame() assert(M.load('models/b.mrg')) end");
    frames(1);
    write_text("mods/one/models/b.mrg", "good, the seconD");
    frames(1);
    well();
    {
        static unsigned char sector[2048];
        assert(Mods_ModelRead(Mods_ModelSector(MODS_MODEL_FILE_FIRST + 1), 1, sector) == 1 && !strcmp((char *)sector, "good, the seconD"));
        assert(!Mods_ModelRead(Mods_ModelSector(MODS_MODEL_FILE_FIRST), 1, sector)); /* the model that was loaded from the old one */
    }
    /* A state, and a new process that asks for its files in another order. */
    script("yfm.state = {} local M = yfm.model function frame() local s = yfm.state if not s.b then s.b, s.a = M.load('models/b.mrg'), M.load('models/a.mrg') end M.draw(s.a) M.draw(s.b) end");
    frames(1);
    save_state();
    script_of_mod("two", "local m function frame() m = m or yfm.model.load('two.mrg') end");
    script("yfm.state = {} local M = yfm.model assert(true) function frame() local s = yfm.state if not s.a then M.load('models/a.mrg') s.a = 1 end end\n"
           "function reset() local s = yfm.state assert(M.at(s.a) == 1 and M.at(s.b) == 1 and s.b == 1 and s.a == 2 and not M.effect(s.a, s.b)) end");
    frames(1);
    load_state();
    well();
    assert(held[0].model == 0x8001 + MODS_MODEL_FILE_FIRST && held[1].model == 0x8001 + MODS_MODEL_FILE_FIRST + 2); /* the one between is the other script's */
    script_of_mod("two", "");
    /* The file broken since: its model is not there, and nothing else goes wrong. */
    write_text("mods/one/models/b.mrg", "broken");
    script("yfm.state = {} function reset() assert(not pcall(yfm.model.at, yfm.state.b) and yfm.model.at(yfm.state.a) == 1) end");
    load_state();
    well();
    /* As many as there are. */
    {
        char name[64];
        for (int i = 0; i < 65; i++) snprintf(name, sizeof(name), "mods/one/models/%d", i), write_text(name, "good");
    }
    {   /* a name that is too long for a save state is no file's */
        char name[128];
        snprintf(name, sizeof(name), "mods/one/%064d", 7), write_text(name, "good");
    }
    script("local M, i = yfm.model, 0 function frame() for _ = 1, 12 do if i < 65 then local n, why = M.load('models/' .. i) assert(n == 1, why) M.free(n) i = i + 1 end end\n"
           "if i == 65 then local a, b = M.load('models/63'), M.load('models/63') M.free(a) assert(b and not M.load(('0'):rep(63) .. '7')) i = 66 end end");
    frames(8);
    well();
    assert(Mods_ModelSector(MODS_MODEL_FILE_FIRST) > 0); /* one still has it */
    script("");
    Mods_SetModelCheck(NULL);
}

/* A row played once ends when a state was loaded in the middle of it, or before it began, as it would have. */
static void once(void)
{
    static const char attacks[] =
        "yfm.state = {} local M = yfm.model function frame() local s = yfm.state if not s.m then s.m, s.n = M.load(5), 0 end s.n = s.n + 1\n"
        "if s.n == 3 then M.play(s.m, 'attack', 200, true) end M.draw(s.m) end";
    static const int saved_at[] = {2, 3, 4, 10, 26, 27, 28, 29};
    int rows[60], places_seen[60], speeds[60];
    for (int k = -1; k < 8; k++) {
        script(attacks);
        for (int f = 1; f <= 50; f++) {
            frames(1);
            well();
            if (k < 0) {
                rows[f] = held[0].row, places_seen[f] = held[0].position, speeds[f] = held[0].speed;
            } else {
                if (held[0].row != rows[f] || held[0].position != places_seen[f] || held[0].speed != speeds[f])
                    fprintf(stderr, "saved at %d, frame %d: row %d at %d, not %d at %d\n", saved_at[k], f, held[0].row, held[0].position, rows[f], places_seen[f]);
                assert(held[0].row == rows[f] && held[0].position == places_seen[f] && held[0].speed == speeds[f]);
                if (f == saved_at[k]) {
                    save_state();
                    script(attacks); /* a new process */
                    load_state();
                    /* what was asked before the state and has not begun begins now */
                }
            }
        }
        if (k < 0) assert(rows[2] == 1 && rows[3] == 3 && rows[26] == 3 && rows[27] == 1 && speeds[30] == 16);
    }
}

/* Asked for between two frames, and the state made before the next; and a row that ended long ago, sought again since. */
static void once_between(void)
{
    static const char text[] =
        "yfm.state = {} local M = yfm.model function frame() local s = yfm.state if not s.m then s.m = M.load(5) end M.draw(s.m) end\n"
        "yfm.on('damage', function(e) if e.amount == 1 then M.play(yfm.state.m, 'attack', 200, true) else M.seek(yfm.state.m, 3, 2) end end)";
    int row = 0, position = 0, speed = 0;
    for (int loads = 0; loads < 2; loads++) {
        script(text);
        frames(2);
        Mods_DamageLife(1, 8000, 1, 0);
        if (loads) save_state(), script(text), load_state();
        frames(4);
        well();
        if (!loads) row = held[0].row, position = held[0].position, speed = held[0].speed;
        assert(row == 3 && speed == 16 && held[0].row == row && held[0].position == position && held[0].speed == speed);
        frames(30);
        assert(held[0].row == 1);
        Mods_DamageLife(1, 8000, 2, 0);
        frames(1);
        if (loads) save_state(), script(text), load_state();
        frames(30);
        well();
        assert(held[0].row == 3); /* it repeats: nothing of the blow is left */
    }
}

static int scenes_held(void) { return ModelHandles_Held(&scene_pool, SCRIPT_OWNER(find("one"))); }
/* .glb files: loaded, drawn, refused with a reason, and back with a state by their names. */
static void scenes(void)
{
    static const char keeps[] =
        "yfm.state = {} local M = yfm.model function frame() local s = yfm.state if not s.a then s.a, s.b = M.load('umi.glb'), M.load('sub/B.GLB') end\n"
        "if s.free then M.free(s.a) s.a = M.load('other.glb') s.free = nil end M.draw(s.a) M.draw(s.b, {over = true}) end\n"
        "yfm.on('damage', function() yfm.state.free = true end)";
    static char large[(1 << 20) + 9] = "glb";
    make_dir("mods/one/sub");
    write_text("mods/one/umi.glb", "glb");
    write_text("mods/one/sub/B.GLB", "glb");
    write_text("mods/one/other.glb", "glb");
    write_text("mods/one/moves.glb", "glbits animations");
    write_text("mods/one/bad.glb", "x");
    memset(large + 3, 'x', sizeof(large) - 4);
    write_text("mods/one/large.glb", large);
    for (int i = 4; i <= 9; i++) {
        char name[32];
        snprintf(name, sizeof(name), "mods/one/n%d.glb", i);
        write_text(name, "glb");
    }
    in_frame("local u, none = M.load('umi.glb') assert(u >= 0x10000 and none == nil and M.has(u) and not M.has(u + 1) and not M.has(65) and M.load('umi.glb') == u)\n"
             "assert(M.draw(u) == true and M.shown() == true)\n"
             "local a, what = M.load('moves.glb') assert(a ~= u and what == 'moves.glb: left out: its animations', what)\n"
             "local b, why = M.load('bad.glb') assert(b == nil and why == 'bad.glb: it is no .glb file', why)\n"
             "for _, f in ipairs{'none.glb', '../two/x.glb', '/etc/x.glb', 'sub/', ('x'):rep(80) .. '.glb'} do b, why = M.load(f) assert(b == nil and why, f) end\n"
             "local large = M.load('large.glb') assert(large)\n"
             "for i = 4, 8 do assert(M.load('n' .. i .. '.glb')) end b, why = M.load('n9.glb') assert(b == nil and why:find('8 .glb') and M.load('n8.glb'))\n"
             "for _, f in ipairs{M.bounds, M.body, M.parts, M.at, M.settle, M.sounds} do assert(no(f, u):find('is a .glb file')) end\n"
             "assert(no(M.play, u, 1):find('.glb') and no(M.effect, m, u):find('.glb'))\n"
             "M.free(u) assert(not M.has(u) and no(M.draw, u):find('does not have') and no(M.free, u)) assert(M.load('umi.glb') == u)");
    assert(scene_size == 3 && ModelHandles_Held(&scene_pool, SCRIPT_OWNER(find("one"))) == 8);
    in_frame("local u = M.load('large.glb') M.draw(u)");
    assert(scene_size == sizeof(large) - 1);
    assert(!scene_posed.over && !scene_posed.behind && scene_posed.light == 1 && scene_posed.sky == -1 && scene_posed.horizon == -1 && scene_posed.edge == -1);
    assert(scene_posed.scale == 4096 && scene_posed.height == 4096 && scene_posed.tint == 0x808080 && scene_posed.depth == MODEL_OWN_DEPTH && !scene_posed.view);
    in_frame("local u = M.load('umi.glb') M.draw(u, {x = 1, y = -2, z = 3, yaw = 5000, scale = 9, height = 8, tint = 0x010203, fade = 7, over = true, light = false,\n"
             " edge = 40, table = 'face', depth = 6, view = 'screen'})\n"
             "for i, w in ipairs{{table = 'face'}, {depth = 6}, {view = 'screen'}} do w.behind = true assert(no(M.draw, u, w):find('its own place')) w.behind, w.sky = nil, 5 no(M.draw, u, w) end\n"
             "for i, w in ipairs{{blend = 'add'}, {stand = true}, {nearer = 1}, {leave_out = true}, {sky = 'blue'}, {sky = {}}, {sky = {1}}, {sky = {1, -1}}, {edge = 101}, {edge = 0/0},\n"
             " {scale = 65536}, {x = 1/0}, {1}, 5} do no(M.draw, u, w) end assert(no(M.draw, u, {stand = true}):find('no \"stand\"'))");
    assert(scene_posed.x == 1 && scene_posed.y == -2 && scene_posed.z == 3 && scene_posed.yaw == 904 && scene_posed.scale == 9 && scene_posed.height == 8);
    assert(scene_posed.tint == 0x010203 && scene_posed.fade == 7 && scene_posed.over && !scene_posed.behind && !scene_posed.light);
    assert(scene_posed.sky == -1 && scene_posed.edge == 40 && scene_posed.table == MODEL_TABLE_FACE && scene_posed.depth == 6);
    assert(scene_posed.view == MODEL_VIEW_SCREEN);
    in_frame("M.draw(M.load('umi.glb'), {sky = {0x112233, 0x445566}, behind = true})");
    assert(scene_posed.behind && scene_posed.sky == 0x112233 && scene_posed.horizon == 0x445566);
    not_shown = no_frame = 1;
    in_frame("local u = M.load('umi.glb') local s, why = M.shown() assert(s == false and why:find('1x') and M.draw(u) == false)");
    not_shown = no_frame = 0;
    /* A state: what the script has stays, what only the state has comes back, and a new process has them all. */
    script(keeps);
    frames(1);
    well();
    save_state();
    scene_loads = 0;
    load_state();
    frames(1);
    well();
    assert(scene_loads == 0 && scene_posed.over && scenes_held() == 2);
    Mods_DamageLife(1, 8000, 1, 0);
    frames(1); /* umi.glb let go, other.glb instead */
    assert(scene_loads == 1 && scenes_held() == 2);
    load_state(); /* yfm.state has umi.glb's number again, and that is umi.glb's */
    assert(scene_loads == 2 && scenes_held() == 3);
    script("yfm.state = {} function frame() local M = yfm.model assert(M.load('umi.glb') == yfm.state.a and M.load('sub/B.GLB') == yfm.state.b) done = true end\n"
           "function reset() assert(yfm.model.has(yfm.state.a) and yfm.model.has(yfm.state.b)) end function stop() assert(done) end");
    assert(!scenes_held());
    load_state();
    frames(1);
    well();
    assert(scenes_held() == 2 && scene_loads == 4);
    /* A damaged state: eight names with no end (the sanitizers see who reads on), and numbers that are not theirs. */
    {
        static unsigned char whole[sizeof(kept)];
        unsigned char *at = (unsigned char *)kept;
        const int32_t eight = 8;
        memcpy(whole, kept, sizeof(kept));
        while (memcmp(at, "YFMG", 4)) at++;
        memcpy(at + 4, &eight, 4);
        memset(at + 8, 'x', 8 * (4 + 64));
        script("yfm.state = {}");
        load_state();
        well();
        assert(!scenes_held());
        memcpy(kept, whole, sizeof(kept));
    }
    /* ...and one number that is another name's. */
    {
        static unsigned char whole[sizeof(kept)];
        unsigned char *at = kept;
        memcpy(whole, kept, sizeof(kept));
        while (memcmp(at, "YFMG", 4)) at++;
        at[8] ^= 1;
        script("yfm.state = {}");
        load_state();
        well();
        assert(scenes_held() == 1);
        memcpy(kept, whole, sizeof(kept));
    }
    /* More than there is room for. */
    script("yfm.state = {} function init() end local n = 0 function frame() n = n + 1 if n == 1 then for i = 4, 9 do yfm.model.load('n' .. i .. '.glb') end yfm.model.load('large.glb') end end");
    frames(1);
    assert(scenes_held() == 7);
    load_state(); /* one of the seven makes room for the state's second */
    well();
    assert(scenes_held() == 8);
    /* Its file is gone by then: the number has no model, and the script is told by has(). */
    {
        char path[600];
        snprintf(path, sizeof(path), "%s/mods/one/umi.glb", root);
        assert(!remove(path));
    }
    script("yfm.state = {} function reset() assert(not yfm.model.has(yfm.state.a) and yfm.model.has(yfm.state.b)) end");
    load_state();
    well();
    write_text("mods/one/umi.glb", "glb");
    /* A script that has one arena at a time, its number in yfm.state, and the state with the first loaded again and again: what no
     * state and no drawing knows of any more makes room, for what is loaded as for what comes back, by number and by memory. */
    for (int most = 8; most >= 2; most -= 6) {
        static const char arenas[] =
            "yfm.state = {} local turn, M = 0, yfm.model\n"
            "function frame() local s = yfm.state s.a = s.a or assert(M.load('n4.glb')) M.draw(s.a) end\n"
            "yfm.on('damage', function() turn = turn + 1 M.free(yfm.state.a) yfm.state.a = assert(M.load(({'n5', 'n6', 'n7', 'n8', 'n9', 'umi', 'other', 'moves', 'large', 'sub/B'})[turn] .. (turn == 10 and '.GLB' or '.glb'))) end)";
        scene_room = most;
        script(arenas);
        frames(1);
        save_state();
        for (int turn = 0; turn < 10; turn++) {
            Mods_DamageLife(1, 8000, 1, 0);
            frames(1);
            load_state();
            frames(1);
            well();
            assert(scenes_held() <= most && scenes_held() >= (turn < most - 1 ? turn + 2 : most));
        }
    }
    /* What is drawn, or loaded again, after a load is not let go; and without a load nothing is. */
    scene_room = 2;
    script("yfm.state = {} local M, n, a, b = yfm.model, 0 function frame() n = n + 1 if n == 1 then return end a, b = a or M.load('n4.glb'), b or M.load('n5.glb')\n"
           "if n > 2 then M.draw(a) M.load('n5.glb') local c, why = M.load('n6.glb') assert(c == nil and why:find('no room') and M.has(a) and M.has(b)) end end");
    frames(1);
    save_state();
    frames(1);
    load_state();
    frames(2);
    well();
    scene_room = MODEL_SERVICE_SCENES;
    /* Two names of one number (found by trying): the second is refused, and the first is what it was. */
    write_text("mods/one/c45211.glb", "glb");
    write_text("mods/one/c59994.glb", "glb");
    in_frame("local u = M.load('c45211.glb') local v, why = M.load('c59994.glb') assert(u and v == nil and why:find('one number') and M.draw(u))");
    /* The notes' own example, its number in a local, in a script that has a yfm.state for something else: a state from before the
     * scene was there, and then round after round of save, a new process, and load. */
    {
        static const char example[] =
            "yfm.state = {hits = 0} local umi\n"
            "function frame() if yfm.model.field() then umi = umi or assert(yfm.model.load('umi.glb')) yfm.model.draw(umi) end end";
        script(example);
        no_frame = 1;
        frames(1);
        save_state(); /* no field yet */
        no_frame = 0;
        frames(2);
        assert(scenes_held() == 1);
        load_state();
        scene_drawn = 0;
        frames(2);
        well();
        assert(scene_drawn && scenes_held() == 1);
        for (int round = 0; round < 12; round++) {
            save_state();
            script(example);
            if (round & 1) frames(1); /* it has loaded its own before the state is */
            load_state();
            load_state();
            scene_drawn = 0;
            frames(2);
            well();
            assert(scene_drawn && scenes_held() == 1);
        }
    }
    /* One without a yfm.state keeps what it has. */
    script("local m function frame() m = m or yfm.model.load('other.glb') yfm.model.draw(m) end");
    frames(1);
    scene_loads = 0;
    load_state();
    frames(1);
    well();
    assert(!scene_loads);
    script("");
    assert(!ModelHandles_Held(&scene_pool, SCRIPT_OWNER(find("one"))));
}

/* Any argument at all: refused or taken, and the stand-in's own checks stand. */
static void anything(void)
{
    in_frame("local names, seen = {}, 0 for k in pairs(M) do names[#names + 1] = k end table.sort(names)\n"
             "local seed = 7 local function r(n) seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF return (seed >> 8) % n + 1 end\n"
             "local v = {0/0, 1/0, -1/0, 0, -1, 1, 2, 12, 13, 33, 4096, 1e18, -1e18, math.maxinteger, math.mininteger, 0.5, 65, 0x10000, 'other.glb', 'field', 'screen', 'attack', 'own', '', '1', true, false, {}, print,\n"
             " {x = 1e9}, {x = 5, stand = true}, {left = 0, top = 0, right = 9, bottom = 9, depth = 3}, ('x'):rep(512), 'abcdef', 3}\n"
             "for i = 1, 400 do local a = {} for k = 1, r(5) do a[k] = v[r(#v)] end local ok = pcall(M[names[i % #names + 1]], table.unpack(a, 1, 5)) if ok then seen = seen + 1 end\n"
             " if yfm.left() < 60000 then break end end assert(seen > 20)");
}

int main(void)
{
    char settings[1024];
    assert(scratch_dir(root, sizeof(root), "memories-lua-model"));
    make_dir("mods");
    snprintf(settings, sizeof(settings), "%s/settings.txt", root);
    assert(!setenv("MEMORIES_SETTINGS", settings, 1));
    assert(!setenv("MEMORIES_USER_DIR", root, 1));
    Settings_Load();
    make_dir("mods/one");
    make_dir("mods/two");
    write_text("mods/one/mod.json", "{ \"id\": \"one\", \"enabled\": true, \"script\": \"main.lua\" }");
    write_text("mods/two/mod.json", "{ \"id\": \"two\", \"enabled\": true, \"script\": \"main.lua\" }");
    /* Two with "models", which cannot be turned off and on while the game runs: one asks for some, on a turn. */
    make_dir("mods/others"), make_dir("mods/zlater");
    write_text("mods/others/mod.json", "{ \"id\": \"others\", \"enabled\": true, \"script\": \"main.lua\", \"models\": [{\"name\": \"own\", \"file\": \"good.mrg\"},"
               "{\"name\": \"broken\", \"file\": \"bad.mrg\"}, {\"name\": \"file.mrg\", \"file\": \"good.mrg\"}] }");
    write_text("mods/zlater/mod.json", "{ \"id\": \"zlater\", \"enabled\": true, \"models\": [{\"name\": \"own\", \"file\": \"good.mrg\"},"
               "{\"name\": \"hers\", \"file\": \"good.mrg\"}, {\"name\": \"other.mrg\", \"file\": \"good.mrg\"}] }");
    write_text("mods/others/good.mrg", "good"), write_text("mods/others/bad.mrg", "bad"), write_text("mods/zlater/good.mrg", "good");
    write_text("mods/others/other.mrg", "good, a file"), write_text("mods/others/file.mrg", "good, a file");
    write_text("mods/others/main.lua",
               "local M, asked = yfm.model yfm.on('turn', function() if asked or not yfm.shared('one:names') then return end asked = true\n"
               "for i, name in ipairs{'own', 'zlater:own', 'hers', 'other.mrg', 'file.mrg', 'others:own'} do assert(M.load(name) == i, name) end\n"
               "local none, why = M.load('broken') assert(not none and why == 'not good', why) none, why = M.load('others:broken') assert(not none and why == 'not good', why)\n"
               "none, why = M.load('one:own') assert(not none and why:find('that mod has no model'), why) none, why = M.load('nobody:own') assert(not none and why:find('that mod'), why) end)");
    write_text("mods/one/main.lua", "");
    write_text("mods/two/main.lua", "");
    Mods_Load();
    moments();
    one_pass();
    places();
    standing();
    answers();
    budget();
    in_a_work();
    endings();
    inside_a_call();
    states();
    files();
    once();
    once_between();
    scenes();
    anything();
    Mods_Shutdown();
    assert(!ModelHandles_Held(&pool, SCRIPT_OWNER(find("one"))) && !ModelHandles_Held(&pool, SCRIPT_OWNER(find("two"))));
    puts("lua_model_test: ok");
    return 0;
}
