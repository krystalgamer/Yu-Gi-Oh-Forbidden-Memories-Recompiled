-- 3D Monsters (mods/3d-monsters/main.lua) over a stand-in of yfm: a few numbers of the game's memory, and models
-- that only remember what was asked. What it looks like is compared in the game (tests/pc/smoke, tests/pc/replays); here are the paths that a duel seldom takes.
-- lua_script_test THIS main.lua script_functions.inc
local MAIN, FUNCTIONS = ...
local BUDGET = 200000
local RECORDS, OBJECTS = 0x1000000, 0x2000000

local game -- the stand-in under way

local function new(settings)
    local g = {memory = {}, names = {}, set = settings, drawn = {}, quads = {}, called = {}, hooks = {}, models = {}, pictures = {}, log = {}, loads = 0, made = 0,
        offset = 0, longest = 0, charged = 0}
    game = g
    local function costs(count) g.charged = g.charged + count if steps() + g.charged > BUDGET then error("budget", 0) end end -- as the port counts them
    for name, at in pairs{gDuel_aCardRecords = RECORDS, gDuel_adwCardStats = 0x1100000} do g.names[name] = at end
    local function address(name)
        if not g.names[name] then
            g.offset = g.offset + 0x10000
            g.names[name] = 0x4000000 + g.offset
        end
        return g.names[name]
    end
    local function place(at, offset) return (math.type(at) == "integer" and at or address(at)) + (offset or 0) end
    function g.put(at, offset, value) g.memory[place(at, offset)] = value end
    function g.get(at, offset) return g.memory[place(at, offset)] or 0 end
    local function known(m) if not g.models[m] then error("there is no model " .. tostring(m), 3) end return g.models[m] end
    local M = {}
    function M.field() return true end
    function M.load(card, star)
        assert(star == 1 or star == 2)
        costs(12000)
        g.asked = (g.asked or 0) + 1
        if g.refuse and g.refuse(card) then return nil, "none" end
        for i = 1, 12 do
            if not g.models[i] then
                g.models[i], g.loads = {card = card, star = star, row = 1, at = 0}, g.loads + 1
                return i
            end
        end
        return nil, "12"
    end
    function M.free(m)
        if m > 32 then assert(g.pictures[m], "no picture") g.pictures[m] = nil return end
        known(m)
        g.models[m] = nil
    end
    function M.has(m) return (g.models[m] or g.pictures[m]) ~= nil end
    function M.project(view, x, y, z) costs(300) if g.no_frame then return nil end return 160 + x // 4, 120 + y // 4 + z // 8, 300 + z / 4 end
    function M.body(m) costs(300) known(m) return 10, -300, 200, 40 end
    function M.bounds(m, where) costs(300) known(m) local h = where.scale // 40 return 100, 100, 100 + h, 100 + h, 250.25 end
    function M.draw(m, where)
        costs(300)
        known(m)
        assert(where.table == nil or where.table == "face")
        if g.fails then error("drawing failed") end
        g.drawn[#g.drawn + 1] = {card = g.models[m].card, star = g.models[m].star, where = where}
        g.models[m].at = g.models[m].at + (g.step or 1)
        if g.models[m].at >= 40 then g.models[m].row, g.models[m].at = 1, 0 end
        return 100, 50, 140, 90, 250.25
    end
    function M.at(m) known(m) return g.models[m].row, g.models[m].at, 40.0, false, 2 + g.models[m].star end
    function M.frames(m) known(m) return 40 end
    function M.play(m, row)
        known(m).row = row == "rest" and 1 or row
        g.models[m].at = 0
        if row == 3 or row == 4 then g.struck = g.struck or {} g.struck[g.models[m].card] = row end
        return true
    end
    function M.seek(m, row, frame) known(m).row, g.models[m].at = row == "rest" and 1 or row, frame return true end
    function M.speed(m) known(m) end
    function M.keep_view(on) assert(type(on) == "boolean") end
    function M.effect(m) known(m) g.effect = m return true end
    function M.effect_state() return g.effect and {started = true, hit = true, done = true, frames = 9} or nil end
    function M.effect_end() g.effect = nil end
    function M.sounds() return {{row = 3, note = 1, when = 10.0, voice = false}, {row = 3, note = 2, when = 1.25, voice = true}, {row = 6, note = 3, when = 0, voice = false}} end
    function M.record(_, first, sectors)
        assert(first == 224 and sectors == 51)
        costs(35000)
        g.records = (g.records or 0) + 1
        if g.no_record then return nil end
        local keys = ("<I2"):rep(204):pack(table.unpack((function() local k = {} for i = 1, 204 do k[i] = i end return k end)()))
        local notes = ("\x40\0\0\0\x00\x3C\x00\x00"):rep(32) -- the disc's samples to their end, at 44,100
        local bank = ("<i4xxxx"):pack(32) .. keys .. notes
        return bank .. ("\0"):rep(2048 - #bank) .. ("\x02\0" .. ("\x17"):rep(14)):rep(50 * 128)
    end
    function M.card_picture(card) costs(1024) if g.no_picture then return nil end g.made = g.made + 1 for i = 33, 56 do if not g.pictures[i] then g.pictures[i] = card return i, 102, 96 end end end
    function M.picture(w, h, texels, colors)
        assert(#texels == w * h and #colors == 512)
        g.glows = (g.glows or 0) + 1
        if g.no_glow then return nil, "none" end
        g.pictures[56] = "glow"
        return 56
    end
    function M.quad(p, where) costs(300) assert(g.pictures[p], "no such picture") assert(where.depth >= 0) g.quads[#g.quads + 1] = {of = g.pictures[p], where = where} return true end
    local functions = {
        Cards_ModelId = function(card) return card end, Cards_Refreshes = function() return 1 end, ratan2 = function() return 512 end, rcos = function() return 4096 end,
        rsin = function() return 0 end, Duel_CompareBattleStrength = function() return g.strength or 500 end, DuelEffect_AllocateRequest = function() return 0x3000000 end}
    _G.yfm = {
        version = 4, setting = function(key, default) local v = g.set[key] if v == nil then v = default or 0 end return v end,
        log = function(text, ...) g.log[#g.log + 1] = text:format(...) end, left = function() return BUDGET - steps() - g.charged end,
        sound = {new = function(rate, channels, samples) assert(rate >= 1000 and channels == 1 and #samples % 2 == 0) costs(#samples * 44100 // rate // 8) g.sounds = (g.sounds or 0) + 1 return g.sounds end,
            play = function(s) g.played = (g.played or 0) + 1 return true end, free = function() end},
        model = M,
        game = {address = address, read = function(at, kind, offset) assert(kind) return g.get(at, offset) end, write = function(at, kind, offset, value) assert(kind and value) g.put(at, offset, value) end,
            call = function(name, ...) g.called[name] = (g.called[name] or 0) + 1 return functions[name] and functions[name](...) or 0 end,
            hook = function(name, with) if g.no_hook then error("too many replaced functions") end assert(not g.hooks[name]) g.hooks[name] = with end}}
    for _, name in ipairs{"frame", "reset", "stop", "init", "overlay"} do _G[name] = nil end
    dofile(MAIN)
    g.put("gViewState_Current", 0, 600) g.put("gViewState_Current", 2, 1024) g.put("gViewState_Current", 4, 256)
    for i = 0, 3 do g.put("gGraphics_apOrderingTables", i * 4, 0x5000000 + i * 64) end
    return g
end

local DEFAULTS = {style = 0, scale = 4096, pixels = 32, lift = 16, pitch = 512, depth = 3, battle_pixels = 160, battle_dim = 50, attack_speed = 200, effects = 1, sounds = 1,
    summon_frames = 30, board_size = 50, glow = 1, glow_r = 255, glow_g = 255, glow_b = 90, glow_reach = 50, glow_period = 90}
local function with(more) local s = {} for k, v in pairs(DEFAULTS) do s[k] = v end for k, v in pairs(more or {}) do s[k] = v end return s end

-- A monster face up in a zone's record.
local function stand(g, index, card, flags)
    local at = RECORDS + index * 0x1C
    g.put(at, 0, OBJECTS + index * 256) g.put(at, 0xC, card) g.put(at, 0x16, flags or 0x8000)
    g.put("gDuel_aCardSlotGroundPositions", index * 4, index * 10 - 100) g.put("gDuel_aCardSlotGroundPositions", index * 4 + 2, index < 15 and -95 or 95)
end
local function frames(g, count, each)
    for i = 1, count do
        g.drawn, g.quads = {}, {}
        g.charged = 0
        local steps = counted(frame) + g.charged
        if steps > g.longest then g.longest = steps end
        if each then each(i) end
    end
end
-- The battle's third step, with the cards lifted: 5 attacks 20, or nobody.
local function attack(g, direct)
    g.put("gDuel_wSceneStateFlags", 0, 9) g.put("gDuel_bSceneSubStep", 0, 2)
    for side = 0, 1 do
        local card = OBJECTS + (side == 0 and 5 or 20) * 256
        g.put("gDuel_awSavedRecordFlags", side * 2, g.get(RECORDS + (side == 0 and 5 or 20) * 0x1C, 0x16)) -- what the 3D battle goes by
        g.put(card, 0x6A, side == 0 and 5 or 20) g.put(card, 8, 0xC0)
        g.put("gDisplayObject_apWorkSlots", side * 4, side == 1 and direct and 0 or card)
    end
    g.put("gDuel_pTerrainIcon", 0, 0x6000000) g.put("gDuel_pLifePointsPanel", 0, 0x6001000)
end

-- Every function it names can be called by a script; the variables are the game's (tools/pc/check_mod_exports.py has no list for scripts).
local source, listed, names = text(MAIN), text(FUNCTIONS), 0
for name in source:gmatch('%f[%w]%l+%("([%w_]+)"') do
    if source:find('call("' .. name .. '"', 1, true) or source:find('hook("' .. name .. '"', 1, true) then
        names = names + 1
        assert(listed:find('{"' .. name .. '", ', 1, true), name .. " is no function that a script can call")
    end
end
assert(names > 12)
local json = text((MAIN:gsub("main%.lua$", "mod.json")))
-- The id, the old key and no library: a player's settings go on, and a compiled one left beside it is not loaded.
assert(json:find('"id"%s*:%s*"3d%-monsters"') and json:find('"legacy_setting"%s*:%s*"3d_monsters"') and json:find('"script_game"%s*:%s*true'))
assert(json:find('"enabled"%s*:%s*true') and not json:find('"librar') and not json:find('"conflicts"'))

-- Ten monsters stand, five on each side facing the other; the same models go on, and two cards of one model share it.
local g = new(with())
for zone = 0, 4 do stand(g, 5 + zone, 10 + zone) stand(g, 20 + zone, 30 + zone) end
frames(g, 5)
assert(#g.drawn == 10 and g.loads == 10 and g.drawn[1].where.yaw == 2048 and g.drawn[10].where.yaw == 0 and not next(g.hooks))
g.put(RECORDS + 6 * 0x1C, 0xC, 10)
frames(g, 1)
assert(#g.drawn == 10 and g.loads == 10)
g.put(RECORDS + 5 * 0x1C, 0x16, 0x9000) -- face down
frames(g, 1)
assert(#g.drawn == 9)
-- After a load: one that did not come back is loaded again, and nothing fails.
g.models[3] = nil
reset()
frames(g, 1)
assert(#g.drawn == 9 and g.loads == 11)
g.no_frame = true
frames(g, 1)
assert(#g.drawn == 0)

-- The summon: it grows once its card has come down; the card flashes, then is not drawn.
g = new(with{summon = 1})
stand(g, 5, 10)
frames(g, 2)
assert(#g.drawn == 0 and g.hooks.Duel_RenderFieldCard3D)
frames(g, 2)
assert(#g.drawn == 1 and g.drawn[1].where.fade > 200)
local cards = 0
local function card() cards = 0 g.hooks.Duel_RenderFieldCard3D(function(record, prim, sprite, color) cards = cards + 1 assert(color == 4) end, RECORDS + 5 * 0x1C, 2, 3, 4) return cards end
assert(card() == 1)
frames(g, 10)
assert(card() == 0)
-- A hook that cannot be had: said, and the monsters stand all the same.
g = new(with{summon = 1})
g.no_hook = true
stand(g, 5, 10)
frames(g, 8)
assert(#g.drawn == 1 and table.concat(g.log, "\n"):find("goes on without Duel_RenderFieldCard3D: .*too many"))

-- A fight on the field, for each outcome: the battle waits, the camera comes back, a number is shown and the battle is ended here.
local function fight(settings, strength, direct, middle)
    g = new(with(settings))
    g.strength = strength
    stand(g, 5, 10) stand(g, 20, 30)
    frames(g, 1)
    attack(g, direct)
    local ran, over = 0, nil
    local function battle() ran = 0 g.hooks.DuelScene_UpdateBattle(function() ran = ran + 1 end) return ran end
    for i = 1, 400 do
        frames(g, 1)
        if i == 1 then assert(battle() == 0 and #g.drawn >= 2 - (direct and 1 or 0)) end
        if i == 40 then assert(g.get("gViewState_Current", 0) < 600) end
        if middle and i == middle.at then middle.run(g) end
        if battle() > 0 then over = i break end
    end
    assert(over, "the battle was never let go")
    assert(g.get("gViewState_Current", 0) == 600 and g.get("gViewState_Current", 2) == 1024)
    return over
end
for _, strength in ipairs{500, 0, -1, -700} do
    fight({attack = 2}, strength)
    assert(g.get("gDuel_wSceneStateFlags") == 5 and g.called.DuelEffect_AllocateRequest and g.sounds and g.played, strength)
    frames(g, 2)
end
fight({attack = 2}, 500, true)
fight({attack = 2, sounds = 0, effects = 0}, 500)
assert(not g.sounds)
fight({attack = 3, battle = 1}, 500)
assert(g.get("gDuel_wSceneStateFlags") == 9) -- the big cards go on
-- A fight that the battle does not wait for any more: the camera is back, and no number of ours is on or asked for beside the game's own
-- effects, which work in the same buffer: two at once ended the game.
local NUMBER = 0x3000000
local function battle() local ran = 0 g.hooks.DuelScene_UpdateBattle(function() ran = ran + 1 end) return ran end
local function begin(settings, step)
    g = new(with(settings))
    stand(g, 5, 10) stand(g, 20, 30) frames(g, 1) attack(g)
    g.step = step
end
local function goes_on(count) frames(g, count, function() assert(battle() == 1 and g.get("gViewState_Current", 0) == 600) end) end
-- It lasted longer than the limit, which a blow that lands late does at no speed of the setting: it is let go before the blow.
begin({attack = 2, effects = 0}, 1 / 80)
frames(g, 1200, function() assert(battle() == 0) end)
goes_on(1000)
assert(table.concat(g.log, "\n"):find("blow lands") and not g.called.DuelEffect_AllocateRequest and g.get("gDuel_wSceneStateFlags") == 9)
-- As slow by the setting: it is waited for, shows its number, and the battle ends there. So it does when the setting goes up meanwhile.
for _, later in ipairs{25, 400} do
    begin({attack = 2, effects = 0, attack_speed = 25}, 1 / 80)
    local waited = 0
    while waited < 9000 do
        frames(g, 1)
        waited = waited + 1
        if waited == 100 then g.set.attack_speed = later end
        if battle() > 0 then break end
    end
    assert(waited > 1600 and waited < 9000 and g.called.DuelEffect_AllocateRequest == 1 and g.get("gDuel_wSceneStateFlags") == 5, waited)
end
-- The style, or where they attack, changed and changed back before the blow and right after its number, while the battle goes on beside it.
for _, change in ipairs{{"style", 1, 0}, {"attack", 0, 2}} do
    for _, after in ipairs{false, true} do
        begin{attack = 2, effects = 0}
        frames(g, 40, function() assert(battle() == 0) end)
        local shown = 0
        while after and not g.called.DuelEffect_AllocateRequest do frames(g, 1) assert(battle() == 0) end
        if after then g.put(NUMBER, 0x1C, 0xC0) shown = 1 end
        g.set[change[1]] = change[2]
        frames(g, 3, function() assert(battle() == 1) end)
        assert(g.get(NUMBER, 0x1C) == 0, "a number is still on")
        g.put(NUMBER, 0x1C, 0xC0) -- the game's own by now
        g.set[change[1]] = change[3]
        goes_on(200)
        assert((g.called.DuelEffect_AllocateRequest or 0) == shown and g.get(NUMBER, 0x1C) == 0xC0, "a number beside the game's effect")
    end
end
-- Turned off with its number on, and turned off later.
for _, held in ipairs{true, false} do
    begin{attack = 2, effects = 0}
    repeat frames(g, 1) assert(battle() == 0) until g.called.DuelEffect_AllocateRequest
    if not held then g.set.style = 1 battle() end
    g.put(NUMBER, 0x1C, 0xC0)
    stop()
    assert(g.get(NUMBER, 0x1C) == (held and 0 or 0xC0))
end
-- Each fights with the attack of the star it was put down with, in attack and in defense, on the field and on the big cards; so
-- the 3D battle does (guardian_star_selection + 3). The two never have the same, so that one side's flags for the other's show.
for _, ways in ipairs{{attack = 2}, {attack = 1, battle = 1}} do
    for case = 0, 7 do
        local star, first, second = case & 1, case & 2 ~= 0 and 0x800 or 0, case & 4 ~= 0 and 0x800 or 0
        g = new(with(ways))
        g.strength = -700 -- the attacked strikes back, unless it is in defense
        stand(g, 5, 10, 0x8000 | first | star * 0x200) stand(g, 20, 30, 0x8000 | second | (1 - star) * 0x200)
        frames(g, 1)
        assert(#g.drawn == 2 and g.drawn[1].star == star + 1 and g.drawn[2].star == 2 - star, "the star of one that stands")
        attack(g)
        for _, index in ipairs{5, 20} do g.put(RECORDS + index * 0x1C, 0x16, 0) end -- the 3D battle does not ask them
        if ways.attack == 1 then
            for side = 0, 1 do
                local big = OBJECTS + (30 + side) * 256
                g.put(big, 8, 0xC0) g.put("gDisplayObject_apWorkSlots", (side + 2) * 4, big)
                g.put("gCardPreview_Resources", side * 0x40 + 0x30, side == 0 and 10 or 30)
            end
            g.put("gDuel_abBattleOutcome", 0, second == 0 and -1 or 0)
            g.put("gDuel_bSceneSubStep", 0, 7)
        end
        frames(g, 200, function() for _, one in ipairs(g.drawn) do assert(one.star == (one.card == 10 and star + 1 or 2 - star), "the star of one that fights") end end)
        local struck = g.struck or {}
        assert(struck[10] == star + 3, "the attacker's row")
        assert(struck[30] == (second == 0 and 4 - star or nil), "the row of the one that strikes back")
    end
end
-- A direct attack: one big card, a monster on it, measured and drawn through the camera of the screen; and none is asked for the other.
for _, on in ipairs{0, 1} do
    g = new(with{battle = 1, attack = on})
    local views, bounds = {}, yfm.model.bounds
    yfm.model.bounds = function(m, where) views[where.view] = true return bounds(m, where) end
    attack(g, true)
    g.put("gDuel_bSceneSubStep", 0, 7) g.put(OBJECTS + 30 * 256, 8, 0xC0)
    g.put("gDisplayObject_apWorkSlots", 8, OBJECTS + 30 * 256) g.put("gCardPreview_Resources", 0x30, 10)
    frames(g, 1)
    assert(#g.drawn == 1 and g.loads == 1 and g.drawn[1].where.view == "screen" and g.drawn[1].where.table == "face" and not views.field)
end
-- A record that cannot be read: its voices are heard, and it is not read again.
g = new(with{attack = 2})
g.no_record = true
stand(g, 5, 10) stand(g, 20, 30) frames(g, 1) attack(g) frames(g, 60)
assert(g.called.SD_EnqueueCdSeek and not g.sounds and g.records == 2)

-- The style changed to Card art while the fight's sounds are being unpacked, with ten monsters: all of it inside the budget.
g = new(with{attack = 2})
for zone = 0, 4 do stand(g, 5 + zone, 10 + zone) stand(g, 20 + zone, 30 + zone) end
frames(g, 1)
attack(g)
frames(g, 3)
g.set.style = 1
for _ = 1, 3 do g.quads, g.charged = {}, 0 assert(counted(frame) < BUDGET // 5) end -- the sounds wait
assert(#g.quads == 20 and g.quads[1].of == 10 and g.quads[2].of == "glow" and g.glows == 1)
g.set.style = 0
frames(g, 60)
assert(g.longest < BUDGET, g.longest)
-- Ten monsters to load in the very frame that a fight begins in: what there is no room for waits for the next, and the fight is played.
g = new(with{attack = 2})
for zone = 0, 4 do stand(g, 5 + zone, 10 + zone) stand(g, 20 + zone, 30 + zone) end
for _, index in ipairs{5, 20} do g.put(RECORDS + index * 0x1C, 0x16, 0) end
attack(g)
frames(g, 1)
assert(g.loads == 10 and #g.drawn == 10 and not g.records)
frames(g, 160)
assert(g.sounds and g.records == 2 and g.longest < BUDGET * 9 // 10, g.longest)
g = new(with())
for zone = 0, 4 do stand(g, 5 + zone, 10 + zone) stand(g, 20 + zone, 30 + zone) end
frames(g, 1)
assert(g.loads == 10 and g.longest < BUDGET * 9 // 10, g.longest)
-- Monsters whose model does not load are asked for again once a second, and a fight beside them is played all the same.
g = new(with{attack = 2})
g.refuse = function(id) return id ~= 10 and id ~= 30 end
for zone = 0, 4 do stand(g, 5 + zone, 10 + zone) stand(g, 20 + zone, 30 + zone) end
frames(g, 60)
assert(g.loads == 2 and #g.drawn == 2 and g.asked == 10, g.asked)
frames(g, 60)
assert(g.asked == 18, g.asked)
attack(g) -- in the very frame that they are asked for in again
for _, index in ipairs{5, 20} do g.put(RECORDS + index * 0x1C, 0x16, 0) end
frames(g, 1)
assert(g.asked == 28 and g.loads == 4 and #g.drawn == 2, g.asked)
frames(g, 160)
assert(g.sounds and table.concat(g.log, "\n"):find("blow lands") and g.longest < BUDGET * 9 // 10, g.longest)
g.refuse = nil
frames(g, 60)
assert(g.models[1] and g.loads == 12, g.loads)
-- No room for the glow: asked for once, and again after a load. A cutout that did not come back is made again.
g = new(with{style = 1})
g.no_glow = true
stand(g, 5, 10) stand(g, 6, 11)
frames(g, 20)
assert(#g.quads == 2 and g.glows == 1 and g.made == 2)
g.pictures[33], g.no_glow = nil, nil
reset()
frames(g, 2)
assert(#g.quads == 4 and g.glows == 2 and g.made == 3)
g.pictures = {}
reset()
frames(g, 1)
assert(#g.quads == 4 and g.glows == 3)

-- An error in the middle of a fight: the camera is where it was, and the reason goes on to the port.
g = new(with{attack = 2})
stand(g, 5, 10) stand(g, 20, 30)
frames(g, 1)
attack(g)
frames(g, 40)
assert(g.get("gViewState_Current", 0) < 600)
g.fails = true
local well, why = pcall(frame)
assert(not well and tostring(why):find("drawing failed") and g.get("gViewState_Current", 0) == 600)
-- And turned off there.
g = new(with{attack = 2})
stand(g, 5, 10) stand(g, 20, 30) frames(g, 1) attack(g) frames(g, 40)
stop()
assert(g.get("gViewState_Current", 0) == 600)
-- A load into the fight: the fighters go, the monsters stay as they are, and the camera is the duel's own again.
g = new(with{attack = 2})
stand(g, 5, 10) stand(g, 20, 30) frames(g, 1) attack(g) frames(g, 100)
assert(g.get("gViewState_Current", 0) < 600)
local size, rest = yfm.state.monsters[1].scale, g.models[1].at
reset()
assert(g.get("gViewState_Current", 0) == 600 and yfm.state.monsters[1].scale == size and g.models[1].at == rest)
local left = 0
for _ in pairs(g.models) do left = left + 1 end
assert(left == 2)
