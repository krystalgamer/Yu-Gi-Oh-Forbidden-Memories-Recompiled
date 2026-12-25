-- The cards a mod adds: the "cards" entries of mod.json that have a "copy" and no "replace", as src/pc/cards/cards.c
-- reads them and src/pc/mods/mod_project.c writes them back. Each is a copy of a disc card with its entry's fields over
-- it; the editor keeps those fields as `given`, and Save writes them under mod.json's names.
local function is_object(value)
    local meta = type(value) == "table" and getmetatable(value)
    return type(value) == "table" and not (type(meta) == "table" and meta.__list)
end

return function(helpers)
    -- helpers: names, is_text, is_true, index_of, named, star, read_frame, base(id), number_of(value), letters(text),
    -- copied_from_base (the fields of a base a copy takes as of its place: project.lua COPIED_FROM_BASE)
    local Added = {}
    local names = helpers.names
    local is_text, is_true = helpers.is_text, helpers.is_true
    local index_of, named, star, read_frame = helpers.index_of, helpers.named, helpers.star, helpers.read_frame
    local base_of, number_of = helpers.base, helpers.number_of
    local copied_from_base = helpers.copied_from_base_of
    local COPIED_FROM_BASE = helpers.copied_from_base or {}

    -- The fields the editor keeps of an entry ("stars" in the file is star1 and star2 here).
    Added.FIELDS = {"name", "description", "attack", "defense", "level", "type", "attribute", "star1", "star2", "frame",
                    "tags", "effect", "art", "thumbnail", "art_transparent", "notes", "password", "drops", "opponents"}
    local NUMBER_KEYS = {"attack", "defense", "level"}
    local BOOLEAN_KEYS = {"drops", "opponents"}
    local DUPLICATE = "Another entry has its key"

    -- A whole number as cards.c reads one, nil for what is none.
    local function whole(value)
        local number = math.tointeger(tonumber(value))
        return number and number >= 0 and number < 1000000 and number or nil
    end

    -- The fields an entry states, as the editor keeps them: a field it leaves out is absent.
    local function read_given(entry)
        local given, stars = {}, entry.stars
        if is_text(entry.name) then given.name = entry.name end
        if is_text(entry.description) then given.description = entry.description end
        if is_text(entry.notes) then given.notes = entry.notes end
        for _, key in ipairs(NUMBER_KEYS) do
            local number = whole(entry[key])
            if number then given[key] = number end
        end
        if entry.type ~= nil then
            local value = index_of(names.types, entry.type, nil)
            if value ~= nil then given.type = value end
        end
        if entry.attribute ~= nil then
            local value = index_of(names.attributes, entry.attribute, nil)
            if value ~= nil then given.attribute = value end
        end
        if type(stars) == "table" then
            local first, second = index_of(names.stars, stars[1] or 0, nil), index_of(names.stars, stars[2] or 0, nil)
            if first ~= nil then given.star1 = first end
            if second ~= nil then given.star2 = second end
        end
        if entry.frame ~= nil then given.frame = read_frame(names, entry.frame) end
        if entry.tags ~= nil then
            given.tags = {}
            for _, tag in ipairs(type(entry.tags) == "table" and entry.tags or {}) do
                if is_text(tag) then given.tags[#given.tags + 1] = tag end
            end
        end
        if is_text(entry.effect) or math.type(entry.effect) == "integer" then given.effect = entry.effect end
        if is_text(entry.art) then given.art = entry.art end
        if is_text(entry.thumbnail) then given.thumbnail = entry.thumbnail end
        if entry.art_transparent ~= nil then given.art_transparent = is_true(entry.art_transparent) end
        if type(entry.password) == "string" or type(entry.password) == "number" then given.password = entry.password end
        for _, key in ipairs(BOOLEAN_KEYS) do
            if entry[key] ~= nil then given[key] = is_true(entry[key]) end
        end
        return given
    end

    -- The key cards.c knows an entry by: its "id" when that is a text not "", else its place from 0.
    local function key_of(entry, index)
        if type(entry.id) == "string" and entry.id ~= "" then return entry.id end
        return "entry-" .. index
    end

    -- Why the editor only shows an entry, or nil: what the game reads of it is not one card it may change.
    local function lock_of(entry, base)
        if not base then return "Its copy is no card of the disc" end
        if entry.count ~= nil and whole(entry.count) ~= 1 then return "It makes more than one card (\"count\")" end
        if entry.count_setting ~= nil then return "Its count comes from a setting (\"count_setting\")" end
        if entry.variant_permille ~= nil then return "It is a variant of its base (\"variant_permille\")" end
    end

    -- The first id the editor gives: after the disc's own cards (1 to 722).
    local FIRST_ID = 723

    -- The next id of a list. It is kept on the list itself, so an id is never given twice while the mod is open,
    -- even after its card left the list.
    local function next_id_of(list)
        return type(list) == "table" and list.next_id or FIRST_ID
    end

    -- The file's added cards, in its order: {key, base, at, entry, given, locked, id}. The place of a key counts every
    -- entry of the list, added or not, from 0 (`at`, as key_of reads it). Ids rise in the list's order, and only a card
    -- the game makes once has one.
    function Added.read(entries)
        local out, seen = {}, {}
        for at, entry in ipairs(type(entries) == "table" and entries or {}) do
            if is_object(entry) and entry.copy ~= nil and entry.replace == nil then
                local key, base = key_of(entry, at - 1), number_of(entry.copy)
                local item = {key = key, base = base, at = at - 1, entry = entry, given = read_given(entry), locked = lock_of(entry, base)}
                for _, other in ipairs(seen[key] or {}) do other.locked = other.locked or DUPLICATE end
                if seen[key] then item.locked = item.locked or DUPLICATE end
                seen[key] = seen[key] or {}
                seen[key][#seen[key] + 1] = item
                out[#out + 1] = item
            end
        end
        local id = FIRST_ID
        for _, item in ipairs(out) do
            if not item.locked then
                item.id, id = id, id + 1
            end
        end
        out.next_id = id
        return out
    end

    -- What mod.json calls the card: "mod:key:n", n its place in the entry's count (cards.c).
    function Added.text(item, mod)
        return mod .. ":" .. item.key .. ":1"
    end

    -- The item of a list by id or by text, nil for none: never a removed one, and a locked one has neither.
    function Added.by_id(list, id)
        for _, item in ipairs(type(list) == "table" and list or {}) do
            if not item.removed and not item.locked and item.id == id then return item end
        end
    end

    function Added.by_text(list, text, mod)
        if type(text) ~= "string" or type(mod) ~= "string" then return nil end
        for _, item in ipairs(type(list) == "table" and list or {}) do
            if not item.removed and not item.locked and Added.text(item, mod) == text then return item end
        end
    end

    -- The card as the game makes it: the base's values, the given ones over them, drops true and opponents false
    -- when left out, and the base's name for a name that is none.
    -- `copied_from_base(item)` (project.lua copy_base_of) is the base for the fields the game copies, when it
    -- is not the base as it is now: the snapshot of the copy's place in the "cards" list as the file has it --
    -- read at load, and again after every Save from the list it wrote (snapshots_from). Between an edit and
    -- its Save the copy keeps its last snapshot. nil: the base as it is.
    function Added.card(item)
        local out, base = {}, item.base and base_of(item.base) or {}
        -- The fields the game copies are the copied base's: the others are the base's now, as the game reads
        -- them after every entry (its name, its pictures). A copied field that is nil stays nil: the base's
        -- later value is never taken.
        local copied_base = copied_from_base and copied_from_base(item) or item.snapshot
        local copied = {}
        for _, key in ipairs(COPIED_FROM_BASE) do copied[key] = true end
        for key, value in pairs(base) do if not (copied_base and copied[key]) then out[key] = value end end
        for key, value in pairs(copied_base or {}) do out[key] = value end
        for key, value in pairs(item.given) do out[key] = value end
        -- A copy of no disc card has no base name: its key names it, never nil (the list writes it).
        if out.name == nil or out.name == "" then out.name = base.name or item.key end
        if out.drops == nil then out.drops = true end
        if out.opponents == nil then out.opponents = false end
        return out
    end

    -- The members Save writes of an added entry from the editor's fields (ModProject_AddedFields): every one it gives
    -- replaces the file's, so one the modder did not change keeps the file's own value.
    local WRITTEN = {"name", "description", "attack", "defense", "type", "attribute", "level", "stars", "frame", "tags",
                     "effect", "trap_threshold", "monster_effects", "notes", "art", "thumbnail", "art_transparent",
                     "password", "drops", "opponents"}

    -- A field put in an entry, nil to take it out (the base's again). A value the base has is kept all the same: the
    -- base may be another mod's. An entry the editor only shows takes nothing. The two stars are the file's "stars".
    function Added.set(item, field, value)
        if item.locked then return false end
        local name = (field == "star1" or field == "star2") and "stars" or field
        item.given[field] = value
        item.changed = item.changed or {}
        item.changed[name] = true
        item.touched = true
        return true
    end

    local function listed(items)
        local out = {}
        for i, value in ipairs(items) do out[i] = value end
        return setmetatable(out, {__list = true})
    end

    -- A changed field in mod.json's words, nil for none.
    local function changed_value(item, name)
        local given = item.given
        if name == "type" then return given.type ~= nil and named(names.types, given.type) or nil end
        if name == "attribute" then return given.attribute ~= nil and named(names.attributes, given.attribute) or nil end
        if name == "stars" then
            if given.star1 == nil and given.star2 == nil then return nil end
            local card = Added.card(item)
            return listed({star(names.stars, card.star1 or 0), star(names.stars, card.star2 or 0)})
        end
        if name == "frame" then
            if given.frame == nil then return nil end
            -- 0 is no frame of its own: the type's
            return given.frame == 0 and "Type" or (names.frame_words[given.frame] or given.frame)
        end
        if name == "tags" then return given.tags ~= nil and listed(given.tags) or nil end
        if name == "art_transparent" then return given.art_transparent and true or nil end
        return given[name]
    end

    -- The JSON fields for Save, under the names mod.json has them: a member the modder changed from `given`, every
    -- other as the entry has it (a null as false, named in the metatable's `__null`). A new card has no entry.
    function Added.fields(item)
        local out, nulls, changed = {}, {}, item.changed or {}
        local entry = not item.new and type(item.entry) == "table" and item.entry or nil
        local meta = entry and getmetatable(entry)
        for _, name in ipairs(WRITTEN) do
            if changed[name] or item.new then
                local value = changed_value(item, name)
                if value ~= nil then out[name] = value end
            elseif entry and entry[name] ~= nil then
                out[name] = entry[name]
                if type(meta) == "table" and type(meta.__null) == "table" and meta.__null[name] then nulls[name] = true end
            end
        end
        if next(nulls) then setmetatable(out, {__null = nulls}) end
        return out
    end

    local function is_taken(taken, key)
        if type(taken) == "function" then return taken(key) and true or false end
        return type(taken) == "table" and taken[key] ~= nil
    end

    -- A new card's key: the name's letters and digits in lower case, one "-" for what is between, 40 at most,
    -- "card" when nothing is left; "-2", "-3"... while one is taken.
    function Added.key_for(name, taken)
        local text = type(name) == "string" and name:lower() or ""
        local slug = text:gsub("[^a-z0-9]+", "-"):gsub("^%-+", ""):gsub("%-+$", ""):sub(1, 40):gsub("%-+$", "")
        if slug == "" then slug = "card" end
        -- "entry-<digits>" is how the game names a card without an id, by its place: never a key of the editor's
        if slug:match("^entry%-%d+$") then slug = "card-" .. slug end
        local key, n = slug, 2
        while is_taken(taken, key) do
            key, n = slug .. "-" .. n, n + 1
        end
        return key
    end

    local function keys_of(list)
        local taken = {}
        for _, item in ipairs(type(list) == "table" and list or {}) do taken[item.key] = true end
        return taken
    end

    -- A new card at the end of the list, a copy of disc card `base` with `name`: made and changed at once.
    function Added.new(list, base, name)
        local id = next_id_of(list)
        local item = {key = Added.key_for(name, keys_of(list)), base = base, given = {name = name},
                      new = true, touched = true, id = id}
        list.next_id = id + 1
        list[#list + 1] = item
        return item
    end

    -- A new card leaves the list; one of the file stays, marked removed for Save.
    function Added.remove(list, item)
        for at, each in ipairs(list) do
            if each == item then
                if item.new then
                    table.remove(list, at)
                else
                    item.removed, item.touched = true, true
                end
                return true
            end
        end
        return false
    end

    -- After a Save that worked, in place: a removed card leaves, and a saved one keeps its key and has as its entry
    -- the fields just written, so a later change keeps what the file has now.
    function Added.saved(list)
        local at = 1
        while at <= #list do
            local item = list[at]
            if item.removed then
                table.remove(list, at)
            else
                if item.touched then
                    item.entry = Added.fields(item)
                    item.new, item.changed, item.touched = nil, {}, nil
                end
                at = at + 1
            end
        end
        return list
    end

    -- What Save is given, in the list's order: a touched card, {key, copy (its base for a new one, else 0), fields,
    -- removed}. A copy of 0 keeps the file's own "copy".
    function Added.edits(list)
        local out = {}
        for _, item in ipairs(type(list) == "table" and list or {}) do
            if item.touched then
                out[#out + 1] = {key = item.key, copy = item.new and item.base or 0, fields = Added.fields(item),
                                 removed = item.removed}
            end
        end
        return out
    end

    return Added
end
