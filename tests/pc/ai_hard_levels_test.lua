-- AI Hard Mode's strength for each duelist (mods/ai-hard-mode/main.lua, "ai_levels") and the spells and traps whose effect a mod
-- replaced, over a stand-in of the game: whom the script plays for, with what settings, what it says of a mod's mistakes, and
-- what the planner makes of such a card. How it reads their bytes in the game is ai_hard_mode_adapter_test.c's.
-- lua_script_test THIS main.lua mod.json
local MAIN, MANIFEST = ...

-- The game: opponent 40 is added by the mod "roster", with Simon Muran (1) as its base; 41 with Heishin (8).
local DUELISTS = {["Simon Muran"] = 1, Teana = 2, Heishin = 8, ["roster:dark-simon"] = 40, ["roster:dark-heishin"] = 41, ["Dark Simon"] = 40}
local game
local function new(manifests, settings)
    local g = {settings = settings or {}, notes = {}, hooks = {}, memory = {}, log = {}, opponent = 1, original = 0}
    game = g
    g.memory["gDuel_bSide0ControllerSelector:0"], g.memory["gDuel_bSide0ControllerSelector:1"], g.memory["gDuel_bActiveSide:0"] = -1, 1, 1
    g.memory["gAiScript_State:4"] = 5000
    local calls = {Cards_CardEffectsReplace = function() return 0 end, Cards_Refreshes = function() return g.refreshes or 0 end}
    g.calls = calls
    yfm = {
        setting = function(key, fallback) return g.settings[key] or fallback end,
        manifests = function(key) assert(key == "ai_levels") return manifests or {} end,
        note = function(text, mod) g.notes[#g.notes + 1] = mod .. ": " .. text end,
        log = function(...) g.log[#g.log + 1] = string.format(...) end,
        work = function() return {stop = function() end} end,
        worked = function() return 0 end,
        duelists = {find = function(name) return DUELISTS[name] end, get = function(id) return {sight = id == 41} end},
        cards = {get = function(id) return {attribute = id % 6} end},
        game = {
            buffer = function(size) g.buffers = (g.buffers or 9000) + size return g.buffers end,
            read = function(at, _, offset)
                if at == "gDuel_bOpponentID" then return g.opponent end
                return g.memory[at .. ":" .. (offset or 0)] or 0
            end,
            write = function(at, _, offset, value) g.memory[at .. ":" .. offset] = value end,
            address = function(name) return name == "gFile_StagingBuffer" and 5000 or 6000 end,
            call = function(name, ...) return calls[name] and calls[name](...) or 0 end,
            hook = function(name, fn) g.hooks[name] = fn end,
        },
    }
    local P = assert(load(text(MAIN), "@main.lua"))()
    frame()
    return P, g
end
local function window(P, opponent)
    game.opponent = opponent
    for i = 0, 4 do game.memory["gDuel_aSideStates:" .. 32 + 26 + i] = i end -- a full hand, a full deck
    return game.hooks.Ai_GetHandSearchCount(function() return 13 end)
end
local function same(got, wanted, what)
    if got ~= wanted then error(("%s: %s, not %s"):format(what, got, wanted), 2) end
end
local function mod(id, value) return {id = id, value = value} end
local max, min = math.max, math.min

-- The table of the settings is mod.json's.
do
    local P = new()
    local list = text(MANIFEST):match('"settings":%s*(%b[])')
    local count = 0
    for spec in list:sub(2, -2):gmatch("%b{}") do
        local key, kind = spec:match('"key":%s*"([%w_]+)"'), spec:match('"type":%s*"(%a+)"')
        if key ~= "levels" and key ~= "others" then
            local field = assert(P.FIELDS[key], key)
            count = count + 1
            same(field[1], tonumber(spec:match('"default":%s*(%d+)')), key .. "'s default")
            if kind == "int" then
                same(field[2], tonumber(spec:match('"min":%s*(%d+)')), key .. "'s least")
                same(field[3], tonumber(spec:match('"max":%s*(%d+)')), key .. "'s most")
            elseif kind == "choice" then
                local _, choices = spec:match('"choices":%s*(%b[])'):gsub('"[^"]*"', "")
                local words = 0
                for _ in pairs(field[4]) do words = words + 1 end
                same(field[3] + 1, choices, key .. "'s choices")
                same(words, choices, key .. "'s words")
            else
                same(field[3], 1, key)
            end
        end
    end
    for _ in pairs(P.FIELDS) do count = count - 1 end
    same(count, 0, "settings that only one of the two has")
    assert(text(MANIFEST):find('"on_for": "ai_levels"', 1, true))
end

-- A strength: whole at every number, never less than the one before, and no two of the settings that weigh most at once.
do
    local P = new()
    local BIG = {deck_window = true, fusion_search = true, fusion_materials = true, hidden_cards = true}
    local before
    for n = 0, 100 do
        local now, big = P.strength(n), 0
        for key, field in pairs(P.FIELDS) do
            if key == "trace" then goto continue end
            same(math.type(now[key]), "integer", key .. " at " .. n)
            assert(now[key] >= field[2] and now[key] <= field[3], key)
            if before then
                assert(now[key] >= before[key], key .. " falls at " .. n)
                assert(now[key] == before[key] or not BIG[key] or now[key] == before[key] + 1, key .. " jumps at " .. n)
                if now[key] ~= before[key] and BIG[key] then big = big + 1 end
            end
            ::continue::
        end
        assert(big <= 1, "two big steps at " .. n)
        before = now
    end
    same(P.strength(0).deck_window, 5, "the weakest sees") same(P.strength(100).deck_window, 20, "the strongest sees")
    same(P.strength(0).fusion_search, 0, "the weakest fuses") same(P.strength(100).hidden_cards, 2, "the strongest looks")
    -- The in-game editor says the same of the words (editor/level_rules.lua).
    local words = 0
    for _, each in ipairs(dofile("editor/level_rules.lua").WORDS) do
        local s = P.strength(each.number)
        same(each.number, P.WORDS[each.word], each.word)
        same(each.text, s.deck_window .. " cards, " .. (s.fusion_search == 0 and "no fusions" or "fuses " .. s.fusion_materials), each.word)
        words = words + 1
    end
    same(words, 5, "the editor's words")
    -- The words are on that scale, in this order.
    local last = -1
    for _, word in ipairs{"beginner", "easy", "normal", "hard", "expert"} do assert(P.WORDS[word] > last) last = P.WORDS[word] end
end

-- Whom it plays for, and with what.
local ROSTER = {mod("roster", {["dark-simon"] = "Easy", ["Simon Muran"] = 50, Teana = {level = "hard", deck_window = 9, hidden_cards = "all", effects = false},
    Heishin = "original", ["roster:dark-heishin"] = {deck_window = 7}})}
do
    local P, g = new(ROSTER)
    same(#g.notes, 0, "notes")
    same(window(P, 40), 7, "an added duelist's cards") same(P.options().materials, 2, "its materials")
    same(window(P, 1), 12, "a number's") same(P.options().materials, 3, "and its materials")
    same(window(P, 2), 9, "a setting over a word's")
    same(P.options().effects, 0, "one turned off") same(P.options().materials, 4, "the word's others")
    same(P.snapshot(56, 0, 1).id, 0, "an empty place")
    g.memory["gDuel_aActiveCards:" .. 56 * 12], g.memory["gDuel_aActiveCards:" .. 56 * 12 + 6] = 7, 0x1000
    assert(P.snapshot(56, 0, 1).id ~= -1, "the one that sees hidden cards sees it")
    g.opponent = 1 same(P.snapshot(56, 0, 1).id, -1, "the one that does not")
    -- "original": the disc's AI, though the player turned the mod on.
    same(window(P, 8), 13, "the disc's window") assert(not P.plays(8))
    -- Single settings alone go over the mod's own, and a number of cards means a custom window.
    same(window(P, 41), 7, "a window alone") same(P.options().materials, 4, "beside the mod's own settings")
    -- An added duelist's hidden cards are its own "sight" where the setting leaves them to the original.
    assert(P.snapshot(56, 0, 1).id ~= -1)
    -- One that no mod speaks of plays as the player has it.
    g.opponent = 9 assert(P.plays(9)) same(P.options().materials, 4, "the mod's own")
    assert(P.plays(42), "another mod's duelist without a level")
end
-- Turned on by the mods and not by the player: only for theirs, unless the player says otherwise.
do
    local P, g = new(ROSTER, {on_for_others = 1})
    assert(P.plays(1) and P.plays(40) and not P.plays(8) and not P.plays(9) and not P.plays(42))
    same(window(P, 9), 13, "the disc's")
    g.settings.others = 1 assert(P.plays(9) and P.plays(42) and not P.plays(8))
    g.settings.others = 2 assert(P.plays(1) and not P.plays(9))
    g.settings.others, g.settings.levels = nil, 0 assert(not P.plays(1) and not P.plays(9))
    -- Without the mods' levels it is the mod as the player has it: turned on, for the duelists that mods add too.
    g.settings.on_for_others = nil assert(P.plays(1) and P.plays(8) and P.plays(40))
    same(window(P, 1), 13, "the opponent's own window")
end
-- What the player changed counts for every duelist; what is left as it came does not.
do
    local P, g = new(ROSTER, {fusion_materials = 5, hidden_cards = 1, deck_window = 18})
    g.opponent = 1
    same(P.options().materials, 5, "the player's") same(P.options().guardian, 1, "the level's")
    same(window(P, 1), 18, "the player's window")
    g.opponent = 2
    g.memory["gDuel_aActiveCards:" .. 56 * 12], g.memory["gDuel_aActiveCards:" .. 56 * 12 + 6] = 7, 0x1000
    same(P.snapshot(56, 0, 1).id, -1, "no hidden cards, the player says")
end
-- Several mods: a duelist by name before "all", and the later mod before the earlier.
do
    local P = new{mod("a", {all = "expert", Teana = "beginner"}), mod("b", {all = "easy"}), mod("c", {["simon muran"] = 0, Heishin = 100})}
    same(window(P, 2), 5, "by name") same(window(P, 9), 7, "the later all") same(window(P, 8), 20, "one that a third names")
end
-- What is wrong is said beside the mod, and the rest still counts.
do
    local P, g = new{mod("broken", "hard"), mod("list", {"hard"}), mod("wrong", {Nobody = "hard", Teana = "hrad", Heishin = 101, ["Simon Muran"] =
        {level = "hard", deck_window = 21, fusion_materials = "many", hidden_cards = "some", spells = 1, equal_trades = 2, material_cost = 5}})}
    same(table.concat(g.notes, "\n"), [[
broken: "ai_levels" is not an object
list: "ai_levels" is not an object
wrong: "ai_levels": Heishin: a level is a word or a number from 0 to 100
wrong: "ai_levels": Nobody: there is no such duelist
wrong: "ai_levels": Simon Muran: deck_window: 21 is not from 5 to 20
wrong: "ai_levels": Simon Muran: equal_trades: 2 is not from 0 to 1
wrong: "ai_levels": Simon Muran: fusion_materials: it takes a number
wrong: "ai_levels": Simon Muran: hidden_cards: there is no 'some' (all, none, original)
wrong: "ai_levels": Simon Muran: spells: there is no such setting
wrong: "ai_levels": Teana: there is no 'hrad' (beginner, easy, expert, hard, normal, original)]], "the notes")
    g.opponent = 1
    same(P.options().material_cost, 5, "a right one beside them") same(window(P, 1), 15, "and the word")
    same(window(P, 2), 13, "a duelist with none") same(window(P, 8), 13, "another")
end
-- A roster of hundreds (the game has room for 127 duelists): no frame and no decision takes more than a script has (200,000 instructions), and all of it is read.
do
    local roster, find = {}, {}
    for i = 1, 600 do roster["d" .. i], find["big:d" .. i] = {level = "hard", material_cost = 5, blind_risk = 300, spells = 1}, i end
    local P, g = new()
    yfm.manifests = function() return {mod("big", roster)} end
    yfm.duelists.find = function(name) return find[name] end
    P.forget_levels()
    assert(counted(frame) < 190000, "the first frame")
    g.opponent = 599
    assert(counted(function() same(P.options().material_cost, 5, "one not come to yet") end) < 20000)
    for _ = 1, 80 do assert(counted(frame) < 50000) end
    same(#g.notes, 1200, "what is wrong in each")
    -- Tens of thousands of names are a mistake of that mod's: said, and the other mods' still count.
    for i = 601, 30000 do roster["d" .. i] = "hard" end
    g.notes = {}
    yfm.manifests = function() return {mod("big", roster), mod("small", {["Simon Muran"] = "easy"})} end
    yfm.duelists.find = function(name) return DUELISTS[name] end
    P.forget_levels()
    assert(counted(frame) < 50000, "the names of thirty thousand")
    same(table.concat(g.notes, "\n"), 'big: "ai_levels" has more than 1000 names, and none of them counts', "the note")
    same(window(P, 1), 7, "the other mod's")
end
-- A Save of the editor's counts at once: the manifests are read again when the game says it took one.
do
    local P, g = new{mod("a", {Teana = "easy"})}
    g.opponent = 2 same(P.options().materials, 2, "as the game started")
    yfm.manifests = function() return {mod("a", {Teana = "expert"})} end
    frame() same(P.options().materials, 2, "nothing was saved")
    g.refreshes = 1 frame() same(P.options().materials, 5, "saved")
end
-- A thought: how long it may take, and how much of each frame. Its search is a stand-in that goes on until it is told, each step 100
-- instructions of its own and 16 for the looking, and a frame gives it `given` of them.
do
    local function thought(settings, given, most)
        local P, g = new({mod("a", {Teana = "expert", Heishin = {level = "expert", think_frames = 30}})}, settings)
        local work, left, worked, steps = nil, 0, 0, 0
        local function spend(n)
            left, worked = left - n, worked + n
            if left <= 0 then coroutine.yield() end -- as the runtime cuts it
        end
        yfm.work = function(fn, done)
            local co = coroutine.create(fn)
            work = function()
                left = min(left, 0) + given
                local ok, decision = coroutine.resume(co)
                assert(ok, decision)
                if coroutine.status(co) == "dead" then work = nil done(decision) end
            end
            return function() work = nil end
        end
        yfm.left = function() spend(16) return max(left, 0) end
        yfm.worked = function() return worked end
        P.PlanHand = function(b, o)
            local s, card = {r = {fusion = function() return 0 end}, o = {}}, {id = 0, type = 1}
            P.bounded, steps = {budget = o.budget}, 0
            while P.bounded.budget ~= 0 and steps ~= most do
                P.combine(s, card, card)
                spend(100)
                steps = steps + 1
            end
            if not most then same(o.budget, 0, "both searches are told") end
            return {selection = {[0] = 11, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0}, result = 1, score = 0, nodes = 0}
        end
        return function(opponent)
            g.opponent, left = opponent, 0
            g.hooks.AiScript_Init(function() end, 0) -- as each decision begins
            for frames = 0, 3000 do
                if game.hooks.AiScript_Run(function() error("the disc's AI") end) ~= 0 then return frames, steps end
                if work then work() end
            end
        end
    end
    local frames = thought({}, 25000)
    local _, far = frames(2)
    same(frames(2), 121, "a level's longest: two seconds") same(frames(8), 31, "its own")
    same(frames(9), nil, "without a level as long as it takes") same(frames(2), 121, "and the same again")
    same(thought({think_frames = 50}, 25000)(9), 51, "the player's")
    -- With a part of a frame, by the setting or because other scripts work too, it takes longer and gets as far.
    for _, way in ipairs{{100, 12500, 241}, {50, 25000, 280}, {50, 12500, 560}, {10, 25000, 1400}, {10, 12500, 1400}, {100, 25000 // 7, 845}} do
        local n, steps = thought({think_share = way[1]}, way[2])(2)
        local what = ("%d%% of %d: %s frames, %s steps of %d"):format(way[1], way[2], n, steps, far)
        assert(n and n <= way[3] and steps >= far * 98 // 100, what)
    end
    -- What others leave is next to nothing: it gets on with that, and comes to an end.
    same(thought({think_share = 50}, 500)(2), 1441, "twelve times the longest")
    -- Without a longest thought: no frame is lost to the setting, whatever there is of it.
    local all = thought({}, 25000, 20000)(9)
    for _, way in ipairs{{100, 12500, 2}, {50, 25000, 2}, {50, 12500, 4}, {10, 12500, 10}} do
        local n = thought({think_share = way[1]}, way[2], 20000)(9)
        assert(n and n <= all * way[3] * 125 // 100 and n > all * way[3] * 9 // 10, ("%d%% of %d: %s frames, and %d whole"):format(way[1], way[2], n, all))
    end
end
-- A game with no such function, as a test's, has no levels.
do
    local P, g = new()
    yfm.manifests = nil
    P.forget_levels() frame()
    assert(P.plays(1) and P.plays(40))
end

-- The field's bonus for a type that a mod added is the mod's own, by the number that the game has, and never Dragon's.
do
    local P, g = new()
    g.calls.Tables_TerrainBonus = function(field, type) return field == 2 and type == 30 and 1 or 0 end
    g.memory["gDuel_aTerrainBoost:0"], g.memory["gDuel_aTerrainBoost:1"] = 50, 50
    local read = yfm.game.read
    yfm.game.read = function(at, kind, offset) return type(at) == "number" and 700 or read(at, kind, offset) end
    assert(P.rules.terrain(0, 1) ~= 0, "Dragon's")
    same(P.rules.terrain(30 - 256, 1), 0, "none") same(P.rules.terrain(30 - 256, 2), 700, "the mod's")
end

-- ---- Spells and traps whose effect a mod replaced ----
local DAMAGE, HEAL, BOOST, DESTROY, MAGIC, FIELD, OWN, FOE, ALL = 3, 2, 1, 4, 0, 5, 1, 3, 4
local function effect(action, target, more)
    local e = {action = action, target = target, type = -1, attribute = -1, card = 0, attack = 0, defense = 0, amount = 0, each = 0,
        each_type = -1, each_attribute = -1, conds = 0}
    for k, v in pairs(more or {}) do e[k] = v end
    return e
end
do
    local P = new()
    local OPTIONS = P.options()
    same(OPTIONS.card_effects, 1, "on as it comes")
    local function none() return 0 end
    local function card(id, type, attack, defense)
        return {id = id, effect = type >= 20 and 0 or id, type = type, attack = attack or 0, defense = defense or 0, star = 0, star2 = 0, flags = 0, worth = 0, zone = 0}
    end
    local list
    local rules = {fusion = none, equip = none, terrain = function(type, field) return type == field and 500 or 0 end, ritual = none,
        card = function(id) local c = card(id, id == 337 and 20 or 1, 1000, 1000) c.effect = id == 337 and 0 or id return c end,
        replaced = function(id) return id == 500 and list or false end, attribute = function(id) return id % 6 end}
    local function row() return {[0] = card(0, 0), card(0, 0), card(0, 0), card(0, 0), card(0, 0)} end
    local function pairs_of() local m = {} for i = 0, 4 do m[i] = {} for j = 0, 4 do m[i][j] = {[0] = 0, 0} end end return m end
    local function board()
        local b = {hand_count = 0, lp = 8000, max_lp = 8000, enemy_lp = 8000, pinned = 0, enemy_pinned = 0, terrain = 0, spellbinding = 500, shadow_spell = 1000,
            own = row(), enemy = row(), back = row(), enemy_back = row(), hand = row(), edge = pairs_of(), hit = pairs_of(), own_fx = {}, enemy_fx = {}}
        for _, key in ipairs{"own_fx_count", "enemy_fx_count", "enemy_immune", "enemy_shields", "enemy_shield_reset", "own_pierce", "own_immune",
            "own_shields", "own_shield_reset", "enemy_pierce"} do b[key] = {[0] = 0, 0, 0, 0, 0} end
        return b
    end
    -- What the card is worth, in the hand: whether it is played at once.
    local function hand(b, type, options)
        b.hand[0], b.hand_count = card(500, type), 1
        local d = P.PlanHand(b, options or OPTIONS, rules)
        same(d.selection[0], 11, "the only card") return d.selection[8] == 0, d.score
    end
    list = {effect(DAMAGE, FOE, {amount = 800})}
    assert(hand(board(), 20), "damage is played")
    local off = {} for k, v in pairs(OPTIONS) do off[k] = v end off.card_effects = 0
    assert(not hand(board(), 20, off), "but not with the setting off")
    list = false
    assert(not hand(board(), 20), "a card of which nothing is known is set")
    local b = board()
    -- Two that win together, though neither does.
    list = {effect(DAMAGE, FOE, {amount = 500}), effect(DAMAGE, FOE, {amount = 500})}
    b.enemy_lp = 1000
    assert(select(2, hand(b, 20)) > 900000, "the two win")
    b.enemy_lp = 1001 assert(select(2, hand(b, 20)) < 900000)
    -- One with a condition may come to nothing: half of it, and no duel is won on it.
    list = {effect(DAMAGE, FOE, {amount = 1000, conds = 1})}
    b.enemy_lp = 1000 assert(select(2, hand(b, 20)) < 900000)
    -- The AI's own loss: not for a small gain, never for the duel.
    list = {effect(DAMAGE, OWN, {amount = 1000}), effect(HEAL, OWN, {amount = 100})}
    assert(not hand(board(), 20))
    list = {effect(DAMAGE, OWN, {amount = 1000}), effect(DESTROY, FOE)}
    b = board() b.enemy[0], b.enemy[1], b.enemy[2] = card(7, 1, 3000, 2000), card(8, 1, 3000, 2000), card(9, 1, 3000, 2000)
    assert(hand(b, 20)) b.lp = 1000 assert(not hand(b, 20), "it would lose the duel")
    -- Destruction: all of the field counts what is lost, and a type or an attribute only those of it.
    list = {effect(DESTROY, ALL)}
    b = board() b.enemy[0], b.own[0] = card(7, 1, 3000, 2000), card(8, 2, 1000, 1000)
    assert(hand(b, 20)) b.own[0].attack = 3500 assert(not hand(b, 20), "its own is the better")
    list = {effect(DESTROY, FOE, {type = 2})}
    assert(not hand(b, 20)) b.enemy[0].type = 2 assert(hand(b, 20))
    list = {effect(DESTROY, FOE, {attribute = 2})}
    assert(not hand(b, 20)) list[1].attribute = 1 assert(hand(b, 20))
    b.enemy[0].id, b.enemy[0].flags = -1, 0x1000
    assert(not hand(b, 20), "a hidden one's attribute is not known") list[1].attribute = -1 assert(hand(b, 20))
    -- "for_each": the face-up ones, and none is no damage.
    list = {effect(DAMAGE, FOE, {amount = 500, each = 2})}
    b = board() assert(not hand(b, 20)) b.enemy[0] = card(7, 1, 500, 500) assert(hand(b, 20))
    b.enemy[0].flags = 0x1000 assert(not hand(b, 20))
    -- A card of the disc's among them, replaced itself: Raigeki does what it does on the disc.
    list = {effect(MAGIC, OWN, {card = 337})}
    b = board() assert(not hand(b, 20)) b.enemy[0] = card(7, 1, 500, 500) assert(hand(b, 20))
    list = {effect(FIELD, OWN, {card = 3})}
    b = board() b.own[0] = card(7, 3, 1000, 1000) assert(hand(b, 20)) b.own[0].type = 4 assert(not hand(b, 20))
    -- One that is not known here leaves the card alone, whatever else it does; a card of the disc's too.
    list = {effect(DAMAGE, FOE, {amount = 5000}), effect(9, FOE)}
    assert(not hand(board(), 20))
    list[2] = effect(MAGIC, OWN, {card = 700})
    assert(not hand(board(), 20))
    -- Dark Hole among them costs the AI its own field, and so does a field that is worse for it, though neither is played for that.
    list = {effect(MAGIC, OWN, {card = 336}), effect(DAMAGE, FOE, {amount = 500})}
    b = board() b.own[0] = card(7, 1, 3000, 2500)
    assert(not hand(b, 20), "its own Blue-Eyes for 500") b.own[0] = card(0, 0) assert(hand(b, 20), "nothing to lose")
    b.own[0], b.enemy[0], b.enemy[1] = card(7, 1, 1000, 1000), card(8, 1, 3000, 2500), card(9, 1, 3000, 2500)
    assert(hand(b, 20), "one for two")
    local worth = P.effects_worth(b, OPTIONS, rules, list, 500)
    b.back[0] = card(500, 20) same(P.effects_worth(b, OPTIONS, rules, list, 500), worth, "the card itself is gone anyway")
    b.back[1] = card(500, 20) assert(P.effects_worth(b, OPTIONS, rules, list, 500) < worth, "a second is lost")
    list = {effect(MAGIC, OWN, {card = 331}), effect(DAMAGE, FOE, {amount = 100})}
    b = board() b.terrain, b.own[0] = 3, card(7, 3, 1000, 1000)
    assert(not hand(b, 20)) b.own[0].type = 2 assert(hand(b, 20))
    -- A type that a mod added, 30 here, is none of the disc's: not for a list of either, not for a card of the disc's against Dragons.
    local OWN_TYPE = 30 - 256
    b = board() b.enemy[0] = card(7, OWN_TYPE, 3000, 2500)
    list = {effect(DESTROY, FOE, {type = 0})} assert(not hand(b, 20), "no Dragon there")
    list = {effect(MAGIC, OWN, {card = 329})} assert(not hand(b, 20), "nor for Dragon Capture Jar")
    list = {effect(DESTROY, FOE, {type = OWN_TYPE})} assert(hand(b, 20), "one of the mod's type")
    b.enemy[0].type = 0 assert(not hand(b, 20), "a Dragon is none")
    list = {effect(DESTROY, FOE, {type = 0})} assert(hand(b, 20))
    list = {effect(DAMAGE, FOE, {amount = 500, each = 2, each_type = OWN_TYPE})}
    assert(not hand(b, 20)) b.enemy[0].type = OWN_TYPE assert(hand(b, 20))
    list = {effect(DESTROY, ALL, {type = OWN_TYPE})}
    b.own[0] = card(8, OWN_TYPE, 3500, 2500) assert(not hand(b, 20), "its own of that type is lost")

    -- A trap is set, for more than one of which nothing is known, and never played; not from the field either.
    list = {effect(DAMAGE, FOE, {amount = 2000})}
    local now, score = hand(board(), 21)
    assert(not now and score > 1000)
    list = false
    now, score = hand(board(), 21) assert(not now and score <= 500)
    list = {effect(DAMAGE, FOE, {amount = 9000})}
    b = board() b.back[1] = card(500, 20)
    local d = P.PlanField(b, OPTIONS, rules) same(d.selection[9], 7, "the spell on the field wins the duel")
    b.back[1].type, b.back[1].waits = 21, true
    d = P.PlanField(b, OPTIONS, rules) same(d.result, 3, "the trap there stays")
    -- A boost goes before the attack that it makes good.
    list = {effect(BOOST, OWN, {attack = 1000, defense = 0})}
    b = board() b.own[0], b.enemy[0], b.back[0] = card(7, 1, 1500, 1000), card(8, 2, 2000, 1000), card(500, 20)
    b.own[0].zone = 1
    d = P.PlanField(b, OPTIONS, rules) same(d.selection[9], 6, "the boost first")
    b.own[0].attack, list[1].attack = 2500, 100
    d = P.PlanField(b, OPTIONS, rules) same(d.selection[9], 6, "a small one too, before an attack that is worth more than it")
    b.back[0] = card(0, 0)
    d = P.PlanField(b, OPTIONS, rules) same(d.selection[9], 1, "then the attack")
end
