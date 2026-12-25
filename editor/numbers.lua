-- The game's numbers a mod may change: the mod's "limits" and the like, as src/pc/cards/tables.c reads them (read_limits,
-- read_values, read_life_points, read_chest_overflow, read_trap_thresholds, read_equip_default). What each is, its bounds, and
-- how one is read from a member of mod.json and put into it, the rest of the member as the file has it.
--
-- A field is {label =, path = where it is, game = the number with no mod, low =, high =, hint =}; `strict`: the game leaves a
-- number past the most out, where it holds the others at it; `from`: the paths that decide when this one says nothing, in turn.
-- A step of a path is a member's name, {card = n} or {duelist = n}: a member whose name names it, however it is written.
local Numbers = {}
local STAT, LIFE, CHIPS = 65535, 65535, 99999999

local START, STATS = {"limits", "life_points", "start"}, {"limits", "stats"}
local function limit(label, key, game, low, high, hint, more)
    local field = {label = label, path = type(key) == "table" and key or {"limits", key}, game = game, low = low, high = high, hint = hint}
    for name, value in pairs(more or {}) do field[name] = value end
    return field
end
local function within(section, name) return {"limits", section, name} end

local function prizes()
    local out = {}
    for i, rank in ipairs({"S", "A", "B", "C", "D"}) do
        out[i] = limit("Starchips for " .. rank, within("starchip_prize", rank), 6 - i, 0, 1000, "A win of that rank gives")
    end
    return out
end

local function traps(project)
    local out = {}
    for card = 681, 686 do
        if project:disc(card) and project:disc(card).name then
            out[#out + 1] = {label = project:disc(card).name, path = {"trap_thresholds", {card = card}}, strict = true,
                             game = project.names.attack_traps[card], low = 0, high = STAT, hint = "The highest ATK it stops"}
        end
    end
    return out
end

-- A duelist's own LP, after "all" of them: what a duel with it starts with, on your side and on its.
local function duelists(project)
    local out = {}
    local function add(name, who)
        for _, side in ipairs({"opponent", "player"}) do
            local field = limit(name .. (side == "player" and ": your LP" or ": its LP"),
                                {"limits", "life_points", "duelists", {duelist = who}, side}, 8000, 1, LIFE,
                                "What that duel starts with", {from = {within("life_points", side), START}})
            if who ~= "all" then table.insert(field.from, 1, {"limits", "life_points", "duelists", {duelist = "all"}, side}) end
            out[#out + 1] = field
        end
    end
    add("Every duelist", "all")
    for _, who in ipairs(project:opponent_list()) do add(project:opponent_name(who), who) end
    return out
end

-- The duel's screen: "ui"."duel" of mod.json, as src/pc/platform/ui_config.c reads it. An element takes some
-- of x, y, scale and hide (its `takes` there): the LP halves and the FIELD box are slid off the screen sideways
-- by the game, so they keep their place across and take y; the card bar takes none of x, y or scale, while the
-- parts of its text (name, atk, ...) move about on it. Pictures, words and colours are not here.
local SCALE, SCALE_MIN = 400, 25 -- ui_config.h UI_SCALE_MAX, UI_SCALE_MIN
local LABEL_MAX = 15 -- ui_config.h UI_LABEL - 1: the C keeps 16 bytes with the 0

-- A colour as ui_config.c reads one (read_color): a number up to 0xFFFFFF, or "#RRGGBB" or "RRGGBB" of hex digits.
-- Given back as "#RRGGBB", in capitals; nil for what is no colour.
function Numbers.color(value)
    local number
    if math.type(value) == "integer" then number = value
    elseif type(value) == "string" then
        local digits = value:match("^#?(%x%x%x%x%x%x)$")
        number = digits and tonumber(digits, 16)
    end
    if not number or number < 0 or number > 0xFFFFFF then return nil end
    return string.format("#%06X", number)
end

local ELEMENTS = {
    -- The scale's most: UiConfig_ScaleMax, which keeps an element's reach (UiConfig_Reach: its own pieces'
    -- own_reach, scaled and rounded) within what still leaves the screen as the game slides it (slide_reach):
    -- 40 * s / 100 <= 64 for the LP halves (161), 28 * s / 100 <= 36 for the FIELD box (130). The cursors do
    -- not slide, so they take the most, 400. Only the LP halves take a label and their digits' colour.
    {key = "lp_opponent", name = "The opponent's LP", takes = {y = true, scale = true}, scale_high = 161, label = true, digits = true},
    {key = "lp_player", name = "Your LP", takes = {y = true, scale = true}, scale_high = 161, label = true, digits = true},
    {key = "field", name = "The field's name", takes = {y = true, scale = true}, scale_high = 130},
    {key = "card_bar", name = "The card bar", takes = {}, parts = true},
    {key = "hand_cursor", name = "The hand's arrow", takes = {x = true, y = true, scale = true}, scale_high = SCALE},
    {key = "field_cursor", name = "The hand pointing at a zone", takes = {x = true, y = true, scale = true}, scale_high = SCALE},
}

local PARTS = {
    {key = "name", name = "Name on the card bar", spacing = true},
    {key = "atk", name = "ATK on the card bar"},
    {key = "def", name = "DEF on the card bar"},
    {key = "type", name = "The type's icon on the card bar"},
    {key = "stars", name = "The stars on the card bar"},
    {key = "kind", name = "A magic card's word"},
}

-- `text` as a label is kept: at most LABEL_MAX bytes, cut between two letters (never inside one). nil for
-- nothing to write (no text, or ""). The game keeps UI_LABEL bytes with the 0 (ui_config.h), so the cut is
-- on bytes, not letters; every place that cuts a label uses this one.
function Numbers.label(text)
    if type(text) ~= "string" or text == "" then return nil end
    -- Short enough: kept as it is, byte for byte -- even one that is no UTF-8 (the game copies the bytes).
    if #text <= LABEL_MAX then return text end
    -- Too long: the longest prefix of at most LABEL_MAX bytes that ends between two letters. A file's text
    -- may be no UTF-8 at all, so a cut byte by byte would leave a lone lead byte. The prefix itself is
    -- checked (utf8.len(prefix): utf8.len(text, 1, n) would count a letter that starts at n and ends after it).
    local n = LABEL_MAX
    while n > 0 and not utf8.len(text:sub(1, n)) do n = n - 1 end
    -- No valid prefix at all: the bytes as the game would copy them, cut to the most (nil would take the key away).
    return n > 0 and text:sub(1, n) or text:sub(1, LABEL_MAX)
end

-- A field of the duel's screen at `where` (the names under "ui"."duel"). `as_is` (a scale's only): a file's
-- number past the high is shown as it is -- the game uses it, a picture making an element bigger than its own
-- pieces allows more. What is typed is still bounded by high. x, y and spacing are `strict`: the game refuses
-- them outside their range and keeps its default (ui_config.c int_member: a number from low to high, or noted
-- and left as it was), so a file's 500 shows as the game's 0, not as 400.
local function ui_field(where, label, game, low, high, hint)
    local path = {"ui", "duel"}
    for _, step in ipairs(where) do path[#path + 1] = step end
    local key = path[#path]
    return {label = label, path = path, game = game, low = low, high = high, hint = hint,
            strict = key == "x" or key == "y" or key == "spacing"}
end

-- A yes or no: the key there is true, or it is not (a JSON false, a null or no key is no).
local function yes_field(where, label, hint)
    local field = ui_field(where, label, false, 0, 1, hint)
    field.kind = "yes"
    return field
end

-- A colour, "#RRGGBB": the game's own is white, which draws them as they are.
local function color_field(where, label, hint)
    local field = ui_field(where, label, "#FFFFFF", 0, 0xFFFFFF, hint)
    field.kind = "color"
    return field
end

-- A label: 15 letters at most (ui_config.h UI_LABEL), the game's own words when none is given.
local function text_field(where, label, hint)
    local field = ui_field(where, label, "", 0, LABEL_MAX, hint)
    field.kind = "text"
    return field
end

local function duel_screen()
    local out = {}
    local across, down = "More is right, less left", "More is down, less up"
    local tint_hint = "White is as drawn; the picture is multiplied by it"
    local function hide(where, name)
        local path = table.move(where, 1, #where, 1, {})
        path[#path + 1] = "hide"
        out[#out + 1] = yes_field(path, name .. ": hidden", "Yes: the game does not draw it")
    end
    for _, element in ipairs(ELEMENTS) do
        if element.takes.x then out[#out + 1] = ui_field({element.key, "x"}, element.name .. ": across", 0, -400, 400, across) end
        if element.takes.y then out[#out + 1] = ui_field({element.key, "y"}, element.name .. ": up or down", 0, -300, 300, down) end
        if element.takes.scale then
            -- A scale is shown as the file has it, even past the high: the game uses it (a picture may allow more).
            local field = ui_field({element.key, "scale"}, element.name .. ": size, percent", 100, SCALE_MIN, element.scale_high,
                                   element.scale_high < SCALE and "Percent of its size: more reaches further, the most still leaves the screen"
                                                                or "Percent of its size: 100 as it is")
            field.as_is = true
            out[#out + 1] = field
        end
        out[#out + 1] = color_field({element.key, "tint"}, element.name .. ": tint", tint_hint)
        if element.digits then out[#out + 1] = color_field({element.key, "digits"}, element.name .. ": the digits' colour", tint_hint) end
        if element.label then
            -- Bytes, as the game counts them: 15 at most, fewer accented letters.
            out[#out + 1] = text_field({element.key, "label"}, element.name .. ": its word",
                                       "15 at most (fewer with accented letters), what the game can print; empty leaves the game's own (" ..
                                       (element.key == "lp_player" and "YOU" or "COM") .. ")")
        end
        hide({element.key}, element.name)
        for _, part in ipairs(element.parts and PARTS or {}) do
            out[#out + 1] = ui_field({element.key, part.key, "x"}, part.name .. ": across", 0, -400, 400, across)
            out[#out + 1] = ui_field({element.key, part.key, "y"}, part.name .. ": up or down", 0, -300, 300, down)
            if part.spacing then
                out[#out + 1] = ui_field({element.key, part.key, "spacing"}, part.name .. ": spacing", 0, -3, 2,
                                        "Pixels between its letters: more spreads them, less draws them together")
            end
            out[#out + 1] = color_field({element.key, part.key, "tint"}, part.name .. ": tint", tint_hint)
            hide({element.key, part.key}, part.name)
        end
    end
    return out
end

Numbers.GROUPS = {
    {title = "Duel", fields = {
        limit("Starting LP", START, 8000, 1, LIFE, "Both sides, against the computer"),
        limit("Your starting LP", within("life_points", "player"), 8000, 1, LIFE, "Yours alone", {from = {START}}),
        limit("The computer's LP", within("life_points", "opponent"), 8000, 1, LIFE, "Its alone", {from = {START}}),
        limit("LP cap", within("life_points", "max"), nil, 1, LIFE, "Healing stops here; nothing said, at the start's"),
        limit("ATK and DEF cap", STATS, 9999, 0, STAT, "With every bonus"),
        limit("ATK cap", "attack", 9999, 0, STAT, "ATK alone", {from = {STATS}}),
        limit("DEF cap", "defense", 9999, 0, STAT, "DEF alone", {from = {STATS}}),
    }},
    {title = "LP by duelist", fields = duelists},
    {title = "Cards", fields = {
        limit("Swords of Revealing Light", "swords_turns", 3, 1, 9, "Turns with no attack"),
        limit("Crush Card", "crush_card", 1500, 0, STAT, "Destroys from this ATK up"),
        limit("Spellbinding Circle", "spellbinding_circle", 500, 0, 9999, "ATK and DEF taken off"),
        limit("Shadow Spell", "shadow_spell", 1000, 0, 9999, "ATK and DEF taken off"),
        {label = "Every equip adds", path = {"equip_bonus_default"}, game = 500, low = -32767, high = 32767, strict = true,
         hint = "Those with no bonus of their own; the game's Megamorph adds 1000"},
    }},
    {title = "Attack traps", fields = traps},
    {title = "Deck and chest", fields = {
        limit("Copies in a deck", "deck_copies", 3, 1, 40, "Build Deck allows"),
        limit("Copies in the chest", "chest", 250, 1, 255, "Kept of each card", {from = {{"chest_overflow", "limit"}}}),
        {label = "Starchips past them", path = {"chest_overflow", "starchips"}, game = 0, low = 0, high = 999999, strict = true,
         hint = "What each card won past those is worth"},
    }},
    {title = "Rewards", fields = {
        prizes()[1], prizes()[2], prizes()[3], prizes()[4], prizes()[5],
        limit("A new game's starchips", "new_game_starchips", 0, 0, CHIPS, "A new save has"),
        limit("Most starchips", "starchips", 999999, 0, CHIPS, "The save holds"),
        limit("Cards a win deals", "card_drops", nil, 1, 99, "In place of the player's Game > Card drops", {strict = true}),
    }},
    {title = "Rank", fields = {
        limit("Score at the start", within("rank_score", "start"), 50, 0, 99, "Below 50 is TEC", {strict = true}),
        limit("A win by Exodia", within("rank_score", "exodia"), 40, -99, 99, "Added to the score", {strict = true}),
        limit("A win by an empty deck", within("rank_score", "deck_out"), -40, -99, 99, "Added to the score", {strict = true}),
    }},
    {title = "Two players, records", fields = {
        limit("Starting LP", within("two_player", "start"), 8000, 1, LIFE, "The choice starts at"),
        limit("Most LP", within("two_player", "max"), 8000, 1, LIFE, "The highest to pick"),
        limit("LP step", within("two_player", "step"), 500, 1, LIFE, "Each press"),
        limit("Free Duel record", "free_duel_record", 999, 1, 32767, "Most wins and losses kept"),
        limit("Two player record", "two_player_record", 9999, 1, 65535, "Most wins and losses kept"),
    }},
    {title = "Duel screen", fields = duel_screen},
}

function Numbers.fields(project, group)
    local fields = Numbers.GROUPS[group].fields
    return type(fields) == "function" and fields(project) or fields
end

local function is_object(value)
    local meta = type(value) == "table" and getmetatable(value)
    return type(value) == "table" and not (type(meta) == "table" and meta.__list)
end
local function letters(text) return (tostring(text):lower():gsub("[^a-z0-9]", "")) end

local function names_it(project, name, step)
    if step.card then return project:number_of(name) == step.card end
    if step.duelist == "all" then return letters(name) == "all" end
    return letters(name) ~= "all" and project:opponent_of(name) == step.duelist
end

-- The names of `t` that a step means, in the file's order: the game reads them all, and the last one that counts decides.
local function names_of(project, t, step)
    if type(step) == "string" then return t[step] ~= nil and {step} or {} end
    local out = {}
    for _, member in ipairs(project:members_in_order(t)) do
        if names_it(project, member[1], step) then out[#out + 1] = member[1] end
    end
    return out
end

-- A value that is a number where the game takes an object too: "life_points" is its "start", and a duelist's is its own LP.
local function short_for(path, depth)
    if path[depth] == "life_points" then return "start" end
    if type(path[depth]) == "table" and path[depth].duelist then return "opponent" end
end

local function taken(field, value)
    if math.type(value) ~= "integer" or value < field.low then return nil end
    -- `as_is` (the duel's screen scales): the game uses a number past the high as it is -- a picture may make an
    -- element bigger than its own pieces -- so it is shown as it is; only what is typed is bounded. x, y and
    -- spacing have no `as_is`: the game refuses them past their range and keeps the default.
    if value <= field.high or field.as_is then return value end
    return not field.strict and field.high or nil
end

local function read(project, field, path, value, depth)
    if depth > #path then return taken(field, value) end
    if math.type(value) == "integer" and depth > 1 then
        return short_for(path, depth - 1) == path[depth] and taken(field, value) or nil
    end
    if not is_object(value) then return nil end
    local out
    for _, name in ipairs(names_of(project, value, path[depth])) do out = read(project, field, path, value[name], depth + 1) or out end
    return out
end

-- "chest_overflow" is taken whole or not at all (read_chest_overflow): one wrong member and the game uses neither.
local function refused(project, path)
    local chest = path[1] == "chest_overflow" and project:member("chest_overflow")
    if not is_object(chest) then return false end
    local copies, chips = chest.limit, chest.starchips
    return copies ~= nil and not (math.type(copies) == "integer" and copies >= 1 and copies <= 255) or
        chips ~= nil and not (math.type(chips) == "integer" and chips >= 0 and chips <= 999999)
end

-- What the file has at `path`, as the game reads a name: the last of the names it means, nil for no key (or one
-- that is not an object on the way).
local function value_at(project, path)
    local value = project:member(path[1])
    for depth = 2, #path do
        if not is_object(value) then return nil end
        local found
        for _, name in ipairs(names_of(project, value, path[depth])) do found = value[name] end
        value = found
    end
    return value
end

-- The number a field has in the mod, and whether the mod says it there; nil and false where the game has none of its own.
-- A yes or no is Yes or No (see Yes), and the file says it when the key is there, a false too. A colour is
-- "#RRGGBB", and a label its letters: a value of another type is the game's, and stays in the file until it is changed.
function Numbers.get(project, field)
    if field.kind == "yes" then
        local value = value_at(project, field.path)
        if value ~= nil then return value == true or (type(value) == "number" and value ~= 0), true end
        return false, false
    end
    if field.kind == "color" or field.kind == "text" then
        local value = value_at(project, field.path)
        if field.kind == "color" then
            local color = Numbers.color(value)
            if color then return color, true end
        elseif type(value) == "string" then
            return value, true
        end
        return field.game, false
    end
    local value = not refused(project, field.path) and read(project, field, field.path, project:member(field.path[1]), 2) or nil
    if value then return value, true end
    for _, path in ipairs(field.from or {}) do
        value = not refused(project, path) and read(project, field, path, project:member(path[1]), 2) or nil
        if value then return value, false end
    end
    return field.game, false
end

-- What a duel with that opponent starts with on a side ("player", "opponent"), where nothing closer to it says: its own LP, those
-- of "all", the side's and the start's (Tables_StartingLifePoints).
function Numbers.starting_life(project, who, side)
    local function of(duelist) return {"limits", "life_points", "duelists", {duelist = duelist}, side} end
    local from = {of("all"), within("life_points", side), START}
    return (Numbers.get(project, {path = of(who or "all"), game = 8000, low = 1, high = LIFE, from = from}))
end

local function name_for(project, step)
    if type(step) == "string" then return step end
    if step.card then return project:disc(step.card).name end
    return type(step.duelist) == "number" and project:stock_name(step.duelist) or step.duelist -- "all", or an identity
end

-- `value` with the field's number put in, or taken out (nil): a new value, nil when nothing is left of it.
local function change(project, path, value, depth, number)
    if depth > #path then return number end
    local short = short_for(path, depth - 1)
    if math.type(value) == "integer" and short then
        if path[depth] == short then return number end
        if number == nil then return value end
        value = setmetatable({[short] = value}, {__order = {short}})
    elseif not is_object(value) then
        if number == nil then return value end
        value = {}
    end
    local meta, out, order = getmetatable(value) or {}, {}, {}
    for _, name in ipairs(meta.__order or {}) do order[#order + 1] = name end
    for name, each in pairs(value) do out[name] = each end
    local names = names_of(project, value, path[depth])
    if number == nil then
        for _, name in ipairs(names) do out[name] = change(project, path, value[name], depth + 1, nil) end
    else
        local name = names[#names] or name_for(project, path[depth])
        if out[name] == nil then order[#order + 1] = name end
        out[name] = change(project, path, out[name], depth + 1, number)
    end
    -- The later values of a name written twice go with the change: the last one would decide.
    local again
    for at, each in pairs(meta.__again or {}) do
        local changed = false
        for _, name in ipairs(names) do changed = changed or meta.__order[at] == name end
        if not changed then
            again = again or {}
            again[at] = each
        end
    end
    if next(out) == nil then return nil end
    if short and next(out) == short and next(out, short) == nil and math.type(out[short]) == "integer" then return out[short] end
    return setmetatable(out, {__order = order, __null = meta.__null, __again = again})
end

-- `t` with a yes or no put at the path's end (`value`: true, false, or nil to take the key out), the rest of each
-- object as the file has it, in its order: a key taken out leaves its order and null mark behind, a false clears the
-- null mark (it is written false, not null), and an object left with nothing goes.
local function yes_change(project, t, path, depth, value)
    if depth > #path then return value end
    local name = path[depth]
    local meta = type(t) == "table" and getmetatable(t) or nil
    local source = is_object(t) and t or {}
    local out, order = {}, {}
    for _, member in ipairs(type(meta) == "table" and meta.__order or {}) do order[#order + 1] = member end
    for key, each in pairs(source) do out[key] = each end
    local child = yes_change(project, source[name], path, depth + 1, value)
    if child == nil then out[name] = nil
    else
        if out[name] == nil then order[#order + 1] = name end
        out[name] = child
    end
    if next(out) == nil then return nil end
    local null, again = {}, {}
    for key, each in pairs(type(meta) == "table" and meta.__null or {}) do
        if key ~= name or child ~= false then null[key] = each end
    end
    for at, each in pairs(type(meta) == "table" and meta.__again or {}) do
        if order[at] ~= name then again[at] = each end
    end
    return setmetatable(out, {__order = order, __null = null, __again = again})
end

-- Puts a number in the mod, or takes the mod's own out (nil). A yes or no: true or false, nil taking the key out.
-- A colour: "#RRGGBB" (or a number), written as the file has "#RRGGBB" in capitals; nil takes it out. A label: its
-- letters, nil (or empty) taking it out.
function Numbers.set(project, field, number)
    if field.kind == "yes" then
        project:set_member(field.path[1], yes_change(project, project:member(field.path[1]), field.path, 2, number))
        return
    end
    if field.kind == "color" then
        local color = number ~= nil and Numbers.color(number) or nil
        if number ~= nil and not color then return end
        project:set_member(field.path[1], yes_change(project, project:member(field.path[1]), field.path, 2, color))
        return
    end
    if field.kind == "text" then
        local text = Numbers.label(number)
        project:set_member(field.path[1], yes_change(project, project:member(field.path[1]), field.path, 2, text))
        return
    end
    if number then number = math.max(field.low, math.min(number, field.high)) end
    project:set_member(field.path[1], change(project, field.path, project:member(field.path[1]), 2, number))
end

return Numbers
