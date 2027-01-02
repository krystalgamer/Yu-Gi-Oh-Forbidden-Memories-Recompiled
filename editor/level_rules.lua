-- How strong the AI plays for each opponent: mod.json's "ai_levels", as AI Hard Mode reads it (mods/ai-hard-mode/main.lua): a
-- word, a number from 0 to 100, or an object with a "level" and single settings, which stay as the file has them.
local Levels = {}

-- The words, weakest first, with their numbers and what each comes to (that script's WORDS and `strength`).
Levels.WORDS = {
    {word = "beginner", number = 0, text = "5 cards, no fusions"}, {word = "easy", number = 15, text = "7 cards, fuses 2"},
    {word = "normal", number = 45, text = "11 cards, fuses 3"}, {word = "hard", number = 70, text = "15 cards, fuses 4"},
    {word = "expert", number = 100, text = "20 cards, fuses 5"},
}

local function is_object(value)
    local meta = type(value) == "table" and getmetatable(value)
    return type(value) == "table" and not (type(meta) == "table" and meta.__list)
end
-- `t` with one member set, or taken out for nil, the rest as the file has it and in its order.
local function with(t, name, value)
    local meta, out, order = getmetatable(t) or {}, {}, {}
    for _, each in ipairs(meta.__order or {}) do order[#order + 1] = each end
    for key, each in pairs(t) do out[key] = each end
    if out[name] == nil and value ~= nil then order[#order + 1] = name end
    out[name] = value
    return setmetatable(out, {__order = order, __null = meta.__null, __again = meta.__again})
end

-- Why they are not edited here, or nil.
function Levels.lock(project)
    local value = project:member("ai_levels")
    if value ~= nil and not is_object(value) then return "Edit \"ai_levels\" in mod.json: it is not an object" end
    return nil
end

-- The opponent that a name of "ai_levels" means: an own duelist's id first, then as everywhere. nil for none and for "all".
function Levels.owner(project, name)
    if type(name) ~= "string" or name:lower() == "all" then return nil end
    for _, row in ipairs(project:duelist_rows()) do
        if row.identity == name and not row.refused and not row.positional then
            local key = project:mod_id() .. ":" .. name
            if row.kind == "copy" then return project:added_row(key) and key or nil end
            return project:replacement(row.base) == row and row.base or nil
        end
    end
    return project:opponent_of(name)
end

local function table_of(project) return not Levels.lock(project) and project:member("ai_levels") or {} end

-- The names an opponent's entries have, in the order they are read: the last that says something counts.
function Levels.names(project, opponent)
    local out = {}
    for name, value in pairs(table_of(project)) do
        if value ~= false and Levels.owner(project, name) == opponent then out[#out + 1] = name end
    end
    table.sort(out)
    return out
end

-- What an entry says: its level, and the names of its single settings.
local function said(value)
    if not is_object(value) then return value, {} end
    local single = {}
    for name in pairs(value) do if name ~= "level" then single[#single + 1] = tostring(name) end end
    table.sort(single)
    return value.level or nil, single
end

-- An opponent's level as the mod has it (nil for none) and its single settings.
function Levels.get(project, opponent)
    local names = Levels.names(project, opponent)
    if #names == 0 then return nil, {} end
    return said(table_of(project)[names[#names]])
end

-- What the mod says of everybody it does not name, or nil.
function Levels.all(project)
    for name, value in pairs(table_of(project)) do
        if type(name) == "string" and name:lower() == "all" and value ~= false then return (said(value)) end
    end
    return nil
end

-- A level as a screen says it.
function Levels.text(project, opponent)
    local level, single = Levels.get(project, opponent)
    if level == nil then return #single > 0 and "own settings" or nil end
    return tostring(level):lower()
end

-- The name a new entry of an opponent's has: the disc's, or an own duelist's id, which a new name of it does not touch.
local function name_for(project, opponent)
    local name = type(opponent) == "number" and project:stock_name(opponent) or opponent:match(":(.*)$") or opponent
    return Levels.owner(project, name) == opponent and name or tostring(opponent) -- another may have that name
end

-- Sets an opponent's level: a word, a number, or nil for none. Its single settings stay. False when it cannot be.
function Levels.set(project, opponent, level)
    if Levels.lock(project) then return false end
    local out, names = table_of(project), Levels.names(project, opponent)
    for i, name in ipairs(names) do
        local value = out[name]
        if i < #names then value = nil -- one entry is the opponent's: the one that counted
        elseif is_object(value) then
            value = with(value, "level", level)
            if next(value) == nil then value = nil end
        else value = level end
        out = with(out, name, value)
    end
    if #names == 0 and level ~= nil then
        out = with(out, name_for(project, opponent), level)
    end
    project:set_member("ai_levels", next(out) ~= nil and out or nil)
    return true
end

-- Does what takes a duelist away, and then the entries that named it.
function Levels.taking(project, opponent, take)
    local names = opponent and Levels.names(project, opponent) or {}
    local taken, why = take()
    if not taken then return taken, why end
    local out = table_of(project)
    for _, name in ipairs(names) do
        if Levels.owner(project, name) ~= opponent then out = with(out, name, nil) end
    end
    if #names > 0 then project:set_member("ai_levels", next(out) ~= nil and out or nil) end
    return taken
end

-- Does what gives a duelist another name. An entry written under the one it had goes on as the same opponent's.
function Levels.renaming(project, rename)
    local before = {}
    for name, value in pairs(table_of(project)) do
        local who = value ~= false and Levels.owner(project, name)
        if who and not before[who] then before[who] = Levels.names(project, who) end
    end
    local done, why = rename()
    if not done then return done, why end
    local now, moved = table_of(project), false
    local out = now
    for who, names in pairs(before) do
        local counted = names[#names]
        if Levels.owner(project, counted) ~= who then
            for _, name in ipairs(names) do out = with(out, name, nil) end -- one is left, as in Levels.set
            out, moved = with(out, name_for(project, who), now[counted]), true
        end
    end
    if moved then project:set_member("ai_levels", out) end
    return done
end

return Levels
