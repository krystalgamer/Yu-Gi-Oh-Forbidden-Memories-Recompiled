/* A script mod in the mod system (src/pc/mods/mods.c): the "script" key, its
 * callbacks where a C mod's run, an error that ends the script alone, and its
 * bytes in what identifies the mod, with nothing changed for the others. The
 * mods test's own fixtures and stubs are the base (mods_test.c). */
#define main original_mods_test
#include "mods_test.c"
#undef main
#include "pc/platform/menu.h"
#include <setjmp.h>
#ifdef __SANITIZE_ADDRESS__
#include <sanitizer/lsan_interface.h>
#endif
#include "pc/mods/lua_yfm.h"
#include "pc/mods/lua_view.h"
#include "pc/mods/lua_game.h"
#include "pc/debug/pad_line.h"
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

/* The Reward Pool Selector as it ships: the chosen pool for every card, and the rank's where the setting is none of the pools. */
static void reward_pool(void)
{
    static const int chosen[] = {0, 1, 2, 3, 4, -1};
    const int mod = find("reward-pool-selector");
    assert(!Mods_Active(mod));
    Mods_SetEnabled(mod, 1);
    for (int i = 0; i < 6; i++) {
        if (i) Settings_SetNamed("mod.reward-pool-selector.pool", chosen[i]); /* first with none saved */
        for (int rank = 0; rank < 3; rank++) {
            const int pool = chosen[i] >= 1 && chosen[i] <= 3 ? chosen[i] - 1 : rank;
            rolled = -1;
            assert(Mods_RollDrop(rank, roll_drop, drop_valid) == 100 + pool && rolled == pool);
        }
    }
    assert(!Mods_Failed(mod));
    Mods_SetEnabled(mod, 0);
    Settings_SetNamed("mod.reward-pool-selector.pool", 3);
    assert(Mods_RollDrop(0, roll_drop, drop_valid) == 100);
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
/* The same for yfm.sound.new, which hands over any samples; no room for those at 8001. */
static int new_count, new_channels[2];
static size_t new_frames[2];
static unsigned new_rates[2];
static int16_t new_samples[4];
static int new_sound(int mod, const char *id, const int16_t *samples, size_t frames, int channels, unsigned rate)
{
    (void)mod, (void)id;
    if (rate == 8001) return -1;
    if (new_count < 2) new_frames[new_count] = frames, new_channels[new_count] = channels, new_rates[new_count] = rate;
    if (!new_count) memcpy(new_samples, samples, frames * (size_t)channels * sizeof(*samples));
    return 100 + ++new_count;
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

/* The model service's two calls (mods.h): before any mod's reset, and after each callback of a script's, one that ended it
 * in the middle too; the frame begins with one for anyone's pass. */
static char models_log[256];
static void models_forget(void) { strcat(models_log, "forget "); }
static void models_returned(int mod) { strcat(models_log, mod < 0 ? "any " : mod != find("events") ? "" : Mods_CallsUnderWay(mod) ? "inner " : "mine "); }
static void script_models(void)
{
    const int mod = find("events");
    Mods_ModelsForget = models_forget;
    Mods_ModelsReturned = models_returned;
    models_log[0] = '\0';
    script("function frame() end function reset() error('over') end yfm.on('damage', function() end)");
    models_log[0] = '\0';
    Mods_DrawFrame();
    assert(!strcmp(models_log, "any mine "));
    models_log[0] = '\0';
    Mods_DamageLife(1, 8000, 1, 0);
    assert(!strcmp(models_log, "mine mine ")); /* before the damage, and after it */
    /* Inside another callback of the same mod's, it is told apart from the outer one's end. */
    models_log[0] = '\0';
    Mods_CallBegins(mod);
    Mods_DamageLife(1, 8000, 1, 0);
    assert(!strcmp(models_log, "inner inner "));
    models_log[0] = '\0';
    Mods_CallEnds(mod);
    assert(!strcmp(models_log, "mine ") && !Mods_CallsUnderWay(mod));
    Mods_CallBegins(mod); /* and one a loaded state cut off is no more */
    models_log[0] = '\0';
    Mods_Reset();
    assert(Mods_Failed(mod) && !strcmp(models_log, "forget mine "));
    Mods_ModelsForget = NULL;
    Mods_ModelsReturned = NULL;
    Mods_SetEnabled(mod, 0);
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
    out->base = 1, out->wins = 3 * id, out->losses = id, out->sight = id == 2;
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
           "  assert(m.id == 2 and m.name == 'Mine' and m.base == 1 and m.wins == 6 and m.losses == 2 and m.sight == true and d.get(1).sight == false)\n"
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
static int act_damages; /* the act comes back as an event at once */
static int act_loads; /* or a state is loaded from in there, which does not come back */
static jmp_buf act_loaded;
static int act_quits;   /* or the game quits in it */
static void shut_hook(MemoriesModEvent *event) { (void)event; }
static int view_act(const MemoriesLuaAct *act)
{
    if (act_loads) Mods_Reset(), longjmp(act_loaded, 1);
    if (act_damages) Mods_DamageLife(0, 8000, 1, 0);
    const size_t at = strlen(acts);
    if (act->what == MEMORIES_ACT_MAGIC && act->number != 337) return -1;
    if (act->what == MEMORIES_ACT_FIELD && act->number > 6) return -1;
    snprintf(acts + at, sizeof(acts) - at, "%d:%d:%d:%d:%d ", act->what, act->side, act->place, act->number, act->defense);
    if (act_quits) { /* where the game would not come back from: what is hung in after it stays */
        act_quits = 0;
        assert(Mods_HasSubscribers(MEMORIES_EVENT_REWARD));
        Mods_Shutdown();
        assert(!Mods_HasSubscribers(MEMORIES_EVENT_REWARD) && Mods_Subscribe(find("plain"), MEMORIES_EVENT_REWARD, 0, shut_hook));
    }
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
    static const MemoriesLuaView view = {view_count, view_card, view_find, view_duel, view_duelists, view_duelist, view_duelist_find, view_act,
                                         NULL, NULL};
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

/* --- API 3 (issue #525) ------------------------------------------------ */

static void well(int mod)
{
    if (Mods_Failed(mod)) fprintf(stderr, "%s\n", Mods_Status(mod));
    assert(!Mods_Failed(mod));
}
/* The script of "events", run to its end by a "damage" handler: `text` has to go through. */
static void in_event(const char *text)
{
    static char all[8192];
    const int mod = find("events");
    assert(snprintf(all, sizeof(all), "yfm.on('damage', function(e)\n%s\nend)", text) < (int)sizeof(all));
    script(all);
    well(mod);
    Mods_DamageLife(1, 8000, 1, 0);
    well(mod);
}
static const char *const endings[] = {"error('over')", "while true do end", ""}; /* the last: its mod is turned off */
/* What `takes` took is given back however the script ends. */
static void ends(const char *takes, void (*taken)(int))
{
    const int mod = find("events");
    char text[1024];
    for (int i = 0; i < 3; i++) {
        snprintf(text, sizeof(text), "yfm.on('damage', function(e) if e.amount == 1 then %s else %s end end)", takes, endings[i]);
        script(text);
        Mods_DamageLife(1, 8000, 1, 0);
        well(mod);
        taken(1);
        Mods_DamageLife(1, 8000, 2, 0);
        assert(Mods_Failed(mod) == (i < 2));
        if (i == 2) Mods_SetEnabled(mod, 0);
        taken(0);
        Mods_SetEnabled(mod, 0);
    }
}

/* yfm.setting: what the Mods window shows, the manifest's "default" (1 for "first") before the script's own fallback. */
static void script_settings(void)
{
    Settings_RemoveNamed("mod.events.first");
    in_event("  assert(yfm.setting('first') == 1 and yfm.setting('first', 7) == 1)\n"
             "  assert(yfm.setting('undeclared') == 0 and yfm.setting('undeclared', 7) == 7)");
    Settings_SetNamed("mod.events.first", 0);
    in_event("assert(yfm.setting('first') == 0 and yfm.setting('first', 7) == 0)");
    assert(!setenv("MEMORIES_MOD_EVENTS_FIRST", "5", 1));
    in_event("assert(yfm.setting('first', 7) == 5)");
    assert(!unsetenv("MEMORIES_MOD_EVENTS_FIRST"));
    in_event("yfm.set_setting('first', 3) assert(yfm.setting('first') == 3)");
    Settings_RemoveNamed("mod.events.first");
    Mods_SetEnabled(find("events"), 0);
}

/* What yfm.on and yfm.after return: the handler goes, that one and no other, and its place can be taken again. */
static void script_off(void)
{
    const int mod = find("events"), other = find("reach");
    script("local offs = {}\n"
           "for i = 1, 3 do offs[i] = yfm.on('damage', function(e) e.amount = e.amount + 10 ^ i // 1 | 0 end) end\n"
           "local off = yfm.after('damage', function() seen = (seen or 0) + 1 end)\n"
           "yfm.on('reward', function(e) if e.card <= 3 then offs[e.card]() elseif e.card == 4 then off() else e.card = seen end end)");
    well(mod);
    assert(8000 - Mods_DamageLife(1, 8000, 1, 0) == 1111);
    sent(MEMORIES_EVENT_REWARD, 2, 0, 0, 0);
    assert(8000 - Mods_DamageLife(1, 8000, 1, 0) == 1011);
    sent(MEMORIES_EVENT_REWARD, 4, 0, 0, 0);
    Mods_DamageLife(1, 8000, 1, 0);
    assert(sent(MEMORIES_EVENT_REWARD, 9, 0, 0, 0).a == 2); /* after() heard two of the three */
    reach("yfm.on('damage', function(e) e.amount = e.amount * 2 end) yfm.on('damage', function(e) e.amount = e.amount * 2 end)");
    sent(MEMORIES_EVENT_REWARD, 2, 0, 0, 0); /* twice: the place is another script's by now */
    sent(MEMORIES_EVENT_REWARD, 4, 0, 0, 0);
    assert(8000 - Mods_DamageLife(1, 8000, 1, 0) == 4 * 1011);
    Mods_SetEnabled(other, 0);
    /* From inside itself, and as often as there is no room for. */
    script("local off\n"
           "off = yfm.on('damage', function(e) off() e.amount = 5 end)\n"
           "for i = 1, 5000 do yfm.on('damage', function() end)() end");
    well(mod);
    assert(Mods_DamageLife(1, 8000, 1, 0) == 7995 && Mods_DamageLife(1, 8000, 1, 0) == 7999);
    script("assert(not pcall(function() for i = 1, 2000 do last = yfm.on('damage', print) end end)) last() yfm.on('damage', print)\n"
           "assert(not pcall(yfm.on, 'damage', print))");
    well(mod);
    Mods_SetEnabled(mod, 0);
}

/* yfm.on("effect"): once for the two calls that start a card's effect, and none of those that run it. */
static int effect_side;
static int view_side(void) { return effect_side; }
static int effect_call(int card, int second, int frame)
{
    MemoriesModEvent event = {MEMORIES_EVENT_EFFECT, MEMORIES_BEFORE, card, second, frame, 0, 0};
    int left_out;
    Mods_Dispatch(&event);
    left_out = event.handled;
    event.phase = MEMORIES_AFTER;
    Mods_Dispatch(&event);
    return left_out;
}
static void redirect(MemoriesModEvent *event) { if (event->phase == MEMORIES_BEFORE && !event->c) event->a = 5; }
static void script_effects(void)
{
    const int mod = find("events");
    script("yfm.on('effect', function(e) yfm.act.heal(e.side, e.card) if e.card == 5 then return false end end)\n"
           "yfm.after('effect', function(e) yfm.act.damage(e.side, e.card) end)");
    acts[0] = 0, effect_side = 1;
    assert(!effect_call(4, 0, 0) && !effect_call(4, 1, 1) && !effect_call(4, 1, 0) && !effect_call(0, 0, 1));
    assert(!strcmp(acts, "0:1:0:4:0 1:1:0:4:0 "));
    acts[0] = 0, effect_side = 0;
    assert(effect_call(5, 0, 0) && effect_call(5, 1, 0));
    assert(!strcmp(acts, "0:0:0:5:0 ")); /* nothing was started: there is no after */
    assert(!effect_call(5, 1, 0)); /* one answer for one start */
    assert(effect_call(5, 0, 0) && !effect_call(4, 0, 0) && !effect_call(5, 1, 0));
    /* A state loaded between the two has the answer; one from before states had it does not, and it is asked for again. */
    for (int card = 4; card <= 5; card++) {
        unsigned size;
        unsigned char half[32];
        effect_call(card, 0, 0);
        assert(Mods_EffectState(&size) && size <= sizeof(half));
        memcpy(half, Mods_EffectState(&size), size);
        effect_call(9 - card, 0, 0), effect_call(9 - card, 1, 0); /* played on, and back */
        memcpy(Mods_EffectState(&size), half, size);
        Mods_Reset();
        acts[0] = 0;
        assert(effect_call(card, 1, 0) == (card == 5) && !acts[0]);
        Mods_LeaveEffectOut(-1);
        assert(effect_call(card, 1, 0) == (card == 5) && strstr(acts, card == 5 ? "0:0:0:5:0 " : "0:0:0:4:0 "));
    }
    well(mod);
    {
        /* A mod before it makes every card another, at both calls: the answer is still for the card that was played. */
        const int token = Mods_Subscribe(find("plain"), MEMORIES_EVENT_EFFECT, 10, redirect);
        assert(effect_call(4, 0, 0) && effect_call(4, 1, 0) && !effect_call(4, 1, 1));
        Mods_Unsubscribe(find("plain"), token);
    }
    /* The answer stands with the handler gone, by itself or as the script ended. */
    script("local off off = yfm.on('effect', function() off() return false end) yfm.on('turn', function() error('over') end)");
    assert(effect_call(4, 0, 0) && effect_call(4, 1, 0) && !effect_call(4, 0, 0) && !effect_call(4, 1, 0));
    script("yfm.on('effect', function() return false end) yfm.on('turn', function() error('over') end)");
    assert(effect_call(4, 0, 0));
    Mods_TurnBegan(0);
    assert(Mods_Failed(mod) && effect_call(4, 1, 0) && !effect_call(4, 0, 0));
    script("yfm.on('effect', function() return 5 end)");
    assert(!effect_call(4, 0, 0) && Mods_Failed(mod) && strstr(Mods_Status(mod), "effect: "));
    Mods_SetEnabled(mod, 0);
}

/* stop(): once, with yfm and what the mod has still there. */
static int stops(void)
{
    int n = 0;
    for (const char *at = acts; (at = strstr(at, "1:0:0:77:0 ")); at++) n++;
    return n;
}
static void script_stop(void)
{
    const int mod = find("events");
    static const char *const text = "local s = yfm.sound.new(8000, 1, 'ab')\n"
                                    "yfm.on('damage', function(e) error('over') end)\n"
                                    "function stop() assert(yfm.sound.play(s) and yfm.save.write('stopped.txt', 'x')) yfm.act.damage(0, 77) end";
    Mods_SetAudioClips(new_sound, play_sound, free_sound);
    acts[0] = 0, sound_played = 0;
    script(text);
    well(mod);
    Mods_DrawFrame();
    Mods_Reset();
    assert(!stops());
    Mods_SetEnabled(mod, 0);
    well(mod);
    assert(stops() == 1 && sound_played);
    Mods_SetEnabled(mod, 0);
    Mods_DrawFrame();
    assert(stops() == 1);
    script(text); /* it had an error: no more of it is called */
    Mods_DamageLife(1, 8000, 1, 0);
    assert(Mods_Failed(mod));
    Mods_SetEnabled(mod, 0);
    assert(stops() == 1);
    for (int i = 0; i < 2; i++) { /* an error in it, or no end: said, and it is gone all the same */
        char bad[200];
        snprintf(bad, sizeof(bad), "yfm.on('damage', function(e) e.amount = 9 end) yfm.input.take(1) function stop() %s end", endings[i]);
        script(bad);
        assert(Mods_TakenPads(0) == 1);
        Mods_SetEnabled(mod, 0);
        assert(strstr(Mods_Status(mod), "stop: ") && !Mods_TakenPads(0) && Mods_DamageLife(1, 8000, 1, 0) == 7999);
    }
    Mods_SetAudioClips(NULL, NULL, NULL);
}
/* And as the game quits, once: the last thing here. A function of the game's that a stop() calls may come to where the game
 * quits: the rest of it is done there, and not again. */
static void script_quits(void)
{
    acts[0] = 0;
    script("function stop() yfm.act.damage(0, 77) end");
    reach("function stop() yfm.act.damage(0, 77) yfm.act.heal(0, 9) end");
    well(find("events"));
    well(find("reach"));
    assert(Mods_Subscribe(find("plain"), MEMORIES_EVENT_REWARD, 0, shut_hook));
    act_quits = 1;
    Mods_Shutdown();
    assert(stops() == 2 && strstr(acts, "0:0:0:9:0 ") && Mods_HasSubscribers(MEMORIES_EVENT_REWARD));
    acts[0] = 0;
    Mods_Shutdown();
    assert(!acts[0]);
}

/* yfm.menu_open, yfm.input.take, yfm.hud.hide and yfm.limit. */
static unsigned menus_up;
static unsigned menus_are_up(void) { return menus_up; }
static int bar_is_high(void) { return 33; }
static unsigned short all_held(int port) { return port ? 0x0001 : 0x4000; }
static long limit_named(const char *name) { return !strcmp(name, "attack") ? 9999 : !strcmp(name, "life_points_max") ? 0 : -1; }
static void pads_are_taken(int yes) { assert(Mods_TakenPads(0) == (yes ? 0x6000u : 0) && Mods_TakenPads(1) == (yes ? 1u : 0)); }
static void hud_is_hidden(int yes) { assert(Mods_HiddenHud() == (yes ? MEMORIES_HUD_RANK | MEMORIES_HUD_FREE_DUEL_PROGRESS : 0u)); }
static void script_host(void)
{
    const int mod = find("events"), other = find("reach");
    static const char *const words[] = {"window", "notice", "window", "bar", "save", "decks", "bar", "window"};
    char text[200];
    in_event("assert(yfm.menu_open() == false and yfm.draw.menu_height() == 0)");
    script("function overlay() assert(yfm.draw.menu_height() == 0) end");
    one_overlay();
    well(mod);
    Mods_SetMenu(menus_are_up, bar_is_high);
    menus_up = 0;
    in_event("local up, down = yfm.menu_open() assert(up == false and down == false)");
    for (int i = 0; i < 8; i++) { /* the player is in the first of several */
        menus_up = (0xFFu << i) & 0xFF;
        snprintf(text, sizeof(text), "assert(yfm.menu_open() == '%s')", words[i]);
        in_event(text);
        menus_up = 1u << i;
        in_event(text);
        in_event(i == 6 ? "assert(not select(2, yfm.menu_open()))" : "assert(select(2, yfm.menu_open()))"); /* the bar alone, over a phone's picture */
    }
    script("assert(yfm.draw.menu_height() == 0) function overlay() assert(yfm.draw.menu_height() == 33) end");
    one_overlay();
    well(mod);
    {
        static uint32_t pixels[32 * 24]; /* a picture's dump has no bar on it */
        script("function overlay() assert(yfm.draw.menu_height() == 0) end");
        Mods_DrawPictureOverlay(pixels, 32, 24, 320, text_drawn, text_measured);
        well(mod);
        one_overlay();
        assert(Mods_Failed(mod));
    }
    Mods_SetMenu(NULL, NULL);

    Mods_PadSource = all_held;
    in_event("local i = yfm.input i.take(0x6000) i.take(1, 1) assert(i.pad() == 0x4000 and i.pad(1) == 1)\n"
             "for _, bad in ipairs{{}, {-1}, {0x10000}, {1.5}, {'x'}, {1, 2}, {1, -1}} do assert(not pcall(i.take, table.unpack(bad))) end");
    pads_are_taken(1);
    reach("yfm.input.take(0x4001)"); /* each its own */
    assert(Mods_TakenPads(0) == 0x6001);
    Mods_DamageLife(1, 8000, 1, 0);
    in_event("yfm.input.take(0x0002)");
    assert(Mods_TakenPads(0) == 0x4003 && !Mods_TakenPads(1));
    in_event("yfm.input.take(2) yfm.input.take(0)");
    assert(Mods_TakenPads(0) == 0x4001);
    Mods_SetEnabled(other, 0);
    pads_are_taken(0);
    ends("yfm.input.take(0x6000) yfm.input.take(1, 1)", pads_are_taken);
    Mods_PadSource = NULL;
    script("function overlay() local ok, why = pcall(yfm.input.take, 1) assert(not ok and why:find('overlay')) end");
    one_overlay();
    well(mod);
    assert(!Mods_TakenPads(0));
    {
        /* A save state has them, for the script that took them and while it runs; what a state has none of is let go. */
        uint32_t kept_pads[4][2] = {{0}};
        in_event("yfm.input.take(0x6000) yfm.input.take(1, 1)");
        reach("yfm.input.take(2)");
        assert(Mods_TakenPadsSave(kept_pads, 1) == 1 && Mods_TakenPadsSave(kept_pads, 4) == 2);
        in_event("yfm.input.take(0x0400)");
        Mods_TakenPadsLoad(kept_pads, 2);
        assert(Mods_TakenPads(0) == 0x6002 && Mods_TakenPads(1) == 1);
        Mods_SetEnabled(other, 0);
        Mods_TakenPadsLoad(kept_pads, 2);
        pads_are_taken(1);
        Mods_TakenPadsLoad(kept_pads, 0);
        assert(!Mods_TakenPads(0) && !Mods_TakenPads(1) && !Mods_TakenPadsSave(kept_pads, 4));
        script("yfm.on('damage', function() error('over') end)");
        Mods_DamageLife(1, 8000, 1, 0);
        Mods_TakenPadsLoad((uint32_t[1][2]){{kept_pads[0][0], 0x6000}}, 1);
        assert(!Mods_TakenPads(0));
    }

    in_event("local h = yfm.hud.hide h('rank', 'free_duel_progress') assert(not pcall(h, 'rank', 'life') and not pcall(h, 1))");
    hud_is_hidden(1);
    in_event("yfm.hud.hide('fusion_helper')");
    assert(Mods_HiddenHud() == MEMORIES_HUD_FUSION_HELPER);
    in_event("yfm.hud.hide('rank') yfm.hud.hide()");
    hud_is_hidden(0);
    ends("yfm.hud.hide('rank', 'free_duel_progress')", hud_is_hidden);

    in_event("local ok, why = pcall(yfm.limit, 'attack') assert(not ok and why:find('not there yet'))");
    Mods_SetLimitSource(limit_named);
    in_event("assert(yfm.limit('attack') == 9999 and yfm.limit('life_points_max') == 0 and not pcall(yfm.limit))\n"
             "local ok, why = pcall(yfm.limit, 'atack') assert(not ok and why:find('no limit \"atack\"', 1, true))");
    Mods_SetLimitSource(NULL);
    Mods_SetEnabled(mod, 0);
}

/* yfm.cards.notes and tag, yfm.duelists.drops and deck. */
static const char *notes_of(int id) { return id == 1 ? "Burns. <burn: 300> <no-fusion>" : NULL; }
static int tag_of(int id, const char *key, char *out, size_t size)
{
    char text[400];
    if (id != 1) return -1;
    memset(text, 'x', sizeof(text));
    text[300] = '\0';
    return snprintf(out, size, "%s", !strcmp(key, "burn") ? "300" : !strcmp(key, "long") ? text : "") * (strcmp(key, "none") ? 1 : 0) -
           !strcmp(key, "none");
}
static const unsigned short *view_pool(int duelist, int pool, int *count)
{
    static const unsigned short weights[4][3] = {{2048, 0, 0}, {0, 2000, 48}, {1, 0, 2047}, {0, 0, 0}};
    if (duelist < 1 || duelist > 2) return NULL;
    *count = 3;
    return weights[pool];
}
static const MemoriesLuaView rest_view = {view_count, view_card, view_find, view_duel, view_duelists, view_duelist, view_duelist_find, view_act,
                                          view_side, view_pool};
static void script_tables(void)
{
    MemoriesLuaView_Set(NULL);
    in_event("for _, f in ipairs{yfm.cards.notes, yfm.cards.tag, yfm.duelists.drops, yfm.duelists.deck} do\n"
             "  local ok, why = pcall(f, 1, 1) assert(not ok and why:find('not there yet')) end");
    MemoriesLuaView_Set(&rest_view);
    Mods_SetCardNotes(notes_of, tag_of);
    in_event("local c, d = yfm.cards, yfm.duelists\n"
             "assert(c.notes(1) == 'Burns. <burn: 300> <no-fusion>' and c.notes(2) == nil and c.notes(0) == nil and c.notes((1 << 32) + 1) == nil)\n"
             "assert(c.tag(1, 'burn') == '300' and c.tag(1, 'no-fusion') == '' and c.tag(1, 'none') == nil and c.tag(2, 'burn') == nil)\n"
             "assert(c.tag(1, 'long') == ('x'):rep(300) and c.tag((1 << 32) + 1, 'burn') == nil)\n"
             "assert(not pcall(c.notes) and not pcall(c.notes, 'x') and not pcall(c.tag, 1) and not pcall(c.tag, 1, {}))\n"
             "local function is(t, want) local n = 0 for k, v in pairs(t) do n = n + 1 assert(want[k] == v) end for _ in pairs(want) do n = n - 1 end assert(n == 0) end\n"
             "is(d.drops(2, 1), {[2] = 2000, [3] = 48}) is(d.drops(1, 2), {[1] = 1, [3] = 2047}) is(d.drops(1, 3), {}) is(d.deck(1), {[1] = 2048})\n"
             "assert(d.drops(0, 1) == nil and d.drops(3, 1) == nil and d.deck(3) == nil and d.deck((1 << 32) + 1) == nil)\n"
             "for _, bad in ipairs{{1}, {1, 0}, {1, 4}, {1, 'x'}, {'x', 1}} do assert(not pcall(d.drops, table.unpack(bad))) end\n"
             "assert(not pcall(d.deck))");
    Mods_SetCardNotes(NULL, NULL);
    in_event("assert(yfm.cards.notes(1) == nil and yfm.cards.tag(1, 'burn') == nil)");
    Mods_SetEnabled(find("events"), 0);
}

/* yfm.draw.image: a picture made of pixels, and new ones for it. */
static uint32_t sunk_pixels[2], sunk_hash;
static int sunk;
static void sink_any(const int clip[4], const uint32_t *pixels, int w, int h, uint32_t hash, int x, int y, int dw, int dh, unsigned alpha)
{
    (void)clip, (void)x, (void)y, (void)dw, (void)dh, (void)alpha;
    if (w != 2 || h != 1) return;
    assert(pixels != gone);
    memcpy(sunk_pixels, pixels, sizeof(sunk_pixels));
    sunk_hash = hash, sunk++;
}
static void script_images(void)
{
    static const ModsOverlaySink sink = {sink_nothing, sink_fill, sink_any, sink_nothing, sink_forget};
    const int mod = find("events"), other = find("reach");
    uint32_t hash;
    Mods_SetOverlaySink(&sink);
    script("local d = yfm.draw local a, b = '\\1\\2\\3\\4\\5\\6\\7\\8', '\\255\\0\\0\\255\\0\\255\\0\\128'\n"
           "local p, w, h = d.image(2, 1, a) assert(p and w == 2 and h == 1)\n"
           "local q = d.load('a.png') assert(q and q ~= p)\n"
           "for _, bad in ipairs{{}, {2, 1}, {1, 1, a}, {2, 1, a .. 'x'}, {0, 1, ''}, {4097, 1, a}, {-2, -1, a}, {2, 1, a, 0}, {2, 1, a, 99},\n"
           "  {1, 2, a, p}, {2, 1, a, (1 << 32) + p}, {1 << 32, 1 << 32, ''}, {2, 1, a, 'x'}} do assert(not pcall(d.image, table.unpack(bad))) end\n"
           "yfm.on('damage', function(e) assert(d.image(2, 1, b, p) == p and d.image(2, 1, b, q) == q) end)\n"
           "yfm.on('turn', function(e) p = q end)\n"
           "yfm.on('reward', function(e) d.free(p) assert(not pcall(d.image, 2, 1, a, p)) end)\n"
           "function overlay() d.picture(p, 0, 0) end");
    well(mod);
    sunk = 0;
    one_overlay();
    assert(sunk == 1 && sunk_pixels[0] == 0x04010203 && sunk_pixels[1] == 0x08050607);
    hash = sunk_hash;
    one_overlay();
    assert(sunk == 2 && sunk_hash == hash);
    Mods_DamageLife(1, 8000, 1, 0);
    well(mod);
    one_overlay();
    assert(sunk == 3 && sunk_pixels[0] == 0xFFFF0000 && sunk_pixels[1] == 0x8000FF00 && sunk_hash != hash);
    Mods_TurnBegan(0); /* one of a file, changed too */
    one_overlay();
    assert(sunk == 4 && sunk_pixels[1] == 0x8000FF00);
    reach("for i = 1, 3 do assert(not pcall(yfm.draw.image, 2, 1, '12345678', i)) end"); /* another script's */
    well(other);
    sent(MEMORIES_EVENT_REWARD, 1, 0, 0, 0);
    well(mod);
    /* In overlay() what is listed is not drawn yet: a new picture may be made there, none may change. */
    script("local p = yfm.draw.image(2, 1, '12345678') local n = 0\n"
           "function overlay() local d = yfm.draw d.picture(p, 0, 0) d.free(d.image(2, 1, 'abcdefgh')) assert(not pcall(d.image, 2, 1, 'abcdefgh', p)) end");
    one_overlay();
    well(mod);
    assert(sunk_pixels[0] == 0x34313233);
    /* All the places, given back however it ends; and no room is no error. */
    for (int i = 0; i < 3; i++) {
        char text[300];
        snprintf(text, sizeof(text), "for i = 1, 256 do assert(yfm.draw.image(1, 1, '1234') == i) end\n"
                 "local p, why = yfm.draw.image(1, 1, '1234') assert(p == nil and why:find('256'))\n"
                 "yfm.on('damage', function() %s end)", endings[i]);
        script(text);
        well(mod);
        Mods_DamageLife(1, 8000, 1, 0);
        assert(Mods_Failed(mod) == (i < 2));
        Mods_SetEnabled(mod, 0);
    }
    Mods_SetOverlaySink(NULL);
    Mods_SetEnabled(other, 0);
}

/* yfm.sound.new: the samples as they are written. */
static void script_sounds_new(void)
{
    const int mod = find("events");
    int freed;
    script("local s, why = yfm.sound.new(8000, 1, 'ab') assert(s == nil and why:find('no sound'))");
    well(mod);
    Mods_SetAudioClips(new_sound, play_sound, free_sound);
    script("local n = yfm.sound.new local s = n(22050, 2, '\\1\\128\\255\\127\\0\\0\\2\\1') assert(s and yfm.sound.play(s) and n(8000, 1, 'ab') ~= s)\n"
           "for _, bad in ipairs{{}, {999, 1, 'ab'}, {192001, 1, 'ab'}, {8000, 0, 'ab'}, {8000, 3, 'abcdef'}, {8000, 1, ''}, {8000, 1, 'abc'},\n"
           "  {8000, 2, 'ab'}, {8000, 1}, {8000.5, 1, 'ab'}} do assert(not pcall(n, table.unpack(bad))) end\n"
           "local none, why = n(8001, 1, 'ab') assert(none == nil and why:find('no room'))"); /* new_sound refuses 8001 */
    well(mod);
    assert(new_frames[0] == 2 && new_channels[0] == 2 && new_rates[0] == 22050 && new_frames[1] == 1 && new_channels[1] == 1);
    assert(new_samples[0] == -32767 && new_samples[1] == 32767 && new_samples[2] == 0 && new_samples[3] == 258);
    reach("assert(yfm.sound.play(1) == false and yfm.sound.play(2) == false) yfm.sound.free(1)");
    well(find("reach"));
    Mods_SetEnabled(find("reach"), 0);
    freed = sounds_freed;
    Mods_SetEnabled(mod, 0);
    assert(sounds_freed == freed + 2);
    script("for i = 1, 256 do assert(yfm.sound.new(8000, 1, 'ab') == i) end local s, why = yfm.sound.new(8000, 1, 'ab') assert(not s and why:find('256'))\n"
           "yfm.on('damage', function() error('over') end)");
    well(mod);
    freed = sounds_freed;
    Mods_DamageLife(1, 8000, 1, 0);
    assert(Mods_Failed(mod) && sounds_freed == freed + 256);
    Mods_SetEnabled(mod, 0);
    Mods_SetAudioClips(NULL, NULL, NULL);
}

/* What a script can make in its 8 MiB and its budget, and all of them together. */
static size_t media_heard;
static int count_sound(int mod, const char *id, const int16_t *samples, size_t frames, int channels, unsigned rate)
{
    (void)mod, (void)id, (void)samples, (void)rate;
    media_heard += frames * (size_t)channels;
    return 1;
}
static void script_sizes(void)
{
    const int mod = find("events");
    Mods_SetAudioClips(count_sound, play_sound, free_sound);
    /* The notes' own sizes, from rows put together; more in one piece. */
    script("local function image(w, h, row) local rows = {} for y = 1, h do rows[y] = row(y) end return yfm.draw.image(w, h, table.concat(rows)) end\n"
           "assert(image(640, 640, function(y) return string.pack('BBBB', y % 256, 0, 0, 255):rep(640) end))\n"
           "assert(yfm.draw.image(960, 960, ('1234'):rep(960 * 960)))\n"
           "local parts = {} for i = 1, 320 do parts[i] = ('ab'):rep(2048) end\n"
           "assert(yfm.sound.new(22050, 1, table.concat(parts)))"); /* 30 seconds */
    well(mod);
    assert(media_heard == 320 * 2048);
    /* A callback's budget goes by the bytes: 200,000 of 16. */
    script("local one, half = ('1234'):rep(512 * 512), ('ab'):rep(1 << 18) local p = yfm.draw.image(512, 512, one)\n"
           "local word = ('x'):rep(60000) yfm.share('word', word)\n"
           "local todo = {function() yfm.draw.image(512, 512, one, p) end, function() yfm.sound.free(yfm.sound.new(44100, 1, half)) end,\n"
           "  function() yfm.share('word', word) end, function() yfm.shared('events:word') end,\n"
           "  function() pcall(yfm.share, 'word', {word, print}) end, function() yfm.duelists.deck(1) end}\n"
           "yfm.on('reward', function(e) local left = yfm.left() todo[e.card]() e.card = left - yfm.left() end)\n"
           "yfm.on('damage', function() for i = 1, 4 do yfm.draw.image(512, 512, one, p) end end)");
    well(mod);
    assert(sent(MEMORIES_EVENT_REWARD, 1, 0, 0, 0).a / 1000 == 65); /* 65,536 */
    assert(sent(MEMORIES_EVENT_REWARD, 2, 0, 0, 0).a > 90000);
    assert(sent(MEMORIES_EVENT_REWARD, 3, 0, 0, 0).a >= 3750);
    assert(sent(MEMORIES_EVENT_REWARD, 4, 0, 0, 0).a >= 15000);
    assert(sent(MEMORIES_EVENT_REWARD, 5, 0, 0, 0).a >= 3750);
    assert(sent(MEMORIES_EVENT_REWARD, 6, 0, 0, 0).a >= 4); /* three cards */
    well(mod);
    Mods_DamageLife(0, 8000, 1, 0);
    assert(Mods_Failed(mod) && strstr(Mods_Status(mod), "200000 instructions"));
    /* 128 MiB for all: 56 of 768 x 768, whoever has them; a sound counts as it is played; and all of it comes back. */
    for (int i = 0; i < 2; i++) {
        script("local all = ('1234'):rep(768 * 768) for i = 1, 40 do assert(yfm.draw.image(768, 768, all)) end");
        well(mod);
        reach("local all = ('1234'):rep(768 * 768) for i = 1, 16 do assert(yfm.draw.image(768, 768, all)) end\n"
              "local p, why = yfm.draw.image(768, 768, all) assert(p == nil and why:find('128 MiB'))\n"
              "p, why = yfm.sound.new(1000, 1, ('ab'):rep(20000)) assert(p == nil and why:find('128 MiB'))\n"
              "assert(yfm.draw.image(8, 8, ('1234'):rep(64)) and yfm.draw.load('a.png'))\n"
              "local s = {} for i = 1, 8 do s[i] = yfm.sound.new(1000, 1, ('ab'):rep(1000)) end assert(#s == 8) for i = 1, 8 do yfm.sound.free(s[i]) end");
        well(find("reach"));
        Mods_SetEnabled(find("reach"), 0);
        Mods_SetEnabled(mod, 0);
    }
    Mods_SetAudioClips(NULL, NULL, NULL);
}

/* yfm.share and yfm.shared: copies, by name, gone with who shares them. */
static void is_shared(int yes)
{
    const int other = find("reach");
    char text[200];
    snprintf(text, sizeof(text), "local v = yfm.shared('events:v') assert(%s)", yes ? "v.n == 1 and v.list[2] == 'b'" : "v == nil");
    reach(text);
    well(other);
    Mods_SetEnabled(other, 0);
}
static void script_shares(void)
{
    const int mod = find("events"), other = find("reach");
    script("local t = {n = 1, list = {'a', 'b', {deep = true}}, [2.5] = false}\n"
           "yfm.share('v', t) t.n = 2 t.list[2] = 'changed'\n" /* as it was then */
           "yfm.share('text', 'a\\0b') yfm.share('no', false) yfm.share('int', 1 << 40) yfm.share('real', 0.5) yfm.share('gone', 1) yfm.share('gone', nil)\n"
           "yfm.share('twice', 1) yfm.share('twice', 2) yfm.share('never', nil)\n"
           "local me = yfm.shared('events:v') me.n = 9 assert(yfm.shared('events:v').n == 1)\n"
           "local self = {} self.me = self\n"
           "assert(not pcall(yfm.share, 'x')) for _, bad in ipairs{{}, {'', 1}, {'a b', 1}, {'a:b', 1}, {('n'):rep(64), 1}, {'a\\0b', 1}, {'f', print}, {'f', {print}}, {'f', self},\n"
           "  {'f', ('x'):rep(65536)}, {1.5, 1}} do assert(not pcall(yfm.share, table.unpack(bad, 1, 2))) end\n"
           "assert(not pcall(yfm.share, 'v', print) and yfm.shared('events:v').n == 1 and yfm.shared('events:f') == nil)\n" /* the old one stays */
           "yfm.share(('n'):rep(63), 1) yfm.share('big', ('x'):rep(65000)) assert(#yfm.shared('events:big') == 65000)");
    well(mod);
    is_shared(1);
    reach("local s = yfm.shared local v = s('events:v')\n"
          "assert(v.n == 1 and #v.list == 3 and v.list[2] == 'b' and v.list[3].deep == true and v[2.5] == false)\n"
          "assert(s('events:text') == 'a\\0b' and s('events:no') == false and math.type(s('events:int')) == 'integer' and s('events:int') == 1 << 40)\n"
          "assert(s('events:real') == 0.5 and s('events:gone') == nil and s('events:twice') == 2 and s('events:never') == nil)\n"
          "assert(s('event:v') == nil and s('eventss:v') == nil and s('events:vv') == nil and s('reach:v') == nil)\n"
          "for _, bad in ipairs{'v', ':v', 'events:', ''} do assert(not pcall(s, bad)) end assert(not pcall(s))\n"
          "yfm.share('v', 'mine') assert(s('reach:v') == 'mine' and s('events:v').n == 1) yfm.share('v', nil) assert(s('events:v').n == 1)");
    well(other);
    script("for i = 1, 64 do yfm.share('n' .. i, i) end assert(not pcall(yfm.share, 'more', 1)) yfm.share('n5', 'again') yfm.share('n6', nil) yfm.share('more', 1)");
    well(mod);
    Mods_SetEnabled(other, 0);
    ends("yfm.share('v', {n = 1, list = {'a', 'b'}})", is_shared);
}

static int packets_place, packets_last, packets_open, packets_done;
static int packets_begin(MemoriesScriptPackets *kept, int last)
{
    assert(!packets_open);
    kept->cursor = 77, packets_last = last;
    if (packets_place == 1) packets_open = 1;
    return packets_place;
}
static void packets_end(const MemoriesScriptPackets *kept)
{
    assert(packets_open && kept->cursor == 77);
    packets_open = 0, packets_done++;
}
/* yfm.game.copy, and the four of the console's library that a script can call. */
static void script_copies(void)
{
    const int mod = find("reach"), other = find("reach-too");
    static const char *const drawing[] = {"DrawSync", "GsSortPoly", "LoadImage", "StoreImage"};
    reach("local none, why = yfm.game.call('GsSortPoly', 1, 1, 0) assert(none == nil and why:find('no frame'))");
    well(mod);
    LuaGame_SetPackets(packets_begin, packets_end);
    for (packets_place = -1; packets_place < 1; packets_place++) {
        reach(packets_place ? "local none, why = yfm.game.call('GsSortPoly', 1, 1, 0) assert(none == nil and why:find('no frame'))"
                            : "local none, why = yfm.game.call('GsSortPoly', 1, 1, 0) assert(none == nil and why:find('no room'))");
        well(mod);
    }
    assert(!(library_calls & 8) && !packets_done);
    packets_place = 1;
    /* A wrong argument leaves no place open; in frame() the game has drawn its own. */
    reach("assert(not pcall(yfm.game.call, 'GsSortPoly', 1, {}, 0)) function frame() yfm.game.call('GsSortPoly', 1, 1, 0) end");
    well(mod);
    assert(!packets_open && !packets_done && !packets_last);
    reach("for _, at in ipairs{{0, 1}, {1, 0}, {1}} do local none, why = yfm.game.call('GsSortPoly', at[1], at[2], 0) assert(none == nil and why:find('no frame')) end\n"
          "function frame() yfm.game.call('GsSortPoly', 1, 1, 0) end");
    well(mod);
    assert(!packets_done);
    Mods_DrawFrame();
    well(mod);
    assert(packets_done == 1 && packets_last == 1);
    for (int i = 0; i < 4; i++) {
        char text[200];
        snprintf(text, sizeof(text), "function overlay() local ok, why = pcall(yfm.game.call, '%s', 0, 0, 0) assert(not ok and why:find('overlay')) end", drawing[i]);
        reach(text);
        one_overlay();
        well(mod);
    }
    assert(packets_done == 1);
    library_calls = 0;
    /* A rectangle of 4 by 5 is 40 bytes: they have to be there, whichever script's the buffer is. */
    reach("local g = yfm.game local rect, a, b = g.buffer(8), g.buffer(48), g.buffer(16)\n"
          "local function is(w, h) g.copy(rect, string.pack('<i2i2i2i2', 0, 0, w, h)) end is(4, 5)\n"
          "for _, f in ipairs{'LoadImage', 'StoreImage'} do\n"
          "  assert(g.call(f, rect, a) and g.call(f, rect, a + 8))\n"
          "  for _, bad in ipairs{{a + 10}, {b}, {a + 48}, {a - 2}} do local ok, why = pcall(g.call, f, rect, bad[1]) assert(not ok and why:find('the buffer has')) end\n"
          "  assert(not pcall(g.call, f, 0, a)) end\n"
          "is(1024, 512) assert(not pcall(g.call, 'StoreImage', rect, a)) is(32767, 32767) assert(not pcall(g.call, 'StoreImage', rect, a))\n"
          "is(0, 5) assert(g.call('StoreImage', rect, a)) is(1024, 512) assert(g.call('StoreImage', rect, g.address('gDuel_wSceneStateFlags')))");
    well(mod);
    library_calls = 0;
    script("yfm.game.copy(1, 'x')"); /* a mod that did not ask to reach the game */
    assert(Mods_Failed(find("events")) && strstr(Mods_Status(find("events")), "script_game"));
    Mods_SetEnabled(find("events"), 0);
    reach("local g = yfm.game local a, b = g.buffer(20), g.buffer(16)\n"
          "g.copy(a, 'ab\\0d') assert(g.read(a, 'u32') == 0x64006261)\n"
          "g.copy(a, ('z'):rep(20)) g.copy(a + 4, 'y') g.copy(a, 'x', 19) g.copy(a + 19, 'w', -18) g.copy(a, '', 20)\n"
          "assert(g.read(a, 'u8') == 122 and g.read(a, 'u8', 1) == 119 and g.read(a, 'u8', 4) == 121 and g.read(a, 'u8', 19) == 120)\n"
          "for _, bad in ipairs{{a, ('q'):rep(21)}, {a, 'qq', 19}, {a, 'q', 20}, {a, 'q', -1}, {a + 20, 'q'}, {a - 1, 'q', 1}, {0, 'q'}, {-1, 'q'}, {a},\n"
          "  {'a', 'q'}, {a, 'q', math.maxinteger}, {a, 'q', math.mininteger}, {a + (1 << 40), 'q'}, {a, 'q', b - a}} do assert(not pcall(g.copy, table.unpack(bad))) end\n"
          "assert(g.read(a, 'u8') == 122 and g.read(a, 'u8', 19) == 120 and g.read(b, 'u32') == 0)\n" /* whole or not at all */
          "yfm.share('buffer', a)\n"
          "g.copy(b, string.pack('<i2i2i2i2', 1, 2, 2, 4))\n"
          "assert(g.call('LoadImage', b, a) == 11 and g.call('StoreImage', b, a) == 12 and g.call('DrawSync', 0) == 13 and select('#', g.call('GsSortPoly', a, b, 60000)) == 1)\n"
          "assert(not pcall(g.hook, 'LoadImage', print))");
    well(mod);
    LuaGame_SetPackets(NULL, NULL);
    assert(packets_done == 2 && !packets_open && library_calls == 15 && library_rect[0] == 1 && library_rect[3] == 4 && library_depth == 60000);
    Mods_SetEnabled(other, 0);
    write_text("mods/reach-too/main.lua",
               "local g, a = yfm.game, yfm.shared('reach:buffer') local mine = g.buffer(8)\n"
               "assert(a and mine ~= a and not pcall(g.copy, a, 'q') and not pcall(g.copy, mine, 'q', a - mine) and g.read(a, 'u8') == 122)");
    Mods_SetEnabled(other, 1);
    well(other);
    Mods_SetEnabled(other, 0);
    Mods_SetEnabled(mod, 0);
}

/* A recording's I line: the taken buttons are at its end, and only where there are any. */
static void pad_lines(void)
{
    static const PadEvent plain = {70, {0x4000, 1}, {0x4000, 0}, {0, 0}, 1}, taking = {4000000000u, {0xFFFF, 2}, {0, 3}, {0x6000, 0x10}, 0};
    PadEvent read;
    unsigned old[6];
    char line[100], path[2048];
    FILE *file;
    snprintf(path, sizeof(path), "%s/lines.txt", root);
    assert((file = fopen(path, "w+")));
    PadLine_Write(file, &plain);
    PadLine_Write(file, &taking);
    rewind(file);
    assert(fgets(line, sizeof(line), file) && !strcmp(line, "I 70 4000 4000 0001 0000 1\n"));
    assert(PadLine_Read(line, &read) && PadLine_Same(&read, &plain) && read.index == 70);
    assert(fgets(line, sizeof(line), file) && PadLine_Read(line, &read) && PadLine_Same(&read, &taking) && read.index == 4000000000u);
    assert(sscanf(line, "I %u %x %x %x %x %u", &old[0], &old[1], &old[2], &old[3], &old[4], &old[5]) == 6 && old[1] == 0xFFFF); /* an earlier game */
    read.taken[1] = 0;
    assert(!PadLine_Same(&read, &taking) && !PadLine_Read("I 70 4000 4000 0001\n", &read) && !PadLine_Read("H 1 2 3\n", &read));
    fclose(file);
}

/* A script that ended inside a call of its own runs that call to its end, and takes nothing more meanwhile. */
static void script_ended_inside(void)
{
    const int mod = find("events");
    script("yfm.on('turn', function() yfm.act.heal(0, 1)\n"
           "  for _, f in ipairs{{yfm.on, 'reward', function(e) e.card = 1 end}, {yfm.input.take, 1}, {yfm.hud.hide, 'rank'}, {yfm.share, 'v', 1},\n"
           "    {yfm.draw.image, 1, 1, '1234'}, {yfm.input.typing, true}} do local ok, why = pcall(table.unpack(f)) said = why end\n"
           "end) yfm.on('damage', function() error('inside') end)");
    act_damages = 1;
    Mods_TurnBegan(0);
    act_damages = 0;
    assert(Mods_Failed(mod) && strstr(Mods_Status(mod), "inside") && !Mods_TakenPads(0) && !Mods_HiddenHud());
    assert(sent(MEMORIES_EVENT_REWARD, 5, 0, 0, 0).a == 5);
    script("yfm.on('damage', function(e) e.amount = 2 end) assert(yfm.shared('events:v') == nil and yfm.draw.image(1, 1, '1234') == 1)");
    well(mod);
    assert(sent(MEMORIES_EVENT_REWARD, 5, 0, 0, 0).a == 5 && Mods_DamageLife(1, 8000, 1, 0) == 7998);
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

static int wrote(const char *name)
{
    char path[1200];
    snprintf(path, sizeof(path), "%s/mod-data/events/%s", root, name);
    return !access(path, F_OK);
}
/* yfm.work in the game's frames: one share for the works of all scripts, over with a load, an error or the mod's end. */
static void script_works(void)
{
    const int mod = find("events"), other = find("reach");
    char text[600];
    int alone, both;
    /* At its end a "damage" is one less. Frames until then: by itself, and beside another script's work. */
    static const char *const job = "yfm.work(function() local n = 0 for i = 1, 400000 do n = n + 1 end return n end,\n"
                                   "  function(n) yfm.on('damage', function(e) e.amount = e.amount - n // 400000 end) end)";
    Mods_SetEnabled(other, 0);
    script(job);
    for (alone = 0; Mods_DamageLife(1, 8000, 100, 0) == 7900; alone++) Mods_DrawFrame(), assert(alone < 1000);
    well(mod);
    script(job);
    reach("n = 0 yfm.work(function() while true do n = n + 1 end end) function frame() yfm.share('n', n) end");
    for (both = 0; Mods_DamageLife(1, 8000, 100, 0) == 7900; both++) Mods_DrawFrame(), assert(both < 1000);
    assert(alone > 10 && both >= 2 * alone - 2 && both <= 2 * alone);
    well(mod), well(other);
    /* A load ends it before reset(), which begins it again: from then on it takes what it takes from the start. */
    snprintf(text, sizeof(text), "function reset() %s end reset()", job);
    Mods_SetEnabled(other, 0);
    script(text);
    for (int i = 0; i < alone - 1; i++) Mods_DrawFrame();
    Mods_Reset();
    for (int i = 0; i < alone - 1; i++) Mods_DrawFrame();
    assert(Mods_DamageLife(1, 8000, 100, 0) == 7900);
    Mods_DrawFrame();
    assert(Mods_DamageLife(1, 8000, 100, 0) == 7901);
    well(mod);
    /* After a jump's load it is run to its end at once, with those its done begins; one that has none is left where it is. */
    script("local n = 0 local function more() n = n + 1 yfm.input.take(n) if n < 3 then yfm.work(function() for i = 1, 200000 do end end, more) end end\n"
           "function reset() n = 0 yfm.work(function() for i = 1, 200000 do coroutine.yield(i) if i == 5 then return end end end, more) end");
    assert(!Mods_WorksUnderWay());
    Mods_Reset();
    assert(Mods_WorksUnderWay() == 1 && Mods_TakenPads(0) != 3);
    Mods_StateLoaded(1);
    assert(!Mods_WorksUnderWay() && Mods_TakenPads(0) == 3);
    script("yfm.work(function() while true do end end)");
    Mods_StateLoaded(1);
    well(mod);
    assert(Mods_WorksUnderWay() == 1);
    /* A state that is made changes nothing of it: a play makes some that its recording did not. */
    snprintf(text, sizeof(text), "yfm.state = {} %s", job);
    script(text);
    for (int i = 0; i < alone; i++) assert(Mods_DamageLife(1, 8000, 100, 0) == 7900 && save_state()), Mods_DrawFrame();
    assert(Mods_DamageLife(1, 8000, 100, 0) == 7901);
    well(mod);
    /* An error ends the script and is said beside the mod. */
    script("yfm.input.take(1) yfm.work(function() for i = 1, 100000 do end error('in work') end)");
    for (int i = 0; i < 10; i++) Mods_DrawFrame();
    assert(Mods_Failed(mod) && strstr(Mods_Status(mod), "work: ") && strstr(Mods_Status(mod), "in work") && !Mods_TakenPads(0));
    script("yfm.work(error)");
    Mods_DrawFrame(); /* at once */
    assert(Mods_Failed(mod));
    script("yfm.on('damage', function() while true do end end) yfm.work(function() yfm.act.heal(0, 1) end)");
    act_damages = 1;
    Mods_DrawFrame();
    act_damages = 0;
    assert(Mods_Failed(mod) && strstr(Mods_Status(mod), "damage: ") && strstr(Mods_Status(mod), "more than 200000 instructions"));
    /* An error of a handler that its own call reaches ends it inside its work, which stops there. */
    script("yfm.on('damage', function() error('inside') end)\n"
           "yfm.work(function() yfm.act.heal(0, 1) while true do end end, function() yfm.save.write('went_on.txt', 'x') end)\n"
           "yfm.save.write('began.txt', 'x')");
    act_damages = 1;
    Mods_DrawFrame();
    act_damages = 0;
    assert(Mods_Failed(mod) && strstr(Mods_Status(mod), "inside") && wrote("began.txt") && !wrote("went_on.txt"));
    /* A handler that a work's call reaches has a callback's budget, and is not suspended with it. */
    script("local seen = 0 yfm.on('damage', function() for i = 1, 100000 do end seen = seen + 1 end)\n"
           "yfm.work(function() for i = 1, 4 do yfm.act.heal(0, 1) assert(seen == i, seen) end end, function() yfm.input.take(1) end)");
    act_damages = 1;
    for (int i = 0; i < 4; i++) Mods_DrawFrame();
    act_damages = 0;
    well(mod);
    assert(Mods_TakenPads(0) == 1);
    /* Its mod turned off with one under way, and on again. */
    script("yfm.work(function() while true do end end) function stop() yfm.share('over', true) end");
    Mods_DrawFrame();
    Mods_SetEnabled(mod, 0);
    Mods_DrawFrame();
    /* Nothing is drawn from one. */
    LuaGame_SetPackets(packets_begin, packets_end);
    packets_place = 1;
    reach("yfm.work(function() local ok, why = pcall(yfm.game.call, 'GsSortPoly', 1, 1, 0) assert(not ok and why:find('not in a work')) end)");
    Mods_DrawFrame();
    well(other);
    LuaGame_SetPackets(NULL, NULL);
    /* Nor a frame of the game's, where one is being drawn or a state applied: not in a done either, nor in a handler that is
     * reached from there, another script's too. */
    library_calls = 0;
#define NO "local function no() local ok, why = pcall(yfm.game.call, 'Main_AdvanceFrame') assert(not ok and why:find('draws frames')) n = n + 1 end n = 0 yfm.on('reward', function(e) e.card = n end)\n"
#define REFUSED sent(MEMORIES_EVENT_REWARD, 0, 0, 0, 0).a
    reach(NO "local function both() no() yfm.work(no, no) end function reset() both() end function frame() no() end function overlay() no() end");
    one_overlay();
    assert(REFUSED == 1);
    Mods_DrawFrame();
    assert(REFUSED == 2);
    Mods_Reset(); /* and what it begins, as after a jump and in the next frame */
    assert(REFUSED == 3);
    Mods_StateLoaded(1);
    assert(REFUSED == 5);
    Mods_Reset();
    Mods_DrawFrame();
    well(other);
    assert(REFUSED == 9);
    act_damages = 1;
    reach(NO "yfm.on('damage', no)");
    script("local function act() yfm.act.heal(0, 1) end function frame() act() yfm.work(act, act) end function overlay() act() end");
    Mods_DrawFrame();
    one_overlay();
    act_damages = 0;
    well(mod), well(other);
    assert(REFUSED == 4 && !library_calls);
    /* A load from inside a frame does not come back: then one can be drawn again. */
    reach("yfm.on('damage', function() yfm.game.call('Main_AdvanceFrame') end)");
    Mods_DamageLife(1, 8000, 1, 0);
    well(other);
    assert(library_calls == 16);
    library_calls = 0;
#ifdef __SANITIZE_ADDRESS__
    __lsan_disable(); /* the call that is left so holds its script for good */
#endif
    script("function frame() yfm.act.heal(0, 1) end");
    act_loads = act_damages = 1;
    if (!setjmp(act_loaded)) {
        Mods_DrawFrame();
        assert(0);
    }
    act_loads = act_damages = 0;
    Mods_DamageLife(1, 8000, 1, 0);
    well(other);
    assert(library_calls == 16);
    Mods_SetEnabled(mod, 0);
#ifdef __SANITIZE_ADDRESS__
    __lsan_enable();
#endif
    Mods_SetEnabled(other, 0);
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
    make_dir("mods/reach-too");
    write_text("mods/reach-too/mod.json", "{ \"id\": \"reach-too\", \"enabled\": true, \"script\": \"main.lua\", \"script_game\": true }");
    write_text("mods/reach-too/main.lua", "");
    write_text("mods/events/main.lua", "");
    make_dir("mods/private");
    write_text("mods/private/mod.json", "{ \"id\": \"private\", \"enabled\": false, \"script\": \"main.lua\", \"replay_data\": false }");
    write_text("mods/private/main.lua", "assert(yfm.save.read('pick.txt'))");
    /* The example as it ships. */
    make_dir("mods/lua-rules");
    copy_text_file("examples/mods/lua-rules/mod.json", "mods/lua-rules/mod.json");
    copy_text_file("examples/mods/lua-rules/main.lua", "mods/lua-rules/main.lua");
    make_dir("mods/reward-pool-selector");
    copy_text_file("mods/reward-pool-selector/mod.json", "mods/reward-pool-selector/mod.json");
    copy_text_file("mods/reward-pool-selector/main.lua", "mods/reward-pool-selector/main.lua");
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
    reward_pool();
    script_left();
    script_models();
    script_buffers();
    script_media();
    script_menus();
    script_input();
    script_area();
    script_replay_data();
    script_settings();
    script_off();
    script_host();
    script_tables(); /* leaves the view there */
    script_effects();
    script_sounds_new();
    script_sizes();
    pad_lines();
    script_stop();
    script_images();
    script_shares();
    script_copies();
    script_ended_inside();
    script_works();
    script_quits();
    printf("lua mods: ok\n");
    return 0;
}
