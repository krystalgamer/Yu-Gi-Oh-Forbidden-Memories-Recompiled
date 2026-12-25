-- What a new game begins with: the mod's written decks ("starter", one or a list) and its pools to draw from
-- ("starter_pools"), as src/pc/cards/starter.c reads them. `kind` is "deck" or "pool". Each change gives the member of mod.json
-- a new value, the rest of it as the file has it: the cards the disc lacks (another mod's, by identity) and what is no card.
local Starters = {SIZE = 40, MOST = {deck = 40, pool = 65535}, NUMBER = {deck = "weight", pool = "draws"}, NUMBER_MAX = {deck = 32767, pool = 40}}
local MEMBER = {deck = "starter", pool = "starter_pools"}
local CONTROL = {name = true, weight = true}

local function is_object(value)
    local meta = type(value) == "table" and getmetatable(value)
    return type(value) == "table" and not (type(meta) == "table" and meta.__list)
end
local function listed(items) return setmetatable(items, {__list = true}) end

-- An object with a member set, or taken out (nil): a new one, its order kept.
local function with(t, name, value)
    local meta, out, order = getmetatable(t) or {}, {}, {}
    for _, each in ipairs(meta.__order or {}) do order[#order + 1] = each end
    for key, each in pairs(t) do out[key] = each end
    if out[name] == nil then order[#order + 1] = name end
    out[name] = value
    return setmetatable(out, {__order = order, __null = meta.__null, __again = meta.__again})
end

-- The entries of a kind, those that are no object too (the game leaves them out): the file's own, not to be changed.
function Starters.list(project, kind)
    local value = project:member(MEMBER[kind])
    if type(value) ~= "table" then return {} end
    if is_object(value) then return kind == "deck" and {value} or {} end
    return value
end

-- A lone deck the file has as an object stays one.
local function put(project, kind, items)
    local alone = kind == "deck" and #items == 1 and is_object(project:member("starter"))
    project:set_member(MEMBER[kind], #items > 0 and (alone and items[1] or listed(items)) or nil)
end
local function put_entry(project, kind, at, entry)
    local items = {table.unpack(Starters.list(project, kind))}
    items[at] = entry
    put(project, kind, items)
end

local function cards_in(kind, entry)
    if not is_object(entry) then return nil end
    if kind == "deck" then return entry end
    return is_object(entry.cards) and entry.cards or nil
end

-- The cards of an entry, in the file's order, one that is named twice once: {{id = the disc's number, nil for a card only
-- another mod knows, name =, count = its copies or its weight}, ...}, and what they add up to.
function Starters.cards(project, kind, entry)
    local out, at, total = {}, {}, 0
    for _, member in ipairs(project:members_in_order(cards_in(kind, entry))) do
        local name, count = member[1], member[2]
        if not (kind == "deck" and CONTROL[name]) and math.type(count) == "integer" and count > 0 and count <= Starters.MOST[kind] then
            local id = project:member_card(name)
            local row = id and at[id]
            if row then row.count = row.count + count
            elseif id or name:find(":", 1, true) then
                row = {id = id, name = id and project:card_name(id) or name, count = count}
                out[#out + 1] = row
                if id then at[id] = row end
            end
            if row then total = total + count end
        end
    end
    return out, total
end

-- Why the game would not deal an entry, or nil; and what it deals as written though the player could not build it.
function Starters.problem(project, kind, entry)
    if not is_object(entry) then return "It is no deck the game can read" end
    local cards, total = Starters.cards(project, kind, entry)
    local number = entry[Starters.NUMBER[kind]]
    if number ~= nil and (math.type(number) ~= "integer" or number < 0 or number > Starters.NUMBER_MAX[kind]) or kind == "pool" and number == nil then
        return kind == "deck" and "Its weight is 0 to 32767" or "It draws 0 to 40 cards"
    end
    if kind == "pool" then return number > 0 and #cards == 0 and "It draws cards and has none" or nil end
    if total ~= Starters.SIZE then return string.format("%d of %d cards: the game leaves it out", total, Starters.SIZE) end
end
function Starters.warning(project, kind, entry)
    if kind ~= "deck" then return nil end
    for _, card in ipairs((Starters.cards(project, kind, entry))) do
        if card.count > 3 then return card.name .. ": Build Deck takes no more than 3 back" end
    end
end

-- The cards the pools draw, all together: the game deals from them only when they make a deck.
function Starters.drawn(project)
    local total = 0
    for _, entry in ipairs(Starters.list(project, "pool")) do
        if not Starters.problem(project, "pool", entry) then total = total + entry.draws end
    end
    return total
end

function Starters.name(kind, entry, at)
    local name = is_object(entry) and entry.name
    return type(name) == "string" and name ~= "" and name or (kind == "deck" and "Deck " or "Pool ") .. at
end
function Starters.number(kind, entry)
    local number = is_object(entry) and entry[Starters.NUMBER[kind]]
    return math.type(number) == "integer" and number or kind == "deck" and 1 or 0
end

function Starters.set(project, kind, at, key, value)
    local entry = Starters.list(project, kind)[at]
    if is_object(entry) then put_entry(project, kind, at, with(entry, key, value)) end
end

-- A card's copies, or its weight; 0 takes it out.
function Starters.set_card(project, kind, at, id, count)
    local entry = Starters.list(project, kind)[at]
    if not is_object(entry) then return end
    local cards, names = cards_in(kind, entry) or setmetatable({}, {__order = {}}), {}
    for _, member in ipairs(project:members_in_order(cards)) do
        if not (kind == "deck" and CONTROL[member[1]]) and project:member_card(member[1]) == id then names[#names + 1] = member[1] end
    end
    -- The text the file writes for it: an own card by its identity (the disc's table has it not), a disc card by its name.
    local own = math.type(id) == "integer" and id > project.game.count
    local text
    if own then text = project:own_text(id) else text = project:disc(id).name end
    local keep = names[1]
    if not keep and not CONTROL[text] then
        if own then keep = text
        elseif project:number_of(text) == id then keep = text end
    end
    keep = keep or tostring(id)
    for _, name in ipairs(names) do if name ~= keep then cards = with(cards, name, nil) end end
    cards = with(cards, keep, count > 0 and math.min(count, Starters.MOST[kind]) or nil)
    put_entry(project, kind, at, kind == "deck" and cards or with(entry, "cards", cards))
end

-- A new entry at the end, a copy of another or an empty one; its place.
function Starters.add(project, kind, from)
    local items = {table.unpack(Starters.list(project, kind))}
    local name = from and Starters.name(kind, items[from], from) .. " copy" or (kind == "deck" and "Deck " or "Pool ") .. #items + 1
    local entry = from and is_object(items[from]) and items[from] or
        setmetatable(kind == "deck" and {} or {draws = 0, cards = {}}, {__order = {"name", "draws", "cards"}})
    items[#items + 1] = with(entry, "name", name)
    put(project, kind, items)
    return #items
end
function Starters.remove(project, kind, at)
    local items = {table.unpack(Starters.list(project, kind))}
    table.remove(items, at)
    put(project, kind, items)
end

return Starters
