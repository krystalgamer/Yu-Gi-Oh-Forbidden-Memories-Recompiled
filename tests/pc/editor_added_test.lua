-- Tests editor/added_cards.lua without the game:
-- ./tmp/luatest.exe tests/pc/editor_added_test.lua editor/added_cards.lua editor/names.lua
-- What the game takes is cards.c (add_entry); what Save writes is mod_project.c (ModProject_AddedFields).
local module_path, names_path = ...
local names = dofile(names_path)

local COUNT = 722
-- A few cards of the disc, as project:disc gives them.
local DISC = {
    [1] = {name = "Blue-eyes White Dragon", description = "A dragon", attack = 3000, defense = 2500, level = 8,
           type = 0, attribute = 0, star1 = 9, star2 = 10, frame = 1, tags = {"dragon"}},
    [4] = {name = "Baby Dragon", description = "Small", attack = 1200, defense = 700, level = 3, type = 0,
           attribute = 5, star1 = 1, star2 = 2, frame = 1, tags = false},
    [58] = {name = "Kuriboh", description = "Fluff", attack = 300, defense = 200, level = 1, type = 7, attribute = 1,
            star1 = 2, star2 = 3, frame = 1, tags = {"fiend"}},
    [336] = {name = "Raigeki", description = "Zap", attack = 0, defense = 0, level = 0, type = 20, attribute = 6,
             star1 = 0, star2 = 0, frame = 2, tags = false},
}

local function ok(condition, message)
    if not condition then error(message, 2) end
end

-- The file's tables as editor_data.c gives them: a list has __list, an object __order and __null.
local function list(items) return setmetatable(items or {}, {__list = true}) end
local function object(members, nulls)
    local order = {}
    for name in pairs(members) do order[#order + 1] = name end
    table.sort(order)
    return setmetatable(members, {__order = order, __null = nulls or {}})
end
local function is_null(t, name)
    local meta = getmetatable(t)
    return type(meta) == "table" and type(meta.__null) == "table" and meta.__null[name] == true
end

-- The helpers project.lua gives the module, made plain here.
local function is_text(value) return type(value) == "string" and value ~= "" and utf8.len(value) ~= nil end
local function is_true(value) return value == true or (type(value) == "number" and value ~= 0) end
local function letters(text)
    if type(text) ~= "string" then return "" end
    return (text:lower():gsub("[^a-z0-9]", ""))
end
local function index_of(table_, value, fallback)
    if math.type(value) == "integer" then return value >= 0 and value < 1000 and value or fallback end
    if type(value) == "string" then
        for i, name in pairs(table_) do
            if letters(name) == letters(value) then return i end
        end
        local number = math.tointeger(tonumber(value))
        if number then return number >= 0 and number < 1000 and number or fallback end
        if letters(value) == "none" then return 0 end
        return utf8.len(value) and value or fallback
    end
    return fallback
end
local function named(table_, value) return table_[value] or value end
local function star(table_, value) return value == 0 and 0 or named(table_, value) end
local function read_frame(names_, value)
    local number = math.tointeger(tonumber(value))
    if number then return number >= 0 and number < #names_.frame_words and number + 1 or 0 end
    for _, words in ipairs({names_.frame_words, names_.frame_colors}) do
        for i, word in ipairs(words) do if letters(word) == letters(value) then return i end end
    end
    return is_text(value) and value or 0
end
local function number_of(value)
    if type(value) == "number" then
        local id = math.tointeger(value)
        return id and id >= 1 and id <= COUNT and id or nil
    end
    if type(value) ~= "string" then return nil end
    if value:match("^%d+$") then
        local id = math.tointeger(tonumber(value))
        return id and id >= 1 and id <= COUNT and id or nil
    end
    for id, card in pairs(DISC) do
        if letters(card.name) == letters(value) then return id end
    end
    return nil
end

local Added = dofile(module_path)({
    names = names, is_text = is_text, is_true = is_true, index_of = index_of, named = named, star = star,
    read_frame = read_frame, base = function(id) return DISC[id] end, number_of = number_of, letters = letters,
})

-- --- read -------------------------------------------------------------------
do
    local entries = list({
        object({copy = 1, id = "a", name = "Mine", attack = 2500}),
        "not an object",
        object({replace = 4, name = "Changed"}), -- a replace: not added
        object({copy = "Kuriboh", id = "007"}),
        object({copy = 4}), -- 5th entry: the key of its place, 4 from 0
        object({copy = "1", id = "digits"}),
        object({copy = "Nothing", id = "lost"}),
        object({copy = 58, id = "many", count = 5}),
        object({copy = 58, id = "setting", count_setting = "count"}),
        object({copy = 58, id = "alt", variant_permille = 50}),
        object({copy = 58, id = "twin"}),
        object({copy = 4, id = "twin"}),
    })
    local items = Added.read(entries)
    ok(#items == 10, "read: one item for each added entry, in the file's order")
    ok(items[1].key == "a" and items[2].key == "007", "read: a key is the entry's id")
    ok(items[3].key == "entry-4", "read: no id, the key is its place from 0, every entry counted")
    ok(items[4].key == "digits" and items[1].base == 1, "read: a base by number")
    ok(items[2].base == 58, "read: a base by name")
    ok(items[4].base == 1, "read: a base by a text of digits")
    ok(items[1].given.name == "Mine" and items[1].given.attack == 2500, "read: given has what is stated")
    ok(items[1].given.description == nil and items[1].given.level == nil, "read: given has nothing left out")
    ok(items[1].locked == nil and items[2].locked == nil, "read: a card of the disc is not locked")
    ok(items[5].base == nil and items[5].locked ~= nil, "read: locked, a copy that is no card of the disc")
    ok(items[6].locked ~= nil, "read: locked, a count")
    ok(items[7].locked ~= nil, "read: locked, a count_setting")
    ok(items[8].locked ~= nil, "read: locked, a variant_permille")
    ok(items[9].locked ~= nil and items[10].locked ~= nil, "read: locked, two entries of one key (the first too)")
    ok(items[9].key == items[10].key, "read: the two have the same key")
end

-- --- id, text, by_id, by_text ------------------------------------------------
do
    local items = Added.read(list({
        object({copy = 1, id = "first"}),
        object({copy = 58, id = "many", count = 5}), -- locked: the game makes five
        object({copy = 4, id = "second"}),
    }))
    ok(items[1].id == 723 and items[2].id == nil and items[3].id == 724,
       "id: in order, a locked one none, the next takes the next number")
    ok(items.next_id == 725, "id: the list keeps the next one")
    ok(Added.by_text(items, "mymod:many:1", "mymod") == nil, "by_text: never a locked one")

    local twins = Added.read(list({object({copy = 58, id = "twin"}), object({copy = 58, id = "twin"})}))
    ok(twins[1].id == nil and twins[2].id == nil and twins.next_id == 723,
       "id: the same key twice, both locked, none")

    local work = Added.read(list({object({copy = 1, id = "keep"})}))
    local made = Added.new(work, 4, "Fresh")
    ok(made.id == 724 and work.next_id == 725, "id: a new card gets the next one")
    Added.remove(work, made)
    local made2 = Added.new(work, 4, "Fresh")
    ok(made2.id == 725, "id: never twice, not even after a card was taken out")

    local saved_list = Added.read(list({object({copy = 1, id = "keep"}), object({copy = 4, id = "gone"})}))
    local first_id = saved_list[1].id
    local new_one = Added.new(saved_list, 58, "Fresh")
    local new_id = new_one.id
    Added.remove(saved_list, saved_list[2])
    Added.saved(saved_list)
    ok(saved_list[1].id == first_id and saved_list[2] == new_one and new_one.id == new_id,
       "id: unchanged by saved")
    ok(saved_list.next_id == new_id + 1, "id: saved leaves the next one")

    ok(Added.text(saved_list[1], "mymod") == "mymod:keep:1", "text: mod:key:1")
    ok(Added.by_text(saved_list, "mymod:keep:1", "mymod") == saved_list[1], "by_text: the exact text")
    ok(Added.by_text(saved_list, "mymod:keep", "mymod") == nil, "by_text: without n, no card")
    ok(Added.by_text(saved_list, "mymod:keep:2", "mymod") == nil, "by_text: another n")
    ok(Added.by_text(saved_list, "othermod:keep:1", "mymod") == nil, "by_text: another mod")
    ok(Added.by_text(saved_list, "mymod:Keep:1", "mymod") == nil, "by_text: another case")
    ok(Added.by_text(saved_list, "mymod:other:1", "mymod") == nil, "by_text: another key")

    ok(Added.by_id(saved_list, first_id) == saved_list[1], "by_id: the item")
    ok(Added.by_id(saved_list, 9999) == nil, "by_id: none")
    Added.remove(saved_list, saved_list[1])
    ok(Added.by_id(saved_list, first_id) == nil, "by_id: never a removed one")
end

-- --- card -------------------------------------------------------------------
do
    local card = Added.card(Added.read(list({object({copy = 1})}))[1])
    ok(card.name == "Blue-eyes White Dragon" and card.attack == 3000, "card: the base's values")
    ok(card.drops == true and card.opponents == false, "card: drops true and opponents false when left out")
    local named_item = Added.read(list({object({copy = 1, name = "Mine", attack = 2000, drops = false})}))[1]
    local named_card = Added.card(named_item)
    ok(named_card.name == "Mine" and named_card.attack == 2000, "card: given over the base")
    ok(named_card.defense == 2500, "card: the base's where given has none")
    ok(named_card.drops == false, "card: drops as given")
    local empty = Added.read(list({object({copy = 1, name = ""})}))[1]
    ok(Added.card(empty).name == "Blue-eyes White Dragon", "card: an empty name is the base's")
    -- A copy of no disc card, with no name: the key names it, and it is locked.
    for _, copy in ipairs({9999, "othermod:x"}) do
        local lost = Added.read(list({object({copy = copy})}))[1]
        ok(lost.locked ~= nil, "card: " .. tostring(copy) .. " is locked")
        ok(Added.card(lost).name == "entry-0", "card: " .. tostring(copy) .. " is named by its key, not nil")
    end
end

-- --- set --------------------------------------------------------------------
do
    local locked = Added.read(list({object({copy = 58, id = "many", count = 5})}))[1]
    local before = locked.given.name
    ok(Added.set(locked, "attack", 100) == false, "set: a locked entry gives false")
    ok(locked.given.attack == nil and locked.given.name == before and locked.touched == nil,
       "set: a locked entry is unchanged")
    local item = Added.read(list({object({copy = 1, attack = 2000})}))[1]
    ok(Added.set(item, "attack", nil) == true, "set: nil is taken")
    ok(item.given.attack == nil and Added.card(item).attack == 3000, "set: nil gives the base's again")
    ok(Added.set(item, "attack", 3000) == true and item.given.attack == 3000,
       "set: a value equal to the base's is kept")
    ok(item.touched == true and item.changed.attack == true, "set: it is touched and changed")
end

-- --- fields -----------------------------------------------------------------
do
    local effects = list({{when = "summon", ["do"] = "boost", target = "self"}})
    local big = Added.read(list({object({
        copy = 1, id = "big", attack = 2000, type = "Cyberse", frame = "Type", drops = false, password = "08124921",
        art = "images/big.png", monster_effects = effects, trap_threshold = false, tags = list({"god"})},
        {trap_threshold = true})}))[1]
    Added.set(big, "attack", 2500)
    local out = Added.fields(big)
    ok(out.attack == 2500, "fields: a changed field from given")
    ok(out.monster_effects == effects, "fields: ATK alone changed keeps monster_effects")
    ok(out.trap_threshold == false and is_null(out, "trap_threshold"),
       "fields: trap_threshold null kept as a marked null")
    ok(out.type == "Cyberse", "fields: a type the mod declares stays as the entry has it")
    ok(out.frame == "Type", "fields: frame as the entry has it")
    ok(out.drops == false and out.password == "08124921" and out.art == "images/big.png",
       "fields: drops false, the password, the art")
    ok(out.tags == big.entry.tags, "fields: tags as the entry has them")
    Added.set(big, "type", 7)
    Added.set(big, "frame", 0)
    Added.set(big, "attribute", 4)
    local again = Added.fields(big)
    ok(again.type == "Fiend", "fields: a changed type in mod.json's words")
    ok(again.attribute == "Fire", "fields: a changed attribute in mod.json's words")
    ok(again.frame == "Type", "fields: frame 0 that was set is written Type")
    local stars_item = Added.read(list({object({copy = 1})}))[1]
    Added.set(stars_item, "star1", 1)
    local stars = Added.fields(stars_item).stars
    ok(stars[1] == "Mars" and stars[2] == "Venus", "fields: star1 alone changed writes both stars")
    local notes_item = Added.read(list({object({copy = 1, notes = "file note"})}))[1]
    Added.set(notes_item, "notes", nil)
    ok(Added.fields(notes_item).notes == nil, "fields: a changed field with no given writes nothing")
    local fresh = Added.new({}, 58, "My Kuriboh")
    local fresh_fields = Added.fields(fresh)
    ok(fresh_fields.name == "My Kuriboh" and fresh_fields.attack == nil, "fields: a new card is all from given")
end

-- --- key_for ----------------------------------------------------------------
do
    ok(Added.key_for("Blue-eyes White Dragon", {}) == "blue-eyes-white-dragon", "key_for: letters, lower case")
    ok(Added.key_for("Kuriboh!!", {}) == "kuriboh", "key_for: what is not a letter is one dash, not at the ends")
    ok(Added.key_for("--x--", {}) == "x", "key_for: no dash at the ends")
    ok(#Added.key_for(string.rep("a", 60), {}) == 40, "key_for: 40 letters at most")
    ok(Added.key_for("!!!", {}) == "card", "key_for: card when nothing is left")
    ok(Added.key_for("x", {x = true}) == "x-2", "key_for: -2 while taken")
    ok(Added.key_for("x", {x = true, ["x-2"] = true}) == "x-3", "key_for: -3 while taken")
    ok(Added.key_for("Entry 2", {}) == "card-entry-2", "key_for: never a key like entry-<digits>")
end

-- --- new, remove, edits, saved ----------------------------------------------
do
    local work = Added.read(list({object({copy = 1, id = "keep"}), object({copy = 4, id = "gone"})}))
    local made = Added.new(work, 58, "Fresh")
    ok(made.key == "fresh" and made.base == 58 and made.given.name == "Fresh", "new: its key, its base, its name")
    ok(made.new == true and made.touched == true and work[#work] == made, "new: appended, made and touched")
    Added.remove(work, made)
    ok(#work == 2, "remove: a new one leaves the list")
    Added.remove(work, work[2])
    ok(#work == 2 and work[2].removed == true and work[2].touched == true, "remove: one of the file stays, removed")
    local edits = Added.edits(work)
    ok(#edits == 1 and edits[1].key == "gone" and edits[1].copy == 0 and edits[1].removed == true,
       "edits: one of the file, copy 0, removed")
    Added.set(work[1], "attack", 100)
    local made2 = Added.new(work, 58, "Fresh")
    local edits2 = Added.edits(work)
    ok(#edits2 == 3 and edits2[1].key == "keep" and edits2[2].key == "gone" and edits2[3].key == made2.key,
       "edits: in the list's order")
    ok(edits2[3].copy == 58, "edits: a new one copies its base")
    ok(edits2[1].removed == nil, "edits: one that stays is not removed")

    local saved_list = Added.read(list({object({copy = 1, id = "keep"}), object({copy = 4, id = "gone"})}))
    local new_one = Added.new(saved_list, 58, "Fresh")
    Added.set(new_one, "attack", 100)
    Added.remove(saved_list, saved_list[2])
    Added.saved(saved_list)
    ok(#saved_list == 2 and saved_list[2] == new_one, "saved: a removed one leaves the list")
    ok(new_one.new == nil and new_one.touched == nil and next(new_one.changed) == nil, "saved: the marks are gone")
    ok(new_one.key == "fresh", "saved: the key stays")
    ok(new_one.entry and new_one.entry.name == "Fresh" and new_one.entry.attack == 100,
       "saved: the entry is what was written")
    ok(#Added.edits(saved_list) == 0, "saved: edits is empty after it")
    Added.set(new_one, "defense", 200)
    local after = Added.fields(new_one)
    ok(after.attack == 100 and after.defense == 200, "saved: a change after it keeps what the file has")
end

-- --- random rounds ----------------------------------------------------------
do
    local FIELDS = {"name", "description", "attack", "defense", "type", "attribute", "level", "stars", "frame",
                    "tags", "effect", "trap_threshold", "monster_effects", "notes", "art", "thumbnail",
                    "art_transparent", "password", "drops", "opponents"}
    local VALUES = {
        name = function() return "Name " .. math.random(1, 9) end,
        description = function() return "Some text" end,
        attack = function() return math.random(0, 5000) end,
        defense = function() return math.random(0, 5000) end,
        type = function() return math.random(0, 23) end,
        attribute = function() return math.random(0, 5) end,
        level = function() return math.random(0, 12) end,
        stars = function() return list({math.random(0, 10), math.random(0, 10)}) end,
        frame = function() return math.random(0, 6) end,
        tags = function() return list({"one", "two"}) end,
        effect = function() return 1 end,
        trap_threshold = function() return 500 end,
        monster_effects = function() return list({{when = "summon"}}) end,
        notes = function() return "A note" end,
        art = function() return "images/a.png" end,
        thumbnail = function() return "images/t.png" end,
        art_transparent = function() return true end,
        password = function() return "12345678" end,
        drops = function() return false end,
        opponents = function() return true end,
    }
    local SETS = {
        stars = function(item) Added.set(item, "star1", 5) end,
        art_transparent = function(item) Added.set(item, "art_transparent", true) end,
    }
    math.randomseed(1234)
    for round = 1, 300 do
        local members, nulls = {copy = 1, id = "r" .. round}, {}
        for _, name in ipairs(FIELDS) do
            local roll = math.random(1, 4)
            if roll == 1 then members[name] = VALUES[name]()
            elseif roll == 2 then members[name], nulls[name] = false, true
            elseif roll == 3 then members[name] = false end
        end
        local item = Added.read(list({object(members, nulls)}))[1]
        local changed = FIELDS[math.random(1, #FIELDS)]
        if SETS[changed] then SETS[changed](item) else Added.set(item, changed, VALUES[changed]()) end
        local out = Added.fields(item)
        for _, name in ipairs(FIELDS) do
            if name ~= changed then
                ok(out[name] == members[name], string.format("random %d: %s is the entry's", round, name))
                ok(is_null(out, name) == (nulls[name] or false), string.format("random %d: %s null kept", round, name))
            end
        end
    end
end

print("editor added cards: ok")
