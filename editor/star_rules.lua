-- The Guardian Stars of the mod open ("guardian_stars"), as src/pc/cards/stars.c reads them: what each is called, and the bonus
-- a monster of one gets attacking a monster of another. A change gives the member of mod.json a new value, the rest of it
-- (the names of other languages, what the editor does not know) as the file has it.
local Stars = {DISC = 10, MOST = 15, BONUS = 500, BONUS_MAX = 32767, CHOICES = {"ask", "first", "best"}}

local function is_object(value)
    local meta = type(value) == "table" and getmetatable(value)
    return type(value) == "table" and not (type(meta) == "table" and meta.__list)
end
local function list_of(value) return type(value) == "table" and not is_object(value) and value or {} end
local function listed(items) return setmetatable(items, {__list = true}) end
local function is_true(value) return value == true or math.type(value) == "integer" and value ~= 0 end
-- A name's letters, those of other alphabets too (stars.c same_letters).
local function letters(text) return (text:lower():gsub("[^a-z0-9\x80-\xFF]", "")) end

local function with(t, name, value)
    local meta, out, order = getmetatable(t) or {}, {}, {}
    for _, each in ipairs(meta.__order or {}) do order[#order + 1] = each end
    for key, each in pairs(t) do out[key] = each end
    if out[name] == nil and value ~= nil then order[#order + 1] = name end
    out[name] = value
    return setmetatable(out, {__order = order, __null = meta.__null, __again = meta.__again})
end

function Stars.section(project)
    local section = project:member("guardian_stars")
    return is_object(section) and section or {}
end
local function put(project, key, value)
    if type(value) == "table" and not is_object(value) and #value == 0 then value = nil end
    local section = with(Stars.section(project), key, value)
    project:set_member("guardian_stars", next(section) ~= nil and section or nil)
end

-- The texts of a "name", {{text, language}, ...} in the file's order: one, or one for each language.
local function texts_of(name)
    if type(name) == "string" then return {{name}} end
    local out, meta = {}, getmetatable(name) or {}
    local order = {table.unpack(meta.__order or {})}
    if #order == 0 then
        for language in pairs(name) do if type(language) == "string" then order[#order + 1] = language end end
        table.sort(order)
    end
    for _, language in ipairs(order) do if type(name[language]) == "string" then out[#out + 1] = {name[language], language} end end
    return out
end

-- The entries of `stars` that declare one, in the file's order.
local function entries(section, star)
    local out = {}
    for at, entry in ipairs(list_of(section.stars)) do
        if is_object(entry) and entry.id == star then out[#out + 1] = {at = at, entry = entry} end
    end
    return out
end

function Stars.declared(project, star) return star <= Stars.DISC or #entries(Stars.section(project), star) > 0 end

-- A star's names in the mod: its last entry's that has a "name", in place of those of the ones before (stars.c read_name).
local function names_in(section, star)
    local out = {}
    for _, each in ipairs(entries(section, star)) do
        local name = each.entry.name
        if type(name) == "string" or is_object(name) then out = texts_of(name) end
    end
    return out
end

-- The one shown: for the game's English, else for every language, else the first there is.
local function shown(texts)
    for _, language in ipairs({"en-us", "default", "en"}) do
        for _, each in ipairs(texts) do if each[2] == language and each[1] ~= "" then return each[1], language end end
    end
    if texts[1] and texts[1][1] ~= "" then return texts[1][1], texts[1][2] end
end
local function name_in(project, section, star)
    return (shown(names_in(section, star))) or star <= Stars.DISC and project.names.stars[star] or "Star " .. star
end
function Stars.name(project, star) return name_in(project, Stars.section(project), star) end

-- The names by number, 0 to the last one declared, for the lists of a card's stars.
function Stars.names(project)
    local section, last = Stars.section(project), Stars.DISC
    for star = Stars.DISC + 1, Stars.MOST do if #entries(section, star) > 0 then last = star end end
    local out = {[0] = project.names.stars[0]}
    for star = 1, last do out[star] = name_in(project, section, star) end
    return out
end

-- A star's icon: the file its last entry with one names, or nil.
function Stars.icon(project, star)
    local out
    for _, each in ipairs(entries(Stars.section(project), star)) do
        if type(each.entry.icon) == "string" and each.entry.icon ~= "" then out = each.entry.icon end
    end
    return out
end

-- Whether it keeps the PNG's colours ("palette": "own"), else it is drawn in the stars' own: the last entry that says has it.
function Stars.own_colours(project, star)
    local out = false
    for _, each in ipairs(entries(Stars.section(project), star)) do
        local palette = type(each.entry.palette) == "string" and letters(each.entry.palette)
        if palette == "own" or palette == "game" then out = palette == "own" end
    end
    return out
end

-- `change(entry)` gives each entry of a star anew; one of a disc star with nothing left but its number says nothing, and goes.
local function each_entry(project, star, change)
    local out = {}
    for _, each in ipairs(list_of(Stars.section(project).stars)) do
        if is_object(each) and each.id == star then
            each = change(each)
            local more = star > Stars.DISC
            for key in pairs(each) do more = more or key ~= "id" end
            if not more then each = nil end
        end
        out[#out + 1] = each
    end
    put(project, "stars", listed(out))
end

function Stars.set_icon(project, star, path)
    if not path then
        return each_entry(project, star, function(entry) return with(with(entry, "icon", nil), "palette", nil) end)
    end
    local own = entries(Stars.section(project), star)
    local target = own[#own]
    for _, each in ipairs(own) do if type(each.entry.icon) == "string" then target = each end end
    local items = {table.unpack(list_of(Stars.section(project).stars))}
    items[target and target.at or #items + 1] = with(target and target.entry or with({}, "id", star), "icon", path)
    put(project, "stars", listed(items))
end

function Stars.set_own_colours(project, star, on)
    each_entry(project, star, function(entry)
        return with(entry, "palette", on and type(entry.icon) == "string" and "own" or nil)
    end)
end

-- The files the stars' icons are, {[path] = true}.
function Stars.icons(project)
    local out = {}
    for _, entry in ipairs(list_of(Stars.section(project).stars)) do
        if is_object(entry) and type(entry.icon) == "string" then out[entry.icon] = true end
    end
    return out
end

-- The star a number or a name means (Stars_Find): the disc's names first, whatever the mod calls them, then the mod's.
local function star_of(project, section, value)
    if type(value) == "string" then value = value:match("^%s*[+-]?%d+$") and math.tointeger(tonumber(value)) or value end
    if math.type(value) == "integer" then return value >= 1 and value <= Stars.MOST and value or nil end
    if type(value) ~= "string" or letters(value) == "" then return nil end
    for star = 1, Stars.DISC do if letters(project.names.stars[star]) == letters(value) then return star end end
    for star = 1, Stars.MOST do
        for _, each in ipairs(names_in(section, star)) do if letters(each[1]) == letters(value) then return star end end
    end
end

-- What the disc gives: each of its two cycles, Mars to Neptune and Mercury to Venus, is strong against the next.
local function disc_bonus(attacker, defender, points)
    local first, size = attacker <= 6 and 1 or 7, attacker <= 6 and 6 or 4
    if attacker > Stars.DISC or defender < first or defender >= first + size then return 0 end
    local step = (defender - attacker) % size
    return step == 1 and points or step == size - 1 and -points or 0
end

local function points_of(value)
    return math.type(value) == "integer" and value >= -Stars.BONUS_MAX and value <= Stars.BONUS_MAX and value or nil
end

-- The whole table of a section, [attacker][defender], as Stars_AddFrom works it out.
local function bonuses(project, section)
    local points = points_of(section.default_bonus) or Stars.BONUS
    local out = {}
    for a = 1, Stars.MOST do
        out[a] = {}
        for d = 1, Stars.MOST do out[a][d] = is_true(section.replace) and 0 or disc_bonus(a, d, points) end
    end
    for _, entry in ipairs(list_of(section.stars)) do -- in the list's order: of two that beat each other the later has it
        local a = is_object(entry) and math.type(entry.id) == "integer" and out[entry.id] and entry.id
        if a then
            for _, value in ipairs(list_of(entry.beats)) do
                local d = star_of(project, section, value)
                if d then
                    out[a][d] = points
                    out[d][a] = -points -- after it: what a star beats itself by is the opposite
                end
            end
        end
    end
    for _, each in ipairs(list_of(section.matchups)) do
        if is_object(each) then
            local a, d = star_of(project, section, each.attacker), star_of(project, section, each.defender)
            local bonus = each.bonus == nil and points or points_of(each.bonus)
            if a and d and bonus then
                out[a][d] = bonus
                if is_true(each.mirror) then out[d][a] = -bonus end
            end
        end
    end
    return out
end
function Stars.bonus(project, attacker, defender) return bonuses(project, Stars.section(project))[attacker][defender] end
function Stars.table(project) return bonuses(project, Stars.section(project)) end

-- One ordered pair: its own matchup changed, or put after every other; none where the rest of the mod gives that already.
function Stars.set_bonus(project, attacker, defender, bonus)
    bonus = math.max(-Stars.BONUS_MAX, math.min(bonus, Stars.BONUS_MAX))
    local section, kept, own = Stars.section(project), {}, nil
    for _, each in ipairs(list_of(section.matchups)) do
        if is_object(each) and not is_true(each.mirror) and star_of(project, section, each.attacker) == attacker and
           star_of(project, section, each.defender) == defender then own = each
        else kept[#kept + 1] = each end
    end
    local rest = with(section, "matchups", listed(kept))
    if bonuses(project, rest)[attacker][defender] ~= bonus then
        own = own or setmetatable({attacker = attacker, defender = defender}, {__order = {"attacker", "defender", "bonus"}})
        kept[#kept + 1] = with(own, "bonus", bonus)
    end
    put(project, "matchups", listed(kept))
end

function Stars.default(project) return points_of(Stars.section(project).default_bonus) or Stars.BONUS end
function Stars.set_default(project, points) put(project, "default_bonus", points ~= Stars.BONUS and points or nil) end
function Stars.cycles(project) return not is_true(Stars.section(project).replace) end
function Stars.set_cycles(project, on) put(project, "replace", not on or nil) end
function Stars.choice(project)
    local value = Stars.section(project).choice
    for i, name in ipairs(Stars.CHOICES) do if type(value) == "string" and letters(value) == name then return i end end
    return 1
end
function Stars.set_choice(project, at) put(project, "choice", at > 1 and Stars.CHOICES[at] or nil) end

-- A star's name: its last entry's, in the language shown; a disc star given its own name back says nothing.
function Stars.set_name(project, star, text)
    local section = Stars.section(project)
    local items, own = {table.unpack(list_of(section.stars))}, entries(section, star)
    local last = own[#own]
    local entry = last and last.entry or setmetatable({id = star}, {__order = {"id", "name"}})
    local name = entry.name
    if is_object(name) then
        local _, language = shown(texts_of(name))
        name = with(name, language or "default", text)
    elseif star <= Stars.DISC and text == project.names.stars[star] then name = nil
    else name = text end
    entry = with(entry, "name", name)
    if star <= Stars.DISC and next(entry) == "id" and next(entry, "id") == nil then -- nothing left but its number
        if last then table.remove(items, last.at) end
    else items[last and last.at or #items + 1] = entry end
    put(project, "stars", listed(items))
end

-- The first number free for a new star, or nil with fifteen; and one taken away with what names it.
function Stars.add(project)
    for star = Stars.DISC + 1, Stars.MOST do
        if not Stars.declared(project, star) then
            Stars.set_name(project, star, "Star " .. star)
            return star
        end
    end
end
function Stars.remove(project, star)
    local section = Stars.section(project)
    local matchups, items = {}, {}
    for _, each in ipairs(list_of(section.matchups)) do
        if not (is_object(each) and (star_of(project, section, each.attacker) == star or star_of(project, section, each.defender) == star)) then
            matchups[#matchups + 1] = each
        end
    end
    for _, each in ipairs(list_of(section.stars)) do
        if not (is_object(each) and each.id == star) then
            if is_object(each) and #list_of(each.beats) > 0 then
                local beats = {}
                for _, value in ipairs(each.beats) do if star_of(project, section, value) ~= star then beats[#beats + 1] = value end end
                if #beats < #each.beats then each = with(each, "beats", #beats > 0 and listed(beats) or nil) end
            end
            items[#items + 1] = each
        end
    end
    put(project, "matchups", listed(matchups))
    put(project, "stars", listed(items))
end

return Stars
