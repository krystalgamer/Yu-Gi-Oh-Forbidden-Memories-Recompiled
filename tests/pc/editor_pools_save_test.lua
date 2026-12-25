-- The Drops and Decks tabs, end to end (tests/pc/editor_pools_save_test.c): random mod.json files, each opened by the
-- editor's project.lua, edited as the screen does, saved through the real C writer, and read again.
--
-- What the game makes of a file is worked out here from its text alone, by a reading of the rules of its own
-- (src/pc/cards/tables.c read_pool_table, read_pool, read_deck_entry, read_fixed_deck, apply and Tables_Scale;
-- duelists.c Duelists_Named): nothing of project.lua's is used for it.
--
--     memories_editor_pools_save_test editor/ tests/pc/editor_pools_save_test.lua [mods] [seed]
local folder, mods, first_seed = ...
local Project = dofile(folder .. "project.lua")
Project.Added = dofile(folder .. "added_cards.lua") -- the rules of the cards a mod adds (main.lua sets it too)
local Names = dofile(folder .. "names.lua")
local Pools = dofile(folder .. "pools.lua")
local MODS, SEED = tonumber(mods) or 150, tonumber(first_seed) or 1
local POOLS = {"pow", "bcd", "tec", "deck"}
local OPPONENTS = {1, 2, 3, 4} -- the ones the files and the edits are about; "all" reaches every one

-- --- JSON, in the file's order ---------------------------------------------
--
-- A value is {kind, value}: "object" has {{name, value}, ...} and "list" {value, ...}.

local function parse(text)
    local at = 1
    local value
    local function skip() at = text:find("[^ \t\r\n]", at) or #text + 1 end
    local function take(what)
        skip()
        assert(text:sub(at, at + #what - 1) == what, "JSON: " .. what .. " at " .. at .. " of " .. text)
        at = at + #what
    end
    local function next_is(what) skip() return text:sub(at, at + #what - 1) == what end
    local function quoted()
        take('"')
        local from = at
        at = text:find('"', at, true) + 1 -- the files here have no escapes
        return text:sub(from, at - 2)
    end
    function value()
        if next_is("{") or next_is("[") then
            local object = next_is("{")
            local close, out = object and "}" or "]", {}
            at = at + 1
            while not next_is(close) do
                if #out > 0 then take(",") end
                if object then
                    local name = quoted()
                    take(":")
                    out[#out + 1] = {name, value()}
                else
                    out[#out + 1] = value()
                end
            end
            take(close)
            return {object and "object" or "list", out}
        elseif next_is('"') then
            return {"text", quoted()}
        end
        for _, word in ipairs({"true", "false", "null"}) do
            if next_is(word) then take(word) return {word} end
        end
        local number = text:match("^-?%d+", at)
        assert(number, "JSON: a value at " .. at .. " of " .. text)
        at = at + #number
        return {"number", tonumber(number)}
    end
    return value()
end

-- A value as text, to compare two: every member, in its order.
local function canon(value)
    local kind, inner, out = value[1], value[2], {}
    if kind == "object" then
        for i, member in ipairs(inner) do out[i] = string.format("%q:", member[1]) .. canon(member[2]) end
        return "{" .. table.concat(out, ",") .. "}"
    elseif kind == "list" then
        for i, each in ipairs(inner) do out[i] = canon(each) end
        return "[" .. table.concat(out, ",") .. "]"
    end
    return kind .. ":" .. tostring(inner)
end

local function member(object, name) -- the first of the name (Json_Member)
    if not object or object[1] ~= "object" then return nil end
    for _, each in ipairs(object[2]) do if each[1] == name then return each[2] end end
    return nil
end

local function is_true(value) return value ~= nil and (value[1] == "true" or (value[1] == "number" and value[2] ~= 0)) end

-- --- the game's reading of a file ------------------------------------------

-- The mod's id as the game knows it: mod.json's "id" when it is one (mods.c read_manifest), else the folder's name,
-- which the harness's folder is.
local function mod_id_of(file)
    local id = member(file, "id")
    id = id and id[1] == "text" and id[2] or nil
    if id and id ~= "" and #id < 64 and id:match("^[%w_-]+$") then return id end
    return "pools-mod"
end

-- A disc card a value names, as the harness's Cards_Named knows one: a number, or "Card N" (nil for none).
local function disc_named(value)
    if value[1] == "number" then
        local id = math.tointeger(value[2])
        return id and id >= 1 and id <= yfm.cards.count and id or nil
    end
    if value[1] ~= "text" then return nil end
    local id = tonumber(value[2]:match("^%d+$") or value[2]:match("^Card (%d+)$"))
    return id and id >= 1 and id <= yfm.cards.count and id or nil
end

-- The mod's own cards as cards.c add_entry makes them: each "cards" entry with a "copy" of a disc card and no
-- "replace" makes its "count" cards (1 when it has none), the first at 723, in the entries' order and each entry's
-- n's: so a text's id is the game's, whether the editor makes a card of it or not (a "count" of 2 is locked there).
-- `own[text]` is its id, `own_order[id]` its text.
local own, own_order, counted = {}, {}, {}
local function own_cards(file)
    local out, order, counted, id = {}, {}, {}, 722
    local list = member(file, "cards")
    for at, entry in ipairs(list and list[1] == "list" and list[2] or {}) do
        local copy = entry[1] == "object" and member(entry, "copy")
        if copy and not member(entry, "replace") and disc_named(copy) then
            local key = member(entry, "id")
            key = key and key[1] == "text" and key[2] ~= "" and key[2] or "entry-" .. (at - 1)
            local count = member(entry, "count")
            count = count and count[1] == "number" and math.tointeger(count[2]) or 1
            for n = 1, math.max(count, 0) do
                id = id + 1
                local text = string.format("%s:%s:%d", mod_id_of(file), key, n)
                out[text], order[id] = id, text
                if count > 1 then counted[text] = true end
            end
        end
    end
    return out, order, counted
end

local function letters(text) return (text:lower():gsub("[^a-z0-9]", "")) end
local function is_all(name) return letters(name) == "all" end

-- The duelists the file's "duelists" makes (duelists.c read_one_duelist, with no other mod on): {{at = its place in
-- the list, id =, key = its identity, base =, name =, replaces =}, ...}, in
-- the order of their places: those that ask for a "slot" first. One without an id is known by its place in the list.
local function stock_named(value)
    if not value or value[1] ~= "text" then return nil end
    if value[2]:match("^%d+$") then
        local id = tonumber(value[2])
        return id >= 1 and id <= yfm.pools.count and id or nil
    end
    for id = 1, yfm.pools.count do if letters(yfm.pools.names[id]) == letters(value[2]) then return id end end
    return nil
end

-- A text as strtol reads it whole, -1 when it is no number (json.c Json_Number): digits one by one, after spaces, a
-- sign and a "0x", and spaces after them.
local function text_number(text)
    local at, sign, base, value, any = 1, 1, 10, 0, false
    while text:sub(at, at):find("%s") do at = at + 1 end
    if text:sub(at, at) == "-" then sign = -1 end
    if text:sub(at, at):find("[+-]") then at = at + 1 end
    if text:sub(at, at + 1):lower() == "0x" then base, at = 16, at + 2 end
    while at <= #text do
        local digit = ("0123456789abcdef"):find(text:sub(at, at):lower(), 1, true)
        if not digit or digit > base then break end
        value, any, at = value * base + digit - 1, true, at + 1
    end
    while text:sub(at, at):find("%s") do at = at + 1 end
    return any and at > #text and sign * value or -1
end

local function duelists_of(file)
    local out, taken, list = {}, {}, member(file, "duelists")
    for at, entry in ipairs(list and list[1] == "list" and list[2] or {}) do
        local id, over, name = member(entry, "id"), member(entry, "replace"), member(entry, "name")
        id = id and id[1] == "text" and id[2] or nil
        local base
        if over then base = stock_named(over) else base = stock_named(member(entry, "copy")) end
        local key = "pools-mod:" .. (id or "#" .. (at - 1))
        if base and not taken[key] then
            taken[key] = true
            name = name and name[1] == "text" and name[2] ~= "" and name[2] or yfm.pools.names[base]
            local slot = member(entry, "slot")
            if slot and slot[1] == "text" then slot = {"number", text_number(slot[2])} end
            slot = slot and slot[1] == "number" and slot[2] >= 40 and slot[2] < 128 and slot[2] or nil
            out[#out + 1] = {at = at, id = id, key = key, base = base, name = name:sub(1, 31), full = name,
                             replaces = over ~= nil, asks = slot}
        end
    end
    local places = {}
    for _, each in ipairs(out) do
        if not each.replaces and each.asks and not places[each.asks] then places[each.asks], each.place = true, each.asks end
    end
    for i, each in ipairs(out) do
        if each.replaces then each.place = i - 1000
        elseif not each.place then
            each.place = 40
            while places[each.place] do each.place = each.place + 1 end
            places[each.place] = true
        end
    end
    table.sort(out, function(a, b) return a.place < b.place end)
    return out
end

-- Whom a name of the file means (Duelists_Named): a stock number, an added duelist's identity, or nil. A number past
-- the stock ones depends on the other mods: "number".
local function opponent_named(name, duelists)
    if name:match("^%d+$") then
        local id = tonumber(name)
        if id > yfm.pools.count then return "number" end
        return id >= 1 and id or nil
    end
    local shown, latest = {}, {}
    for _, each in ipairs(duelists) do if each.replaces then shown[each.base], latest[each.base] = each.name, each.key end end
    for _, each in ipairs(duelists) do
        if each.key == name and (not each.replaces or latest[each.base] == name) then return each.replaces and each.base or each.key end
    end
    if letters(name) == "unused" then return nil end -- 0's, which is no opponent
    for id = 1, yfm.pools.count do
        if letters(shown[id] or yfm.pools.names[id]) == letters(name) or letters(yfm.pools.names[id]) == letters(name) then return id end
    end
    for _, each in ipairs(duelists) do
        if not each.replaces and letters(each.name) == letters(name) then return each.key end
    end
    return nil
end

local function base_of(opponent, duelists)
    for _, each in ipairs(duelists) do if each.key == opponent then return each.base end end
    return opponent
end

local SPELLINGS = {pow = "pow", sapow = "pow", bcd = "bcd", tec = "tec", satec = "tec"}
local function pool_named(name) return SPELLINGS[letters(name)] end

local function card_named(name) -- the harness's Cards_Named: "Card N", the number, or the mod's own card by its text
    if name:find(":", 1, true) then return own[name] end
    local id = tonumber(name:match("^%d+$") or name:match("^Card (%d+)$"))
    return id and id >= 1 and id <= yfm.cards.count and id or nil
end

local function scale(weights, chosen, target)
    local sum, given, shares = 0, 0, {}
    for card in pairs(chosen) do sum = sum + (weights[card] or 0) end
    if sum == 0 then return target == 0 end
    for card in pairs(chosen) do
        if (weights[card] or 0) > 0 then
            local part = weights[card] * target
            weights[card] = part // sum
            given = given + weights[card]
            shares[#shares + 1] = {part % sum, card}
        end
    end
    table.sort(shares, function(a, b) if a[1] ~= b[1] then return a[1] > b[1] end return a[2] < b[2] end)
    for _, share in ipairs(shares) do
        if given >= target then break end
        weights[share[2]] = weights[share[2]] + 1
        given = given + 1
    end
    return true
end

local function applied(before, cards, replace, deck) -- the pool after an edit, or nil when the game refuses it
    local weights, listed, others, given, rest, out, count = {}, {}, {}, 0, 0, {}, 0
    if not replace then for card, weight in pairs(before) do weights[card] = weight end end
    for card, weight in pairs(cards) do weights[card], listed[card] = weight, true end
    for card, weight in pairs(weights) do
        if listed[card] then given = given + weight else others[card], rest = true, rest + weight end
    end
    if given >= 2048 or rest == 0 then
        for card in pairs(others) do weights[card] = nil end
        if not scale(weights, listed, 2048) or given == 0 then return nil end
    elseif not scale(weights, others, 2048 - given) then
        return nil
    end
    for card, weight in pairs(weights) do if weight ~= 0 then out[card], count = weight, count + 1 end end
    if deck and count < 14 then return nil end
    return out
end

local function read_pool(body) -- {cards, replace}, nil when the game takes nothing of it
    if body[1] ~= "object" then return nil end
    local cards, replace = {}, is_true(member(body, "replace"))
    for _, each in ipairs(body[2]) do
        local id = each[1] ~= "replace" and each[1] ~= "fixed" and card_named(each[1])
        if id and each[2][1] == "number" and each[2][2] >= 0 then cards[id] = math.min(each[2][2], 0xFFFF) end
    end
    if next(cards) == nil and not replace then return nil end
    return {cards, replace}
end

local function read_fixed(entry) -- its copies by card, nil when it is not 40
    local cards, total = {}, 0
    for _, each in ipairs(entry[2]) do
        local id = each[1] ~= "replace" and each[1] ~= "fixed" and card_named(each[1])
        if id and each[2][1] == "number" and each[2][2] >= 0 and each[2][2] <= 40 then
            total = total + each[2][2]
            if each[2][2] > 0 then cards[id] = (cards[id] or 0) + each[2][2] end
        end
    end
    return total == 40 and cards or nil
end

-- A deck entry's "fixed", as tables.c read_deck_entry reads it: "reads" when the game goes on with the entry (a
-- number, or true or false: is_true has it), "refused" when it is there but neither (a null, a text, a list: the
-- whole entry is left out), "none" when it has no "fixed" at all.
local function fixed_kind(body)
    local flag = member(body, "fixed")
    if not flag then return "none" end
    if flag[1] == "true" or flag[1] == "false" or flag[1] == "number" then return "reads" end
    return "refused"
end

-- The pool the game deals an opponent, and whether that is a fixed deck; `others` leaves the opponent's own entries out.
local function game_pool(file, opponent, pool, others)
    local deck = pool == "deck"
    local duelists = duelists_of(file)
    local now, fixed = yfm.pools.disc(base_of(opponent, duelists), pool), nil
    local table_ = member(file, deck and "decks" or "drops")
    local function apply(body)
        local edit = read_pool(body)
        if not edit then return end
        now = applied(now, edit[1], edit[2], deck) or now
    end
    for _, entry in ipairs(table_ and table_[2] or {}) do
        local all = is_all(entry[1])
        if (all or (opponent_named(entry[1], duelists) == opponent and not others)) and entry[2][1] == "object" then
            if deck then
                local kind = fixed_kind(entry[2])
                if kind == "refused" then -- left out
                elseif kind == "reads" and is_true(member(entry[2], "fixed")) then fixed = read_fixed(entry[2]) or fixed
                else apply(entry[2]) end
            else
                for _, each in ipairs(entry[2][2]) do if pool_named(each[1]) == pool then apply(each[2]) end end
            end
        end
    end
    return fixed or now, fixed ~= nil
end

-- The cards of the opponent's own edit of a pool when it is the one thing it has of it, changes it, takes no "replace"
-- and is the last to change it: an edit on the screen is then joined to it, and the game's rule applied once.
local function own_alone(file, opponent, pool)
    local deck, duelists, own = pool == "deck", duelists_of(file), nil
    local table_ = member(file, deck and "decks" or "drops")
    for _, entry in ipairs(table_ and table_[2] or {}) do
        local all = is_all(entry[1])
        if (all or opponent_named(entry[1], duelists) == opponent) and entry[2][1] == "object" then
            local bodies = {}
            if deck then
                -- Only an entry the game reads as weights: a fixed deck of any kind is no weights (game_pool).
                if fixed_kind(entry[2]) == "none" or (fixed_kind(entry[2]) == "reads" and not is_true(member(entry[2], "fixed"))) then
                    bodies[1] = entry[2]
                end
            else for _, each in ipairs(entry[2][2]) do if pool_named(each[1]) == pool then bodies[#bodies + 1] = each[2] end end end
            for _, body in ipairs(bodies) do
                local edit = read_pool(body)
                if edit then
                    if own then return nil end
                    own = not all and edit or nil
                end
            end
        end
    end
    if not own or own[2] then return nil end
    return applied(game_pool(file, opponent, pool, true), own[1], false, deck) and own[1]
end

-- The own edit and the screen's as one; nil when they are all the pool has and ask for less than it.
local function joined(base, own, set)
    local both, given, rest = {}, 0, false
    for card, weight in pairs(own) do both[card] = weight end
    for card, weight in pairs(set) do both[card] = weight end
    for _, weight in pairs(both) do given = given + weight end
    for card in pairs(base) do rest = rest or both[card] == nil end
    return (rest or given >= 2048) and both or nil
end

-- --- random files -----------------------------------------------------------

local state
local function random(n) -- 1 to n
    state = (state * 48271) % 0x7FFFFFFF
    return state % n + 1
end
local function chance(percent) return random(100) <= percent end
local function pick(list) return list[random(#list)] end

local own_texts = {} -- the random file's own cards, as its pools may name them (own_cards_text)
local function card_text(opponent, pool)
    local id
    if #own_texts > 0 and chance(20) then return pick(own_texts) end
    if #own_texts > 0 and chance(8) then return pick({"pools-mod:k1", "other:k1:1", "pools-mod:none:1"}) end
    if chance(60) then
        local disc = {}
        for card in pairs(yfm.pools.disc(opponent, pool)) do disc[#disc + 1] = card end
        table.sort(disc)
        id = pick(disc)
    else
        id = random(722)
    end
    return id ~= 14 and chance(50) and "Card " .. id or tostring(id) -- 14 has 13's name in this disc
end

local function weight_text()
    if chance(5) then return pick({"-5", '"30"', "null", "true", "70000", "[4]"}) end
    return tostring(pick({0, 1, random(50), random(400), random(400), random(2048), 3000}))
end

local function body_text(opponent, pool)
    if chance(4) then return pick({"5", "null", '"x"', "[1, 2]", "{}"}) end
    local out = {}
    for _ = 1, random(4) do out[#out + 1] = string.format('"%s": %s', card_text(opponent, pool), weight_text()) end
    if chance(15) then out[#out + 1] = string.format('"New Card": %d', random(300)) end
    if chance(20) then
        table.insert(out, random(#out + 1), '"replace": ' .. pick({"true", "true", "true", "false", "1", "0", "null", '"true"'}))
    end
    if pool == "deck" and chance(40) then -- enough cards to be a deck of its own
        for i = 1, 14 + random(4) do out[#out + 1] = string.format('"%d": %d', 40 * i + random(30), random(200)) end
    end
    if pool == "deck" and chance(10) then out[#out + 1] = '"fixed": ' .. pick({"false", "0", "null", '"true"'}) end
    return "{" .. table.concat(out, ", ") .. "}"
end

local function fixed_text()
    local out, left = {'"fixed": ' .. pick({"true", "true", "1"})}, chance(70) and 40 or 39
    for i = 1, 14 do
        local copies = i == 14 and left or math.min(left, random(5))
        out[#out + 1] = string.format(i % 2 == 0 and '"Card %d": %d' or '"%d": %d', 30 * (i // random(2)) + random(3), copies)
        left = left - copies
    end
    return "{" .. table.concat(out, ", ") .. "}"
end

local IDS = {"a", "b", "c"}
local LONG = "A name of more than thirty-one letters"
local NAMES = {"Dark Simon", "dark simon", "Zed", "Teana", "Seto", "Unused", "pools-mod:#1"}

-- A random file's own cards: 1 to 3 entries {"copy": a disc card, "id": "k1"...}, one of them sometimes with
-- "count": 2 (the game makes two cards of it, which the editor only shows). And the texts its pools may name them
-- by: each card's, the count's ":1" and ":2", and now and then one that is no card.
local function cards_text()
    local list = {}
    for i = 1, random(3) do
        local entry = string.format('{"copy": %d, "id": "k%d"', random(722), i)
        if i ~= 1 and chance(30) then entry = entry .. ', "count": 2' end
        list[i] = entry .. "}"
    end
    return "[" .. table.concat(list, ", ") .. "]"
end

local function own_cards_text(file)
    local texts, out = own_cards(file), {}
    for text in pairs(texts) do out[#out + 1] = text end
    table.sort(out)
    return out
end

local function name_text(opponent)
    if chance(30) then return "pools-mod:" .. pick(IDS) end
    if chance(5) then return pick({"Dark Simon", "Zed", "40", "pools-mod:#1", "Unused", LONG, LONG:sub(1, 31)}) end
    local name = yfm.pools.names[opponent]
    return pick({name, name, name, name:upper(), name:lower(), (name:gsub(" ", "-")), name .. "!", (name:gsub("^.", "%0\u{2013}")), tostring(opponent),
                 "0" .. opponent})
end

local function table_text(decks)
    local out = {}
    for _ = 1, random(7) - 1 do
        local opponent = pick(OPPONENTS)
        local name = name_text(opponent)
        if chance(22) then name = pick({"all", "all", "ALL", "A.l.l", "all\u{a0}"})
        elseif chance(10) then name = pick({"pools-mod:dark", "Nobody", " 1", "+1", "1.0", "99", "0"}) end
        local value
        if chance(4) then value = pick({"5", "null", '"x"', "[]", "[1]", "{}"})
        elseif decks then value = chance(12) and fixed_text() or body_text(opponent, "deck")
        else
            local pools = {}
            for _ = 1, random(4) do
                local pool = pick({"pow", "bcd", "tec"})
                local spelled = {pow = {"pow", "pow", "S/A-POW", "sa-pow", "S/A\u{2013}POW"}, bcd = {"bcd", "bcd", "B/C/D", "BCD"},
                                 tec = {"tec", "tec", "S/A-TEC", "Sa Tec"}}
                pools[#pools + 1] = string.format('"%s": %s', pick(spelled[pool]), body_text(opponent, pool))
            end
            if chance(10) then table.insert(pools, random(#pools + 1), '"note": ' .. pick({'"mine"', "{\"Card 1\": 5}"})) end
            value = "{" .. table.concat(pools, ", ") .. "}"
        end
        out[#out + 1] = string.format('"%s": %s', name, value)
    end
    return "{" .. table.concat(out, ", ") .. "}"
end

local function file_text()
    local out = {}
    if chance(50) then out[#out + 1] = '"id": "pools-mod"' end -- else the folder's name is the mod's id
    out[#out + 1] = '"name": "Pools"'
    if chance(33) then out[#out + 1] = '"cards": ' .. cards_text() end
    if chance(90) then table.insert(out, random(#out + 1), '"drops": ' .. table_text(false)) end
    if chance(80) then table.insert(out, random(#out + 1), '"decks": ' .. table_text(true)) end
    if chance(75) then
        local list = {}
        for _ = 1, random(4) do
            local each = {}
            if chance(90) then each[#each + 1] = '"id": "' .. pick(IDS) .. '"' end
            each[#each + 1] = string.format('"%s": "%s"', chance(75) and "copy" or "replace",
                                            chance(95) and pick({yfm.pools.names[pick(OPPONENTS)], tostring(pick(OPPONENTS))}) or "Nobody")
            if chance(60) then each[#each + 1] = '"name": "' .. (chance(10) and LONG or pick(NAMES)) .. '"' end
            if chance(20) then each[#each + 1] = '"slot": ' .. pick({"39", "41", "41", "50", "127", "128", '"41"', '" 41 "', '"0x29"', '"50.0"', '"5e1"', '"-41"', '"41 x"', '""', "true"}) end
            if chance(20) then each[#each + 1] = '"ai": 3' end
            list[#list + 1] = "{" .. table.concat(each, ", ") .. "}"
        end
        table.insert(out, random(#out + 1), '"duelists": [' .. table.concat(list, ", ") .. "]")
    end
    if chance(30) then table.insert(out, random(#out + 1), '"mine": {"a": [1, {"b": null}]}') end
    return "{" .. table.concat(out, ", ") .. "}"
end

-- Files that a random one is seldom like, each a few times with other edits, before the random ones.
local HAND = {
    -- A "replace" of the opponent's own takes out a card the disc lacks that an "all" gives.
    '{"id": "pools-mod", "name": "Pools", "drops": {"all": {"pow": {"New Card": 100, "Card 1": 200}, "tec": {"New Card": 94}}, ' ..
        '"Simon Muran": {"pow": {"replace": true, "Card 2": 2048}, "tec": {"replace": true, "Card 59": 700, "Card 106": 300}}}}',
    -- An own entry that goes past an "all" with the same card.
    '{"id": "pools-mod", "name": "Pools", "drops": {"Simon Muran": {"pow": {"New Card": 100, "Card 1": 200}, "bcd": {"Card 9": 30}}, ' ..
        '"all": {"pow": {"New Card": 300, "Card 2": 400}, "bcd": {"Card 9": 60}}}}',
    -- A stock duelist given the name of another, and one added with a name and an entry under it.
    '{"id": "pools-mod", "name": "Pools", "duelists": [{"id": "a", "replace": "Simon Muran", "name": "Seto"}, ' ..
        '{"id": "b", "copy": "Teana", "name": "Zed"}], "decks": {"Seto": {"Card 1": 300}, "Zed": {"Card 2": 300}}}',
}
local HAND_TIMES = 12

-- --- the checks ---------------------------------------------------------------

local pools = {count = yfm.pools.count, names = yfm.pools.names, apply = Pools.apply, edit_for = Pools.edit_for,
               same = Pools.same, scaled = Pools.scaled, disc = yfm.pools.disc}
local card_facts = {}
local cards = setmetatable({disc = function(id) -- the disc's cards do not change: read once for every project
    card_facts[id] = card_facts[id] or yfm.cards.disc(id)
    return card_facts[id]
end}, {__index = yfm.cards})
local function open()
    return Project.new(cards, Names, "pools-mod", "Pools", assert(yfm.project.read("pools-mod")), pools)
end

local counts, order = {}, {}
local skipped = 0 -- pools not compared, a counted own card named in them
local function count(what)
    if not counts[what] then counts[what] = 0; order[#order + 1] = what end
    counts[what] = counts[what] + 1
end

local mod, log, text, steps -- what a failure prints
local function say(pool)
    local ids, out = {}, {}
    for card in pairs(pool) do ids[#ids + 1] = card end
    table.sort(ids, function(a, b) return tostring(a) < tostring(b) end)
    for i, card in ipairs(ids) do out[i] = card .. "=" .. tostring(pool[card]) end
    return "{" .. table.concat(out, " ") .. "}"
end
local function check(good, what, more)
    count(what)
    if good then return end
    error(string.format("mod %d: %s%s\n--- the file\n%s\n--- the steps\n%s\n--- the file now\n%s", mod, what,
                        more and ": " .. more or "", text, table.concat(log, "\n"), mod_read()), 0)
end
local function same_pool(a, b, what, where)
    check(Pools.same(a, b), what, where .. "\n  " .. say(a) .. "\n  " .. say(b))
end

-- --- the fixed cases, before the random ones --------------------------------
--
-- Each opens one small mod.json and checks the pool it shows against the game's reading (game_pool) and against
-- plain numbers. The mod's one own card is "a", a copy of disc card 1, so it is card 723.
local FIXED = {
    {what = "an own card alone with 2048 is the whole pool", opponent = 1, pool = "pow", expected = {[723] = 2048},
     text = '{"id": "pools-mod", "name": "Pools", "cards": [{"copy": 1, "id": "a"}], ' ..
            '"drops": {"Simon Muran": {"pow": {"pools-mod:a:1": 2048}}}}'},
    -- A tie of remainders: 1, 1 and 3 of 5, the extras to the largest remainders, then the lower id: card 1's over
    -- the own card's, which has the same remainder.
    {what = "a tie of remainders between a disc card and an own one goes to the disc's", opponent = 1, pool = "pow",
     expected = {[1] = 410, [2] = 1229, [723] = 409},
     text = '{"id": "pools-mod", "name": "Pools", "cards": [{"copy": 1, "id": "a"}], ' ..
            '"drops": {"Simon Muran": {"pow": {"replace": true, "1": 1, "2": 3, "pools-mod:a:1": 1}}}}'},
    -- 14 different cards, one of them the mod's own: the game takes it (a deck needs 14). 2048 of 14 is 146 each,
    -- with 4 over, to the four lowest ids.
    {what = "a deck of 13 disc cards and one own card is taken (14)", opponent = 1, pool = "deck",
     expected = {[1] = 147, [2] = 147, [3] = 147, [4] = 147, [5] = 146, [6] = 146, [7] = 146, [8] = 146, [9] = 146,
                 [10] = 146, [11] = 146, [12] = 146, [13] = 146, [723] = 146},
     text = '{"id": "pools-mod", "name": "Pools", "cards": [{"copy": 1, "id": "a"}], "decks": {"Simon Muran": ' ..
            '{"replace": true, "1": 1, "2": 1, "3": 1, "4": 1, "5": 1, "6": 1, "7": 1, "8": 1, "9": 1, "10": 1, ' ..
            '"11": 1, "12": 1, "13": 1, "pools-mod:a:1": 1}}}'},
}

local function fixed_cases()
    for at, case in ipairs(FIXED) do
        mod, text, log = -at, case.text, {}
        assert(mod_write(text))
        local file, p = parse(text), open()
        own, own_order, counted = own_cards(file)
        same_pool(p:pool(case.opponent, case.pool), game_pool(file, case.opponent, case.pool),
                  case.what .. ": the game's reading", "case " .. at)
        same_pool(p:pool(case.opponent, case.pool), case.expected, case.what .. ": plain numbers", "case " .. at)
    end
end

-- Every member of a parsed file named `text`, at any depth: how many, and the last one's value.
local function named_in(value, text, found)
    found = found or {times = 0}
    if type(value) ~= "table" or (value[1] ~= "object" and value[1] ~= "list") then return found end
    for _, each in ipairs(value[2]) do
        if value[1] == "object" then
            if each[1] == text then found.times, found.value = found.times + 1, each[2] end
            named_in(each[2], text, found)
        else
            named_in(each, text, found)
        end
    end
    return found
end

-- The "cards" entries of a file, the objects among them.
local function card_entries(file)
    local list, out = member(file, "cards"), {}
    for _, entry in ipairs(list and list[1] == "list" and list[2] or {}) do
        if entry[1] == "object" then out[#out + 1] = entry end
    end
    return out
end

local function entry_field(entry, name)
    local value = member(entry, name)
    return value and value[2]
end

-- A Save that must work, and the file as it is after it.
local function saved(p)
    log[#log + 1] = "Save"
    local ok, why = p:save(yfm.project.save)
    check(ok, "the Save is made", tostring(why))
    text = mod_read()
    return parse(text)
end

-- The editor's id of a card the game names: a disc card as it is, an own one by its text (own_order), nil when the
-- editor has no card of it (one of a "count" entry is only shown).
local function to_editor(p, card)
    if math.type(card) ~= "integer" or card <= yfm.cards.count then return card end
    local text = own_order[card]
    local item = text and p.added_rules and p.added_rules.by_text(p.added, text, p:mod_id())
    return item and item.id or nil
end

-- The editor's own id of a card, by its text.
local function editor_text(p, card)
    local item = p.added_rules and p.added_rules.by_id(p.added, card)
    return item and p.added_rules.text(item, p:mod_id()) or nil
end

-- The editor's pool in the game's ids: every own card by its text, so that a "count" entry before another own card
-- does not shift them (the editor gives no id to a locked one).
local function shown_pool(p, opponent, pool)
    local out = {}
    for card, weight in pairs(p:pool(opponent, pool)) do
        if card > yfm.cards.count then
            local text = editor_text(p, card)
            local id = text and own[text]
            if id then out[id] = weight end
        else
            out[card] = weight
        end
    end
    return out
end

-- Cases with cards made and renamed: each step is checked on the file just written (mod_read), the last also on
-- the mod opened again.
local function added_cases()
    -- (a) a mod without "cards": a new card, its weight, a rename, another weight, and a Save that changes nothing.
    mod, text, log = -#FIXED - 1, '{"id": "pools-mod", "name": "Pools"}', {}
    assert(mod_write(text))
    local file, p = parse(text), open()
    own, own_order, counted = own_cards(file)
    own_texts = own_cards_text(file)
    local item = p:new_card(1, "Ding")
    check(item ~= nil, "a new card is made", "added cards (a)")
    local key = "pools-mod:" .. item.key .. ":1"
    p:set_weight(1, "pow", item.id, 500)
    local after = saved(p)
    local found = named_in(after, key)
    check(found.times == 1 and found.value[1] == "number" and found.value[2] == 500,
          "the drops name the new card with its weight", key .. " (added cards (a))")
    local entries = card_entries(after)
    check(#entries == 1 and entry_field(entries[1], "name") == "Ding", "the cards list has the new card's entry",
          "added cards (a)")
    check(not p:unsaved(), "nothing is unsaved after the Save", "added cards (a)")
    p:set_added(item, "name", "Dong")
    after = saved(p)
    found = named_in(after, key)
    check(found.times == 1 and found.value[2] == 500, "a rename keeps the key and the pool's weight",
          key .. " (added cards (a))")
    entries = card_entries(after)
    check(#entries == 1 and entry_field(entries[1], "name") == "Dong", "the entry is renamed", "added cards (a)")
    p:set_weight(1, "pow", item.id, 300)
    after = saved(p)
    found = named_in(after, key)
    check(found.times == 1 and found.value[2] == 300, "the new weight is in the file once", key .. " (added cards (a))")
    local same = mod_read()
    after = saved(p)
    check(mod_read() == same, "a Save with nothing changed leaves the file as it was", "added cards (a)")
    -- (c) the card taken out of the pool, then removed: neither "cards" nor "drops" names it.
    p:take_out(1, "pow", item.id)
    local removed, why = p:remove_added(item)
    check(removed, "the card is removed once no pool has it", tostring(why) .. " (added cards (c))")
    after = saved(p)
    check(named_in(after, key).times == 0, "neither the drops nor the cards name it", key .. " (added cards (c))")
    for _, entry in ipairs(card_entries(after)) do
        check(entry_field(entry, "name") ~= "Dong", "no entry of the removed card stays", "added cards (c)")
    end
    local again = open()
    own, own_order, counted = own_cards(after)
    same_pool(shown_pool(again, 1, "pow"), game_pool(after, 1, "pow"), "opened again, the file is what the game deals",
              "added cards (c)")

    -- (b) an added card with no "id", named by its place, and a new "replace" entry written in the same Save.
    mod, text, log = -#FIXED - 2, '{"id": "pools-mod", "name": "Pools", "cards": [{"replace": 9}, {"copy": 5}], ' ..
        '"drops": {"Simon Muran": {"pow": {"pools-mod:entry-1:1": 400}}}}', {}
    assert(mod_write(text))
    file, p = parse(text), open()
    own, own_order, counted = own_cards(file)
    own_texts = own_cards_text(file)
    check(own["pools-mod:entry-1:1"] == 723, "the second entry is entry-1", "added cards (b)")
    p:set(2, "attack", 1234) -- a new "replace" entry of card 2
    p:set_weight(1, "pow", 723, 700)
    after = saved(p)
    own, own_order, counted = own_cards(after)
    local names, weight = false, nil
    local drops = member(after, "drops")
    for _, entry in ipairs(drops and drops[2] or {}) do
        for _, each in ipairs(entry[2][1] == "object" and entry[2][2] or {}) do
            if each[2][1] == "object" then
                for _, card in ipairs(each[2][2]) do
                    if card[1]:find("^pools%-mod:") then
                        check(own[card[1]] ~= nil, "the drops name a card the file has", card[1] .. " (added cards (b))")
                        names, weight = true, card[2][2]
                    end
                end
            end
        end
    end
    check(names and weight > 0, "the drops still name the mod's card, with its weight", "added cards (b)")
    check(game_pool(after, 1, "pow")[own["pools-mod:entry-1:1"] or -1] ~= nil or game_pool(after, 1, "pow")[723] ~= nil,
          "the game deals it", "added cards (b)")
end

-- Whether a pool the file has names a card of an own entry with a "count": the editor leaves it out of its sums (it
-- stays a text there), so what it shows is not compared with the game's reading.
local function names_counted(file, opponent, pool)
    local deck, duelists = pool == "deck", duelists_of(file)
    local table_ = member(file, deck and "decks" or "drops")
    local function read(body)
        if body[1] ~= "object" then return false end
        for _, each in ipairs(body[2]) do if counted[each[1]] then return true end end
        return false
    end
    for _, entry in ipairs(table_ and table_[2] or {}) do
        if (is_all(entry[1]) or opponent_named(entry[1], duelists) == opponent) and entry[2][1] == "object" then
            if deck then
                local flag = member(entry[2], "fixed")
                if read(entry[2]) and (not flag or flag[1] == "false" or (flag[1] == "number" and flag[2] == 0)) then return true end
            else
                for _, each in ipairs(entry[2][2]) do if pool_named(each[1]) == pool and read(each[2]) then return true end end
            end
        end
    end
    return false
end

-- The editor's id of a card the game names: a disc card as it is, an own one by its text (own_order), nil when the
-- editor has no card of it (one of a "count" entry is only shown).
local function to_editor(p, card)
    if math.type(card) ~= "integer" or card <= yfm.cards.count then return card end
    local text = own_order[card]
    local item = text and p.added_rules and p.added_rules.by_text(p.added, text, p:mod_id())
    return item and item.id or nil
end

-- The editor's own id of a card, by its text.
local function editor_text(p, card)
    local item = p.added_rules and p.added_rules.by_id(p.added, card)
    return item and p.added_rules.text(item, p:mod_id()) or nil
end

-- The editor's pool in the game's ids: every own card by its text, so that a "count" entry before another own card
-- does not shift them (the editor gives no id to a locked one).
local function shown_pool(p, opponent, pool)
    local out = {}
    for card, weight in pairs(p:pool(opponent, pool)) do
        if card > yfm.cards.count then
            local text = editor_text(p, card)
            local id = text and own[text]
            if id then out[id] = weight end
        else
            out[card] = weight
        end
    end
    return out
end

local function label(opponent) return yfm.pools.names[opponent] or opponent end

-- The opponents the editor lists of a file: the stock ones the files are about, and those it adds that have an id.
local function opponents_of(file, some)
    local out = {}
    for _, id in ipairs(some and OPPONENTS or {1, 2, 3, 4, 39}) do out[#out + 1] = id end
    for _, each in ipairs(duelists_of(file)) do if each.id and not each.replaces then out[#out + 1] = each.key end end
    return out
end

-- Whether the drops or the deck of an added duelist are under a name or number that another mod may take: only shown
-- then. Under a number what they deal is not known here.
local function unsure(file, opponent, pool)
    if type(opponent) ~= "string" then return false end
    local duelists, named, number = duelists_of(file), false, false
    local table_ = member(file, pool == "deck" and "decks" or "drops")
    for _, entry in ipairs(table_ and table_[2] or {}) do
        local whose = not is_all(entry[1]) and opponent_named(entry[1], duelists)
        if whose == "number" then number = true end
        if whose == opponent and entry[1] ~= opponent then named = true end
    end
    return named or number, number
end

local function every_pool(file, each)
    for _, opponent in ipairs(opponents_of(file)) do
        for _, pool in ipairs(POOLS) do
            local _, number = unsure(file, opponent, pool)
            if not number then each(opponent, pool, label(opponent) .. " " .. pool) end
        end
    end
end

-- The own entries of an opponent in a table of a file, {place, name, value}, and whether an "all" comes after the last.
local function own_entries(table_, opponent, duelists)
    local out, after = {}, false
    for at, entry in ipairs(table_ and table_[2] or {}) do
        if opponent_named(entry[1], duelists) == opponent and not is_all(entry[1]) then out[#out + 1], after = {at, entry[1], entry[2]}, false
        elseif is_all(entry[1]) then after = true end
    end
    return out, after
end

-- What Save may change of the file: the edited pools of the edited opponents, and nothing else. Whose an entry is, is
-- asked of the duelists the file has now.
local function check_file(before, after, edited)
    local rest, duelists = {{}, {}}, duelists_of(after)
    for i, file in ipairs({before, after}) do
        for _, each in ipairs(file[2]) do
            if each[1] ~= "drops" and each[1] ~= "decks" and each[1] ~= "duelists" then table.insert(rest[i], each[1] .. canon(each[2])) end
        end
    end
    check(table.concat(rest[1], "\n") == table.concat(rest[2], "\n"), "the rest of the file is as it was")
    for _, name in ipairs({"drops", "decks"}) do
        local tables = {member(before, name), member(after, name)}
        local lists = {{}, {}}
        for i = 1, 2 do
            for _, entry in ipairs(tables[i] and tables[i][2] or {}) do
                local opponent = not is_all(entry[1]) and opponent_named(entry[1], duelists)
                if not (opponent and edited[name][opponent]) then
                    table.insert(lists[i], string.format("%q ", entry[1]) .. canon(entry[2]))
                end
            end
        end
        check(table.concat(lists[1], "\n") == table.concat(lists[2], "\n"), "the entries not edited are as they were, in order")
        for opponent, which in pairs(edited[name]) do
            local old, moves = own_entries(tables[1], opponent, duelists)
            local new = own_entries(tables[2], opponent, duelists)
            check(#new <= math.max(#old, 1), "an opponent gets one entry at most", label(opponent))
            for _, entry in ipairs(type(opponent) == "string" and new or {}) do
                check(entry[2] == opponent, "an added duelist's edits are under its identity", entry[2])
            end
            if #old == 0 then
                for _, entry in ipairs(new) do check(entry[2] == label(opponent) or entry[2] == tostring(opponent), "a new entry has the stock name or number, or the identity") end
            end
            local kept, times = {{}, {}}, {}
            for i, list in ipairs({old, new}) do
                for _, entry in ipairs(list) do
                    if name == "decks" then
                        if i == 2 then times.deck = (times.deck or 0) + 1 end
                    else
                        for _, each in ipairs(entry[3][1] == "object" and entry[3][2] or {}) do
                            local pool = pool_named(each[1])
                            if i == 2 and pool and which[pool] then times[pool] = (times[pool] or 0) + 1 end
                            -- An entry that goes past an "all" has its other pools written anew.
                            if not (pool and (which[pool] or moves)) then
                                table.insert(kept[i], entry[2] .. "/" .. each[1] .. canon(each[2]))
                            end
                        end
                    end
                end
            end
            check(table.concat(kept[1], "\n") == table.concat(kept[2], "\n"), "an edited opponent's other members are as they were",
                  label(opponent))
            for pool, n in pairs(times) do check(n == 1, "an edited pool is in the file once", label(opponent) .. " " .. pool) end
        end
    end
end

-- The weight the file gives "New Card", a card the disc lacks, in a pool: the last one written, less what a "replace"
-- after it takes out; 0 for none.
-- `duelists` are those the names are asked of.
local function unknown_card(file, opponent, pool, duelists)
    local weight, table_ = 0, member(file, pool == "deck" and "decks" or "drops")
    local function read(body)
        if body[1] ~= "object" then return end
        if is_true(member(body, "replace")) then weight = 0 end
        for _, each in ipairs(body[2]) do
            if each[1] == "New Card" and each[2][1] == "number" then weight = each[2][2] end
        end
    end
    for _, entry in ipairs(table_ and table_[2] or {}) do
        if (is_all(entry[1]) or opponent_named(entry[1], duelists) == opponent) and entry[2][1] == "object" then
            local flag = member(entry[2], "fixed")
            if pool ~= "deck" then
                for _, each in ipairs(entry[2][2]) do if pool_named(each[1]) == pool then read(each[2]) end end
            elseif not flag or flag[1] == "false" or (flag[1] == "number" and flag[2] == 0) then
                read(entry[2])
            end
        end
    end
    return weight
end

-- A change of the mod's duelists, as the Duelists tab makes it, and the file as it would be with it (nothing is
-- written): nil when the editor says no, which it must not do for nothing.
local function change_duelists(p, file, unsaved)
    local duelists, rows = duelists_of(file), {}
    for _, each in ipairs(duelists) do if each.id then rows[#rows + 1] = each end end
    local changed = {"object", {}}
    for i, each in ipairs(file[2]) do changed[2][i] = each end
    local list, at = {"list", {}}, #changed[2] + 1
    for i, each in ipairs(changed[2]) do if each[1] == "duelists" then list, at = {"list", {table.unpack(each[2][2])}}, i end end
    local what, good, why = random(3), nil, nil
    if what == 1 or #rows == 0 then
        local base, id, name = pick(OPPONENTS), pick(IDS), chance(60) and pick(NAMES) or nil
        log[#log + 1] = string.format("a duelist added: %s, a copy of %s, %s", id, yfm.pools.names[base], tostring(name))
        good, why = p:add_duelist(base, id, name)
        local entry = {{"id", {"text", id}}, {"copy", {"text", yfm.pools.names[base]}}}
        if name then entry[3] = {"name", {"text", name}} end
        table.insert(list[2], {"object", entry})
    else
        local row = pick(rows)
        if what == 2 then
            local name = chance(80) and pick(NAMES) or nil
            log[#log + 1] = string.format("%s renamed: %s", row.key, tostring(name))
            good, why = p:set_duelist_name(row.id, name)
            local entry = {"object", {}}
            for _, each in ipairs(list[2][row.at][2]) do if each[1] ~= "name" then table.insert(entry[2], each) end end
            if name then table.insert(entry[2], {"name", {"text", name}}) end
            list[2][row.at] = entry
        else
            log[#log + 1] = row.key .. " removed"
            good, why = p:remove_duelist(row.id)
            table.remove(list[2], row.at)
        end
    end
    if not good then
        log[#log] = log[#log] .. " -- refused: " .. tostring(why)
        if why then check(unsaved, "a change of the duelists is refused for an edit not saved only", why) end
        return nil
    end
    changed[2][at] = {"duelists", list}
    return changed
end

local function run()
    local hand = HAND[(mod - SEED) // HAND_TIMES + 1]
    text, log = hand or file_text(), {}
    assert(mod_write(text))
    local file, p = parse(text), open()
    own, own_order, counted = own_cards(file)
    own_texts = own_cards_text(file)
    for round = 1, 3 do
        every_pool(file, function(opponent, pool, where)
            if names_counted(file, opponent, pool) then
                skipped = skipped + 1 -- the editor's sums leave a counted card out: not compared
                return
            end
            same_pool(shown_pool(p, opponent, pool), (game_pool(file, opponent, pool)),
                      round == 1 and "a file opened shows what the game deals" or "the next edits start from what the game deals", where)
        end)
        check(not p:unsaved(), "nothing is unsaved before an edit")
        -- The edits: the weights set on a pool since it was opened or reset hold together, over what it was.
        local was, shown, others = file, {}, false
        local function changes(edit) return not edit.locked and not edit.over and not Pools.same(edit.want, (game_pool(file, edit.opponent, edit.pool))) end
        for _ = 1, random(6) do
            if chance(25) then
                local unsaved = false
                for _, edit in pairs(shown) do unsaved = unsaved or changes(edit) end
                local changed = change_duelists(p, file, unsaved)
                if changed then
                    others = true
                    -- What the screen set without an effect may be forgotten: those pools are left alone from now on.
                    local there = {}
                    for _, opponent in ipairs(opponents_of(changed)) do there[opponent] = true end
                    for key, edit in pairs(shown) do
                        if not there[edit.opponent] then shown[key] = nil
                        elseif not changes(edit) then edit.over = true end
                    end
                    file = changed
                end
            end
            local opponent, pool = pick(opponents_of(file, true)), pick(POOLS)
            local key, where = opponent .. pool, label(opponent) .. " " .. pool
            local now, fixed = game_pool(file, opponent, pool)
            local base = game_pool(file, opponent, pool, true)
            local locked, number = unsure(file, opponent, pool)
            check((p:pool_lock(opponent, pool) ~= nil) == locked, "a pool under a name that is not sure is only shown", where)
            if names_counted(file, opponent, pool) then goto next end -- neither compared nor edited, nor shown: an edit would not be done
            shown[key] = shown[key] or {from = now, set = {}, opponent = opponent, pool = pool,
                                        base = base, own = own_alone(file, opponent, pool)}
            local edit = shown[key]
            if edit.over then goto next end
            if chance(20) then
                log[#log + 1] = where .. ": as on the disc"
                p:reset_pool(opponent, pool)
                edit.from, edit.set, edit.own = yfm.pools.disc(base_of(opponent, duelists_of(file)), pool), {}, nil
                if not Pools.same(base, edit.from) then -- it has to be written, and the game scales what it reads
                    local chosen = {}
                    for card in pairs(edit.from) do chosen[card] = true end
                    scale(edit.from, chosen, 2048)
                end
            else
                local card
                for _ = 1, 20 do -- one the editor has too: a counted card has no id there
                    card = card_named(card_text(base_of(opponent, duelists_of(file)), pool))
                    if card and to_editor(p, card) then break end
                    card = nil
                end
                if chance(30) and next(p:pool(opponent, pool)) then
                    local first = p:cards_of(p:pool(opponent, pool))[1]
                    if first then card = first <= yfm.cards.count and first or own[editor_text(p, first) or ""] or card end
                end
                if card then
                    local weight = pick({0, random(60), random(400), random(400), random(2047), 2048, 5000})
                    log[#log + 1] = where .. ": card " .. card .. " = " .. weight
                    local target = to_editor(p, card)
                    if weight == 0 then p:take_out(opponent, pool, target) else p:set_weight(opponent, pool, target, weight) end
                    edit.set[card] = weight
                end
            end
            do
                local want = edit.from
                edit.both = edit.own and next(edit.set) and joined(edit.base, edit.own, edit.set)
                if edit.both then want = applied(edit.base, edit.both, false, pool == "deck") or edit.from
                elseif next(edit.set) then want = applied(edit.from, edit.set, false, pool == "deck") or edit.from end
                if fixed or locked then want = now end -- only shown
                edit.want, edit.locked = want, locked
                if not number then same_pool(shown_pool(p, opponent, pool), want, "an edit does what the game would", where) end
            end
            ::next::
        end
        local edited, differs = {drops = {}, decks = {}}, others
        for key, edit in pairs(shown) do
            -- A rename, an addition or a removal may give a pool a counted own card: it is then not the file's edit.
            if changes(edit) and not names_counted(file, edit.opponent, edit.pool) then
                differs = true
                local table_ = edited[edit.pool == "deck" and "decks" or "drops"]
                table_[edit.opponent] = table_[edit.opponent] or {}
                table_[edit.opponent][edit.pool] = true
            end
        end
        -- A duelist added and taken out again leaves nothing to save: only the pools are sure then.
        if differs and not others or not differs then
            check(p:unsaved() == differs, "unsaved when a pool is not the file's, and only then")
        end
        local before = {}
        every_pool(file, function(opponent, pool)
            if not names_counted(file, opponent, pool) then before[opponent .. pool] = shown_pool(p, opponent, pool) end
        end)
        for key, edit in pairs(shown) do
            edit.written = changes(edit)
            if edit.written and before[key] then same_pool(before[key], edit.want, "an edit is still there at the Save", key) end
        end
        log[#log + 1] = "Save"
        local ok, why = p:save(yfm.project.save)
        check(ok, "the Save is made", tostring(why))
        local wanted = member(file, "duelists")
        file = parse(mod_read())
        if others then -- the duelists are the Duelists tab's: pc_editor_project has its own check of them
            local list = {}
            for i, each in ipairs({wanted, member(file, "duelists")}) do
                list[i] = {}
                for _, row in ipairs(duelists_of({"object", {{"duelists", each}}})) do
                    table.insert(list[i], row.key .. " " .. row.base .. " " .. row.full .. tostring(row.replaces) .. row.place)
                end
                list[i] = table.concat(list[i], "\n")
            end
            check(list[1] == (list[2] or ""), "the duelists are written as they were changed")
        end
        local again = open()
        every_pool(file, function(opponent, pool, where)
            local want = before[opponent .. pool]
            if not want then return end -- a counted own card in it: not compared
            same_pool((game_pool(file, opponent, pool)), want, "the game deals from the saved file what was shown", where)
            same_pool(shown_pool(p, opponent, pool), want, "the Save changes nothing shown", where)
            same_pool(shown_pool(again, opponent, pool), want, "the saved file opened again shows the same", where)
            check(p:fixed_why(opponent) == again:fixed_why(opponent) and p:deck_read_only(opponent) == again:deck_read_only(opponent),
                  "what is said of a fixed deck is the same", where)
            check(p:opponent_name(opponent) == again:opponent_name(opponent), "an opponent has the same name", where)
        end)
        for key, edit in pairs(shown) do -- what is written names the author's cards and no other
            local saved = edit.written and edit.both and own_alone(file, edit.opponent, edit.pool)
            -- An edit that lists no card is none to the game (tables.c read_pool): when the pool wanted is the
            -- others' alone, scaled, the editor writes the lowest card with the weight it has (pools.lua edit_for).
            local scaled = Pools.same(edit.want, Pools.scaled(edit.base) or {})
            local written = 0
            for card in pairs(saved or {}) do written = written + 1 end
            local lowest = nil
            for card in pairs(edit.want or {}) do if not lowest or card < lowest then lowest = card end end
            local allowed = scaled and written == 1 and saved[lowest] ~= nil and saved[lowest] == edit.want[lowest]
            for card in pairs(saved or {}) do
                check(edit.both[card] ~= nil or (allowed and card == lowest),
                      "a card nobody edited is not written", key .. " card " .. card)
            end
            if allowed then -- and no card edited is still in the pool
                for card in pairs(edit.both) do
                    check(edit.want[card] == nil, "a card edited is not still in the pool", key .. " card " .. card)
                end
            end
        end
        check(not p:unsaved() and not again:unsaved(), "nothing is unsaved after a Save")
        check_file(was, file, edited)
        local duelists = duelists_of(file)
        every_pool(file, function(opponent, pool, where)
            local had, has = unknown_card(was, opponent, pool, duelists), unknown_card(file, opponent, pool, duelists)
            check(has == had, "a card the disc lacks has the weight it had", where .. ": " .. had .. ", now " .. has)
        end)
        if chance(50) then p = again; log[#log + 1] = "opened again" end
    end
end

-- --- round trips of a "cards" list through the real writer -------------------
--
-- A random "cards" list (copies with and without an "id", replaces with fields, notes-only replaces, a
-- variant and a count, in a random order), opened, a few random actions on it, saved through
-- yfm.project.save (editor_data.c's project_save, ModProject_Merge) and opened again: every own card
-- of the session must be what the saved file gives -- the fields a copy takes from its base, its type
-- and its effect -- matched by its key. A copy of a key that is there twice is not compared (the
-- editor's and the file's pairing of them is not one thing). check prints the seed as "mod <seed>",
-- the list before, the actions and the file now.

local TRIPS = 200

local function shuffled(list)
    for i = #list, 2, -1 do
        local j = random(i)
        list[i], list[j] = list[j], list[i]
    end
    return list
end

local BASES = {1, 2, 4, 5}

local function field_text(name)
    if name == "type" then return tostring(pick({0, 3, 9, 20})) end
    if name == "effect" then return tostring(random(5)) end
    return tostring(random(4000))
end

-- A "cards" list as text: one copy named "base" first (there is always one own card), then 2 to 6
-- entries of every kind, in a random order. An unnamed copy is a key of its place ("entry-N"), so one
-- after it is written may take the place another had: those keys are the ones not compared.
local function cards_list_text()
    local out = {string.format('{"copy": %d, "id": "base"}', pick(BASES))}
    for i = 2, 2 + random(5) do
        local base, kind = pick(BASES), random(10)
        if kind <= 2 then out[i] = string.format('{"copy": %d, "id": "k%d"}', base, i)
        elseif kind == 3 then out[i] = string.format('{"copy": %d}', base)
        elseif kind == 4 then out[i] = string.format('{"copy": %d, "id": "v%d", "variant_permille": 500}', base, i)
        elseif kind == 5 then out[i] = string.format('{"copy": %d, "id": "c%d", "count": 2}', base, i)
        elseif kind == 6 then out[i] = string.format('{"replace": %d, "notes": "note %d"}', base, i)
        else
            local fields = {}
            for _, name in ipairs({"attack", "defense", "level", "type", "effect", "trap_threshold"}) do
                if chance(35) then fields[#fields + 1] = string.format('"%s": %s', name, field_text(name)) end
            end
            if #fields == 0 then fields[1] = '"attack": ' .. random(4000) end
            out[i] = string.format('{"replace": %d, %s}', base, table.concat(fields, ", "))
        end
    end
    return "[" .. table.concat(shuffled(out), ", ") .. "]"
end

-- An action of the screen, done and said: a field of a base set, a base reset, a field of an own
-- card set, or a new own card.
local function act(p)
    local what = random(7)
    -- Own-card edits a modder makes on purpose: a copied field set to the base's value now, or to the value the
    -- copy shows (each the same number by another way, which the kept value must not confuse), and As its base.
    if what >= 5 then
        local item = pick(p:added_cards())
        if not item then return "nothing" end
        if what == 7 then
            for _, name in ipairs(p.added_rules.FIELDS) do
                if name ~= "name" then p:set_added(item, name, nil) end
            end
            return string.format("as_its_base(%q)", item.key)
        end
        local field = pick({"attack", "defense", "level"})
        local value = what == 5 and item.base and p:card(item.base) and p:card(item.base)[field]
                      or p:added_card(item)[field]
        if value == nil then return "nothing" end
        p:set_added(item, field, value)
        return string.format("set_added(%q, %q, %s) -- %s", item.key, field, tostring(value),
                             what == 5 and "the base's now" or "as shown")
    end
    if what == 1 then
        local base, field, value = pick(BASES), pick({"attack", "defense", "level"}), random(4000)
        p:set(base, field, value)
        return string.format("set(%d, %q, %d)", base, field, value)
    elseif what == 2 then
        local base = pick(BASES)
        p:reset(base)
        return string.format("reset(%d)", base)
    elseif what == 3 then
        local item = pick(p:added_cards())
        -- One star alone too: the other is then written from the card as shown (the kept value).
        local field = pick({"attack", "defense", "level", "star1", "star2"})
        local value = (field == "star1" or field == "star2") and random(10) or random(4000)
        p:set_added(item, field, value)
        return string.format("set_added(%q, %q, %d)", item.key, field, value)
    end
    local made = p:new_card(pick(BASES), "Fresh " .. random(1000))
    return "new_card(" .. tostring(made and made.key) .. ")"
end

-- A value as text: a table's members by name, sorted, however deep (a list by its places).
local function value_text(value)
    if type(value) ~= "table" then return type(value):sub(1, 1) .. ":" .. tostring(value) end
    local keys, out = {}, {}
    for key in pairs(value) do keys[#keys + 1] = key end
    table.sort(keys, function(a, b) return tostring(a) < tostring(b) end)
    for _, key in ipairs(keys) do out[#out + 1] = tostring(key) .. "=" .. value_text(value[key]) end
    return "{" .. table.concat(out, ",") .. "}"
end

-- What a copy is, as the screens read it: the fields it takes from its base, its type and its effect
-- (by its own id, none for a locked card).
local function copy_text(p, item)
    local card, out = p:added_card(item) or {}, {}
    for _, key in ipairs(Project.COPIED_FROM_BASE) do out[#out + 1] = key .. "=" .. value_text(card[key]) end
    out[#out + 1] = "type_of=" .. (item.id and tostring(p:type_of(item.id)) or "no id")
    out[#out + 1] = "effect_of=" .. (item.id and tostring(p:effect_of(item.id)) or "no id")
    return table.concat(out, " ")
end

-- The own cards by key, and the keys there twice.
local function by_key(list)
    local one, many = {}, {}
    for _, item in ipairs(list) do
        if one[item.key] == nil then one[item.key] = item else many[item.key] = true end
    end
    return one, many
end

local function copies_round_trip()
    local compared, twice = 0, 0
    for seed = 1, TRIPS do
        mod = seed -- check prints it
        state = seed * 104729 + 1
        text, log = string.format('{"id": "pools-mod", "name": "Pools", "cards": %s}', cards_list_text()), {}
        assert(mod_write(text))
        local p = open()
        -- Three rounds in the same session: the later Saves run the writer's moves and its stamped keys
        -- against the session's own, and each round is compared with the file opened again.
        for round = 1, 3 do
        log[#log + 1] = "-- round " .. round
        for _ = 1, random(3) do log[#log + 1] = act(p) end
        local ok, why = p:save(yfm.project.save)
        check(ok, "the round trip's Save is made", tostring(why))
        local again = open()
        local mine, mine_twice = by_key(p:added_cards())
        local theirs, theirs_twice = by_key(again:added_cards())
        for key, item in pairs(mine) do
            if mine_twice[key] or theirs_twice[key] then
                twice = twice + 1
            else
                local other = theirs[key]
                check(other ~= nil, "an own card of the session is in the saved file", tostring(key))
                if other then
                    local was, is = copy_text(p, item), copy_text(again, other)
                    check(was == is, "an own card is what the saved file opened again gives",
                          tostring(key) .. "\n  session: " .. was .. "\n  opened:  " .. is)
                    compared = compared + 1
                end
            end
        end
        end
    end
    return compared, twice
end

fixed_cases()
added_cases()
local trip_cards, trip_twice = copies_round_trip()
for at = 1, MODS do
    mod = SEED + at - 1
    state = mod * 7919 + 1
    run()
end
for _, what in ipairs(order) do print(string.format("editor pools save: %6d checked: %s", counts[what], what)) end
print(string.format("editor pools save: %6d pools not compared (a counted own card in them)", skipped))
print(string.format("editor pools save: %6d own cards compared after a Save, %d not (a key twice), %d round trips",
                     trip_cards, trip_twice, TRIPS))
print(string.format("editor pools save: %d mods, 3 saves each: the screen, the file and the game agree", MODS))
