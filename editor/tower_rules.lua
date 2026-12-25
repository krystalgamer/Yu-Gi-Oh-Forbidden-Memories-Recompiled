-- The tower of the mod open ("tower"), as src/pc/tower/tower_config.c reads it: what it and each of its
-- floors say, their opponent, deck and reward. A change gives mod.json's member a new value, the rest as it is.
local Tower = {FLOORS = 99, DECK = 40, LP = 65535, STAR_MAX = 999999, USUAL_LP = 8000}
local function is_object(value)
    local meta = type(value) == "table" and getmetatable(value)
    return type(value) == "table" and not (type(meta) == "table" and meta.__list)
end
local function listed(items) return setmetatable(items, {__list = true}) end
local function with(t, name, value)
    local meta, out, order = getmetatable(t) or {}, {}, {}
    for _, each in ipairs(meta.__order or {}) do order[#order + 1] = each end
    for key, each in pairs(t) do out[key] = each end
    if out[name] == nil and value ~= nil then order[#order + 1] = name end
    out[name] = value
    return setmetatable(out, {__order = order, __null = meta.__null, __again = meta.__again})
end
local function whole(value, low, high)
    return math.type(value) == "integer" and value >= low and value <= high and value or nil
end
-- One value, or a list of them.
local function as_list(value)
    if value == nil then return {} end
    if type(value) == "table" and not is_object(value) then return value end
    return {value}
end
-- What the tower says of itself: `game` is what the game takes when it says nothing.
local YES = {{true, "Yes"}, {false, "No"}}
Tower.FIELDS = {
    {key = "name", title = "Name", kind = "text", max = 63, none = "The mod's id"},
    {key = "label", title = "The menu button's words", kind = "text", game = "TOWER", max = 31},
    {key = "unlock", title = "When it opens", kind = "choice", game = "always",
     choices = {{"always", "From the start"}, {"after_ending", "After the ending"}}},
    {key = "on_lose", title = "A loss goes", kind = "choice", game = "checkpoint",
     choices = {{"checkpoint", "Back to the checkpoint"}, {"restart", "Back to floor 1"}}},
    {key = "on_leave", title = "Leaving goes", kind = "choice", game = "resume",
     choices = {{"resume", "Back where the player was"}, {"checkpoint", "Back to the checkpoint"},
                {"restart", "Back to floor 1"}}},
    {key = "drops", title = "Cards a won duel gives", kind = "number", low = 1, high = 99, game = 1},
    {key = "save_states", title = "Save states", kind = "choice", choices = YES, game = true},
    {key = "cheats", title = "Cheats", kind = "choice", choices = YES, game = true},
}
-- A floor's: its life points are one line of the file, a number for both sides or an object of them.
local TERRAIN = {"none", "forest", "wasteland", "mountain", "meadow", "sea", "dark"}
local TERRAIN_ALSO = {sogen = 4, umi = 5, yami = 6}
Tower.FLOOR_FIELDS = {
    {key = "duelist", title = "Opponent", kind = "duelist"},
    {key = "field", title = "Field", kind = "choice", game = "none",
     choices = {{"none", "None"}, {"Forest", "Forest"}, {"Wasteland", "Wasteland"}, {"Mountain", "Mountain"},
                {"Meadow", "Meadow (Sogen)"}, {"Sea", "Sea (Umi)"}, {"Dark", "Dark (Yami)"}}},
    {key = "life_points.player", title = "The player's life points", kind = "number", low = 1, high = 65535,
     game = 8000},
    {key = "life_points.opponent", title = "The opponent's life points", kind = "number", low = 1, high = 65535,
     game = 8000},
    {key = "no_fusions", title = "No fusions", kind = "choice", choices = YES, game = false},
    {key = "no_equips", title = "No equips", kind = "choice", choices = YES, game = false},
    {key = "checkpoint", title = "A checkpoint", kind = "choice", choices = YES, game = false},
    {key = "unlock_opponent", title = "Beaten, the opponent in Free Duel", kind = "choice", choices = YES,
     none = "If only the tower has them"},
}
-- --- the tower and its floors -------------------------------------------------
local function tower(project)
    local value = project:member("tower")
    return is_object(value) and value or nil
end
local function put(project, value) project:set_member("tower", value) end
function Tower.floors(project)
    local value = tower(project)
    local items = value and value.floors
    return type(items) == "table" and not is_object(items) and items or {}
end
local function put_floors(project, items)
    put(project, with(tower(project) or {}, "floors", #items > 0 and listed(items) or nil))
end
local function put_floor(project, at, floor)
    local items = {table.unpack(Tower.floors(project))}
    items[at] = floor
    put_floors(project, items)
end
-- The "drops" that follow the player's own setting (tower_config.c same_word).
function Tower.is_player(value) return type(value) == "string" and value:lower() == "player" end

-- A value as written, and whether it is: nil for a field the file does not have, which the game fills in.
function Tower.get(t, field)
    if not is_object(t) then return field.game, false end
    local side = field.key:match("^life_points%.(%a+)$")
    if side then
        local lp = t.life_points
        if math.type(lp) == "integer" then return lp, true end
        if is_object(lp) and lp[side] ~= nil then return lp[side], true end
        return field.game, false
    end
    if t[field.key] == nil then return field.game, false end
    return t[field.key], true
end
-- A value put in the tower (at 0) or a floor, nil to take it out.
function Tower.set(project, at, key, value)
    local side = type(key) == "string" and key:match("^life_points%.(%a+)$")
    if side then
        if at > 0 then Tower.set_life(project, at, side, value) end
        return
    end
    if at == 0 then
        local entry = tower(project)
        if not entry and (project:member("tower") ~= nil or value == nil) then return end -- one that is no tower is kept
        local now = with(entry or {}, key, value)
        put(project, next(now) ~= nil and now or nil)
        return
    end
    local entry = Tower.floors(project)[at]
    if is_object(entry) then put_floor(project, at, with(entry, key, value)) end
end
-- The life points of a floor, both sides (8000, the usual, for a side it does not give).
local function life_of(lp, side)
    if math.type(lp) == "integer" then return lp end
    return is_object(lp) and math.type(lp[side]) == "integer" and lp[side] or Tower.USUAL_LP
end
function Tower.life(floor) return life_of(is_object(floor) and floor.life_points, "player"),
                                  life_of(is_object(floor) and floor.life_points, "opponent") end
function Tower.set_life(project, at, side, value)
    local entry = Tower.floors(project)[at]
    if not is_object(entry) then return end
    local lp = entry.life_points
    local both = math.type(lp) == "integer" and {player = lp, opponent = lp} or (is_object(lp) and lp or {})
    both = with(both, side, whole(value, 1, Tower.LP))
    local one = both.player ~= nil and both.player == both.opponent
    put_floor(project, at, with(entry, "life_points", one and both.player or (next(both) and both or nil)))
end
-- A floor's deck, {card: copies} or a list: {{id = the disc's number, nil for a card only another mod
-- knows, name =, copies =}, ...}, the cards they add up to, and the first line that is wrong, for which the game
-- deals the opponent's own.
function Tower.deck(project, floor)
    local deck = is_object(floor) and floor.deck or nil
    local list = type(deck) == "table" and not is_object(deck)
    local out, at, total, broken = {}, {}, 0, nil
    for _, member in ipairs(project:members_in_order(deck)) do
        local name, copies = list and member[2] or member[1], list and 1 or member[2]
        local id = project:member_card(name)
        local card = id or type(name) == "string" and name:find(":", 1, true)
        if not card or not whole(copies, 0, Tower.DECK) then broken = broken or tostring(name) end
        copies = whole(copies, 0, Tower.DECK) or 0
        if copies > 0 and card then
            if id and at[id] then at[id].copies = at[id].copies + copies
            else
                local row = {id = id, name = id and project:card_name(id) or name, copies = copies}
                out[#out + 1] = row
                if id then at[id] = row end
            end
            total = total + copies
        end
    end
    return out, total, broken
end
-- A card's copies in a floor's deck, 0 or nil to take it out. A deck written as a list of forty is left.
function Tower.set_copies(project, at, id, copies)
    local entry = Tower.floors(project)[at]
    local disc = is_object(entry) and math.type(id) == "integer" and project:pool_has(id) and project:card_name(id) or nil
    if not disc or entry.deck ~= nil and not is_object(entry.deck) then return end
    local deck, keep = entry.deck or setmetatable({}, {__order = {}}), nil
    for _, member in ipairs(project:members_in_order(deck)) do
        if project:member_card(member[1]) == id then
            if keep then deck = with(deck, member[1], nil) else keep = member[1] end
        end
    end
    keep = keep or project:own_text(id) or (project:number_of(disc) == id and disc) or tostring(id)
    deck = with(deck, keep, whole(copies, 1, Tower.DECK))
    put_floor(project, at, with(entry, "deck", next(deck) and deck or nil))
end
-- A floor's reward: its starchips as written, and its cards (their "card" and "cards"), {{id =, name =}, ...}.
function Tower.reward(project, floor)
    local reward = is_object(floor) and is_object(floor.reward) and floor.reward or {}
    local cards = {}
    for _, key in ipairs({"card", "cards"}) do
        for _, name in ipairs(as_list(reward[key])) do
            local id = project:member_card(name)
            cards[#cards + 1] = {id = id, name = id and project:card_name(id) or name}
        end
    end
    return math.type(reward.starchips) == "integer" and reward.starchips or nil, cards
end
local function reward_of(entry)
    return is_object(entry) and is_object(entry.reward) and entry.reward or setmetatable({}, {__order = {}})
end
local function put_reward(project, at, entry, reward)
    put_floor(project, at, with(entry, "reward", next(reward) and reward or nil))
end
function Tower.set_reward_starchips(project, at, value)
    local entry = Tower.floors(project)[at]
    if not is_object(entry) then return end
    put_reward(project, at, entry, with(reward_of(entry), "starchips", whole(value, 0, Tower.STAR_MAX)))
end
-- A card given or not, whichever of "card" and "cards" has it: once given it stays where it is, its first copy alone.
function Tower.set_reward_card(project, at, id, on)
    local entry = Tower.floors(project)[at]
    if not is_object(entry) or math.type(id) ~= "integer" or not project:pool_has(id) then return end
    local reward, had = reward_of(entry), false
    for _, key in ipairs({"card", "cards"}) do -- in the game's order (read_reward)
        local out, all = {}, as_list(reward[key])
        for _, name in ipairs(all) do
            local this = project:member_card(name) == id
            if not this or on and not had then out[#out + 1] = name end
            had = had or this
        end
        if #out < #all then
            local one = type(reward[key]) ~= "table"
            reward = with(reward, key, #out > 0 and (one and out[1] or listed(out)) or nil)
        end
    end
    if on and not had then
        local name, key = project:card_name(id), reward.cards == nil and reward.card ~= nil and "card" or "cards"
        local out = {table.unpack(as_list(reward[key]))}
        out[#out + 1] = project:own_text(id) or (project:number_of(name) == id and name) or tostring(id)
        reward = with(reward, key, listed(out))
    end
    put_reward(project, at, entry, reward)
end
-- A new floor at the end, a copy of another or empty; its place.
function Tower.add(project, from)
    local items = {table.unpack(Tower.floors(project))}
    items[#items + 1] = from and is_object(items[from]) and items[from] or setmetatable({}, {__order = {}})
    put_floors(project, items)
    return #items
end
function Tower.remove(project, at)
    local items = {table.unpack(Tower.floors(project))}
    table.remove(items, at)
    put_floors(project, items)
end
function Tower.move(project, at, by)
    local items = {table.unpack(Tower.floors(project))}
    if not items[at] or not items[at + by] then return at end
    items[at], items[at + by] = items[at + by], items[at]
    put_floors(project, items)
    return at + by
end
-- --- what the game leaves out, and what it reads otherwise ----------------------
-- A duelist another mod adds, by its identity ("mod:id"): there with that mod on.
local function elsewhere(project, value)
    local mod = type(value) == "string" and value:match("^(.-):")
    return mod and mod ~= project:mod_id()
end

-- Why the game leaves a floor out (read_floor: no opponent it knows), or nil.
function Tower.problem(project, floor)
    if not is_object(floor) then return "It is no floor: the game leaves it out" end
    if floor.duelist == nil then return "It has no duelist: the game leaves it out" end
    if not project:opponent_of(floor.duelist) and not elsewhere(project, floor.duelist) then
        return "No duelist " .. tostring(floor.duelist) .. ": the game leaves it out"
    end
end
-- Why the game leaves the tower out, or nil.
function Tower.tower_problem(project)
    local value = project:member("tower")
    if value == nil then return nil end
    if not is_object(value) then return "It is no tower: the game leaves it out" end
    local items = Tower.floors(project)
    if #items == 0 then return "It has no floors: the game leaves the tower out" end
    local fought = 0
    for at, floor in ipairs(items) do
        if at > Tower.FLOORS then break end
        if not Tower.problem(project, floor) then fought = fought + 1 end
    end
    if fought == 0 then return "No floor can be fought: the game leaves the tower out" end
end
-- A floor's "field": the terrain's number, 0 to 6, or nil for none the game knows (tables.c Fields_Find).
local function field_of(value)
    if math.type(value) == "integer" then return value >= 0 and value <= 6 and value or nil end
    if type(value) ~= "string" then return nil end
    local word = value:lower():gsub("[_%-]", " ")
    if word:match("^%d+$") then local number = tonumber(word) return number <= 6 and number or nil end
    for at, name in ipairs(TERRAIN) do if word == name then return at - 1 end end
    return TERRAIN_ALSO[word]
end
local UNLOCK = {{"wins", 65535}, {"copies", 250}, {"story", 2047}}
-- What the game makes of an "unlock" written wrong: the tower stays locked.
local function unlock_warning(project, unlock)
    if unlock == nil then return nil end
    local word = type(unlock) == "string" and unlock:lower() or nil
    if word == "always" or word == "after_ending" then return nil end
    local wrong = "Its unlock is \"always\", \"after_ending\" or conditions: the tower stays locked"
    if not is_object(unlock) then return wrong end
    if unlock.after_ending ~= nil and type(unlock.after_ending) ~= "boolean" then return wrong end
    for _, each in ipairs(UNLOCK) do
        if unlock[each[1]] ~= nil and not whole(unlock[each[1]], 0, each[2]) then return wrong end
    end
    local beat, card = unlock.beat, unlock.card
    if beat ~= nil and beat ~= "" and not project:opponent_of(beat) and not elsewhere(project, beat) then
        return "Its unlock's duelist " .. tostring(beat) .. " is nobody: the tower stays locked"
    end
    if card ~= nil and card ~= "" and not project:member_card(card) then
        return "Its unlock's card " .. tostring(card) .. " is none: the tower stays locked"
    end
end
-- What the game reads otherwise than written, of the tower (no floor) or a floor, or nil.
function Tower.warning(project, floor)
    if floor == nil then
        local value = tower(project)
        if not value then return nil end
        local wrong = unlock_warning(project, value.unlock)
        if wrong then return wrong end
        if #Tower.floors(project) > Tower.FLOORS then return "The game leaves out the floors past " .. Tower.FLOORS end
        for _, field in ipairs(Tower.FIELDS) do
            local got, own = Tower.get(value, field)
            local word = type(got) == "string" and got:lower() or nil
            local ok = not own or field.key == "unlock"
            if field.kind == "text" then
                if own and word and #got > field.max then
                    return field.title .. ": the game cuts it at " .. field.max .. " bytes"
                end
                ok = ok or word
            elseif field.kind == "number" then ok = ok or whole(got, field.low, field.high) or word == "player" end
            for _, choice in ipairs(field.choices or {}) do ok = ok or got == choice[1] or word == choice[1] end
            if not ok then return field.title .. ": the game takes " .. tostring(field.game or "the mod's id") end
        end
        return nil
    end
    if not is_object(floor) then return nil end
    if elsewhere(project, floor.duelist) then return "Its duelist is another mod's: the floor is there with that mod on" end
    local _, total, broken = Tower.deck(project, floor)
    if broken then return "Its deck has " .. broken .. ", which is wrong: the opponent's own is dealt" end
    if floor.deck ~= nil and total ~= Tower.DECK then
        return string.format("Its deck is %d cards, not %d: the opponent's own is dealt", total, Tower.DECK)
    end
    if floor.field ~= nil and not field_of(floor.field) then
        return "Its field is none, Forest, Wasteland, Mountain, Meadow, Sea, Dark or a mod's"
    end
    local lp, many = floor.life_points, "Its life points are 1 to " .. Tower.LP
    if lp ~= nil and not is_object(lp) and math.type(lp) ~= "integer" then
        return "Its life points are a number, or {\"player\": ..., \"opponent\": ...}"
    end
    if math.type(lp) == "integer" and not whole(lp, 1, Tower.LP) then return many end
    for _, side in ipairs(is_object(lp) and {"player", "opponent"} or {}) do
        if lp[side] ~= nil and not whole(lp[side], 1, Tower.LP) then return many end
    end
    for _, field in ipairs(Tower.FLOOR_FIELDS) do
        local got, own = Tower.get(floor, field)
        if own and field.choices and type(field.choices[1][1]) == "boolean" and type(got) ~= "boolean" then
            return field.title .. " is true or false, without quotes"
        end
    end
end
return Tower
