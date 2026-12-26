/* A script mod in the mod system (src/pc/mods/mods.c): the "script" key, its
 * callbacks where a C mod's run, an error that ends the script alone, and its
 * bytes in what identifies the mod, with nothing changed for the others. The
 * mods test's own fixtures and stubs are the base (mods_test.c). */
#define main original_mods_test
#include "mods_test.c"
#undef main
#include "pc/platform/menu.h"
#include "pc/mods/lua_yfm.h"
#include "pc/mods/lua_view.h"
#include "pc/audio/replace.h"

static char drawn_text[128];
static int drawn_at[3];
static void text_drawn(MenuCanvas *canvas, int x, int middle, const char *text, uint32_t rgb, int scale)
{
    (void)rgb;
    drawn_at[0] = x, drawn_at[1] = middle, drawn_at[2] = scale;
    if (canvas->width > 0 && canvas->height > 0) snprintf(drawn_text, sizeof(drawn_text), "%s", text);
}
static int text_measured(const char *text, int scale)
{
    for (int px = 4; px <= 32; px++) if (scale == MENU_TEXT_PX(px)) return (int)strlen(text) * px / 2;
    return (int)strlen(text) * 6 * scale;
}

/* What gameplay-rules does (examples/mods), said in C: the script beside it must give the same. */
static int rules_percent, rules_fusion;
static void rules_damage(MemoriesModEvent *event)
{
    if (event->phase == MEMORIES_BEFORE) event->b = event->b * rules_percent / 100;
}
static void rules_fuse(MemoriesModEvent *event)
{
    if (event->phase != MEMORIES_BEFORE || !rules_fusion) return;
    if ((event->a == 1 && event->b == 2) || (event->a == 2 && event->b == 1)) event->result = 3, event->handled = 1;
}

static MemoriesModEvent sent(unsigned type, int a, int b, int c, int result)
{
    MemoriesModEvent event = {type, MEMORIES_BEFORE, a, b, c, result, 0};
    Mods_Dispatch(&event);
    return event;
}

static void script(const char *text)
{
    const int mod = find("events");
    Mods_SetEnabled(mod, 0);
    write_text("mods/events/main.lua", text);
    Mods_SetEnabled(mod, 1);
}

static void copy_text_file(const char *from, const char *to)
{
    static char text[16384];
    FILE *file = fopen(from, "rb");
    size_t size;
    assert(file);
    size = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[size] = '\0';
    write_text(to, text);
}

/* yfm.on and yfm.after: what a script's handlers change of the game's events, and what they cannot. */
static void events(void)
{
    static const int percents[] = {0, 50, 100, 130, 300};
    const int mod = find("events"), rules = find("lua-rules");
    MemoriesModEvent event;
    char path[1024];
    int i, a, b, c_tokens[2];

    Mods_SetEnabled(find("scripted"), 0); /* it draws too */

    /* The example, against the C one's rules, over the same events. */
    for (i = 0; i < 5; i++) {
        for (int on = 0; on < 2; on++) {
            Mods_SetEnabled(rules, 0);
            rules_percent = percents[i], rules_fusion = on;
            c_tokens[0] = Mods_Subscribe(mod, MEMORIES_EVENT_DAMAGE, 0, rules_damage);
            c_tokens[1] = Mods_Subscribe(mod, MEMORIES_EVENT_FUSION, 0, rules_fuse);
            int want[3] = {Mods_DamageLife(1, 8000, 1234, 0), sent(MEMORIES_EVENT_FUSION, 2, 1, 0, 0).result,
                           sent(MEMORIES_EVENT_FUSION, 2, 5, 0, 0).handled};
            Mods_Unsubscribe(mod, c_tokens[0]);
            Mods_Unsubscribe(mod, c_tokens[1]);
            snprintf(path, sizeof(path), "mod.lua-rules.damage_percent");
            Settings_SetNamed(path, percents[i]);
            Settings_SetNamed("mod.lua-rules.fusion", on);
            Mods_SetEnabled(rules, 1);
            assert(Mods_Active(rules) && !Mods_Failed(rules));
            assert(Mods_DamageLife(1, 8000, 1234, 0) == want[0]);
            assert(sent(MEMORIES_EVENT_FUSION, 2, 1, 0, 0).result == want[1]);
            assert(sent(MEMORIES_EVENT_FUSION, 2, 5, 0, 0).handled == want[2]);
        }
    }
    Mods_SetEnabled(rules, 0);
    assert(Mods_DamageLife(0, 8000, 1000, 0) == 7000); /* turned off, its handlers are gone */

    /* The fields each event has, an answer, and what comes after. */
    script("seen = ''\n"
           "local function note(...) for _, v in ipairs({...}) do seen = seen .. tostring(v) .. ' ' end end\n"
           "yfm.on('damage', function(e) if e.kind == 'effect' then return e.life end note(e.side, e.amount, e.kind, e.life) end)\n"
           "yfm.after('damage', function(e) note('left', e.life) e.life = 1 return 5 end)\n"
           "yfm.on('equip', function(e) if e.equip == 7 then return true elseif e.monster == 9 then return false end end)\n"
           "yfm.on('fusion', function(e) if e.first == e.second then return false end end)\n"
           "yfm.on('reward', function(e) if e.card == 13 then return false end e.card = e.card + 1 end)\n"
           "yfm.on('monster', function(e) note(e.card, e.side, e.zone, e.what) if e.what == 'flip' then return false end end)\n"
           "function overlay() yfm.draw.text(10, 10, seen:sub(1, -2), 0xFFFFFF, 1) end\n");
    assert(!Mods_Failed(mod));
    assert(Mods_DamageLife(1, 8000, 500, 0) == 7500 && Mods_DamageLife(0, 8000, 500, 1) == 8000);
    event = sent(MEMORIES_EVENT_EQUIP, 7, 1, 0, 0);
    assert(event.handled && event.result == 1);
    event = sent(MEMORIES_EVENT_EQUIP, 8, 9, 0, 0);
    assert(event.handled && event.result == 0 && !sent(MEMORIES_EVENT_EQUIP, 8, 8, 0, 0).handled);
    event = sent(MEMORIES_EVENT_FUSION, 4, 4, 0, 0);
    assert(event.handled && event.result == 0);
    assert(sent(MEMORIES_EVENT_REWARD, 5, 0, 0, 0).a == 6 && sent(MEMORIES_EVENT_REWARD, 13, 0, 0, 0).handled);
    assert(!sent(MEMORIES_EVENT_MONSTER, 20, 21, MEMORIES_MONSTER_SUMMON, 0).handled);
    assert(sent(MEMORIES_EVENT_MONSTER, 20, 5, MEMORIES_MONSTER_FLIP, 0).handled);
    {
        static uint32_t pixels[64 * 64];
        MenuCanvas canvas = {pixels, 64, 64, 64, 1};
        int box[4] = {0};
        Mods_DrawOverlay(&canvas, 1, text_drawn, text_measured, &box[0], &box[1], &box[2], &box[3]);
        if (strcmp(drawn_text, "1 500 battle 8000 left 7500 left 8000 20 1 2 summon 20 0 1 flip")) fprintf(stderr, "seen: \"%s\"\n", drawn_text);
        assert(!strcmp(drawn_text, "1 500 battle 8000 left 7500 left 8000 20 1 2 summon 20 0 1 flip"));
    }

    /* What only an after has is not left over from the one before. */
    script("function f(e) if e.made then n = (n or 0) + 1 elseif n then return 9 end end yfm.on('fusion', f) yfm.after('fusion', f)");
    event = sent(MEMORIES_EVENT_FUSION, 1, 2, 0, 0);
    assert(!event.handled);
    event.phase = MEMORIES_AFTER, event.result = 5;
    Mods_Dispatch(&event);
    event = sent(MEMORIES_EVENT_FUSION, 1, 2, 0, 0);
    assert(event.handled && event.result == 9);

    /* Two handlers by priority, a script's after a C mod's that comes first; the first answer wins. */
    script("yfm.on('starchip', function(e) e.prize = e.prize * 2 end, -5)\n"
           "yfm.on('starchip', function(e) e.prize = e.prize + 3 end, 5)\n");
    assert(sent(MEMORIES_EVENT_STARCHIP, 4, 0, 0, 0).a == 14);

    /* One that fails, in any way, leaves the event as it was, and the script ends: its other handlers too. */
    {
        static const char *const bad[] = {
            "e.amount = 1 error('boom')", "e.amount = 1 while true do end", "e.amount = 'x'", "e.amount = -1", "return 'much'",
            "e.amount = 1 return -1", "e.amount = nil"};
        for (i = 0; i < 7; i++) {
            snprintf(path, sizeof(path), "yfm.on('damage', function(e) %s end)\nyfm.on('reward', function(e) e.card = 1 end)", bad[i]);
            script(path);
            assert(!Mods_Failed(mod));
            assert(Mods_DamageLife(1, 8000, 500, 0) == 7500 && Mods_Failed(mod) && strstr(Mods_Status(mod), "damage: "));
            assert(sent(MEMORIES_EVENT_REWARD, 5, 0, 0, 0).a == 5);
        }
    }
    script("yfm.on('input', print)");
    assert(Mods_Failed(mod) && strstr(Mods_Status(mod), "no event \"input\""));
    /* Started again and again, the places of its handlers are given back. */
    for (i = 0; i < 300; i++) {
        script("for i = 1, 5 do yfm.on('damage', function(e) e.amount = e.amount + 1 end) end");
        assert(!Mods_Failed(mod));
    }
    a = Mods_DamageLife(1, 8000, 500, 0);
    Mods_SetEnabled(mod, 0);
    b = Mods_DamageLife(1, 8000, 500, 0);
    assert(a == 7495 && b == 7500);
}

/* A save state's part in this: every registered state copied out, or back. */
static unsigned char kept[MEMORIES_LUA_STATE_SIZE];
static int states_seen;
static void copy_state(int owner, void *data, size_t size, unsigned version, void *back)
{
    (void)version;
    if (owner != find("events")) return;
    states_seen++;
    assert(size == sizeof(kept));
    memcpy(back ? data : kept, back ? kept : data, size);
}
static int save_state(void)
{
    MemoriesModEvent event = {MEMORIES_EVENT_SAVE, MEMORIES_BEFORE, 0, 0, 0, 0, 0};
    Mods_Dispatch(&event);
    states_seen = 0;
    Mods_VisitState(copy_state, NULL);
    return states_seen;
}
static void load_state(void)
{
    Mods_VisitState(copy_state, kept);
    Mods_Reset();
}

/* yfm.state: what a script declares goes with a save state, and is back before its reset() is called. */
static void script_state(void)
{
    static const char *const bad[] = {"yfm.state.f = print", "yfm.state.me = yfm.state", "yfm.state.s = ('x'):rep(70000)",
                                      "for i = 1, 9000 do yfm.state[i] = i end", "yfm.state = 5"};
    const int mod = find("events");
    char text[1400];
    int i;
    script("function frame() end");
    assert(!Mods_Failed(mod) && !save_state()); /* none declared, none kept */
    /* A damage of 1 changes the table, 2 checks that it is the changed one, 3 that the first is back. */
    script("yfm.state = {wins = 0, list = {10, 20.5, 'three', {deep = true}}, [7] = false}\n"
           "resets = 0\n"
           "function reset() resets = resets + 1 wins = yfm.state.wins end\n"
           "yfm.on('damage', function(e)\n"
           "  local s = yfm.state\n"
           "  if e.amount == 1 then s.wins = s.wins + 1 s.list[4].deep = nil s.more = 'x' s[7] = nil\n"
           "  elseif e.amount == 2 then assert(s.wins == 1 and s.more == 'x' and s[7] == nil)\n"
           "  else assert(s.wins == 0 and wins == 0 and resets >= 1 and s.more == nil and s[7] == false)\n"
           "    assert(#s.list == 4 and s.list[1] == 10 and math.type(s.list[1]) == 'integer' and s.list[2] == 20.5)\n"
           "    assert(s.list[3] == 'three' and s.list[4].deep == true) end end)");
    assert(!Mods_Failed(mod) && save_state() == 1);
    Mods_DamageLife(1, 8000, 1, 0);
    Mods_DamageLife(1, 8000, 2, 0);
    load_state();
    Mods_DamageLife(1, 8000, 3, 0);
    assert(!Mods_Failed(mod));
    /* What a state made after the script ended has: the table is as declared again. */
    Mods_DamageLife(1, 8000, 1, 0);
    memset(kept, 0, sizeof(kept));
    load_state();
    Mods_DamageLife(1, 8000, 3, 0);
    assert(!Mods_Failed(mod));
    /* Taken away when the state was made, and so after a load; and back from one that has it. */
    script("yfm.state = {n = 1} yfm.on('damage', function(e) if e.amount == 1 then yfm.state = nil\n"
           "elseif e.amount == 2 then yfm.state = {n = 9} elseif e.amount == 3 then assert(yfm.state == nil)\n"
           "else assert(yfm.state.n == 9) end end)");
    Mods_DamageLife(1, 8000, 1, 0);
    assert(save_state() == 1);
    Mods_DamageLife(1, 8000, 2, 0);
    load_state();
    Mods_DamageLife(1, 8000, 3, 0);
    Mods_DamageLife(1, 8000, 2, 0);
    assert(save_state() == 1);
    Mods_DamageLife(1, 8000, 1, 0);
    load_state();
    Mods_DamageLife(1, 8000, 4, 0);
    assert(!Mods_Failed(mod));
    /* One that is damaged ends the script, and only that. */
    assert(save_state() == 1);
    for (i = 0; i < 3; i++) {
        script("yfm.state = {n = 1}");
        assert(!Mods_Failed(mod) && save_state() == 1);
        if (i == 0) memset(kept + 8, 0xFF, 5);
        if (i == 1) kept[8] = 0;                      /* a table's end where the table should begin */
        if (i == 2) memset(kept + 4, 0xFF, 4);        /* a length past the buffer: read to its end, and the table is whole */
        load_state();
        assert(Mods_Failed(mod) == (i < 2) && (i == 2 || strstr(Mods_Status(mod), "damaged")));
    }
    /* What cannot be kept ends it as the state is made, which is made all the same. */
    for (i = 0; i < 5; i++) {
        snprintf(text, sizeof(text), "yfm.state = {} yfm.on('damage', function(e) %s end)", bad[i]);
        script(text);
        assert(!Mods_Failed(mod));
        Mods_DamageLife(1, 8000, 1, 0);
        assert(!Mods_Failed(mod));
        /* The state has its part with nothing in it, or a session where the script runs again would refuse it. */
        memset(kept, 1, sizeof(kept));
        assert(save_state() == 1 && Mods_Failed(mod) && strstr(Mods_Status(mod), "yfm.state"));
        assert(!kept[0] && !memcmp(kept, kept + 1, sizeof(kept) - 1));
        assert(i != 1 || strstr(Mods_Status(mod), "holds itself"));
        memset(kept, 1, sizeof(kept));
        load_state(); /* one with a table, while the script is ended: not kept for the next */
        assert(save_state() == 1 && !kept[0]);
    }
    /* So does one that ended for another reason, after a state was made. */
    script("yfm.state = {n = 1} yfm.on('damage', function(e) error('no') end)");
    assert(save_state() == 1 && kept[0]);
    Mods_DamageLife(1, 8000, 1, 0);
    assert(Mods_Failed(mod) && save_state() == 1 && !kept[0]);
    script("yfm.state = {print}"); /* and at once when it is declared so */
    assert(Mods_Failed(mod) && strstr(Mods_Status(mod), "cannot keep a function") && !save_state());
    /* Random tables, the same after a save and a load. */
    script("local function make(depth)\n"
           "  local t = {}\n"
           "  for i = 1, yfm.random(0, 12) do\n"
           "    local pick, key = yfm.random(1, 7), i\n"
           "    if yfm.random(1, 2) == 1 then key = ('k'):rep(yfm.random(0, 60)) .. i elseif yfm.random(1, 4) == 1 then key = i + 0.5 end\n"
           "    if pick == 1 then t[key] = yfm.random(-1000000, 1000000) elseif pick == 2 then t[key] = yfm.random(1, 1000) / 7\n"
           "    elseif pick == 3 then t[key] = yfm.random(1, 2) == 1 elseif pick == 4 then t[key] = math.mininteger\n"
           "    elseif pick == 5 then t[key] = ('a\\0b'):rep(yfm.random(0, 30)) elseif depth < 4 then t[key] = make(depth + 1) end\n"
           "  end\n"
           "  return t\n"
           "end\n"
           "local function same(a, b)\n"
           "  if type(a) ~= 'table' then return a == b and math.type(a) == math.type(b) end\n"
           "  if type(b) ~= 'table' then return false end\n"
           "  for k, v in pairs(a) do if not same(v, b[k]) then return false end end\n"
           "  for k in pairs(b) do if a[k] == nil then return false end end\n"
           "  return true\n"
           "end\n"
           "yfm.state = {}\n"
           "yfm.on('damage', function(e) if e.amount == 1 then mine = make(0) yfm.state = mine\n"
           "  else assert(yfm.state ~= mine and same(mine, yfm.state)) end end)");
    for (i = 0; i < 300; i++) {
        Mods_DamageLife(1, 8000, 1, 0);
        assert(save_state() == 1);
        load_state();
        Mods_DamageLife(1, 8000, 2, 0);
        assert(!Mods_Failed(mod));
    }
    /* A mod whose library keeps a state of its own keeps that one, and has no other. */
    Mods_SetEnabled(mod, 0);
    assert(!save_state() && Mods_RegisterState(mod, kept, sizeof(kept), 1));
    script("yfm.state = {}");
    assert(Mods_Failed(mod) && strstr(Mods_Status(mod), "library") && Mods_HasState(mod));
    Mods_ClearHooks(mod);
    Mods_SetEnabled(mod, 0);
}

static void c_callback(MemoriesModEvent *event) { (void)event; }
/* yfm.on("drop") and yfm.on("turn"): the pool or the card of a won duel's roll, and whose turn begins. */
static int rolled;
static int roll_drop(int pool) { rolled = pool; return 100 + pool; }
static int drop_valid(int card) { return card >= 1 && card <= 722; }
static void script_moments(void)
{
    const int mod = find("events");
    script("yfm.on('drop', function(e) assert(e.card == nil) if e.pool == 1 then e.pool = 3 elseif e.pool == 2 then return 58 end end)\n"
           "yfm.after('drop', function(e) last = e.card seen = (seen or 0) + 1 end)\n"
           "yfm.on('turn', function(e) turn = e.side end)\n"
           "yfm.on('damage', function(e) assert(last == e.amount and seen == e.side + 1 and turn == e.side) end)");
    rolled = -1;
    assert(Mods_RollDrop(0, roll_drop, drop_valid) == 102 && rolled == 2); /* another pool */
    Mods_TurnBegan(0);
    Mods_DamageLife(0, 8000, 102, 0);
    rolled = -1;
    assert(Mods_RollDrop(1, roll_drop, drop_valid) == 58 && rolled == -1); /* the card itself: nothing is rolled */
    Mods_TurnBegan(1);
    Mods_DamageLife(1, 8000, 58, 0);
    assert(Mods_RollDrop(2, roll_drop, drop_valid) == 102);
    assert(!Mods_Failed(mod));
    script("yfm.on('drop', function(e) return 60000 end)"); /* no such card: the game's roll */
    assert(Mods_RollDrop(1, roll_drop, drop_valid) == 101 && !Mods_Failed(mod));
    script("yfm.on('drop', function(e) e.pool = 4 end)"); /* no such pool: said, and the game's */
    assert(Mods_RollDrop(1, roll_drop, drop_valid) == 101 && Mods_Failed(mod) && strstr(Mods_Status(mod), "S/A-TEC"));
    script("yfm.on('turn', function(e) return true end)");
    Mods_TurnBegan(0);
    assert(Mods_Failed(mod) && strstr(Mods_Status(mod), "returns nothing"));
    Mods_SetEnabled(mod, 0);
    assert(Mods_RollDrop(0, roll_drop, drop_valid) == 100);
    /* A C mod's events end where its API's do. */
    assert(!Mods_Subscribe(mod, MODS_EVENT_DROP, 0, c_callback) && !Mods_Subscribe(mod, MODS_EVENT_TURN, 0, c_callback));
}

/* The mod that may reach the game (yfm.game). */
static void reach(const char *text)
{
    const int mod = find("reach");
    Mods_SetEnabled(mod, 0);
    write_text("mods/reach/main.lua", text);
    Mods_SetEnabled(mod, 1);
}

/* yfm.draw.load and yfm.sound.load: numbers of the script's own, of files in its folder, gone with it. */
static int sounds_added, sounds_freed, sound_played, sound_volume, sound_pan;
static int add_sound(int mod, const char *id, const int16_t *samples, size_t frames, int channels, unsigned rate)
{
    (void)mod, (void)id;
    assert(samples && frames == 3 && channels == 2 && rate == 44100);
    return ++sounds_added;
}
static int play_sound(int mod, int handle, int volume, int pan)
{
    (void)mod;
    sound_played = handle, sound_volume = volume, sound_pan = pan;
    return 1;
}
static void free_sound(int mod, int handle) { (void)mod, (void)handle, sounds_freed++; }
static int decode_sound(const unsigned char *data, size_t size, struct AudioClip *clip, char *error, size_t error_size)
{
    if (size != 4 || memcmp(data, "good", 4)) {
        snprintf(error, error_size, "no sound this is");
        return -1;
    }
    clip->frames = calloc(6, sizeof(int16_t));
    clip->count = 3;
    return clip->frames ? 0 : -1;
}
static void one_overlay(void);
/* Text at a size of its own, blended, and the place of the game's picture. */
static void script_area(void)
{
    const int mod = find("events");
    Mods_SetPicture(4, 5, 40, 30, 320);
    script("assert(select('#', yfm.draw.area()) == 5 and yfm.draw.area() == 0 and yfm.draw.text_width_px('ab', 20) == 0)\n"
           "function overlay() local d = yfm.draw local x, y, w, h, across = d.area()\n"
           "  assert(x == 4 and y == 5 and w == 40 and h == 30 and across == 320)\n"
           "  assert(d.text_width_px('abc', 20) ~= d.text_width_px('abc', 10))\n"
           "  assert(not pcall(d.text_px, 1, 2, 'x'))\n"
           "  d.text_px(3, 20, 'hidden', 20, 0xFF0000, 0) d.text_px(7, 21, 'sized', 20, 0xFF0000) end");
    drawn_text[0] = 0;
    one_overlay();
    if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
    assert(!Mods_Failed(mod) && !strcmp(drawn_text, "sized") && drawn_at[2] == MENU_TEXT_PX(20));
    Mods_SetPicture(0, 0, 0, 0, 0);
    Mods_SetEnabled(mod, 0);
}
/* A sink draws what the overlays listed once they are back: a picture let go of meanwhile has to be there still. */
static const uint32_t *gone;
static int images_sunk, images_gone;
static void sink_nothing(void) {}
static void sink_fill(const int clip[4], int x, int y, int w, int h, uint32_t rgb, unsigned alpha)
{
    (void)clip, (void)x, (void)y, (void)w, (void)h, (void)rgb, (void)alpha;
}
static void sink_image(const int clip[4], const uint32_t *pixels, int w, int h, uint32_t hash, int x, int y, int dw, int dh, unsigned alpha)
{
    (void)clip, (void)hash, (void)x, (void)y, (void)dw, (void)dh, (void)alpha;
    if (w != 2 || h != 1) return; /* a text's */
    assert(pixels != gone && (pixels[0] & 0xFFFFFF) == 0xFF0000 && (pixels[1] & 0xFFFFFF) == 0x00FF00);
    images_sunk++;
}
static void sink_forget(const uint32_t *pixels) { gone = pixels, images_gone++; }
static void one_overlay(void)
{
    static uint32_t pixels[64 * 64];
    MenuCanvas canvas = {pixels, 64, 64, 64, 1};
    int box[4];
    gone = NULL;
    Mods_DrawOverlay(&canvas, 1, text_drawn, text_measured, &box[0], &box[1], &box[2], &box[3]);
}
static void script_media(void)
{
    static const ModsOverlaySink sink = {sink_nothing, sink_fill, sink_image, sink_nothing, sink_forget};
    /* 2 x 1 pixels */
    static const unsigned char png[] = {
        137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 2, 0, 0, 0, 1,
        8, 2, 0, 0, 0, 123, 64, 232, 221, 0, 0, 0, 15, 73, 68, 65, 84, 120, 156, 99, 248, 207, 192, 192,
        240, 159, 1, 0, 7, 255, 1, 255, 1, 127, 137, 167, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130};
    const int mod = find("events");
    write_file("mods/events/a.png", png, sizeof(png));
    write_text("mods/events/a.wav", "good");
    write_text("mods/events/b.wav", "bad!");
    Mods_SetAudioDecoder(decode_sound);
    Mods_SetAudioClips(add_sound, play_sound, free_sound);
    script("local d, a = yfm.draw, yfm.sound\n"
           "local p, w, h = d.load('a.png') assert(p and w == 2 and h == 1)\n"
           "local none, why = d.load('a.wav') assert(none == nil and why:find('a.wav'))\n"
           "assert(d.load('no.png') == nil and d.load('../events/a.png') == nil)\n"
           "local s = a.load('a.wav') assert(s) none, why = a.load('b.wav') assert(none == nil and why == 'no sound this is')\n"
           "none, why = a.load('no.wav') assert(none == nil and why:find('no file'))\n"
           "assert(a.play(s, 100, -128) == true and a.play(99) == false and a.play(0) == false and a.play(-1) == false)\n"
           "assert(not pcall(a.play, s, 256) and not pcall(a.play, s, 1, 200) and not pcall(d.picture, p, 0, 0, 1, 1, 256))\n"
           "d.free(p) d.free(p) d.free(99) d.picture(p, 0, 0)\n"
           "for i = 1, 256 do assert(d.load('a.png') == i) end assert(d.load('a.png') == nil)\n"
           "local q = a.load('a.wav') a.free(q) a.free(q) assert(a.play(q) == false)");
    if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
    assert(!Mods_Failed(mod) && sounds_added == 2 && sounds_freed == 1);
    assert(sound_played == 1 && sound_volume == 100 && sound_pan == -128);
    Mods_SetEnabled(find("reach"), 0); /* another script has none of its pictures and sounds */
    write_file("mods/reach/a.png", png, sizeof(png)); /* every place is the other's, and stays so */
    reach("assert(yfm.sound.play(1) == false and yfm.draw.load('a.png') == nil) yfm.draw.free(1) yfm.sound.free(1)\n"
          "assert(yfm.draw.load('a.png') == nil)");
    assert(!Mods_Failed(find("reach")) && sounds_freed == 1);
    Mods_SetEnabled(find("reach"), 0);
    script("assert(yfm.draw.load('a.png') == 1)"); /* all given back */
    assert(!Mods_Failed(mod) && sounds_freed == 2);
    Mods_SetOverlaySink(&sink);
    script("local p = yfm.draw.load('a.png') function overlay() yfm.draw.picture(p, 0, 0) yfm.draw.free(p) end");
    images_gone = 0; /* the script's before went as this one came */
    one_overlay();
    assert(!Mods_Failed(mod) && images_sunk == 1 && images_gone == 0);
    one_overlay();
    assert(images_sunk == 1 && images_gone == 1);
    script("local p = yfm.draw.load('a.png') function overlay() yfm.draw.picture(p, 0, 0) error('ends here') end");
    one_overlay();
    assert(Mods_Failed(mod) && images_sunk == 2 && images_gone == 1);
    one_overlay();
    assert(images_sunk == 2 && images_gone == 2);
    Mods_SetOverlaySink(NULL);
    Mods_SetEnabled(mod, 0);
    Mods_SetAudioDecoder(NULL);
    Mods_SetAudioClips(NULL, NULL, NULL);
}

/* The menus' moments: another mod's option is no matter of this script's. */
static const char *menu_word(int item) { return item == 3 ? "arena" : NULL; }
static void script_menus(void)
{
    const int mod = find("events");
    MemoriesModEvent menu = {MEMORIES_EVENT_MENU, MEMORIES_BEFORE, 3, 1, 7, -1, 0}, scene = {MEMORIES_EVENT_SCENE, MEMORIES_BEFORE, 2, 5, 0, 0, 0};
    MemoriesModEvent away = {MEMORIES_EVENT_MENU, MEMORIES_BEFORE, 4, 0, 9, -1, 0};
    MemoriesModEvent nameless = {MEMORIES_EVENT_MENU, MEMORIES_BEFORE, 4, 1, 7, -1, 0};
    MemoriesModEvent mine = {MEMORIES_EVENT_SETTINGS, MEMORIES_AFTER, mod, 1, 6, 0, 0}, other = mine;
    MemoriesModEvent saved = {MEMORIES_EVENT_SLOT_SAVE, MEMORIES_AFTER, 2, 77, 0, 0, 0}, loaded = {MEMORIES_EVENT_SLOT_LOAD, MEMORIES_AFTER, 1, 78, 0, 0, 0};
    other.a = find("reach");
    Mods_SetMenuItemSource(menu_word);
    script("heard = {}\n"
           "local function hear(word) heard[#heard + 1] = word end\n"
           "yfm.on('menu', function(e) hear(tostring(e.item) .. e.menu .. e.value) if e.value == 9 then return 12 end if e.item then return false end end)\n"
           "yfm.on('scene', function(e) assert(e.choice == 2 and e.from == 5) e.choice = 4 end)\n"
           "yfm.after('option', function(e) hear(e.key .. e.value) end)\n"
           "yfm.after('saved', function(e) hear('s' .. e.slot .. e.token) end)\n"
           "yfm.after('loaded', function(e) hear('l' .. e.slot .. e.token) end)\n"
           "yfm.on('damage', function(e) error(table.concat(heard, ' ')) end)\n"
           "assert(yfm.input.key() == nil and yfm.input.wheel() == 0 and select('#', yfm.input.mouse()) == 3)\n"
           "assert(not pcall(yfm.input.capture, 3) and not pcall(yfm.input.typing, 1) and not pcall(yfm.input.wheel, 1))");
    Mods_Dispatch(&menu);
    Mods_Dispatch(&nameless);
    Mods_Dispatch(&away);
    Mods_Dispatch(&scene);
    Mods_Dispatch(&other); /* another mod's option is not told */
    Mods_Dispatch(&mine);
    Mods_Dispatch(&saved);
    Mods_Dispatch(&loaded);
    if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
    assert(!Mods_Failed(mod) && menu.handled && menu.result == -1 && !nameless.handled && away.handled && away.result == 12 && scene.a == 4 && !scene.handled);
    Mods_DamageLife(1, 8000, 1, 0);
    if (!strstr(Mods_Status(mod), "arena17 nil17 nil09 second6 s277 l178")) fprintf(stderr, "%s\n", Mods_Status(mod));
    assert(strstr(Mods_Status(mod), "arena17 nil17 nil09 second6 s277 l178"));
    script("yfm.on('scene', function(e) return false end)"); /* the title is gone: there is no staying */
    scene.a = 2;
    Mods_Dispatch(&scene);
    assert(Mods_Failed(mod) && !scene.handled && scene.a == 2);
    Mods_SetMenuItemSource(NULL);
    Mods_SetEnabled(mod, 0);
}

/* yfm.input: the window's, through the host, and given back when the script ends or is turned off. */
static int captured, wheel_taken, typing_on, keys_at;
static int point_at(int *x, int *y, unsigned *buttons) { return *x = -5, *y = 200, *buttons = 1, 1; }
static void moved(int *dx, int *dy, unsigned *buttons, int escape) { *dx = 3, *dy = -4, *buttons = escape ? 0x102 : 2; }
static void capture(int mode) { captured = mode; }
static int notches(void) { return -2; }
static void take_wheel(int on) { wheel_taken = on; }
static void type_keys(int on) { typing_on = on; }
static int next_key(void)
{
    static const int keys[] = {'z', 0, 'a', ' ', 8, 13, 27, 0}; /* the first typed before the script had the keyboard */
    return keys_at < 8 ? keys[keys_at++] : 0;
}
static void script_input(void)
{
    const int mod = find("events");
    static const char *const ends[] = {"error('over')", "yfm.input.capture(0) yfm.input.wheel(false) yfm.input.typing(false)", ""};
    char text[1200];
    Mods_SetMouse(moved, capture);
    Mods_SetPointer(point_at, notches, take_wheel);
    Mods_SetText(type_keys, next_key);
    for (int i = 0; i < 3; i++) {
        keys_at = 0;
        snprintf(text, sizeof(text),
                 "local i = yfm.input\n"
                 "yfm.on('damage', function(e)\n"
                 "  if e.amount == 1 then\n"
                 "    local x, y, b = i.pointer() assert(x == -5 and y == 200 and b == 1)\n"
                 "    local dx, dy, held = i.mouse() assert(dx == 3 and dy == -4 and held == 2)\n"
                 "    assert(i.wheel() == 0 and i.key() == nil)\n"
                 "    i.capture(1) i.wheel(true) i.typing(true)\n"
                 "    dx, dy, held = i.mouse() assert(held == 0x102 and i.pointer() == nil and i.wheel() == -2)\n"
                 "    assert(i.key() == 'a' and i.key() == ' ' and i.key() == 'backspace' and i.key() == 'enter')\n"
                 "    assert(i.key() == 'escape' and i.key() == nil)\n"
                 "  else %s end end)", ends[i]);
        script(text);
        Mods_DamageLife(1, 8000, 1, 0);
        if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
        assert(!Mods_Failed(mod) && captured == 1 && wheel_taken == 1 && typing_on == 1);
        Mods_DamageLife(1, 8000, 2, 0);
        assert(Mods_Failed(mod) == (i == 0));
        if (i == 2) Mods_SetEnabled(mod, 0);
        assert(!captured && !wheel_taken && !typing_on);
        Mods_SetEnabled(mod, 0);
    }
    Mods_SetMouse(NULL, NULL);
    Mods_SetPointer(NULL, NULL, NULL);
    Mods_SetText(NULL, NULL);
}

/* yfm.left: it goes down as a handler works, in a coroutine too, and a job that heeds it is never cut short. */
static void script_left(void)
{
    const int mod = find("events");
    script("local job = coroutine.wrap(function() local n = 0 while true do n = n + 1 if yfm.left() < 20000 then coroutine.yield(n) end end end)\n"
           "yfm.on('damage', function(e) local a = yfm.left() assert(a > 100000 and a <= 200000) local n = job()\n"
           "  assert(n > (last or 0) + 1000 and yfm.left() < 20000 and yfm.left() > 0) last = n end)");
    for (int i = 0; i < 20; i++) Mods_DamageLife(1, 8000, 1, 0);
    if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
    assert(!Mods_Failed(mod));
    Mods_SetEnabled(mod, 0);
}

/* yfm.game.buffer: the script's own memory, zeros, apart from each other, given back when it ends. */
static void script_buffers(void)
{
    const int mod = find("reach");
    int i;
    script("yfm.game.buffer(8)"); /* a mod that did not ask to reach the game */
    assert(Mods_Failed(find("events")) && strstr(Mods_Status(find("events")), "script_game"));
    Mods_SetEnabled(find("events"), 0);
    for (i = 0; i < 40; i++) { /* more than there is room for, were it not given back */
        reach("local g = yfm.game local a, b, c = g.buffer(20000), g.buffer(1), g.buffer(30000)\n"
              "assert(a ~= b and b ~= c and a % 16 == 0 and b % 16 == 0)\n"
              "assert(g.read(a, 'u32', 19996) == 0 and g.read(c, 'u8', 29999) == 0)\n"
              "for k = 0, 19999 do g.write(a, 'u8', k, 255) end for k = 0, 29999 do g.write(c, 'u8', k, 255) end\n"
              "assert(g.read(b, 'u32') == 0 and g.read(b, 'u32', 12) == 0)\n"
              "g.write(b, 's16', 2, -7) assert(g.read(b, 's16', 2) == -7 and g.read(b, 'u16', 2) == 65529 and g.read(b, 'u8') == 0)\n"
              "g.write(b, 'pointer', 4, a) assert(a >= 1 << 32 or g.read(b, 'pointer', 4) == a and g.read(g.read(b, 'pointer', 4), 'u8') == 255)\n"
              "g.write(b, 'written', 8, a) assert(g.read(b, 'written', 8) == a)\n"
              "assert(not pcall(g.buffer, 20000) and not pcall(g.buffer, 0) and not pcall(g.buffer, 65537) and not pcall(g.buffer))\n"
              "assert(not pcall(g.read, 0, 'u8') and not pcall(g.read, a, 'u64') and not pcall(g.read, 'No_Such', 'u8'))");
        if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
        assert(!Mods_Failed(mod));
    }
    Mods_SetEnabled(mod, 0);
}

/* yfm.cards and yfm.duel: what the game gives, as tables, and nothing of the game to change through them. */
static int view_duels;
static int view_count(void) { return 3; }
static int view_card(int id, MemoriesLuaCard *out)
{
    if (id < 1 || id > 3) return 0;
    strcpy(out->name, id == 1 ? "Drag\xC3\xA3o" : id == 2 ? "Raigeki" : "One star");
    out->kind = id == 2 ? "magic" : "monster";
    out->attack = 3000, out->defense = 2500, out->level = 8, out->type = 1, out->attribute = 2;
    out->stars[0] = id == 1 ? 3 : 0, out->stars[1] = 7;
    return 1;
}
static int view_find(const char *name) { return strcmp(name, "Raigeki") ? -1 : 2; }
static int view_duel(MemoriesLuaDuel *out)
{
    if (!view_duels) return 0;
    out->turn = 1, out->field = 4;
    out->sides[0].life = 7900, out->sides[0].deck = 35, out->sides[1].life = 8000, out->sides[1].deck = 34;
    out->sides[0].hand[4] = (MemoriesLuaDuelCard){.id = 2, .attack = 1, .defense = 2};
    out->sides[1].monsters[1] = (MemoriesLuaDuelCard){.id = 1, .attack = 3500, .defense = 3000, .face_down = 1, .defending = 1};
    out->sides[1].spells[0] = (MemoriesLuaDuelCard){.id = 3, .attack = 9, .used = 1};
    return 1;
}
static int view_duelists(void) { return 2; }
static int view_duelist(int id, MemoriesLuaDuelist *out)
{
    if (id < 1 || id > 2) return 0;
    strcpy(out->name, id == 1 ? "Simon Muran" : "Mine");
    out->base = 1, out->wins = 3 * id, out->losses = id;
    return 1;
}
static int view_duelist_find(const char *name) { return strcmp(name, "Mine") ? -1 : 2; }
/* yfm.files, yfm.duelists, yfm.disc: read, and only read. */
static void script_files(void)
{
    const int mod = find("events");
    write_text("mods/events/data.txt", "a\nb");
    write_text("mods/plain/other.txt", "not its own");
    script("yfm.on('damage', function()\n"
           "  assert(yfm.files.read('data.txt') == 'a\\nb' and yfm.files.read('none.txt') == nil and yfm.files.read('../plain/other.txt') == nil)\n"
           "  assert(yfm.files.write == nil and yfm.save.read('data.txt') == nil)\n"
           "  local d = yfm.duelists local m = d.get(2)\n"
           "  assert(d.count() == 2 and d.find('Mine') == 2 and d.find('none') == nil and d.get(0) == nil and d.get(3) == nil)\n"
           "  assert(m.id == 2 and m.name == 'Mine' and m.base == 1 and m.wins == 6 and m.losses == 2)\n"
           "  local r = yfm.disc.read\n"
           "  assert(r('DATA/TEST.MRG', 0, 3) == string.char(0, 1, 2) and r('DATA/TEST.MRG', 2047, 2) == string.char(255, 1))\n"
           "  assert(#r('DATA/TEST.MRG', 0, 1048576) == 5000 and #r('DATA/TEST.MRG', 4990, 100) == 10 and r('DATA/TEST.MRG', 5000, 1) == nil)\n"
           "  assert(r('DATA/NONE.MRG', 0, 1) == nil)\n"
           "  assert(not pcall(r, 'DATA/TEST.MRG', -1, 1) and not pcall(r, 'DATA/TEST.MRG', 0, 0) and not pcall(r, 'DATA/TEST.MRG', 0, 1048577))\n"
           "end)");
    Mods_DamageLife(1, 8000, 1, 0);
    if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
    assert(!Mods_Failed(mod));
    Mods_SetEnabled(mod, 0);
}
static char acts[400];
static int view_act(const MemoriesLuaAct *act)
{
    const size_t at = strlen(acts);
    if (act->what == MEMORIES_ACT_MAGIC && act->number != 337) return -1;
    if (act->what == MEMORIES_ACT_FIELD && act->number > 6) return -1;
    snprintf(acts + at, sizeof(acts) - at, "%d:%d:%d:%d:%d ", act->what, act->side, act->place, act->number, act->defense);
    return act->side == 0 || act->what != MEMORIES_ACT_DESTROY;
}
static void script_acts(void)
{
    const int mod = find("events");
    acts[0] = 0;
    script("yfm.on('damage', function()\n"
           "  local a = yfm.act\n"
           "  assert(a.heal(0, 1) == true and a.damage(1, 65535) and a.boost(0, 5, 300) and a.boost(1, 1, -200, 0))\n"
           "  assert(a.destroy(0, 2) and a.destroy(1, 3) == false and a.magic(1, 337) and a.field(0, 6))\n"
           "  for _, bad in ipairs{{a.heal, 2, 1}, {a.heal, 0, 0}, {a.heal, 0, 65536}, {a.damage, 0, -1}, {a.boost, 0, 6, 1}, {a.boost, 0, 0, 1},\n"
           "    {a.boost, 0, 1}, {a.boost, 0, 1, 65536}, {a.destroy, 0}, {a.magic, 0, 336}, {a.field, 0, 7}, {a.heal, 0, 1.5}} do assert(not pcall(table.unpack(bad))) end\n"
           "  local ok, why = pcall(a.magic, 0, 336) assert(why:find('card 336 is no magic card', 1, true))\n"
           "  ok, why = pcall(a.heal, 0, 0) assert(why:find('argument 2 is 1 to 65535', 1, true))\n"
           "end)");
    Mods_DamageLife(1, 8000, 1, 0);
    if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
    assert(!Mods_Failed(mod) && !strcmp(acts, "0:0:0:1:0 1:1:0:65535:0 2:0:4:300:300 2:1:0:-200:0 3:0:1:0:0 3:1:2:0:0 4:1:0:337:0 5:0:0:6:0 "));
    Mods_SetEnabled(mod, 0);
}
static void script_reads(void)
{
    static const MemoriesLuaView view = {view_count, view_card, view_find, view_duel, view_duelists, view_duelist, view_duelist_find, view_act};
    const int mod = find("events");
    /* Before the cards are there a script is told so, and may look without ending. */
    script("yfm.cards.count()");
    assert(Mods_Failed(mod) && strstr(Mods_Status(mod), "not there yet"));
    script("early = {pcall(yfm.cards.find, 'Raigeki')} assert(not early[1] and not pcall(yfm.duel))\n"
           "yfm.on('damage', function(e)\n"
           "  if e.amount == 1 then assert(yfm.duel() == nil) return end\n"
           "  local c = yfm.cards\n"
           "  assert(c.count() == 3 and c.find('Raigeki') == 2 and c.find('none') == nil)\n"
           "  assert(c.get(0) == nil and c.get(4) == nil and c.get(-1) == nil and c.get((1 << 32) + 1) == nil and c.get(math.mininteger) == nil)\n"
           "  local d = c.get(1)\n"
           "  assert(d.id == 1 and d.name == 'Drag\xC3\xA3o' and d.kind == 'monster' and d.attack == 3000 and d.defense == 2500)\n"
           "  assert(d.level == 8 and d.type == 1 and d.attribute == 2 and #d.stars == 2 and d.stars[1] == 3 and d.stars[2] == 7)\n"
           "  d.attack = 5 assert(c.get(1).attack == 3000)\n"
           "  local m = c.get(2) assert(m.kind == 'magic' and m.attack == nil and m.stars == nil and m.level == nil)\n"
           "  assert(#c.get(3).stars == 1 and c.get(3).stars[1] == 7)\n"
           "  assert(not pcall(c.get, 'x') and not pcall(c.get) and not pcall(c.find))\n"
           "  local u = yfm.duel()\n"
           "  assert(u.turn == 1 and u.field == 4 and u.sides[0].life == 7900 and u.sides[0].deck == 35)\n"
           "  assert(u.sides[1].life == 8000 and u.sides[1].deck == 34 and u.sides[2] == nil)\n"
           "  local h, x, s = u.sides[0].hand, u.sides[1].monsters, u.sides[1].spells\n"
           "  assert(h[1] == nil and h[5].id == 2 and h[5].attack == 1 and h[5].defending == nil and h[5].face_down == false)\n"
           "  assert(x[1] == nil and x[2].id == 1 and x[2].attack == 3500 and x[2].defense == 3000)\n"
           "  assert(x[2].face_down == true and x[2].defending == true and x[2].used == false)\n"
           "  assert(s[1].id == 3 and s[1].attack == nil and s[1].used == true and next(u.sides[0].spells) == nil) end)");
    assert(!Mods_Failed(mod));
    MemoriesLuaView_Set(&view);
    view_duels = 0;
    Mods_DamageLife(1, 8000, 1, 0);
    view_duels = 1;
    Mods_DamageLife(1, 8000, 2, 0);
    if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
    assert(!Mods_Failed(mod));
    MemoriesLuaView_Set(NULL);
    Mods_SetEnabled(mod, 0);
    MemoriesLuaView_Set(&view);
    script_acts();
    script_files();
    MemoriesLuaView_Set(NULL);
}

/* The recorder's turn with a mod's own folder (a play puts the replay's files there): before the script's first line, and once,
 * as a script that starts again has written there since. */
static char told[200];
static void replay_puts_data(const char *id, int opt_out)
{
    char path[1200];
    FILE *file;
    snprintf(told + strlen(told), sizeof(told) - strlen(told), "%s%d ", id, opt_out);
    snprintf(path, sizeof(path), "%s/mod-data", root);
    mkdir(path, 0777);
    snprintf(path, sizeof(path), "%s/mod-data/%s", root, id);
    mkdir(path, 0777);
    snprintf(path, sizeof(path), "%s/mod-data/%s/pick.txt", root, id);
    assert((file = fopen(path, "wb")) && fputs("the replay's", file) >= 0 && !fclose(file));
}
static void script_replay_data(void)
{
    const int mod = find("events"), late = find("private");
    Mods_ReplayDataHook(replay_puts_data);
    script("pick = yfm.save.read('pick.txt') assert(pick == \"the replay's\") yfm.save.write('pick.txt', 'its own')");
    if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
    assert(!Mods_Failed(mod) && !strcmp(told, "events0 "));
    script("assert(yfm.save.read('pick.txt') == 'its own')");
    assert(!Mods_Failed(mod) && !strcmp(told, "events0 "));
    Mods_SetEnabled(find("plain"), 0); /* no code: no folder */
    Mods_SetEnabled(find("plain"), 1);
    Mods_SetEnabled(late, 1); /* turned on later, and it keeps its folder out of replays */
    assert(!Mods_Failed(late) && !strcmp(told, "events0 private1 "));
    Mods_ReplayDataHook(NULL);
    Mods_SetEnabled(late, 0);
    Mods_SetEnabled(mod, 0);
}

int main(void)
{
    char settings[1024], line[1024];
    static uint32_t pixels[320 * 240];
    MenuCanvas canvas = {pixels, 320, 320, 240, 1};
    int box[4] = {0};
    int index, other, late;
    unsigned hash;
    assert(scratch_dir(root, sizeof(root), "memories-mods"));
    make_dir("mods");
    snprintf(settings, sizeof(settings), "%s/settings.txt", root);
    assert(!setenv("MEMORIES_SETTINGS", settings, 1));
    assert(!setenv("MEMORIES_USER_DIR", root, 1));
    Settings_Load();
    Mods_SetTexturePack(NULL, NULL);
    Mods_SetAssets(NULL, NULL);
    /* A script mod: no library at all. It counts its frames, draws in the
     * overlay and logs; its reset is a call too. */
    make_dir("mods/scripted");
    write_text("mods/scripted/mod.json",
               "{ \"id\": \"scripted\", \"name\": \"Scripted\", \"enabled\": true, \"script\": \"main.lua\" }");
    write_text("mods/scripted/main.lua",
               "frames = 0\n"
               "function init() started = 'ok' end\n"
               "function frame() frames = frames + 1 end\n"
               "function overlay() yfm.draw.text(10, 10, started .. ' ' .. frames, 0xFFFFFF, 1) end\n"
               "function reset() frames = 0 end\n");
    /* A script with an error: it ends, and the reason is the mod's status. */
    make_dir("mods/script-broken");
    write_text("mods/script-broken/mod.json",
               "{ \"id\": \"script-broken\", \"name\": \"Broken\", \"enabled\": true, \"script\": \"main.lua\" }");
    write_text("mods/script-broken/main.lua", "error('boom')\n");
    /* One whose error comes later, in a frame. */
    make_dir("mods/script-late");
    write_text("mods/script-late/mod.json", "{ \"id\": \"script-late\", \"enabled\": true, \"script\": \"main.lua\" }");
    write_text("mods/script-late/main.lua", "function frame() local t = nil; return t.x end\n");
    /* And a mod without one. */
    make_dir("mods/plain");
    write_text("mods/plain/mod.json", "{ \"id\": \"plain\", \"enabled\": true }");
    make_dir("mods/events");
    write_text("mods/events/mod.json", "{ \"id\": \"events\", \"enabled\": true, \"script\": \"main.lua\""
               ", \"settings\": [{\"key\": \"first\", \"label\": \"First\", \"type\": \"int\", \"min\": 0, \"max\": 9, \"default\": 1}, {\"key\": \"second\", \"label\": \"Second\", \"type\": \"int\", \"min\": 0, \"max\": 9, \"default\": 1}] }");
    make_dir("mods/reach");
    write_text("mods/reach/mod.json", "{ \"id\": \"reach\", \"enabled\": true, \"script\": \"main.lua\", \"script_game\": true"
               ", \"settings\": [{\"key\": \"first\", \"label\": \"First\", \"type\": \"int\", \"min\": 0, \"max\": 9, \"default\": 1}, {\"key\": \"second\", \"label\": \"Second\", \"type\": \"int\", \"min\": 0, \"max\": 9, \"default\": 1}] }");
    write_text("mods/reach/main.lua", "");
    write_text("mods/events/main.lua", "");
    make_dir("mods/private");
    write_text("mods/private/mod.json", "{ \"id\": \"private\", \"enabled\": false, \"script\": \"main.lua\", \"replay_data\": false }");
    write_text("mods/private/main.lua", "assert(yfm.save.read('pick.txt'))");
    /* The example as it ships. */
    make_dir("mods/lua-rules");
    copy_text_file("examples/mods/lua-rules/mod.json", "mods/lua-rules/mod.json");
    copy_text_file("examples/mods/lua-rules/main.lua", "mods/lua-rules/main.lua");
    /* A script that leaves its mod: refused like a library that does. */
    make_dir("mods/script-outside");
    write_text("mods/script-outside/mod.json",
               "{ \"id\": \"script-outside\", \"script\": \"../main.lua\" }");
    Mods_Load();
    index = find("scripted");
    other = find("script-broken");
    assert(index >= 0 && Mods_Active(index));
    /* Code, with no object of a target's: its text is in its hash. */
    assert(Mods_HasCode(index) && !Mods_CodeHash(index) && Mods_ScriptHash(index) && !Mods_ScriptHash(find("plain")));
    Mods_ReplaySetLine(line, sizeof(line));
    assert(strstr(line, "/code/") && !strstr(line, Mods_CodeTarget()));
    hash = Mods_ReplayHash(index);
    /* Its overlay is drawn with no C mod's beside it; the others add nothing. */
    assert(Mods_OverlaySignature(1) && Mods_OverlaySignature(1) != Mods_OverlaySignature(2));
    /* The callbacks run where a C mod's do: frame once a frame, overlay in
     * the overlay pass, reset after a load. */
    Mods_DrawFrame();
    Mods_DrawFrame();
    Mods_DrawOverlay(&canvas, 1, text_drawn, text_measured, &box[0], &box[1], &box[2], &box[3]);
    assert(!strcmp(drawn_text, "ok 2") && box[2] > 0); /* the window is its to draw on */
    Mods_Reset();
    Mods_DrawOverlay(&canvas, 1, text_drawn, text_measured, &box[0], &box[1], &box[2], &box[3]);
    assert(!strcmp(drawn_text, "ok 0"));
    /* An error, as it starts or in a frame: said beside the mod, which stays
     * applied (its data would), and the script runs no more. */
    late = find("script-late");
    assert(Mods_Active(other) && Mods_Failed(other) && strstr(Mods_Status(other), "boom"));
    assert(Mods_Active(late) && Mods_Failed(late) && strstr(Mods_Status(late), "frame: "));
    assert(!Mods_Failed(index) && !Mods_Failed(find("plain")));
    /* A script outside the mod is a broken mod. */
    assert(find("script-outside") >= 0 && Mods_Failed(find("script-outside")));
    /* Off, its state is gone; on again, it starts anew, from the text it has now. */
    Mods_SetEnabled(index, 0);
    assert(!Mods_Active(index) && !Mods_OverlaySignature(1));
    write_text("mods/scripted/main.lua", "function overlay() yfm.draw.text(10, 10, 'anew', 0xFFFFFF, 1) end\n");
    Mods_SetEnabled(index, 1);
    assert(Mods_Active(index) && !Mods_Failed(index) && Mods_ReplayHash(index) != hash);
    Mods_DrawOverlay(&canvas, 1, text_drawn, text_measured, &box[0], &box[1], &box[2], &box[3]);
    assert(!strcmp(drawn_text, "anew"));
    events();
    script_state();
    script_reads();
    script_moments();
    script_left();
    script_buffers();
    script_media();
    script_menus();
    script_input();
    script_area();
    script_replay_data();
    Mods_Shutdown();
    printf("lua mods: ok\n");
    return 0;
}
