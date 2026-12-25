-- The card packs of the mod open ("packs"), as src/pc/cards/packs.c reads them: what each says of itself, and its cards, in one
-- pool ("cards") or by rarity ("tiers"). A change gives the member of mod.json a new value, the rest of a pack (its slots,
-- unlock, sounds...) as the file has it.
local Packs = {MOST = 255, TIERS = 16, WEIGHT = 1000000}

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
local function whole(value, low, high) return math.type(value) == "integer" and value >= low and value <= high and value or nil end

-- What a pack says of itself: `game` is what the game takes when it says nothing, nil for no such thing.
local YES = {{true, "Yes"}, {false, "No"}}
Packs.FIELDS = {
    {key = "name", title = "Name", kind = "text", max = 40},
    {key = "description", title = "Description", kind = "text", max = 120},
    {key = "price", title = "Price in starchips", kind = "number", low = 0, high = 999999, game = 100},
    {key = "count", title = "Cards a pack", kind = "number", low = 1, high = 40, game = 5},
    {key = "image", title = "Picture", kind = "picture", none = "A card's art"},
    {key = "image_style", title = "Its picture is shown", kind = "choice", game = "card", needs = "image",
     choices = {{"card", "In a card's frame"}, {"full", "Whole"}}},
    {key = "stock", title = "Times one save may buy it", kind = "number", low = 1, high = 999999, none = "No limit"},
    {key = "password", title = "Password that sells it", kind = "password", none = "None"},
    {key = "listed", title = "In the shop's list", kind = "choice", choices = YES},
    {key = "once", title = "By password only once", kind = "choice", choices = YES, game = false},
    {key = "duplicates", title = "The same card twice in a pack", kind = "choice", game = "allow",
     choices = {{"allow", "Allowed"}, {"unique_in_pack", "Never"}}},
    {key = "max_copies", title = "Not a card the player has this many of", kind = "number", low = 1, high = 250, none = "No limit"},
    {key = "locked", title = "While it is locked", kind = "choice", game = "hidden", choices = {{"hidden", "Not in the list"}, {"shown", "Face down"}}},
    {key = "reveal", title = "Its cards turn over", kind = "choice", game = "flip", choices = {{"flip", "One at a time"}, {"quick", "By themselves"}, {"list", "All at once"}}},
}

function Packs.list(project)
    local value = project:member("packs")
    return type(value) == "table" and not is_object(value) and value or {}
end
local function put(project, items) project:set_member("packs", #items > 0 and listed(items) or nil) end
local function put_entry(project, at, entry)
    local items = {table.unpack(Packs.list(project))}
    items[at] = entry
    put(project, items)
end

-- The id a pack has with no "id" (packs.c slug): its name's letters and digits, lower case, a hyphen for what is between.
local function slug(name)
    local out = name:lower():gsub("[^a-z0-9]+", "-"):gsub("^%-", ""):gsub("%-$", "")
    out = out:sub(1, 63)
    return out ~= "" and out or "pack"
end
local function valid_key(text) return type(text) == "string" and #text >= 1 and #text <= 63 and not text:find("[^%w_%-]") end
function Packs.id(entry)
    if entry.id ~= nil then return entry.id end
    return slug(type(entry.name) == "string" and entry.name or "pack")
end
function Packs.name(entry, at)
    return is_object(entry) and (type(entry.name) == "string" and entry.name ~= "" and entry.name or tostring(Packs.id(entry))) or "Pack " .. at
end

function Packs.get(entry, field)
    local value = entry[field.key]
    if field.key == "price" and is_object(entry.cost) and entry.cost.starchips ~= nil then value = entry.cost.starchips end
    if field.key == "listed" and value == nil then return entry.password == nil, false end
    if field.key == "count" and value == nil and type(entry.slots) == "table" then return #entry.slots, false end
    if value == nil then return field.game, false end
    return value, true
end

-- A value put in a pack, nil to take it out. Its name is not its identity: the save counts what it bought by the id, so one
-- that goes by its name is written down before the name changes.
function Packs.set(project, at, key, value)
    local entry = Packs.list(project)[at]
    if not is_object(entry) then return end
    if key == "name" and entry.id == nil and Packs.id(entry) ~= slug(value or "pack") then
        entry = with(entry, "id", Packs.id(entry))
    end
    if key == "price" and is_object(entry.cost) and entry.cost.starchips ~= nil then
        entry = with(entry, "cost", with(entry.cost, "starchips", value or 100))
    elseif key == "image" and value == nil then entry = with(with(entry, "image", nil), "image_style", nil)
    else entry = with(entry, key, value) end
    put_entry(project, at, entry)
end

-- The place of a pack by its id, or nil: `was` when it is still that one's, as a file written by hand may have an id twice.
function Packs.at(project, id, was)
    local list = Packs.list(project)
    if is_object(list[was]) and Packs.id(list[was]) == id then return was end
    for i, entry in ipairs(list) do if is_object(entry) and Packs.id(entry) == id then return i end end
end
-- The files the packs name as their pictures, {[path] = true}.
function Packs.images(project)
    local out = {}
    for _, entry in ipairs(Packs.list(project)) do
        if is_object(entry) and type(entry.image) == "string" then out[entry.image] = true end
    end
    return out
end

-- The pools of a pack, commonest first: {{name =, only = it is the pack's "cards", odds =, cards =, label =}, ...}.
function Packs.tiers(project, entry)
    if not is_object(entry) then return {} end
    if entry.cards ~= nil then return {{name = "cards", only = true, odds = 1, cards = entry.cards}} end
    local out = {}
    for _, member in ipairs(is_object(entry.tiers) and project:members_in_order(entry.tiers) or {}) do
        local tier = is_object(member[2]) and member[2] or {}
        out[#out + 1] = {name = member[1], odds = whole(tier.odds, 0, Packs.WEIGHT) or 1, cards = tier.cards, label = tier.label}
    end
    return out
end

-- The cards of a pool, a list of them or their weights: {{id = the disc's number or nil, name =, weight =}, ...}, one named
-- twice once, and the weights together.
function Packs.cards(project, pool)
    local out, at, total = {}, {}, 0
    local function add(name, weight)
        local id = project:member_card(name)
        if not id and not (type(name) == "string" and name:find(":", 1, true)) or not whole(weight, 1, Packs.WEIGHT) then return end
        local key = id or name
        if at[key] then at[key].weight = at[key].weight + weight
        else
            at[key] = {id = id, name = id and project:card_name(id) or name, weight = weight}
            out[#out + 1] = at[key]
        end
        total = total + weight
    end
    if is_object(pool) then for _, member in ipairs(project:members_in_order(pool)) do add(member[1], member[2]) end
    elseif type(pool) == "table" then for _, name in ipairs(pool) do add(name, 1) end end
    return out, total
end

-- What is wrong with a pool, for which the game leaves the whole pack out.
local function pool_problem(project, pool)
    if type(pool) ~= "table" then return "Its cards are a list, or cards and their weights" end
    if not is_object(pool) then return nil end
    for _, member in ipairs(project:members_in_order(pool)) do
        if not whole(member[2], 0, Packs.WEIGHT) then return "A card's weight is 0 to " .. Packs.WEIGHT end
    end
    if select(2, Packs.cards(project, pool)) > Packs.WEIGHT then return "Its weights add up to more than " .. Packs.WEIGHT end
end

-- A slot: a tier's name, {"tiers": {tier: weight}}, {"cards": pool} or {"card": X} (packs.c read_slot).
local function slot_problem(project, entry, slot)
    local tiers = {}
    for _, tier in ipairs(Packs.tiers(project, entry)) do tiers[tier.name] = true end
    if type(slot) == "string" then return not tiers[slot] and "A slot names no tier of it" or nil end
    if not is_object(slot) then return "A slot is a tier's name, or an object" end
    if slot.cards ~= nil then return pool_problem(project, slot.cards) end
    for _, member in ipairs(is_object(slot.tiers) and project:members_in_order(slot.tiers) or {}) do
        if not tiers[member[1]] then return "A slot names no tier of it" end
    end
    if slot.card ~= nil or is_object(slot.tiers) then return nil end
    return "A slot is a tier's name, or an object"
end

local function problem_of(project, entry)
    if entry.cards ~= nil and entry.tiers ~= nil then return "It has both cards and tiers" end
    for _, field in ipairs(Packs.FIELDS) do
        if field.kind == "number" and field.key ~= "stock" then
            local value, own = Packs.get(entry, field)
            if (own or value ~= nil) and not whole(value, field.low, field.high) or field.key == "price" and entry.price ~= nil and
               not whole(entry.price, field.low, field.high) then return field.title .. ": " .. field.low .. " to " .. field.high end
        end
    end
    if entry.cards == nil and not is_object(entry.tiers) then return "It has no cards" end
    local any, odds, different = false, 0, {}
    for at, member in ipairs(entry.cards == nil and project:members_in_order(entry.tiers) or {}) do
        local name, tier = member[1], member[2]
        if not valid_key(name) then return "A tier's name is letters, digits, _ or -" end
        if at > Packs.TIERS then return "It has more than " .. Packs.TIERS .. " tiers" end
        if not is_object(tier) then return "The tier " .. name .. " is no object" end
        for key, high in pairs({odds = Packs.WEIGHT, color = 15, sound = 65535}) do
            if tier[key] ~= nil and not whole(tier[key], 0, high) then return name .. ": " .. key .. " is 0 to " .. high end
        end
        local wrong = tier.cards ~= nil and pool_problem(project, tier.cards)
        if wrong then return name .. ": " .. wrong end
    end
    if entry.cards ~= nil then
        local wrong = pool_problem(project, entry.cards)
        if wrong then return wrong end
    end
    for _, tier in ipairs(Packs.tiers(project, entry)) do
        for _, card in ipairs((Packs.cards(project, tier.cards))) do any, different[card.id or card.name] = true, true end
        odds = odds + tier.odds
    end
    if not any and entry.slots == nil then return "It has no cards" end
    if odds > Packs.WEIGHT then return "The odds of its tiers add up to more than " .. Packs.WEIGHT end
    local count = Packs.get(entry, Packs.FIELDS[4])
    if entry.slots == nil and odds == 0 then return "All its tiers have odds of 0" end
    if entry.slots ~= nil and (type(entry.slots) ~= "table" or is_object(entry.slots) or #entry.slots ~= count) then return "Its slots are " .. count .. ", one a card" end
    local deals = entry.slots == nil
    for _, slot in ipairs(entry.slots or {}) do
        local wrong = slot_problem(project, entry, slot)
        if wrong then return wrong end
        if type(slot) == "string" or slot.cards == nil and slot.card == nil then deals = deals or any
        elseif slot.cards == nil or #Packs.cards(project, slot.cards) > 0 then deals = true end
        if is_object(slot) then
            for _, card in ipairs((Packs.cards(project, slot.cards))) do different[card.id or card.name] = true end
            if slot.card ~= nil then
                local card = project:member_card(slot.card)
                if card then different[card] = true end
            end
        end
    end
    if not deals then return "It has no cards" end
    local kinds = 0
    for _ in pairs(different) do kinds = kinds + 1 end
    if entry.duplicates == "unique_in_pack" and kinds < count then
        return string.format("It deals %d different cards and has %d", count, kinds)
    end
end

-- Why the game leaves a pack out, or nil. An id is taken by the first pack the game keeps with it.
function Packs.problem(project, entry, at)
    if not is_object(entry) then return "It is no pack the game can read" end
    if not valid_key(Packs.id(entry)) then return "Its id is 1 to 63 letters, digits, _ or -" end
    for i, other in ipairs(Packs.list(project)) do
        if i >= at then break end
        if is_object(other) and Packs.id(other) == Packs.id(entry) and not Packs.problem(project, other, i) then
            return "Another pack has its id, " .. Packs.id(entry)
        end
    end
    return problem_of(project, entry)
end

local function put_pool(project, at, tier, pool)
    local entry = Packs.list(project)[at]
    if tier.only then return put_entry(project, at, with(entry, "cards", pool)) end
    local own = is_object(entry.tiers[tier.name]) and entry.tiers[tier.name] or {}
    put_entry(project, at, with(entry, "tiers", with(entry.tiers, tier.name, with(own, "cards", pool))))
end

-- A card's weight in a pool, 0 to take it out. A list, whose cards weigh 1 each, stays one while that is enough.
function Packs.set_card(project, at, tier, id, weight)
    local pool = type(tier.cards) == "table" and tier.cards or nil
    local name = project:own_text(id)
    if not name then
        if id > project.game.count then name = tostring(id)
        else
            local disc = project:disc(id).name
            name = project:number_of(disc) == id and disc or tostring(id)
        end
    end
    if type(pool) == "table" and not is_object(pool) or pool == nil then
        local items, had = {}, nil
        for _, each in ipairs(pool or {}) do
            if project:member_card(each) ~= id then items[#items + 1] = each
            elseif not had then
                had = each
                if weight > 0 then items[#items + 1] = each end
            end
        end
        if not had and weight > 0 then items[#items + 1] = name end
        if weight <= 1 then return put_pool(project, at, tier, listed(items)) end
        local order, weights = {}, {}
        for _, each in ipairs(items) do
            local key = tostring(each)
            if not weights[key] then order[#order + 1] = key end
            weights[key] = project:member_card(each) == id and weight or (weights[key] or 0) + 1
        end
        return put_pool(project, at, tier, setmetatable(weights, {__order = order}))
    end
    local keep
    for _, member in ipairs(project:members_in_order(pool)) do
        if project:member_card(member[1]) == id then
            if keep then pool = with(pool, member[1], nil) else keep = member[1] end
        end
    end
    put_pool(project, at, tier, with(pool, keep or name, weight > 0 and math.min(weight, Packs.WEIGHT) or nil))
end

function Packs.set_tier(project, at, tier, key, value)
    local entry = Packs.list(project)[at]
    if tier.only then return end
    local own = is_object(entry.tiers[tier.name]) and entry.tiers[tier.name] or {}
    put_entry(project, at, with(entry, "tiers", with(entry.tiers, tier.name, with(own, key, value))))
end

-- Another rarity after the others, its name; a pack of one pool has that one as the first of its tiers.
function Packs.add_tier(project, at)
    local entry = Packs.list(project)[at]
    local tiers = is_object(entry.tiers) and entry.tiers or {}
    if entry.cards ~= nil then tiers = with({}, "common", with({}, "cards", entry.cards)) end
    local name
    for _, each in ipairs({"common", "uncommon", "rare", "ultra-rare"}) do name = name or tiers[each] == nil and each end
    for i = 5, Packs.TIERS + 1 do name = name or tiers["tier-" .. i] == nil and "tier-" .. i end
    put_entry(project, at, with(with(entry, "cards", nil), "tiers", with(tiers, name, with(with({}, "odds", 1), "cards", listed({})))))
    return name
end
-- Whether the pack names a tier elsewhere, where it would be missed.
function Packs.tier_used(entry, tier)
    for _, key in ipairs({"guarantee", "pity"}) do if is_object(entry[key]) and entry[key][tier.name] ~= nil then return true end end
    return entry.slots ~= nil
end
function Packs.remove_tier(project, at, tier)
    local entry = Packs.list(project)[at]
    if not tier.only and not Packs.tier_used(entry, tier) then put_entry(project, at, with(entry, "tiers", with(entry.tiers, tier.name, nil))) end
end

-- A new pack at the end, empty or a copy of another, with a name and an id no other has; its place.
function Packs.add(project, from)
    local items, taken = {table.unpack(Packs.list(project))}, {}
    for _, each in ipairs(items) do if is_object(each) then taken[Packs.id(each)] = true end end
    local base, n = from and Packs.name(items[from], from) .. " copy" or "Pack", from and 1 or #items + 1
    local name = from and base or base .. " " .. n
    while taken[slug(name)] do
        n = n + 1
        name = base .. " " .. n
    end
    local entry = from and is_object(items[from]) and items[from] or setmetatable({cards = listed({})}, {__order = {"id", "name", "cards"}})
    items[#items + 1] = with(with(entry, "name", name), "id", slug(name))
    put(project, items)
    return #items
end
function Packs.remove(project, at)
    local items = {table.unpack(Packs.list(project))}
    table.remove(items, at)
    put(project, items)
end
function Packs.move(project, at, by)
    local items = {table.unpack(Packs.list(project))}
    if not items[at] or not items[at + by] then return at end
    items[at], items[at + by] = items[at + by], items[at]
    put(project, items)
    return at + by
end

return Packs
