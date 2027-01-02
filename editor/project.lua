-- One mod being edited: the disc's cards with the mod's changes over them, the opponents' drops, and what Save
-- writes. It knows nothing of the screen; tests/pc/editor_project_test.lua runs it without the game.
local Project = {}
Project.__index = Project

-- The fields that are plain numbers, here and in mod.json.
local NUMBERS = {"attack", "defense", "level"}

-- The fields of a base a copy takes from it: its card as it is when the copy is made (cards.c add_entry reads
-- the base's stats, type, level and attribute, stars, frame, tags, trap threshold, monster and card effects,
-- and effect of it). A replace after the copy changes the base's card, not the copy's. As the editor keeps
-- them: a copy's snapshot of its place in the "cards" list as a file has it (read at load, and from what
-- each Save wrote), which an edit of the base does not change before that Save.
-- Left out, as the editor has them: the name and the description -- the copy's fall back to the retail name
-- of the disc card its base is (cards.c Cards_NameCodes), which a replace does not change: NOT modelled
-- here, a gap of its own -- and the model (cards.c copies it): the editor keeps no model field for an own
-- card, so there is none to copy.
local COPIED_FROM_BASE = {"attack", "defense", "level", "type", "attribute", "star1", "star2", "frame", "tags",
                          "effect", "trap_threshold", "monster_effects"}
Project.COPIED_FROM_BASE = COPIED_FROM_BASE

-- The opponents' pools, in the drops screen's order.
Project.DROP_POOLS = {"pow", "bcd", "tec"}
local DROP_POOLS = Project.DROP_POOLS

-- A deck is 40 cards, at most 3 of each: the game needs 14 different ones (tables.c DECK_POOL_MIN_CARDS).
Project.DECK_MIN_CARDS = 14

-- The names a pool may be written as (the game's own short and long ones).
local POOL_SPELLINGS = {
    pow = {"pow", "sa-pow", "s/a-pow"},
    bcd = {"bcd", "b-c-d", "b/c/d"},
    tec = {"tec", "sa-tec", "s/a-tec"},
}

-- A name the game would show: text that is not UTF-8 it leaves out.
local function is_text(value) return type(value) == "string" and value ~= "" and utf8.len(value) ~= nil end

-- Whether a value is a JSON object: a table that was no list in the file (`__list`, editor_data.c push_json).
local function is_object(value)
    local meta = type(value) == "table" and getmetatable(value)
    return type(value) == "table" and not (type(meta) == "table" and meta.__list)
end

-- Whether a JSON value is true to the game: true, or a number but 0 (json.c Json_Bool).
local function is_true(value) return value == true or (type(value) == "number" and value ~= 0) end

-- The whole number a JSON value is to the game, or nil: a text that is one counts, in decimals or with a "0x", and
-- nothing else is in it but spaces (json.c Json_Number: "50.0" and "5e1" are none).
local function number_in(value)
    if math.type(value) == "integer" then return value end
    if type(value) ~= "string" then return nil end
    local digits = value:match("^%s*[+-]?(%d+)%s*$") or value:match("^%s*[+-]?0[xX](%x+)%s*$")
    return digits and #digits < 16 and math.tointeger(tonumber(value)) or nil
end

-- "Blue-Eyes" is "blueeyes": names are compared as the game compares them, by their letters and digits.
local function letters(text)
    if type(text) ~= "string" then return "" end
    return (text:lower():gsub("[^a-z0-9]", "")) -- tables.c same_letters, duelists.c: a dash of any alphabet is none
end

-- Attributes and guardian stars are told apart by the letters of other alphabets too (attributes.c, stars.c).
local function all_letters(text)
    return (text:lower():gsub("[^a-z0-9\x80-\xFF]", ""))
end

-- The number of a type, an attribute or a star given by number or name; a name the disc does not have (another mod's)
-- stays as written, and what is neither a number nor a name is `fallback`.
local function index_of(names, value, fallback, same)
    same = same or letters
    if math.type(value) == "integer" then return value >= 0 and value < 1000 and value or fallback end
    if type(value) == "string" then
        for i, name in pairs(names) do
            if same(name) == same(value) then return i end
        end
        local number = math.tointeger(tonumber(value))
        if number then return number >= 0 and number < 1000 and number or fallback end
        if same(value) == "none" then return 0 end
        return utf8.len(value) and value or fallback
    end
    return fallback
end

-- The settings a mod declares in its own mod.json (mods.c setting_value reads a mod's "settings", each with
-- its "key"): the ones an entry's "setting" may name.
local function declared_settings(manifest)
    local out = {}
    for _, spec in ipairs(type(manifest) == "table" and type(manifest.settings) == "table" and manifest.settings or {}) do
        local key = type(spec) == "table" and spec.key
        if type(key) == "string" then out[key] = true end
    end
    return out
end

-- The monster types a mod declares in its own mod.json ("card_types": {"types": [{"id":, "name":}]},
-- cards.c: each name is the name of its id, so [letters(name)] = id, as type_names[id] is there): the game
-- knows a name as a monster type's only for a monster type id (Cards_IsMonsterType: 0..19, or 24..255 with
-- a name). The first magic type id ends the monsters (names.lua first_magic). The first declaration of a
-- name counts (Cards_TypeNamed returns the first match).
local function declared_types(manifest, first_magic)
    local out, seen = {}, {}
    local section = type(manifest) == "table" and manifest.card_types
    local types = type(section) == "table" and section.types
    for _, spec in ipairs(type(types) == "table" and types or {}) do
        local id, name = type(spec) == "table" and spec.id, type(spec) == "table" and spec.name
        if math.type(id) == "integer" and id >= 0 and id < 256 and
           (id < first_magic or id > first_magic + 3) and type(name) == "string" and name ~= "" and not seen[letters(name)] then
            seen[letters(name)] = true
            -- By its letters, the id (type_named, type_of) ...
            out[letters(name)] = id
            -- ... and in the file's order, its name (the Rituals tab's ritual_type_ok).
            out[#out + 1] = name
        end
    end
    return out
end

-- `game` is yfm.cards, `names` names.lua, `pools` the pools the editor works with (main.lua joins yfm.pools and
-- pools.lua: names, count, disc, apply, edit_for, same). `folder` is where the mod is or will be, `manifest` its
-- mod.json as yfm.project.read gives it, or nil for a new one. `rules` is the added cards' rules to use, nil to
-- make them from Project.Added (main.lua sets it): a caller that has them already (snapshots_from) passes them,
-- so a walk of a written list never depends on the global.

local INFO = {"author", "version", "description"} -- a mod's own texts, beside its name

function Project.new(game, names, folder, name, manifest, pools, rules) -- mod_id() is the folder's, or mod.json's "id"
    local self = setmetatable({game = game, names = names, folder = folder, name = name, file_name = name, touched = {}, written = {}, entries = {},
                               changed = {}, disc_cards = {}, by_name = nil, is_new = manifest == nil, manifest = manifest,
                               pools = pools, disc_pools = {}, drop_pools = {}, pool_file = {drops = {}, decks = {}},
                               pool_states = {}, pool_reach = {}, fixed_states = {},
                               fusion_file = {}, fusion_screen = {}, fusion_written = {}, fusion_unread = {},
                               equip_file = {}, equip_screen = {}, equip_written = {}, card_effects = {}, effect_text = {}, card_notes = {}, card_pictures = {}, trap_points = {}, trap_table = {}, bonus_edits = {}, effect_lists = {}, file_members = {}, member_edits = {},
                               ritual_file = {}, ritual_screen = {}, ritual_dropped = {}, ritual_entries = 0,
                               password_file = {}, password_of = {}, password_own = {}, password_written = {}, password_lock = false,
                               info = {}, info_edits = {}, duelist_name_edits = {}, duelist_face_edits = {}, duelist_removed = {}, duelist_adds = {},
                               declared = declared_settings(manifest),
                               monster_types = declared_types(manifest, names.first_magic or 20)}, Project)
    -- The added cards' rules (main.lua sets Project.Added), made with the helpers this file has: given, they
    -- are the caller's (another project's, of the same editor's Lua).
    local helpers = self:added_helpers()
    self.added_rules = rules or (Project.Added and Project.Added(helpers) or nil)
    self.added = {}
    if manifest then
        self.manifest_id = manifest.id
        self.name = is_text(manifest.name) and manifest.name or name
        for _, key in ipairs(INFO) do
            local value = manifest[key]
            self.info[key] = type(value) == "number" and tostring(value) or is_text(value) and value or nil
        end
        self.added = self:snapshot_walk(manifest.cards, self.added_rules)
        self.file_name = self.name
        for _, name in ipairs(Project.MEMBERS) do self.file_members[name] = manifest[name] or nil end
        self:read_members()
        self:read_drops(manifest.drops)
        self:read_fusions(manifest.fusions)
        self:read_rituals(manifest.rituals)
        self:read_decks(manifest.decks)
        self:read_equips(manifest.equips)
        self:read_duelists(manifest.duelists)
        self:read_passwords(manifest.passwords)
    end
    return self
end

-- The "cards" walk of Project.new, `rules` being added_rules (nil: no added cards read): the entries in
-- file order, as the game reads them, and the added cards of the list, each copy with the snapshot of its
-- base as of its place. The returns are the list, never the project: a Save's written list is walked
-- with the project's own rules, without a second project.
function Project:snapshot_walk(entries, rules)
    -- The copies are made from their base as the entries before them left it (cards.c add_entry, in file
    -- order): a replace after a copy does not reach the copy. The last replace of each card is found first,
    -- and a copy before it keeps a snapshot of the base's copied fields (COPIED_FROM_BASE) as of its place.
    -- The snapshots are keyed by Added.read's `at`: the entry's place from 0.
    entries = type(entries) == "table" and entries or {}
    local last_replace, snapshots = {}, {}
    for at, entry in ipairs(entries) do
        local id = type(entry) == "table" and entry.replace ~= nil and self:number_of(entry.replace)
        -- From 0, as Added.read's `at` (key_of): one convention on both sides.
        if id then last_replace[id] = at - 1 end
    end
    for at, entry in ipairs(entries) do
        if type(entry) == "table" then
            local id = entry.replace ~= nil and self:number_of(entry.replace)
            if id then self:read_entry(id, entry)
            else
                -- A variant is no copy of the first pass: the game applies it in the second, after every
                -- replace (cards.c entry_pass), so it takes the final values. (lock_of locks every
                -- variant too, so the snapshot would not reach it either way: this is the rule, not
                -- the only defence.)
                local base = entry.copy ~= nil and entry.variant_permille == nil and self:number_of(entry.copy)
                -- Keyed and compared by the file index as Added.read has it: the place from 0 (key_of).
                if base and last_replace[base] and last_replace[base] > at - 1 then
                    snapshots[at - 1] = {}
                    for _, key in ipairs(COPIED_FROM_BASE) do
                        -- Each from its store: the effect is the card it plays as, which is the base
                        -- itself when none says (cards.c Cards_EffectId), never nil; the threshold and
                        -- the effects are not fields of the card (trap_points, effect_lists).
                        snapshots[at - 1][key] = (key == "effect" and self:effect_of(base))
                            or (key == "trap_threshold" and self:trap_of(base))
                            or (key == "monster_effects" and self:monster_effects(base))
                            or self:card(base)[key]
                    end
                end
            end
        end
    end
    local added = rules and rules.read(entries) or {}
    -- Also a locked copy (one the game makes several of, or a variant of a mod's card): the game
    -- makes it in pass 0 at its place. A variant has no snapshot at all (the walk leaves it out).
    for _, item in ipairs(added) do
        if snapshots[item.at] then item.snapshot = snapshots[item.at] end
    end
    return added
end

function Project:disc(id)
    local card = self.disc_cards[id]
    if not card then
        card = self.game.disc(id)
        if card then card.frame, card.tags = 0, false end -- left out of the entry, as every disc card's
        self.disc_cards[id] = card
    end
    return card
end

-- The disc card a "replace" names: its number, or its name. As Cards_Named reads one (cards.c): a number as
-- it is, a text only when it is all digits (" 4 ", "+4", "0x4" and "4.0" name no card).
function Project:number_of(value)
    if type(value) == "number" then
        local id = math.tointeger(value)
        return id and id >= 1 and id <= self.game.count and id or nil
    end
    if type(value) ~= "string" then return nil end
    if value:match("^%d+$") then
        local id = math.tointeger(tonumber(value))
        return id and id >= 1 and id <= self.game.count and id or nil
    end
    if value:find(":", 1, true) then return nil end -- a mod's card, by its identity (cards.c Cards_Named)
    if not self.by_name then
        self.by_name = {}
        for i = self.game.count, 1, -1 do self.by_name[letters(self:disc(i).name)] = i end
    end
    return self.by_name[letters(value)]
end

-- A card a pool or a fixed deck names: a number as it is, a text the mod's own cards know as its id (added_cards), else
-- what number_of makes of it.
function Project:pool_card(value)
    if math.type(value) == "integer" then return value end
    local item = self.added_rules and self.added_rules.by_text(self.added, value, self:mod_id())
    return item and item.id or self:number_of(value)
end

-- Whether a card of a pool is one the game knows: a disc card, or one the mod adds.
function Project:pool_has(card)
    if math.type(card) ~= "integer" then return false end
    if card >= 1 and card <= self.game.count then return true end
    return self.added_rules ~= nil and self.added_rules.by_id(self.added, card) ~= nil
end

-- Whether `table_[name]` was a JSON null in the file: it reaches Lua as false, as JSON false does, and the file's
-- metatable keeps the nulls' names (`__null`, editor_data.c push_json). A table made by a script has none.
local function is_null(table_, name)
    local meta = getmetatable(table_)
    return type(meta) == "table" and type(meta.__null) == "table" and meta.__null[name] == true
end

-- A "frame" as names.frames counts them, 0 for none: by its word, its color or its number from 0 (cards.c choice). One
-- the game does not know stays as written.
local function read_frame(names, value)
    local number = math.tointeger(tonumber(value))
    if number then return number >= 0 and number < #names.frame_words and number + 1 or 0 end
    for _, words in ipairs({names.frame_words, names.frame_colors}) do
        for i, word in ipairs(words) do if letters(word) == letters(value) then return i end end
    end
    return is_text(value) and value or 0
end

-- "tags" as the screen writes them, words with commas between: "" for none, "[]" for an entry that clears them.
function Project.tags_text(tags) return not tags and "" or #tags == 0 and "[]" or table.concat(tags, ", ") end

local TAG_MAX = 31 -- bytes of a tag (cards.c MAX_TAG_LENGTH); a longer one the game leaves out
function Project.read_tags(text)
    if text:match("^%s*%[%s*%]%s*$") then return {} end
    local out, seen = {}, {}
    for word in text:gmatch("[^,]+") do
        word = word:match("^%s*(.-)%s*$")
        while #word > TAG_MAX do word = word:sub(1, utf8.offset(word, -1) - 1) end
        if word ~= "" and not seen[word] then seen[word], out[#out + 1] = true, word end
    end
    return #out > 0 and out
end

-- The highest ATK a trap of `effect` stops when the card says nothing: the mod's "trap_thresholds", else the disc's. nil
-- for an effect that destroys no attacker.
Project.TRAP_MAX = 65535
function Project:trap_default(effect)
    return self.names.attack_traps[effect] and (self.trap_table[effect] or self.names.attack_traps[effect])
end

-- What the card says of it (cards.c "trap_threshold"), nil for nothing or for what the game does not take.
function Project:trap_of(id)
    local points = self.trap_points[id]
    return math.type(points) == "integer" and points >= 0 and points <= Project.TRAP_MAX and points or nil
end

function Project:is_attack_trap(id)
    return self:type_of(id) == self.names.trap_type and self:trap_default(self:effect_of(id)) ~= nil
end

-- The modder's own words on a card, which the game does not read: of several entries all, a line between (cards.c add_notes).
function Project:notes(id) return self.card_notes[id] or "" end

-- Its pictures as the entries have them (not to be changed): {big = , small = , big_see_through = , small_see_through = }.
-- A card of no entry has none. read_entry keeps the entry's "art", "thumbnail" and "art_transparent" (card_pictures).
function Project:art(id)
    local pictures, art = self.card_pictures[id], {}
    if not pictures then return art end
    local clear = pictures.transparent == true
    if pictures.art then
        art.big, art.big_see_through, art.small, art.small_see_through = pictures.art, clear, pictures.art, clear
    end
    if pictures.thumbnail then art.small, art.small_see_through = pictures.thumbnail, clear end
    return art
end

-- What the mod makes a monster do, a list of the entry's objects ({} takes an earlier mod's away), or nil when it says
-- nothing. Not to be changed: set gives another list.
function Project:monster_effects(id) return self.effect_lists[id] end

function Project:read_entry(id, entry)
    local card, disc = self:edit(id), self:disc(id)
    -- An entry of notes alone changes nothing of the card (cards.c notes_only).
    local only_notes = entry.notes ~= nil
    for key in pairs(entry) do only_notes = only_notes and (key == "replace" or key == "notes" or key == "id") end
    -- A later entry's name and description take an earlier one's place whether it gives them or not: left out (or
    -- empty) the disc's come back (cards.c add_entry: names[id] = name && *name ? ... : NULL).
    if not only_notes then
        card.name = is_text(entry.name) and entry.name or disc.name
        card.description = is_text(entry.description) and entry.description or disc.description
    end
    for _, key in ipairs(NUMBERS) do
        local value = math.tointeger(tonumber(entry[key]))
        if value and value >= 0 and value < 1000000 then card[key] = value end
    end
    card.type = index_of(self.names.types, entry.type, card.type)
    -- The card it plays as (Cards_EffectId): what the equip rules read it for too (Tables_Equip). A card's name counts,
    -- as the game reads it (Cards_Reference). Kept apart from the card's fields, with what the file wrote for it.
    local effect = self:number_of(entry.effect)
    if effect then self.card_effects[id] = effect end
    if effect or not self.card_effects[id] then
        self.effect_text[id] = (is_text(entry.effect) or math.type(entry.effect) == "integer") and entry.effect or nil
    end
    card.attribute = index_of(self.names.attributes, entry.attribute, card.attribute, all_letters)
    if type(entry.stars) == "table" then
        card.star1 = index_of(self.names.stars, entry.stars[1] or 0, card.star1, all_letters)
        card.star2 = index_of(self.names.stars, entry.stars[2] or 0, card.star2, all_letters)
    end
    if is_text(entry.notes) then self.card_notes[id] = (self.card_notes[id] and self.card_notes[id] .. "\n" or "") .. entry.notes end
    -- "monster_effects" (monster_effects.c MonsterEffects_ReadEx): a list, or a null for none; what is neither leaves the
    -- earlier entry's. Each effect is kept as the file has it, one the game refuses too.
    local list = entry.monster_effects
    if type(list) == "table" and not is_object(list) then self.effect_lists[id] = list
    elseif is_null(entry, "monster_effects") then self.effect_lists[id] = {} end
    -- A null, which takes an earlier mod's away, is kept as false; so is a number or a text the game does not take, as it is.
    local points = entry.trap_threshold
    local before = self.trap_points[id]
    if is_text(points) or math.type(points) == "integer" or is_null(entry, "trap_threshold") then
        self.trap_points[id] = points
        if points and before ~= nil and not self:trap_of(id) then self.trap_points[id] = before end -- refused: the earlier stays
    end
    if entry.frame ~= nil then card.frame = read_frame(self.names, entry.frame) end
    if entry.tags ~= nil then -- what is no list of words clears them, as the game reads it
        card.tags = {}
        for _, tag in ipairs(type(entry.tags) == "table" and entry.tags or {}) do
            if is_text(tag) then card.tags[#card.tags + 1] = tag end
        end
    end
    -- Its "password", which the mod's "passwords" go over (file_shop).
    if not only_notes then
        self.password_own[id] = entry
        -- Its pictures, the last such entry's alone: one that names none gives the card the disc's back (cards.c
        -- art_handles). "art" is the big one and the small, "thumbnail" the small over it; an empty text or a value that
        -- is no text is none, as the game takes it, and "art_transparent" is true as it reads it (Json_Bool).
        local art = is_text(entry.art) and entry.art or nil
        local thumbnail = is_text(entry.thumbnail) and entry.thumbnail or nil
        local clear = is_true(entry.art_transparent)
        if art or thumbnail or clear then
            self.card_pictures[id] = {art = art, thumbnail = thumbnail, transparent = clear}
        else
            self.card_pictures[id] = nil
        end
    end
    self.changed[id] = self:differs(card, disc) or nil
end

-- The card as the mod has it (not to be changed: set does that).
function Project:card(id) return self.entries[id] or self:disc(id) end

-- The card of an id: a disc card with the mod's changes (card), or one the mod adds (added_card of its item),
-- nil for an id neither has.
function Project:card_of_id(id)
    if math.type(id) ~= "integer" then return nil end
    if id >= 1 and id <= self.game.count then return self:card(id) end
    local item = self.added_rules and self.added_rules.by_id(self.added, id)
    return item and self:added_card(item) or nil
end

function Project:edit(id)
    local card = self.entries[id]
    if not card then
        card = {}
        for key, value in pairs(self:disc(id)) do card[key] = value end
        self.entries[id] = card
    end
    return card
end

function Project:differs(card, disc)
    for key, value in pairs(disc) do
        -- The password and price are the mod's "passwords", not the card's fields (password_changed).
        if key ~= "password" and key ~= "price" and card[key] ~= value then return true end
    end
    return false
end

-- Whether `table_[name]` was a JSON null in the file: it reaches Lua as false, as JSON false does, and the file's
-- metatable keeps the nulls' names (`__null`, editor_data.c push_json). A table made by a script has none.
local function is_null(table_, name)
    local meta = getmetatable(table_)
    return type(meta) == "table" and type(meta.__null) == "table" and meta.__null[name] == true
end

local function same(a, b)
    if type(a) ~= "table" or type(b) ~= "table" then return a == b end
    for key, value in pairs(a) do
        if not same(value, b[key]) then return false end
    end
    for key in pairs(b) do
        if a[key] == nil then return false end
    end
    return true
end

-- The fields whose change can change an equip answer: the type (type_of, kind_changed: a card made an
-- Equip or no more). What else feeds an equip answer is not a card's field the screen sets: the card it plays
-- as ("effect") is read from the entry, and set refuses it (file-only); base is the disc's ("base": base_of reads self:disc, never
-- a mod's card); a name is no target the game matches (number_of and type_named read the disc's names, not a
-- mod's); and attack, defense, level, attribute and stars are read by no equip answer.
local EQUIP_FIELDS = {type = true}

-- Whether a card is touched: Save writes it (touch sets this when its fields differ from the file's), so its
-- entries are folded into one, after the copies of it. A copy's snapshot is the file's values only while
-- this is false (copy_base_of).
function Project:is_touched(id)
    return self.touched[id] == true
end

-- Runs `change` on a card: what is then unsaved is told from what the mod's file holds.
-- `equip` says the change can change an equip answer -- a field of EQUIP_FIELDS -- and then the equips are
-- read again: the file's entries against the mod's cards (one of a card that is no equip any more is not read,
-- one of a card made an equip is: read_equips), and the tables and what Save would write (equip_touched).
-- Otherwise they are left as they are: a name or attack typed in is no reason to re-read them all.
function Project:touch(id, change, equip)
    self.written[id] = self.written[id] or self:fields(id)
    local type_, effect = self:type_of(id), self:effect_of(id)
    change()
    self.changed[id] = self.entries[id] and self:differs(self.entries[id], self:disc(id)) or nil
    self.touched[id] = not same(self:fields(id), self.written[id]) or nil
    if equip then
        self.equip_reads = (self.equip_reads or 0) + 1
        self:read_equips(self.equip_items)
        self:equip_touched()
    end
    -- The rituals read a card's type and its "effect": read again only when one of them changed
    -- (a name or a number typed leaves them as they were).
    if self:type_of(id) ~= type_ or self:effect_of(id) ~= effect then
        -- The file's entries are read again, as opening the mod reads them (a card made no ritual
        -- drops its entries), and the screen's changes with them.
        self:read_rituals(self.ritual_items)
        self:ritual_touched()
    end
end

function Project:set(id, key, value)
    if key == "effect" then return self:set_effect(id, value) end
    if key == "notes" then return self:touch(id, function() self.card_notes[id] = value:find("%S") and value or nil end) end
    if key == "monster_effects" then return self:touch(id, function() self.effect_lists[id] = value end) end
    if key == "trap_threshold" then -- nil for the effect's own
        if value and value > Project.TRAP_MAX then value = Project.TRAP_MAX end
        return self:touch(id, function() self.trap_points[id] = value end)
    end
    -- The password and the price are under "passwords" (set_password).
    if key == "password" or key == "price" then return self:set_password(id, key, value) end
    if key == "tags" then value = Project.read_tags(value) end
    if self:card(id)[key] == value then return end
    self:touch(id, function() self:edit(id)[key] = value end, EQUIP_FIELDS[key] == true)
end

-- Its picture: "art" (the big one and the small) or "thumbnail" (the small over it), a text or nil for none. It goes
-- through touch as set does, so the card is marked for Save; setting "art" keeps a thumbnail that is there, and with
-- neither left the see-through flag goes too.
function Project:set_art(id, part, path)
    if part ~= "art" and part ~= "thumbnail" then return end
    self:touch(id, function()
        local pictures = self.card_pictures[id] or {}
        pictures[part] = is_text(path) and path or nil
        if not pictures.art and not pictures.thumbnail then pictures = nil end
        self.card_pictures[id] = pictures
    end)
end

-- Whether the picture's see-through parts stay see-through: nothing when the card has no picture of its own.
function Project:set_art_transparent(id, on)
    local pictures = self.card_pictures[id]
    if not pictures or not (pictures.art or pictures.thumbnail) then return end
    self:touch(id, function() pictures.transparent = not not on end)
end

-- The card this one plays as, its own when `effect` is the one it has with no "effect" in the mod.
function Project:set_effect(id, effect)
    if self:effect_of(id) == effect and self.card_effects[id] then return end
    self:touch(id, function()
        self.card_effects[id], self.effect_text[id] = nil, nil
        if self:effect_of(id) ~= effect then self.card_effects[id] = effect end
    end, true)
end

-- The disc's cards whose effect a Magic, Trap or Ritual card may have: those of its type, as the game plays one by the
-- type its effect has on the disc (Cards_RetailType). None for a monster or an equip, which play by their own rules.
function Project:effects_for(id)
    local type_, out = self:type_of(id), {}
    if math.type(type_) ~= "integer" or type_ < self.names.first_magic or type_ >= self.names.equip_type then return out end
    for other = 1, self.game.count do
        if self:disc(other).type == type_ then out[#out + 1] = other end
    end
    return out
end

-- What the mod says of itself: its "name", and its "author", "version" and "description", "" for one it has not.
function Project:about(key)
    if key == "name" then return self.name end
    return self.info_edits[key] or self.info[key] or not self.info[key] and key == "version" and self.is_new and "1.0" or ""
end

-- A text the same as the file's is no edit, and a mod is never without a name.
function Project:set_about(key, text)
    if key == "name" then
        if not is_text(text) then return end
        self.info_edits.name = text ~= self.file_name and text or nil
        self.name = text
    else
        self.info_edits[key] = text ~= (self.info[key] or self.is_new and key == "version" and "1.0" or "") and text or nil
    end
end

-- --- the members of mod.json written whole ----------------------------------
--
-- The tables of the game's numbers ("limits" and the like): read and set as the file's own value, which is never changed in
-- place, and written where the file has it (mod_project.c ModProject_Members). What the editor does not know of one stays in
-- it, for the value set is the file's with a change (editor/numbers.lua).
Project.MEMBERS = {"limits", "chest_overflow", "equip_bonus_default", "trap_thresholds", "starter", "starter_pools", "guardian_stars", "packs", "tower", "data", "ui", "ai_levels"}

function Project:member(name)
    local edit = self.member_edits[name]
    if edit == nil then return self.file_members[name] end
    return edit or nil
end

function Project:set_member(name, value)
    if value == nil then value = false end
    self.member_edits[name] = nil
    if not same(value, self.file_members[name] or false) then self.member_edits[name] = value end
    self:read_members()
end

-- What a member names one of the mod's own cards by: its text, "mod-id:key:1". nil for a disc card, which the member's
-- rules write as they always did (its name where the game finds it by that, else its number).
function Project:own_text(id)
    if math.type(id) ~= "integer" or id <= self.game.count or not self.added_rules then return nil end
    local item = self.added_rules.by_id(self.added, id)
    return item and self.added_rules.text(item, self:mod_id()) or nil
end

-- The card a member's value names: one of the mod's own by its text, else the disc's (number_of). A bare number past the
-- disc's cards is none: the ids the editor gives the own cards are its own.
function Project:member_card(value)
    local item = type(value) == "string" and self.added_rules and self.added_rules.by_text(self.added, value, self:mod_id())
    return item and item.id or self:number_of(value)
end

-- What else of the editor goes by them: what an equip adds with no entry, and the ATK a trap stops.
function Project:read_members()
    self.bonus_default = self:bonus_points(self:member("equip_bonus_default"))
    self.trap_table = {}
    for _, member in ipairs(self:members_in_order(self:member("trap_thresholds"))) do
        local trap, points = self:number_of(member[1]), member[2]
        if trap and math.type(points) == "integer" and points >= 0 and points <= Project.TRAP_MAX then self.trap_table[trap] = points end
    end
    self:equip_touched()
end

-- The card back as the disc has it; its notes are the modder's, and stay.
function Project:reset(id)
    if self:bonus_changed(id) then self:set_equip_bonus(id) end
    self:touch(id, function()
        self.entries[id], self.card_effects[id], self.effect_text[id] = nil, nil, nil
        self.trap_points[id], self.effect_lists[id], self.card_pictures[id] = nil, nil, nil
        self:password_touched(id)
    end, true)
end

function Project:is_changed(id)
    return self.changed[id] == true or self.card_effects[id] ~= nil or self.effect_text[id] ~= nil or self.trap_points[id] ~= nil or
        self.effect_lists[id] ~= nil or self.card_pictures[id] ~= nil or self:password_changed(id) or self:bonus_changed(id)
end
function Project:unsaved() return next(self.touched) ~= nil or next(self.info_edits) ~= nil or next(self.drop_pools) ~= nil or #self:fusion_edits() > 0 or
    #self:equip_edits() > 0 or #self:bonus_cards() > 0 or next(self.member_edits) ~= nil or #self:ritual_edits() > 0 or self:ritual_incomplete() or self:duelist_unsaved() or
    next(self.password_written) ~= nil or self:added_touched() end

-- Whether the rituals are what is unsaved: a ritual change Save writes, or one it cannot write yet.
function Project:ritual_unsaved() return #self:ritual_edits() > 0 or self:ritual_incomplete() end

local function named(names, value) return names[value] or value end

-- A star as the FM Editor writes it: none is 0.
local function star(names, value) return value == 0 and 0 or named(names, value) end

-- What mod.json holds for a card: the fields that are not the disc's.
function Project:fields(id)
    local card, disc, out = self:card(id), self:disc(id), {}
    if card.name ~= disc.name then out.name = card.name end
    if card.description ~= disc.description then out.description = card.description end
    for _, key in ipairs(NUMBERS) do
        if card[key] ~= disc[key] then out[key] = card[key] end
    end
    if card.type ~= disc.type then out.type = named(self.names.types, card.type) end
    if card.attribute ~= disc.attribute then out.attribute = named(self.names.attributes, card.attribute) end
    -- A card made a monster without "stars" would get default ones in the game: written, they stay as shown.
    local made = card.type ~= disc.type and self:is_monster(card) and not self:is_monster(disc)
    if made or card.star1 ~= disc.star1 or card.star2 ~= disc.star2 then
        out.stars = {star(self.names.stars, card.star1), star(self.names.stars, card.star2)}
    end
    if card.frame ~= 0 then out.frame = self.names.frame_words[card.frame] or card.frame end
    if card.tags then out.tags = card.tags end
    out.trap_threshold, out.notes, out.monster_effects = self.trap_points[id], self.card_notes[id], self.effect_lists[id]
    -- Its pictures are fields too, so a change of another field keeps them: the C writer takes no fraction, and a
    -- false art_transparent is written as null, so it is given only when true.
    local pictures = self.card_pictures[id]
    if pictures then
        out.art, out.thumbnail = pictures.art, pictures.thumbnail
        if pictures.transparent then out.art_transparent = true end
    end
    out.effect = self.effect_text[id] or self.card_effects[id] -- as the file wrote it, until the screen changes it
    return out
end

function Project:is_monster(card)
    return math.type(card.type) ~= "integer" or card.type < self.names.first_magic or card.type > 23
end

-- --- the cards' passwords and prices -----------------------------------------
--
-- A disc card's password and price are not its "cards" entry's: they go in the mod's top-level
-- "passwords" table, as the FM Editor writes them (manifest.py build_passwords), and the game reads
-- them there (tables.c read_passwords): {"<the card's disc name>": {"password": "08124921",
-- "starchips": 100}}. The card shows what the table makes of it (`password` a text of digits, "" for
-- none, `price` a number), over the disc's own (yfm.cards.disc, whatever mods this run has).
--
-- `password_file` is each entry of the file in its order: {name =, all =, card = the card it names (nil for all, or for
-- one the disc lacks), entry =}; `password_of` its entries by card, and "all"'s; `password_written` the cards whose
-- values the screen made others than the file's. Save writes only those, and C keeps the rest as it was.

-- The most a price is: the save's SAVE_DATA_STARCHIP_MAX (mem_card.h, tables.c STARCHIP_MAX).
Project.PRICE_MAX = 999999

-- A "password" member as the game reads it (tables.c read_shop_password): eight digits, "" for none (a null, or an
-- empty text), a text or number of up to eight digits with its zeros in front, "card number" the card's own; or
-- nil for one it refuses. A "cards" entry's has no "card number" (cards.c read_password): no `id`.
local function read_password(entry, id)
    local value = entry.password
    if is_null(entry, "password") or value == "" then return "" end
    if id and type(value) == "string" and letters(value) == "cardnumber" then return string.format("%08d", id) end
    if type(value) == "string" and #value <= 8 and value:find("^%d+$") then return string.format("%08d", tonumber(value)) end
    if math.type(value) == "integer" and value >= 0 and value <= 99999999 then return string.format("%08d", value) end
end

-- A price as the game reads it (tables.c read_shop_entry, Tables_PasswordShop), or nil: "starchips" alone when the
-- entry has both, even one the game refuses; a percent of the disc's price is rounded, and never down to free.
local function read_price(entry, disc)
    local price, percent = entry.starchips, entry.starchips_percent
    if price ~= nil then return math.type(price) == "integer" and price >= 0 and price <= Project.PRICE_MAX and price or nil end
    if math.type(percent) ~= "integer" or percent < 0 or percent > 1000 then return nil end
    local value = (disc * percent + 50) // 100
    if value == 0 and disc > 0 and percent > 0 then value = 1 end
    return math.min(value, Project.PRICE_MAX)
end

-- The manifest's "passwords", and what it makes of each card. One that is no object is locked: nothing is read of it,
-- and Save writes nothing there.
function Project:read_passwords(passwords)
    self.password_lock = passwords ~= nil and not is_object(passwords)
    for _, member in ipairs(self.password_lock and {} or self:members_in_order(passwords)) do
        local all = letters(member[1]) == "all"
        local card = not all and self:number_of(member[1]) or nil
        self:add_password_entry({name = member[1], all = all, card = card, entry = member[2]})
    end
    for id = 1, self.game.count do
        local disc, password, price = self:disc(id), self:file_shop(id)
        if password ~= disc.password or price ~= disc.price then
            local card = self:edit(id)
            card.password, card.price = password, price
        end
    end
end

function Project:add_password_entry(each)
    self.password_file[#self.password_file + 1] = each
    local key = each.all and "all" or each.card
    if not key or not is_object(each.entry) then return end -- as the game leaves it out
    self.password_of[key] = self.password_of[key] or {}
    table.insert(self.password_of[key], each.entry)
end

-- A card's password and price as the file makes them: "all"'s, then its own entries in the file's order, over the
-- password of its "cards" entry (the last one) and the disc's. `others` leaves its own of "passwords" out.
function Project:file_shop(id, others)
    local disc = self:disc(id)
    local password, price = self.password_own[id] and read_password(self.password_own[id]) or disc.password, disc.price
    for _, entries in ipairs({self.password_of.all or {}, not others and self.password_of[id] or {}}) do
        for _, entry in ipairs(entries) do
            password = read_password(entry, id) or password
            price = read_price(entry, disc.price) or price
        end
    end
    return password, price
end

-- Whether the mod, its file or the screen, gives the card another password or price than the disc's.
function Project:password_changed(id)
    local card, disc = self:card(id), self:disc(id)
    return card.password ~= disc.password or card.price ~= disc.price
end

function Project:password_locked() return self.password_lock end

-- The first other card with this card's password, which the Password screen gives to the lower number alone.
function Project:password_twin(id)
    local password = self:card(id).password
    for other = 1, password ~= "" and self.game.count or 0 do
        if other ~= id and self:card(other).password == password then return other end
    end
end

-- Whether the card's password or price is not the file's: what Save is to write.
function Project:password_touched(id)
    local card, password, price = self:card(id), self:file_shop(id)
    self.password_written[id] = not self.password_lock and (card.password ~= password or card.price ~= price) or nil
end

-- A password (up to eight digits, "" for none) or a price from the screen; false when it is not one, or "passwords" is
-- locked.
function Project:set_password(id, key, value)
    if self.password_lock then return false end
    if key == "password" then
        if type(value) ~= "string" then return false end
        value = read_password({password = value:find("^%d*$") and value or false}, id)
        if not value then return false end
    elseif math.type(value) ~= "integer" or value < 0 or value > Project.PRICE_MAX then return false end
    if self:card(id)[key] == value then return true end
    self:edit(id)[key] = value
    self:password_touched(id)
    return true
end

-- What Save hands C, in card order: {card =, name = the text a new entry is written under, keys = the texts the file
-- has the card under, password = a text, price = a number}; each of the two nil when the screen left it as the file
-- has it, and false when the file without the card's own entries gives it (it is taken out).
function Project:password_edits()
    local out, keys = {}, {}
    if next(self.password_written) == nil then return out end
    for _, each in ipairs(self.password_file) do
        if each.card then
            keys[each.card] = keys[each.card] or {}
            table.insert(keys[each.card], each.name)
        end
    end
    for id in pairs(self.password_written) do
        local card, name = self:card(id), self:disc(id).name
        if self:number_of(name) ~= id then name = tostring(id) end -- two cards of one name: the first has it
        local edit = {card = id, name = name, keys = keys[id] or {}}
        local password, price = self:file_shop(id)
        local other_password, other_price = self:file_shop(id, true)
        if card.password ~= password then edit.password = card.password ~= other_password and card.password end
        if card.price ~= price then edit.price = card.price ~= other_price and card.price end
        out[#out + 1] = edit
    end
    table.sort(out, function(a, b) return a.card < b.card end)
    return out
end

-- After a Save the entries are the file's as C wrote it (mod_project.c add_passwords): a card's changed members out of
-- each of its entries, the new ones in its last, one left with nothing out, and a new one at the end.
function Project:password_saved(edits)
    local file, by_card, last = self.password_file, {}, {}
    for _, edit in ipairs(edits) do by_card[edit.card] = edit end
    for at, each in ipairs(file) do if each.card then last[each.card] = at end end
    self.password_file, self.password_of, self.password_written = {}, {}, {}
    local function add(each, edit, is_last)
        local entry, order, nulls = {}, {}, {}
        local function put(name, value)
            if entry[name] == nil then entry[name], order[#order + 1] = value, name end
        end
        for _, member in ipairs(self:members_in_order(is_object(each.entry) and each.entry or {})) do
            local name = member[1]
            if not (name == "password" and edit.password ~= nil or
                    (name == "starchips" or name == "starchips_percent") and edit.price ~= nil) then
                put(name, member[2])
                nulls[name] = is_null(each.entry, name) or nil
            end
        end
        if is_last and edit.password then put("password", edit.password) end
        if is_last and edit.price then put("starchips", edit.price) end
        if #order == 0 then return end
        self:add_password_entry({name = each.name, card = each.card,
                                 entry = setmetatable(entry, {__order = order, __null = nulls})})
    end
    for at, each in ipairs(file) do
        local edit = each.card and by_card[each.card]
        if edit then add(each, edit, at == last[each.card]) else self:add_password_entry(each) end
    end
    for _, edit in ipairs(edits) do
        if not last[edit.card] then add({name = edit.name, card = edit.card}, edit, true) end
    end
end

--
-- The pools of each opponent as the mod makes them. An opponent is a stock duelist, by its number, or one this mod
-- adds, by its identity, "<mod>:<id>": never by a place, which another entry's removal or another mod changes.
--
-- `pool_file[table]` is what the file has, in its order: {name =, key = the entry's name when it is a text (C looks for
-- it), all = whether it is every opponent's, pools = {pool = {edits}}, raw = a deck's whole entry, rest = whether it has
-- anything else, plain = whether it is no object}. Whose an entry is (entries_of) is asked anew when the mod's duelists
-- change, for a name may be another's then. The game applies an opponent's entries in turn (tables.c read_pool_table,
-- Tables_PoolFor).
--
-- Save takes an edited pool out of the opponent's own entries and writes it once, applied last (mod_project.c), so
-- what it is worked out from is the pool's *base*: the disc's with the entries that are not the opponent's own.
--
-- `pool_states["opponent/pool"]` is a pool as it is now: `file` what the file makes of it, `from` and `listed` what
-- the screen does to it (the weights in `listed` applied over `from`). `drop_pools` is what Save is to write of the pools the screen changed.

local TABLE_OF = {pow = "drops", bcd = "drops", tec = "drops", deck = "decks"}

local function key_of(opponent, pool) return opponent .. "/" .. pool end

function Project:opponents() return self.pools.count or 0 end

-- The rows of the duelists this mod adds, in the order of the places the game gives them with no other mod on
-- (duelists.c place_pending): those that ask for a "slot" first, then the others in the places left.
function Project:placed_rows()
    if self.placed_cache then return self.placed_cache end
    local out, at, place = {}, {}, self:stock_count() + 1
    local rows = {}
    for _, row in ipairs(self:duelist_rows()) do if row.kind == "copy" and not row.refused then rows[#rows + 1] = row end end
    for _, row in ipairs(rows) do
        if row.slot and row.slot >= place and row.slot < Project.DUELIST_PLACES and not at[row.slot] then
            at[row.slot], at[row] = row, true
        end
    end
    for _, row in ipairs(rows) do
        while at[place] do place = place + 1 end
        if not at[row] and place < Project.DUELIST_PLACES then at[place] = row end
    end
    for each = 1, Project.DUELIST_PLACES - 1 do if at[each] then out[#out + 1] = at[each] end end
    self.placed_cache = out
    return out
end

-- The duelists this mod adds that have a name their pools can be written under: {{key = "<mod>:<id>", base = the stock
-- duelist it copies, name = the name the game shows}, ...}, in the list's order. One without an id has none, and one
-- whose identity has the letters of "all" would be read as every opponent.
function Project:added_rows()
    if self.added_cache then return self.added_cache end
    local out, placed = {}, {}
    for _, row in ipairs(self:placed_rows()) do placed[row] = true end
    for _, row in ipairs(self:duelist_rows()) do
        local key = self:mod_id() .. ":" .. tostring(row.identity)
        if placed[row] and not row.positional and letters(key) ~= "all" then
            out[#out + 1] = {key = key, base = row.base, name = row.name}
        end
    end
    self.added_cache = out
    return out
end

function Project:added_row(opponent)
    for _, row in ipairs(type(opponent) == "string" and self:added_rows() or {}) do
        if row.key == opponent then return row end
    end
    return nil
end

-- Every opponent the screens list: the stock ones, then the mod's own.
function Project:opponent_list()
    local out = {}
    for id = 1, self:opponents() do out[id] = id end
    for _, row in ipairs(self:added_rows()) do out[#out + 1] = row.key end
    return out
end

-- The stock duelist whose pools an opponent starts from: itself, or the one an added one copies (duel_scene.c).
function Project:pool_base(opponent)
    local row = self:added_row(opponent)
    return row and row.base or opponent
end

-- The entry of this mod's that takes a stock duelist's place, the latest one (duelists.c), or nil.
function Project:replacement(id)
    local out
    for _, row in ipairs(self:duelist_rows()) do
        if row.kind == "replace" and row.base == id and not row.refused then out = row end
    end
    return out
end

-- The name the game shows for an opponent (Duelists_Name).
function Project:opponent_name(opponent)
    local row = self:added_row(opponent) or (type(opponent) == "number" and self:replacement(opponent))
    return row and row.name or self:stock_name(opponent)
end

-- The letters the game knows a duelist's name by: it keeps 31 bytes of it (duelists.c read_one_duelist).
local function name_letters(name) return letters(name:sub(1, 31)) end

-- The opponent a name or number means, as the game reads a name with no other mod on (duelists.c Duelists_Named), or
-- nil: ASCII digits only are a number ("+1", "1.0", " 5" and "0x1" are nobody's), then an identity, exactly, then the
-- names by their letters, the stock duelists' first, each by the name shown and by the disc's. A number past the stock
-- ones is an added duelist's place, which the other mods decide.
function Project:opponent_of(value)
    if math.type(value) == "integer" then
        return value >= 1 and value <= self:opponents() and value or nil
    end
    if type(value) ~= "string" or value == "" then return nil end
    if value:match("^%d+$") then
        local number = math.tointeger(tonumber(value))
        return number and self:opponent_of(number) or nil
    end
    if self:added_row(value) then return value end
    for _, row in ipairs(self:placed_rows()) do
        -- One the screens do not list (added_rows) has its identity too.
        if self:mod_id() .. ":" .. row.identity == value then return nil end
    end
    for id = 1, self:opponents() do
        local row = self:replacement(id)
        if row and self:mod_id() .. ":" .. row.identity == value then return id end
    end
    local unused = (self.pools.names or {})[0] -- Deck Build's, which is no opponent
    if unused and letters(unused) == letters(value) then return nil end
    for id = 1, self:opponents() do
        if name_letters(self:opponent_name(id)) == letters(value) or letters(self:stock_name(id)) == letters(value) then
            return id
        end
    end
    for _, row in ipairs(self:placed_rows()) do
        if name_letters(row.name) == letters(value) then
            local key = self:mod_id() .. ":" .. row.identity
            return self:added_row(key) and key or nil
        end
    end
    return nil
end

function Project:disc_pool(opponent, pool)
    local rows = self.disc_pools[opponent]
    if not rows then
        rows = {}
        self.disc_pools[opponent] = rows
    end
    if rows[pool] == nil then rows[pool] = self.pools.disc(self:pool_base(opponent), pool) or {} end
    return rows[pool]
end

-- The entries the file has that reach an opponent, in its order: {{entry =, own = whether it is this opponent's own}}.
function Project:entries_of(table_, opponent)
    local key = opponent .. "/" .. table_
    local out = self.pool_reach[key]
    if not out then
        out = {}
        for _, entry in ipairs(self.pool_file[table_]) do
            if entry.owner == nil then entry.owner = not entry.all and self:opponent_of(entry.name) or false end
            if entry.all or entry.owner == opponent then out[#out + 1] = {entry = entry, own = not entry.all} end
        end
        self.pool_reach[key] = out
    end
    return out
end

-- Why the drops or the deck of a duelist this mod adds are only shown: the file has some of them under a name another
-- mod's duelist may have, or something under a number, which is another duelist's place with other mods on. nil when it
-- is not so. All the drops then, for the entry that has one pool is the one the others would be written in.
function Project:pool_lock(opponent, pool)
    if not self:added_row(opponent) then return nil end
    for _, entry in ipairs(self.pool_file[TABLE_OF[pool]]) do
        local number = type(entry.name) == "string" and entry.name:match("^%d+$") and tonumber(entry.name)
        local unsure
        if number then unsure = number > self:opponents()
        else unsure = not entry.all and entry.name ~= opponent and self:opponent_of(entry.name) == opponent end
        if unsure then
            return string.format("mod.json has %s under \"%s\": edit it there", pool == "deck" and "a deck" or "drops",
                                 tostring(entry.name))
        end
    end
    return nil
end

-- Whether a deck's entry is the whole deck by copies, a fixed deck.
function Project:is_fixed_deck(entry) return type(entry) == "table" and entry.fixed ~= nil end

-- Why a fixed deck entry is not used by the game, or nil when it is: the "fixed" that is not true (tables.c
-- read_deck_entry: a number other than 0 is, a text is not), and the copies that are not the 40 cards of a deck
-- (read_fixed_deck: every card the game can name counts, a count of 0 too, while a count past 40 or below 0 is left
-- out). A fixed deck the game uses is the whole deck, and no weighted edit of it is used.
function Project:fixed_why_of(entry)
    if not is_true(entry.fixed) then return "\"fixed\" is not true" end
    local total = 0
    for _, each in ipairs(self:fixed_copies(entry)) do total = total + each[2] end
    if total ~= 40 then return "it is " .. total .. " cards, not 40" end
    return nil
end

-- The copies a fixed deck lists, {{card, copies}, ...}, one for each time a card is written (the game adds them up).
-- A card the disc lacks counts, under its name: it may be one the mod adds, and the deck is then one the game uses.
function Project:fixed_copies(entry)
    local out, members = {}, {}
    if getmetatable(entry) then members = self:members_in_order(entry)
    else
        for card, copies in pairs(entry) do members[#members + 1] = {card, copies} end -- a script's table
    end
    for _, member in ipairs(members) do
        local card, copies = member[1], member[2]
        if card ~= "fixed" and card ~= "replace" and math.type(copies) == "integer" and copies >= 0 and copies <= 40 then
            out[#out + 1] = {self:pool_card(card) or card, copies}
        end
    end
    return out
end

function Project:fixed_why(opponent)
    local entry = self:fixed_state(opponent).entry
    return entry and self:fixed_why_of(entry) or nil
end

-- The fixed deck the game deals, if any: the latest fixed entry of the duelist that read_fixed_deck
-- keeps (40 cards, "fixed" true). A later fixed entry of under 40 cards is left out whole, and does
-- not unset it; the weighted entries of the duelist wait under it (Tables_FixedDeck).
function Project:fixed_kept(opponent) return self:fixed_state(opponent).used end

-- Whether a fixed deck is used by the game: the pool is then only shown (a deck fixed is no weighted one).
function Project:fixed_used(opponent) return self:fixed_kept(opponent) ~= nil end

-- Whether the pool is one the screen only shows: a fixed deck the game uses, or one under a name that is not sure.
function Project:pool_read_only(opponent, pool)
    return pool == "deck" and self:fixed_used(opponent) or self:pool_lock(opponent, pool) ~= nil
end

function Project:deck_read_only(opponent) return self:pool_read_only(opponent, "deck") end

-- A weight as the game keeps it: a pool's weights are 16 bits, so 65535 at most (tables.c read_pool, 0xFFFF).
local function capped(weight) return math.min(weight, 0xFFFF) end

-- The disc's pool with every weight the game's 16 bits hold.
function Project:disc_pool_capped(opponent, pool)
    local out = {}
    for card, weight in pairs(self:disc_pool(opponent, pool)) do out[card] = capped(weight) end
    return out
end

-- One edit applied over a pool, as the game applies it: the pool after it, and whether the game refuses the edit and
-- keeps the pool as it was (tables.c apply).
function Project:applied(before, edit, pool)
    local listed = {}
    for card, weight in pairs(edit) do
        -- A text is a card the disc lacks, kept for the file: it is no weight of this pool.
        if math.type(card) == "integer" then listed[card] = capped(weight) end
    end
    local after = self.pools.apply(before, listed, edit.replace == true, pool == "deck")
    return after or before, after == nil
end

-- Whether an edit read from the file is one to the game: it has a card, or a "replace" (tables.c read_pool).
local function says_something(edit)
    if edit.replace then return true end
    for card in pairs(edit) do if math.type(card) == "integer" then return true end end
    return false
end

-- What the file's entries make of a pool, applied in turn over the disc's: every one, or (`others`) those that are
-- not the opponent's own. And whether the last was refused.
function Project:file_pool(opponent, pool, others)
    local now, refused = self:disc_pool_capped(opponent, pool), false
    for _, each in ipairs(self:entries_of(TABLE_OF[pool], opponent)) do
        if not (others and each.own) then
            for _, edit in ipairs(each.entry.pools[pool] or {}) do
                if says_something(edit) then now, refused = self:applied(now, edit, pool) end
            end
        end
    end
    return now, refused
end

-- The cards the disc lacks that the file gives a pool, {card = {weight =, own = whether the opponent's own entry gave
-- it}}, read in turn as the weights are: the last one written counts, and a "replace" takes out those before it. Every
-- entry's, or (`others`) those of the entries that are not the opponent's own.
function Project:unknown_cards(opponent, pool, others)
    local out = {}
    for _, each in ipairs(self:entries_of(TABLE_OF[pool], opponent)) do
        for _, edit in ipairs(not (others and each.own) and each.entry.pools[pool] or {}) do
            if edit.replace then out = {} end
            for card, weight in pairs(edit) do
                if type(card) == "string" and card ~= "replace" then out[card] = {weight = weight, own = each.own} end
            end
        end
    end
    return out
end

-- A pool as it is now (pool_states, above).
-- The opponent's own edit of a pool, when the file has one, with no "replace", and nothing changes the pool after it.
function Project:own_edit(opponent, pool)
    local own
    for _, each in ipairs(self:entries_of(TABLE_OF[pool], opponent)) do
        for _, edit in ipairs(each.entry.pools[pool] or {}) do
            if says_something(edit) then
                if own then return nil end
                own = each.own and edit or nil
            end
        end
    end
    return own and not own.replace and own or nil
end

function Project:pool_state(opponent, pool)
    local key = key_of(opponent, pool)
    local state = self.pool_states[key]
    if not state then
        local file, refused = self:file_pool(opponent, pool)
        state = {file = file, from = file, listed = {}}
        state.own = not refused and self:own_edit(opponent, pool) or nil
        state.base = state.own and self:file_pool(opponent, pool, true)
        self.pool_states[key] = state
    end
    return state
end

-- The pool the game deals with what the screen set, and whether it would refuse that.
function Project:shown_pool(opponent, pool)
    local state = self:pool_state(opponent, pool)
    if next(state.listed) == nil then return state.from, false end
    if state.own and state.from == state.file then
        -- One edit with what the file already has: over the pool it makes, the rest would be scaled and rounded twice,
        -- and come out as no edit of the author's cards alone makes it. Not where theirs are all the pool has: there is
        -- no rest to make room, and a weight would not be the one typed.
        local both, given, rest = {}, 0, false
        for card, weight in pairs(state.own) do both[card] = weight end
        for card, weight in pairs(state.listed) do both[card] = weight end
        for card, weight in pairs(both) do if math.type(card) == "integer" then given = given + capped(weight) end end
        for card in pairs(state.base) do rest = rest or not both[card] end
        if rest or given >= 2048 then
            local now, refused = self:applied(state.base, both, pool)
            return refused and state.from or now, refused
        end
    end
    return self:applied(state.from, state.listed, pool)
end

-- The pool as the screen shows it: what the game deals from it (a fixed deck the game uses is that deck).
function Project:pool(opponent, pool)
    if pool == "deck" and self:fixed_used(opponent) then return self:fixed_state(opponent).cards end
    return (self:shown_pool(opponent, pool))
end

-- Whether a pool is not the disc's. A fixed deck is no weighted pool: it is never changed here.
function Project:pool_changed(opponent, pool)
    if pool == "deck" and self:fixed_used(opponent) then return false end
    return not self.pools.same(self:pool(opponent, pool), self:disc_pool(opponent, pool))
end

function Project:opponent_changed(opponent)
    for _, pool in ipairs(DROP_POOLS) do
        if self:pool_changed(opponent, pool) then return true end
    end
    return self:deck_changed(opponent)
end

function Project:deck_changed(opponent) return self:pool_changed(opponent, "deck") end

-- Whether the deck has fewer different cards than the game deals one from: it then keeps the old deck, whole.
-- The screen says so; it does not stop the edit, which the game's own refusal would leave unwritten anyway.
function Project:deck_warning(opponent)
    if self:deck_read_only(opponent) then return false end
    local tried, refused = self:deck_tried(opponent)
    return refused or #self:cards_of(tried) < Project.DECK_MIN_CARDS
end

-- The deck the game has for a duelist, and whether it refused the last edit of it (under 14 cards) and kept the deck
-- as it was: the screen's, or the file's last when the screen has none.
function Project:deck_tried(opponent)
    local now, refused = self:shown_pool(opponent, "deck")
    if next(self:pool_state(opponent, "deck").listed) == nil and not self.drop_pools[key_of(opponent, "deck")] then
        local _, last = self:file_pool(opponent, "deck")
        refused = last
    end
    return now, refused
end

-- The cards of a pool with a weight, the heaviest first (the lower id first between equals).
function Project:cards_of(weights)
    local out = {}
    for card, weight in pairs(weights) do
        if weight ~= 0 then out[#out + 1] = card end
    end
    table.sort(out, function(a, b)
        if weights[a] ~= weights[b] then return weights[a] > weights[b] end
        return a < b
    end)
    return out
end

-- A pool's cards in the list's order, and what the mod does to them, {[card] = "added", "changed" or "taken out"}: those
-- first, by number, so that none moves while its weight is typed (one taken out stays, to be given a weight again), then
-- the rest by weight. Adding a card moves every weight a little: that is the game's doing, and marks none.
function Project:pool_cards(opponent, pool)
    local weights, marks, out = self:pool(opponent, pool), {}, {}
    if self:pool_changed(opponent, pool) and not self:pool_read_only(opponent, pool) then
        local disc = self:disc_pool_capped(opponent, pool)
        for card in pairs(self:touched_cards(opponent, pool)) do
            local now, was = (weights[card] or 0) > 0, (disc[card] or 0) > 0
            marks[card] = now and (was and "changed" or "added") or was and "taken out" or nil
        end
    end
    for card in pairs(marks) do out[#out + 1] = card end
    table.sort(out)
    for _, card in ipairs(self:cards_of(weights)) do
        if not marks[card] then out[#out + 1] = card end
    end
    return out, marks
end

-- A card's chance in a pool, in percent of 2048, as a text: "1.9%".
function Project:chance(opponent, pool, card)
    local weight = self:pool(opponent, pool)[card] or 0
    return string.format("%.1f%%", weight * 100 / 2048)
end

-- How near a name is to a search (`wanted` in lower case): 1 when it is it, 2 when it begins with it, 3 when one of its
-- words does, 4 when it has it elsewhere, nil when it has it not. No word begins after an apostrophe or inside an accented letter.
local function rank(name, wanted)
    local best, at = nil, 1
    while true do
        local from = name:find(wanted, at, true)
        if not from then return best end
        if from == 1 then return name == wanted and 1 or 2 end
        if not name:find("^[%w'\x80-\xFF]", from - 1) then return 3 end
        best, at = 4, from + 1
    end
end

-- The ids, 1 to `count`, whose name (name_of(id)) or number a search finds, the nearest first: the one of that number
-- or name, the names that begin with it, then a word of theirs, then the rest; by number in each, all when it is empty.
-- Groups and no sort: some screens search at every draw.
function Project:ranked(count, name_of, wanted)
    wanted = wanted:lower()
    local number = wanted:match("^0*(%d+)$") -- 004, as the lists write it, is 4
    local groups = {{}, {}, {}, {}}
    for id = 1, count do
        local group = groups[(wanted == "" or tostring(id) == number) and 1 or rank(name_of(id):lower(), wanted)]
        if group then group[#group + 1] = id end
    end
    local out = groups[1]
    for i = 2, 4 do table.move(groups[i], 1, #groups[i], #out + 1, out) end
    return out
end

-- The disc's cards a search finds.
function Project:search(wanted)
    return self:ranked(self.game.count, function(id) return self:disc(id).name end, wanted)
end

-- A card's name: the disc's, or one the mod adds, or "?" for an id neither has.
function Project:card_name(id)
    if math.type(id) == "integer" then
        if id >= 1 and id <= self.game.count then return self:disc(id).name end
        local item = self.added_rules and self.added_rules.by_id(self.added, id)
        if item then return self.added_rules.card(item).name end
    end
    return "?"
end

-- How many of the mod's own cards are copies of disc card `id` and may be won or dealt in a pool's place: those that
-- drop (pow, bcd, tec) or are dealt ("deck"). None for an id that is no disc card.
function Project:pool_sharers(id, pool)
    if math.type(id) ~= "integer" or id < 1 or id > self.game.count then return 0 end
    local out = 0
    for _, item in ipairs(self:added_cards()) do
        if not item.locked and item.base == id then
            local card = self.added_rules.card(item)
            if pool == "deck" and card.opponents or pool ~= "deck" and card.drops then out = out + 1 end
        end
    end
    return out
end

-- The cards a search finds: the mod's own first, by id, then the disc's (search). An empty search is every own card,
-- and a number finds no own card, as ranked has it.
function Project:pool_search(wanted)
    local out, text = {}, wanted:lower()
    local groups = {{}, {}, {}, {}}
    if not text:match("^0*(%d+)$") then
        for _, item in ipairs(self:added_cards()) do
            if item.id then
                local near = text == "" and 1 or rank(self.added_rules.card(item).name:lower(), text)
                if near then groups[near][#groups[near] + 1] = item.id end
            end
        end
    end
    for _, group in ipairs(groups) do
        table.sort(group)
        for _, id in ipairs(group) do out[#out + 1] = id end
    end
    for _, id in ipairs(self:search(wanted)) do out[#out + 1] = id end
    return out
end

-- --- fusions --------------------------------------------------------------
--
-- The disc's fusion table (yfm.cards.fusions: {low, high, result} rows, a pair's first record
-- winning) with the mod's "fusions" rules over it, in the order the game applies them
-- (src/pc/cards/tables.c read_fusion): {"with": [A, B], "result": C} sets the pair (C null or 0
-- forbids it), {"remove": C} takes every recipe of C away, {"remove": "all"} the whole table.
-- `fusion_file` is the file's rules as the editor reads them, `fusion_screen` what the screen
-- set since the mod was opened or saved, and `fusion_written` the rules Save wrote.
--
-- Save writes what the mod's table differs from the disc's by. A result whose every recipe is
-- taken away is written as one {"remove": C}, as the game reads it; the other pairs as
-- {"with": [A, B], "result": C} (C nil: forbidden). A rule the editor cannot read is left in the
-- file, untouched.
--
-- The disc's table is thousands of rows and the editor is drawn every frame, so its rows are
-- read once, kept by pair in `fusion_disc_at`, and the table and the rules to write are worked
-- out once per change (`fusion_cache`, `fusion_edit_cache`).

-- A pair's key: the two card ids, the smaller first, as text "a:b". The game's card ids go to CARD_ID_LIMIT
-- (0x7FFF, notes/more-cards.md), so no packing into one number is collision-free for them all.
local function pair_key(a, b) return (a < b and a or b) .. ":" .. (a < b and b or a) end

-- A rule to write, read back as one of the file's: {a, b, result}, {remove = C}.
local function as_read(rule)
    if rule.remove then return {remove = rule.remove} end
    local a, b = rule.with[1], rule.with[2]
    return {a = math.min(a, b), b = math.max(a, b), result = rule.result}
end

-- Whether two fusion rules read from a file are the same rule.
local function same_rule(one, other)
    if one.remove ~= other.remove or one.result ~= other.result then return false end
    if (one.with == nil) ~= (other.with == nil) then return false end
    return not one.with or (one.with[1] == other.with[1] and one.with[2] == other.with[2])
end

-- A rule of the file read into {a, b, result}, {remove = C} or {all = true}: nil when the editor
-- cannot show it (it stays in the file, untouched).
function Project:read_fusion(rule)
    if type(rule) ~= "table" then return nil end
    -- A card as a pool names one, but an entry the editor only shows (locked) is left unread, as is another mod's.
    local function card_of(value)
        local card = self:pool_card(value)
        if card and card > self.game.count then
            local item = self.added_rules and self.added_rules.by_id(self.added, card)
            if not item or item.locked then return nil end
        end
        return card
    end
    if rule.remove ~= nil then
        if rule.remove == "all" and self:number_of(rule.remove) == nil then -- exactly (tables.c removes_all)
            return {all = true}
        end
        local card = card_of(rule.remove)
        return card and {remove = card} or nil
    end
    if type(rule.with) ~= "table" or #rule.with ~= 2 then return nil end
    -- Read as the game reads it (src/pc/cards/tables.c read_fusion): a rule with
    -- no "result" member at all, or one that is not a card (a boolean), is one
    -- it notes and drops, so the disc's answer stands; "result": null (or 0) is
    -- the one that forbids the pair.
    local a, b = card_of(rule.with[1]), card_of(rule.with[2])
    if not a or not b then return nil end
    local result = rule.result
    if result == nil or (result == false and not is_null(rule, "result")) then
        -- Not a rule the game keeps either: the pair's last rule the editor can read stays its answer.
        return nil
    elseif is_null(rule, "result") or result == 0 then
        -- A null (or a 0) is the forbid.
        result = nil
    else
        result = card_of(result)
        if not result then
            -- A card the editor cannot name, which the game may: its rule still answers for the pair
            -- (the last one in the file, which this one may be: fusion_unread, read_fusions).
            self.fusion_unread[pair_key(a, b)] = true
            return nil
        end
    end
    self.fusion_unread[pair_key(a, b)] = nil -- a rule read after it is the pair's answer
    return {a = math.min(a, b), b = math.max(a, b), result = result}
end

function Project:read_fusions(fusions)
    if type(fusions) ~= "table" then return end
    for _, rule in ipairs(fusions) do
        local read = self:read_fusion(rule)
        if read then self.fusion_file[#self.fusion_file + 1] = read end
    end
end

-- The disc's fusion rows, read once: {a, b, result}, one per pair, and by pair in fusion_disc_at.
-- yfm.cards.fusions allocates for the limit it is given (the most is DISC_FUSION_LIST_MAX,
-- 262144 rows: 3 MB), so it is asked without one and gives every row the disc has.
function Project:disc_fusion_rows()
    if self.fusion_rows_disc then return self.fusion_rows_disc end
    local rows, at = {}, {}
    local source = self.game.fusions
    for _, row in ipairs(source and source() or {}) do
        local a, b, result = row[1], row[2], row[3]
        local k = a and b and ((a < b and a or b) .. ":" .. (a < b and b or a))
        if k and result and not at[k] then
            at[k] = result
            rows[#rows + 1] = {a = (a < b and a or b), b = (a < b and b or a), result = result, key = k}
        end
    end
    self.fusion_rows_disc, self.fusion_disc_at = rows, at
    return rows
end

-- The disc's result of a pair, if it has one.
function Project:disc_result(a, b)
    self:disc_fusion_rows()
    return self.fusion_disc_at[pair_key(a, b)]
end

-- Something changed: what was worked out from the rules is worked out again.
function Project:fusion_touched()
    self.fusion_cache, self.fusion_cache_edit = nil, nil
    self.fusion_rows_cache, self.fusion_edit_cache = nil, nil
end

-- The ground changed (the file's rules or the mod's own cards): it is made again too.
function Project:fusion_ground_touched()
    self.fusion_ground_cache, self.fusion_ground_at = nil, nil
    self.fusion_ground_disc, self.fusion_ground_groups = nil, nil
    self:fusion_touched()
end

-- The row an entry is shown as, or false when it is no row: what fusion_rows makes of it. A pair
-- the disc does not fuse and the mod only forbids is not a fusion, so not a row; a pair of the
-- mod's own cards that the mod forbids is shown ("never"), so it can be put as on the disc.
local function fusion_row(project, e)
    if e.gone then return false end
    local disc = project:disc_result(e.a, e.b)
    local own = e.a > project.game.count or e.b > project.game.count
    if e.result == nil and disc == nil and not (own and e.mod) then return false end
    -- The mod's only when the pair is not as the disc has it now, or for an own pair it forbids: both
    -- results are nil there, and it must still be put as on the disc.
    return {a = e.a, b = e.b, result = e.result, mod = e.mod and (e.result ~= disc or (own and e.result == nil))}
end

-- The disc's table and the file's rules: the ground, made once and kept (self.fusion_ground, with
-- its index by pair key in self.fusion_ground_at) until the file's rules or the mod's own cards
-- change. Its entries are never changed in place: an edit makes a new one. Each entry is
-- {a, b, result (nil: forbidden), mod (a mod's rule), gone (a remove took it), all (a remove of
-- all), place (its place in the list), row (its row, or false)}.
function Project:fusion_ground()
    if self.fusion_ground_cache then return self.fusion_ground_cache end
    local list, at, disc = {}, {}, {}
    local rows = self:disc_fusion_rows()
    for i = 1, #rows do
        local row = rows[i]
        local k = row.key
        if not at[k] then
            local e = {a = row.a, b = row.b, result = row.result, mod = false, place = #list + 1,
                       row = {a = row.a, b = row.b, result = row.result, mod = false}}
            at[k] = e
            list[#list + 1] = e
            disc[k] = row.result
        end
    end
    -- A remove takes the disc's answer away, not the mod's rules before it: the game asks the
    -- mods' table first (Tables_Fusion) and filters the disc's only when no row matched
    -- (Tables_FilterFusion). So a pair a rule of the mod's set keeps fusing, as it does there.
    for _, rule in ipairs(self.fusion_file) do
        if rule.all then
            for i = 1, #list do
                local e = list[i]
                if not e.mod and not e.gone then
                    local made = {a = e.a, b = e.b, result = e.result, mod = e.mod, gone = true, all = true, place = i}
                    list[i] = made
                    at[(e.a < e.b and e.a or e.b) .. ":" .. (e.a < e.b and e.b or e.a)] = made
                end
            end
        elseif rule.remove then
            for i = 1, #list do
                local e = list[i]
                if not e.mod and not e.gone and e.result == rule.remove then
                    local made = {a = e.a, b = e.b, result = e.result, mod = e.mod, gone = true, place = i}
                    list[i] = made
                    at[(e.a < e.b and e.a or e.b) .. ":" .. (e.a < e.b and e.b or e.a)] = made
                end
            end
        else
            local a, b = rule.a, rule.b
            local k = (a < b and a or b) .. ":" .. (a < b and b or a)
            local e, made = at[k], nil
            if e then
                made = {a = e.a, b = e.b, result = rule.result, mod = true, place = e.place}
                list[e.place] = made
            else
                made = {a = a < b and a or b, b = a < b and b or a, result = rule.result, mod = true, place = #list + 1}
                list[#list + 1] = made
            end
            at[k] = made
        end
    end
    -- Each entry's row, worked out once: the disc's entries have theirs already, only what a rule
    -- made anew goes through fusion_row.
    for i = 1, #list do
        local e = list[i]
        if e.row == nil then e.row = fusion_row(self, e) end
    end
    self.fusion_ground_cache, self.fusion_ground_at, self.fusion_ground_disc = list, at, disc
    return list
end

-- The table as the mod makes it: a copy of the ground's list, one new entry an edit.
-- self.fusion_cache_edit is the small index of the changed keys, before the ground's.
function Project:fusion_table()
    if self.fusion_cache then return self.fusion_cache end
    local list = self:fusion_ground()
    if #self.fusion_screen == 0 then
        self.fusion_cache, self.fusion_cache_edit = list, {}
        return list
    end
    local copy = table.move(list, 1, #list, 1, {})
    local edited = {}
    for _, edit in ipairs(self.fusion_screen) do
        local a, b = edit.a, edit.b
        local k = (a < b and a or b) .. ":" .. (a < b and b or a)
        local before = edited[k] or self.fusion_ground_at[k]
        local made = {a = a < b and a or b, b = a < b and b or a, place = before and before.place or #copy + 1}
        if edit.disc then
            -- As the disc has it: a pair it does not fuse is taken out of the table altogether.
            local r = self.fusion_ground_disc[k]
            made.result, made.mod, made.gone, made.drop = r, false, r == nil, edit.drop
        else
            made.result, made.mod, made.gone = edit.result, true, false
        end
        made.row = fusion_row(self, made)
        copy[made.place] = made
        edited[k] = made
    end
    self.fusion_cache, self.fusion_cache_edit = copy, edited
    return copy
end

-- The fusions shown, in the table's order: one loop gathering each entry's row.
function Project:fusion_rows()
    if self.fusion_rows_cache then return self.fusion_rows_cache end
    local list, rows, n = self:fusion_table(), {}, 0
    for i = 1, #list do
        local r = list[i].row
        if r then
            n = n + 1
            rows[n] = r
        end
    end
    self.fusion_rows_cache = rows
    return rows
end

function Project:fusion_name(id) return self:card_name(id) end

-- The name of an own card's base, or nil for a card that is not the mod's: a copy fuses as its base does.
function Project:fusion_base(id)
    local item = math.type(id) == "integer" and id > self.game.count and self.added_rules and
        self.added_rules.by_id(self.added, id)
    if not item or not item.base then return nil end
    return self:card_name(item.base)
end

-- The entry of a pair in the table as the mod makes it, or nil: the edited index first, then the ground's.
function Project:fusion_entry(a, b)
    self:fusion_table()
    local k = (a < b and a or b) .. ":" .. (a < b and b or a)
    return self.fusion_cache_edit[k] or self.fusion_ground_at[k]
end

-- The row of a pair, or nil when it is no row: what the screen showed of it before.
function Project:fusion_of(a, b)
    local e = self:fusion_entry(a, b)
    return e and e.row or nil
end

-- Whether a pair is not as the disc has it.
function Project:fusion_changed(a, b)
    local row = self:fusion_of(a, b)
    return (row and row.mod or false) or (row and row.result) ~= self:disc_result(a, b)
end

-- Sets a pair: its result, nil to forbid it, or "disc" for as the disc has it.
function Project:set_fusion(a, b, result)
    a, b = math.min(a, b), math.max(a, b)
    -- One edit per pair: the last one made is the one the screen shows.
    for i = #self.fusion_screen, 1, -1 do
        if self.fusion_screen[i].a == a and self.fusion_screen[i].b == b then table.remove(self.fusion_screen, i) end
    end
    -- For a pair with one of the mod's own cards, as on the disc is not a null: a copy makes its base's fusions
    -- when no rule names it, and a null forbids them. A rule the file has is dropped instead.
    local drop = false
    if result == "disc" and (a > self.game.count or b > self.game.count) then
        local k = pair_key(a, b)
        for _, rule in ipairs(self.fusion_file) do
            if rule.a and pair_key(rule.a, rule.b) == k then drop = true end
        end
        -- A rule the editor cannot read is the pair's too (the game reads it): it is dropped as well.
        if self.fusion_unread[k] then drop = true end
    end
    self.fusion_screen[#self.fusion_screen + 1] = {a = a, b = b, result = result, disc = result == "disc", drop = drop}
    self:fusion_touched()
end

-- The rules Save writes: only what the screen edited, as the mod's table differs from the disc's
-- by it, and the rules the file last read or written has left out of it.
function Project:fusion_edits()
    if self.fusion_edit_cache then return self.fusion_edit_cache end
    -- Nothing edited on the screen: a file read as it is has nothing to write, whatever it says.
    if #self.fusion_screen == 0 then
        self.fusion_edit_cache = {}
        return self.fusion_edit_cache
    end
    self:fusion_ground()
    self:fusion_table()
    -- The table's entry of a pair: the screen's edit, or the ground's.
    local function eff(k) return self.fusion_cache_edit[k] or self.fusion_ground_at[k] end
    -- What the file alone makes of a pair: an edit that leaves it as it was is not written.
    local function alone(k) return self.fusion_ground_at[k] end
    local disc = self:disc_fusion_rows()
    -- The disc's pair keys by result, made once for the project.
    local groups = self.fusion_ground_groups
    if not groups then
        groups = {}
        for _, row in ipairs(disc) do
            local keys = groups[row.result]
            if not keys then
                keys = {}
                groups[row.result] = keys
            end
            keys[#keys + 1] = pair_key(row.a, row.b)
        end
        self.fusion_ground_groups = groups
    end
    -- The pairs the screen edited: only those are written.
    local screen_at = {}
    for _, edit in ipairs(self.fusion_screen) do screen_at[pair_key(edit.a, edit.b)] = true end
    local function state(x)
        if not x or x.gone then return "none" end
        return x.result or "never"
    end
    local function file_says(k, e)
        if self.fusion_unread[k] then return false end
        -- A pair with one of the mod's own cards: no rule, a forbidden one and a result are three answers, for a
        -- copy fuses as its base when no rule names it.
        if e.a > self.game.count or e.b > self.game.count then return state(alone(k)) == state(e) end
        local f = alone(k)
        if not f then return false end
        local f_shown = not f.gone and not (f.result == nil and self:disc_result(f.a, f.b) == nil)
        local e_shown = not e.gone and not (e.result == nil and self:disc_result(e.a, e.b) == nil)
        if not f_shown or not e_shown then
            return f_shown == e_shown
        end
        return f.result == e.result
    end
    -- The results whose every recipe is gone, and not by a "remove": "all", and one of whose
    -- recipes the screen edited. Only the results an edited pair has on the disc are looked at.
    local removed, taken, looked = {}, {}, {}
    for k in pairs(screen_at) do
        local result = self.fusion_ground_disc[k]
        if result ~= nil and not looked[result] then
            looked[result] = true
            local keys = groups[result]
            local gone, edited = true, false
            for i = 1, #keys do
                local key = keys[i]
                local e = eff(key)
                if not e or not e.gone or e.all then gone = false end
                if screen_at[key] then edited = true end
            end
            if gone and edited then removed[#removed + 1] = result end
        end
    end
    table.sort(removed)
    for _, result in ipairs(removed) do taken[result] = true end
    local out = {}
    -- One remove rule is enough to take every recipe of a result away; the file's others stay. Only the disc's
    -- results: a result of the mod's has no row there, so the disc makes none of it.
    for _, result in ipairs(removed) do out[#out + 1] = {remove = result} end
    -- What the file says of a pair, in the shape of an edit's result: its last rule wins, as the
    -- game reads the rules in order (tables.c read_fusion).
    local file_result, file_named = {}, {}
    for _, rule in ipairs(self.fusion_file) do
        if rule.a then
            local k = pair_key(rule.a, rule.b)
            file_result[k], file_named[k] = rule.result, true
        end
    end
    -- A result the editor cannot name (a mod's card by name, a card past the disc) makes its rule
    -- unreadable (read_fusion): the game still reads it for the pair, so the pair's answer is not the
    -- file's last rule the editor could read (fusion_unread, read_fusions).
    local function written(k, result)
        return file_named[k] == true and not self.fusion_unread[k] and file_result[k] == result
    end
    -- The edited pairs the disc has, in the disc's order (the ground's: its disc rows come first).
    local on_disc = {}
    for k in pairs(screen_at) do
        local at = self.fusion_ground_at[k]
        if at and self.fusion_ground_disc[k] ~= nil then on_disc[#on_disc + 1] = at end
    end
    table.sort(on_disc, function(one, other) return one.place < other.place end)
    for i = 1, #on_disc do
        local row = on_disc[i]
        local a, b = row.a, row.b
        local k, e = pair_key(a, b), eff(pair_key(a, b))
        if not file_says(k, e) then
            if e.gone then
                if not e.all and not taken[self.fusion_ground_disc[k]] then out[#out + 1] = {with = {a, b}} end
            elseif not written(k, e.result) then
                -- Back at the disc's answer too: the rule the file has is taken away by it.
                out[#out + 1] = {with = {a, b}, result = e.result}
            end
        end
    end
    -- The edited pairs the disc does not fuse, in the table's order: a result the mod sets, and a
    -- rule of the file's taken back.
    local named = {}
    for _, rule in ipairs(self.fusion_file) do
        if rule.a then named[pair_key(rule.a, rule.b)] = true end
    end
    local off_disc = {}
    for k in pairs(screen_at) do
        local e = eff(k)
        if e and not self:disc_result(e.a, e.b) then off_disc[#off_disc + 1] = e end
    end
    table.sort(off_disc, function(one, other) return one.place < other.place end)
    for i = 1, #off_disc do
        local e = off_disc[i]
        local k = pair_key(e.a, e.b)
        if not file_says(k, e) then
            if e.drop then
                -- As on the disc: the pair's rules are taken away, and none written (a null would forbid them).
                if named[k] or self.fusion_unread[k] then out[#out + 1] = {with = {e.a, e.b}, drop = true} end
            elseif e.gone then
                if named[k] and not e.all then out[#out + 1] = {with = {e.a, e.b}} end
            elseif e.result == nil then
                -- Taken out: a result the file gives (or may, unread) is written as a null. A pair with one of the
                -- mod's own cards is written so whenever the file does not already forbid it: a null is not a no
                -- rule there (a copy makes its base's fusions).
                if e.a > self.game.count or e.b > self.game.count then
                    if not written(k, nil) then out[#out + 1] = {with = {e.a, e.b}} end
                elseif (named[k] and file_result[k] ~= nil) or self.fusion_unread[k] then
                    out[#out + 1] = {with = {e.a, e.b}}
                end
            elseif not written(k, e.result) then
                out[#out + 1] = {with = {e.a, e.b}, result = e.result}
            end
        end
    end
    -- What was written last time is not written again: a rule already in the file that is the
    -- one the game reads for its pair (the last) is taken from the written list; an older rule
    -- of a pair the file names again is not.
    local written, kept = {}, {}
    for i, rule in ipairs(self.fusion_written) do written[i] = rule end
    local last_written = {}
    for i, rule in ipairs(self.fusion_written) do
        if rule.a then last_written[pair_key(rule.a, rule.b)] = i end
    end
    for _, rule in ipairs(out) do
        if rule.drop then
            -- Always written: what it asks is that the pair's rule go.
            kept[#kept + 1] = rule
        else
            local read = as_read(rule)
            local had = false
            if read.a then
                local i = last_written[pair_key(read.a, read.b)]
                if i and written[i] and same_rule(written[i], read) then
                    written[i], had = nil, true
                end
            else
                for i = 1, #written do
                    if written[i] and same_rule(written[i], read) then
                        written[i], had = nil, true
                        break
                    end
                end
            end
            if not had then kept[#kept + 1] = rule end
        end
    end
    self.fusion_edit_cache = kept
    return kept
end

-- The rules Save wrote are the file's now, and the screen's edits are in them.
function Project:fusion_saved(rules)
    for _, rule in ipairs(rules) do
        if rule.drop or rule.with then
            -- Every rule of the pair leaves the file, one whose result the editor cannot read too,
            -- as the C writer has it (mod_project.c rule_stays): the one written comes at the end.
            local a, b = math.min(rule.with[1], rule.with[2]), math.max(rule.with[1], rule.with[2])
            local k, kept = pair_key(a, b), {}
            for _, other in ipairs(self.fusion_file) do
                if not other.a or pair_key(other.a, other.b) ~= k then kept[#kept + 1] = other end
            end
            self.fusion_file = kept
            self.fusion_unread[k] = nil
            -- As on the disc: nothing is written of the pair (a null would forbid it).
            if not rule.drop then kept[#kept + 1] = {a = a, b = b, result = rule.result} end
        else
            local read = self:read_fusion(rule)
            if read then
                local had = false
                for _, other in ipairs(self.fusion_file) do had = had or same_rule(other, read) end
                if not had then self.fusion_file[#self.fusion_file + 1] = read end
            end
        end
    end
    self.fusion_screen = {}
    self.fusion_written = {}
    for _, rule in ipairs(self.fusion_file) do self.fusion_written[#self.fusion_written + 1] = rule end
    -- The file's rules are what they were written as: the ground is made again.
    self:fusion_ground_touched()
end

-- --- equips ---------------------------------------------------------------
--
-- The disc's equip table (yfm.cards.equips: {equip, monster} pairs, a record's
-- first equip winning) with the mod's "equips" entries over it, in the order the
-- game applies them (src/pc/cards/tables.c read_equips): an entry's {"card": E}
-- names the equip, "replace": true makes it fit every monster, "add" and "remove"
-- list cards or monster types. Each entry is one order; within it a card is surer
-- than a type, and a type than "replace", the latest entry that says anything
-- deciding (Tables_Equip). `equip_file` is the file's entries as the editor reads
-- them, `equip_screen` what the screen set since the mod was opened or saved, and
-- `equip_written` the entries Save wrote.
--
-- Save writes what the mod's table differs from the disc's by, as entries the
-- game reads: each equip's fitting monsters, a card at a time or a whole type,
-- and the disc monsters it no longer fits, taken out. An entry the editor cannot
-- read, or one with a "setting", is left in the file, untouched.

-- A target's key in the tables: a card as "c<id>", a monster type as "t<id>".
local function target_key(kind, value) return (kind == "type" and "t" or "c") .. value end

-- The disc's types by number (names.lua), and the names the game reads a target's
-- type by: the editor's own, with the first that matches a name, as Cards_TypeNamed;
-- then a monster type the mod declares (declared_types).
local function type_named(names, text, monster_types)
    text = letters(text)
    for i = 0, names.first_magic - 1 do
        local name = names.types[i]
        if name and letters(name) == text then return i end
    end
    for i = names.first_magic, 23 do
        local name = names.types[i]
        if name and letters(name) == text then return i end
    end
    return (monster_types or {})[text]
end

-- A target of a rule, as the game reads one (tables.c target): {kind = "type"|"card", value =}.
-- nil when it names no card the game knows. A type the mod declares is its name (type_of reads it); a card
-- is one a pool names (pool_card), so the mod's own "mod:key:1" is its id.
function Project:read_target(value)
    local card = self:pool_card(value)
    if type(value) == "string" then
        local type = type_named(self.names, value, self.monster_types)
        if type and not card then return {kind = "type", value = type} end
    end
    return card and {kind = "card", value = card} or nil
end

-- Whether an entry is under a mod setting the game reads as a gate (mods.c entry_used, setting_value): its
-- "setting" names one this mod declares in its own mod.json, and its "value" is absent or a number (the
-- choice of a "choice" setting). In every other case the game warns and USES the entry (an empty or no
-- "setting", one the mod does not declare, a "value" that is not a number), so it is an ordinary entry.
function Project:entry_gated(entry)
    if type(entry) ~= "table" then return false end
    local setting = entry.setting
    if type(setting) ~= "string" or setting == "" or not self.declared[setting] then return false end
    if entry.value ~= nil and math.type(entry.value) ~= "integer" then return false end
    return true
end

-- One entry of the file's "equips" read into {card =, replace =, targets = {{kind =, value =, allow =}}, setting =,
-- raw = (the entry as the file has it)}: nil when the editor cannot show it (it stays in the file, untouched). A card
-- it cannot name, or one that is not an equip card, is one the game leaves out.
function Project:read_equip(entry)
    if type(entry) ~= "table" then return nil end
    local card = self:pool_card(entry.card)
    if card and card > self.game.count then -- another mod's card, or a locked entry's, is left unread
        local item = self.added_rules and self.added_rules.by_id(self.added, card)
        if not item or item.locked then card = nil end
    end
    if not card or self:type_of(card) ~= self.names.equip_type then return nil end
    -- A gate (a rule under a mod setting, entry_gated) is no answer of the screen: the game
    -- applies it only while the setting has its value, which the editor cannot read. Any entry
    -- with a "setting" key is hand-written, never the editor's own -- a gate or not.
    if self:entry_gated(entry) then return {setting = true, card = card, gated = entry.setting, raw = entry} end
    local read = {card = card, replace = entry.replace == true or
                  (type(entry.replace) == "number" and entry.replace ~= 0), targets = {}, raw = entry}
    -- The adds first, then the removes, as the game reads them (tables.c read_equips).
    for _, pass in ipairs({{key = "add", allow = true}, {key = "remove", allow = false}}) do
        local list = entry[pass.key]
        if type(list) == "table" then
            for _, value in ipairs(list) do
                local target = self:read_target(value)
                if target then
                    target.allow = pass.allow
                    read.targets[#read.targets + 1] = target
                end
            end
        end
    end
    return read
end

-- A "equips" list read from its start: each entry the editor can show, at its real place (`at`).
function Project:read_equip_list(equips)
    local out = {}
    if type(equips) ~= "table" then return out end
    for at, entry in ipairs(equips) do
        local read = self:read_equip(entry)
        if read then
            read.at = at
            out[#out + 1] = read
        end
    end
    return out
end

-- The mod's "equips" read: `equip_file` (each entry's real place `at`), and `equip_items` keeps the list's
-- entries themselves, for Save to rebuild it.
function Project:read_equips(equips)
    self.equip_items = type(equips) == "table" and equips or nil
    self.equip_file = self:read_equip_list(equips)
end

-- --- what an equip adds ------------------------------------------------------
--
-- The points an equip adds to ATK and DEF are in the mod's "equips" too: an entry's "bonus", or "bonus_attack" and
-- "bonus_defense" (tables.c read_equip_bonus), the latest entry of the equip, or of a card it is read as (equip_ids), that
-- says something of each. A "bonus_if", for the monsters of a type, is the author's own: it stays, and goes on deciding
-- where it did.
--
-- So a bonus is changed where the file has it, and a new one goes before every "bonus_if". `bonus_steps` is the list Save
-- writes: {at = the entry's place in the file, 0 for a new one, entry = it as it is to be (nil: left out; a null of the file's is false, and stays), card =, points =
-- what its bonus becomes: {ATK, DEF}, false for none, nil when it is as it was}.
Project.BONUS_MAX = 32767
function Project:bonus_points(value)
    return math.type(value) == "integer" and value >= -Project.BONUS_MAX and value <= Project.BONUS_MAX and value or nil
end

local BONUS_KEYS = {"bonus", "bonus_attack", "bonus_defense"}
local function has_bonus(entry) return entry.bonus ~= nil or entry.bonus_attack ~= nil or entry.bonus_defense ~= nil end

-- The card of an entry that counts for a bonus: nil for one of a setting's, or of no equip (tables.c read_equips).
function Project:bonus_card(entry)
    if type(entry) ~= "table" or self:entry_gated(entry) then return nil end
    local card = self:number_of(entry.card)
    return card and self:type_of(card) == self.names.equip_type and card or nil
end

-- An entry without its bonus, and with the one given. nil when only its card is left.
function Project:with_bonus(entry, points)
    local out, order, members = {}, {}, 0
    for _, member in ipairs(self:members_in_order(entry)) do
        local name = member[1]
        if name ~= "bonus" and name ~= "bonus_attack" and name ~= "bonus_defense" and out[name] == nil then
            out[name], order[#order + 1] = entry[name], name
            if name ~= "card" then members = members + 1 end
        end
    end
    local added = points and (points[1] == points[2] and {bonus = points[1]} or {bonus_attack = points[1], bonus_defense = points[2]}) or {}
    for _, name in ipairs(BONUS_KEYS) do
        if added[name] then out[name], order[#order + 1], members = added[name], name, members + 1 end
    end
    local meta = getmetatable(entry)
    return members > 0 and setmetatable(out, {__order = order, __null = type(meta) == "table" and meta.__null or nil}) or nil
end

-- The equips whose bonus the screen changed. One of a card that is no Equip now is kept, and not written (as a pair's is).
function Project:bonus_cards()
    local out = {}
    for equip in pairs(self.bonus_edits) do
        if self:type_of(equip) == self.names.equip_type then out[#out + 1] = equip end
    end
    return out
end

function Project:bonus_steps()
    if self.bonus_steps_cache then return self.bonus_steps_cache end
    local steps, order = {}, self:bonus_cards()
    for at, entry in ipairs(type(self.equip_items) == "table" and self.equip_items or {}) do steps[at] = {at = at, entry = entry} end
    table.sort(order)
    for _, equip in ipairs(order) do
        local points, own, others = self.bonus_edits[equip], 0, 0
        for i, step in ipairs(steps) do
            local card = step.entry and self:bonus_card(step.entry)
            if card and has_bonus(step.entry) and self:equip_reads_as(equip, card) then
                if card == equip then own = i else others = i end
            end
        end
        if points.none then
            for _, step in ipairs(steps) do
                if step.entry and self:bonus_card(step.entry) == equip and has_bonus(step.entry) then
                    step.entry, step.card, step.points = self:with_bonus(step.entry), equip, false
                end
            end
        elseif own > others then
            steps[own] = {at = steps[own].at, entry = self:with_bonus(steps[own].entry, points), card = equip, points = points}
        else
            table.insert(steps, others + 1, {at = 0, entry = self:with_bonus({card = equip}, points), card = equip, points = points})
        end
    end
    self.bonus_steps_cache = steps
    return steps
end

-- The ATK and DEF an equip adds as the list says; `others` leaves the equip's own entries out.
function Project:bonus_in(steps, equip, others)
    local points = self.bonus_default or self.names.equip_points[self:effect_of(equip)] or self.names.equip_points.default
    local attack, defense = points, points
    for _, step in ipairs(steps) do
        local entry = step.entry
        local card = entry and has_bonus(entry) and self:bonus_card(entry)
        if card and self:equip_reads_as(equip, card) and not (others and card == equip) then
            local both = self:bonus_points(entry.bonus)
            attack = self:bonus_points(entry.bonus_attack) or both or attack
            defense = self:bonus_points(entry.bonus_defense) or both or defense
        end
    end
    return attack, defense
end

function Project:equip_bonus(equip, others)
    local key = others and -equip or equip
    self.bonus_cache = self.bonus_cache or {}
    local had = self.bonus_cache[key]
    if not had then
        had = {self:bonus_in(self:bonus_steps(), equip, others)}
        self.bonus_cache[key] = had
    end
    return had[1], had[2]
end

-- Whether the mod gives monsters of some type another bonus ("bonus_if"), which the screen does not show.
function Project:bonus_by_type(equip)
    for _, step in ipairs(self:bonus_steps()) do
        local card = step.entry and step.entry.bonus_if ~= nil and self:bonus_card(step.entry)
        if card and self:equip_reads_as(equip, card) then return true end
    end
    return false
end

function Project:bonus_changed(id)
    if self:type_of(id) ~= self.names.equip_type then return false end
    local attack, defense = self:equip_bonus(id)
    local other_attack, other_defense = self:equip_bonus(id, true)
    return attack ~= other_attack or defense ~= other_defense
end

-- What the equip adds, set by the screen; both nil for what it adds with no entry of its own.
function Project:set_equip_bonus(equip, attack, defense)
    local had_attack, had_defense = self:equip_bonus(equip)
    local other_attack, other_defense = self:equip_bonus(equip, true)
    attack, defense = attack or other_attack, defense or other_defense
    if attack == had_attack and defense == had_defense then return end
    self.bonus_edits[equip] = nil
    self:equip_touched()
    attack, defense = math.max(-Project.BONUS_MAX, math.min(attack, Project.BONUS_MAX)), math.max(-Project.BONUS_MAX, math.min(defense, Project.BONUS_MAX))
    had_attack, had_defense = self:equip_bonus(equip) -- the file's
    if attack ~= had_attack or defense ~= had_defense then
        self.bonus_edits[equip] = attack == other_attack and defense == other_defense and {none = true} or {attack, defense}
        self:equip_touched()
    end
end

-- The disc's equip pairs, read once: {equip = {monster = true}}, and the list in the table's order.
-- yfm.cards.equips allocates for the limit it is given (the most is DISC_EQUIP_LIST_MAX).
function Project:disc_equip_table()
    if self.equip_disc then return self.equip_disc end
    local at, list = {}, {}
    local source = self.game.equips
    for _, row in ipairs(source and source() or {}) do
        local equip, monster = row[1], row[2]
        if equip and monster then
            at[equip] = at[equip] or {}
            if not at[equip][monster] then
                at[equip][monster] = true
                list[#list + 1] = {equip, monster}
            end
        end
    end
    self.equip_disc, self.equip_disc_list = at, list
    return at
end

-- Whether the disc lets an equip fit a monster, as CardRules_Equip reads it when no mod rule matched
-- (src/game/duel_scene.c): the disc's table is looked up by base ids -- of the equip, or of the effect id when the
-- card is an equip and plays as a disc equip -- and by the monster's base id, and a card the mod changed the kind of
-- is out of it (Cards_KindChanged), the equip's and the monster's alike.
function Project:disc_equips(equip, monster)
    -- as = (the card's type now is Equip and the disc type of its effect card is Equip) ? effect : 0
    local e, m = self:equip_fact(equip), self:equip_fact(monster)
    local as = e.as
    -- fits = (as or not kind_changed(a)) and not kind_changed(b) and disc_table[as or base(a)][base(b)]
    if not (as ~= 0 or not e.changed) or m.changed then return false end
    local at = self:disc_equip_table()[as ~= 0 and as or e.base]
    return at ~= nil and at[m.base] == true
end

-- Something changed: what was worked out from the entries is worked out again. The disc's table is the disc's,
-- so it stays; the rest reads the mod's cards and the file's entries with the screen's over them, and what Save
-- would write.
function Project:equip_touched()
    self.equip_cache, self.equip_rows_cache, self.equip_edit_cache, self.equip_cards_cache, self.equip_projected_cache =
        nil, nil, nil, nil, nil
    self.equip_monsters_cache, self.equip_by_base, self.equip_file_by_card = nil, nil, nil
    self.equip_all_ids_cache = nil
    self.equip_facts, self.equip_read_cache = nil, nil
    self.bonus_steps_cache, self.bonus_cache = nil, nil
end

-- A rule's rank in its entry: a card is surer than a type, and a type than "replace" (Tables_Equip).
local function rule_rank(rule) return rule.kind == "card" and 2 or rule.kind == "type" and 1 or 0 end

-- What an entry makes of one pair: true, false or nil (nothing of it matched), as equip_rule reads it -- the
-- highest kind wins (a card over a type, a type over "replace"), and the last among equals (a remove after an add
-- of the same kind), whatever the file's order of them. A card rule matches the monster or its base id.
local function entry_answer(entry, monster, monster_type, base_monster)
    local best
    local rules = {}
    if entry.replace then rules[#rules + 1] = {kind = "any", target = 0, allow = false} end
    for _, target in ipairs(entry.targets or {}) do
        rules[#rules + 1] = {kind = target.kind, target = target.value, allow = target.allow}
    end
    for _, rule in ipairs(rules) do
        local fits = rule.kind == "any" or (rule.kind == "type" and rule.target == monster_type) or
                     (rule.kind == "card" and (rule.target == monster or rule.target == base_monster))
        local rank = rule_rank(rule)
        if fits and (not best or rank >= best.rank) then best = {rank = rank, allow = rule.allow} end
    end
    return best and best.allow
end

-- A card's base id: what a rule for a card is read for too (tables.c Tables_Equip, Cards_BaseId). The
-- editor's yfm.cards.disc gives it as "base".
function Project:base_of(card)
    if math.type(card) == "integer" and card > self.game.count then
        local item = self.added_rules and self.added_rules.by_id(self.added, card)
        if item then return item.base or card end
    end
    local read = self:disc(card)
    return read and read.base or card
end

-- The base of an added card as the game makes the copy from it, for the fields it copies
-- (COPIED_FROM_BASE): the snapshot of the copy's place in the "cards" list as a file has it -- the
-- one of load's manifest (Project.new's walk), and after every Save the one snapshots_from takes
-- from the list that Save wrote. Between an edit and its Save the copy keeps its last snapshot (an
-- edit of the base does not change it). nil when the copy has no snapshot: the base as it is, as
-- before.
function Project:copy_base_of(item)
    if not item or not item.snapshot or not item.base then return nil end
    return item.snapshot
end

-- The type number of a card as the mod makes it, or of a disc card when it says none. A type the mod
-- gives as text is the id of that name -- a disc type's or one the mod declares (type_named, cards.c
-- type_choice) -- and -1 when nothing has that name: no type, not the disc's (cards.c keeps a mod's type
-- over the disc's, and a name nothing knows is no monster type).
function Project:type_of(id)
    local own = math.type(id) == "integer" and self.added_rules and self.added_rules.by_id(self.added, id)
    local card = own and self:added_card(own) or self:card(id)
    local type_ = card and card.type
    if math.type(type_) == "integer" then return type_ end
    if type_ ~= nil then return type_named(self.names, type_, self.monster_types) or -1 end
    if own then return own.base and self:type_of(own.base) or -1 end -- its base's, as the mod has it
    local disc = self:disc(id)
    return disc and disc.type or -1
end

-- The card it plays as (cards.c Cards_EffectId): the mod's "effect" when its entry states one
-- (card_effects, the one store of it), else its base card. Never -1, and the type is no part of it.
function Project:effect_of(card)
    if math.type(card) == "integer" and card > self.game.count then
        local item = self.added_rules and self.added_rules.by_id(self.added, card)
        if item then
            local effect = item.given.effect
            if effect ~= nil then
                local named = math.type(effect) == "integer" and effect or self:number_of(effect)
                if named then return named end
            end
            -- Its base as the copy was made from it: the loaded snapshot, or the disc's once the base is
            -- touched (copy_base_of); a replace after the copy does not reach it (cards.c).
            local copied = self:copy_base_of(item)
            if copied and copied.effect ~= nil then return copied.effect end
            return item.base and self:effect_of(item.base) or card -- its base's, as the mod has it
        end
    end
    local effect = self.card_effects[card]
    if effect then return effect end
    local disc = self:disc(card)
    if disc and disc.effect then return disc.effect end
    -- A copy has its base's disc card as its base id (cards.c gCard_awBaseId): that card's final effect,
    -- also when a replace after the copy changed it -- the game reads Cards_EffectId after every entry.
    return self:base_of(card) or card
end

-- Whether the mod changed the card's kind (Cards_KindChanged): its type is not of the kind its disc base has.
-- A monster is every monster type; the others are their own kind.
local function kind(type, names)
    if type == nil then return nil end
    if math.type(type) ~= "integer" or type < names.first_magic or type > 23 then return "monster" end
    return type
end
function Project:kind_changed(card)
    local base = self:disc(self:base_of(card))
    if not base then return false end -- a card the disc lacks is not one it can have changed
    local now, was = kind(self:type_of(card), self.names), kind(base.type, self.names)
    return now ~= nil and was ~= nil and now ~= was
end

-- What is known of a card, worked out once: its type, base and effect, whether the mod changed its
-- kind, and the id it plays as when it is an Equip whose effect card is typed Equip ("as", 0 for
-- none: the disc's type, as disc_equips reads it) -- "seed_as", the same by the retail type
-- equip_seed reads. Kept until the mod's cards or the file change (equip_touched), so a pair costs
-- no card read.
function Project:equip_fact(id)
    local facts = self.equip_facts
    if not facts then facts = {}; self.equip_facts = facts end
    local fact = facts[id]
    if fact then return fact end
    local type_, base, effect = self:type_of(id), self:base_of(id), self:effect_of(id)
    fact = {type = type_, base = base, effect = effect, changed = self:kind_changed(id), as = 0, seed_as = 0}
    if type_ == self.names.equip_type then
        local disc_plays = self:disc(effect)
        if disc_plays and disc_plays.type == self.names.equip_type then fact.as = effect end
        local plays = effect > self.game.count and self:card_of_id(effect) or disc_plays
        if plays and plays.type == self.names.equip_type then fact.seed_as = effect end
    end
    facts[id] = fact
    return fact
end

-- The ids a card's rules may be written for: itself, its base, and the card it plays as (Tables_Equip
-- reads a rule for the equip, its base and its effect; effect_of is the mod's "effect").
-- The card ids the equips' table goes over: the disc's, 1 to count, then the mod's own cards that have an id, in
-- the added list's order. Made once per change (equip_touched).
function Project:equip_all_ids()
    if self.equip_all_ids_cache then return self.equip_all_ids_cache end
    local out = {}
    for id = 1, self.game.count do out[#out + 1] = id end
    for _, item in ipairs(self:added_cards()) do
        if item.id then out[#out + 1] = item.id end
    end
    self.equip_all_ids_cache = out
    return out
end

function Project:equip_ids(equip)
    local out = {equip}
    local function add(id)
        if id and id ~= 0 then
            for _, each in ipairs(out) do if each == id then return end end
            out[#out + 1] = id
        end
    end
    -- base_of and effect_of read the disc, and the disc reads the mod's cards of the equips' graph: no more
    -- than the list needs, each added once.
    local fact = self:equip_fact(equip)
    add(fact.base)
    add(fact.effect)
    return out
end

-- The disc's pairs seeded in `out` for every equip, as the disc's answer is read: the monsters of the card it
-- plays as -- as when it plays as a disc equip, else of its base -- each for the monsters the disc reads that
-- id for (a monster's base id too, disc_equips), from 1 to count, so that a rule for a card is shown for the
-- equip that reads it.
function Project:equip_seed(out)
    local disc = self:disc_equip_table()
    local by_base = {}
    for _, monster in ipairs(self:equip_all_ids()) do
        local base = self:equip_fact(monster).base
        by_base[base] = by_base[base] or {}
        by_base[base][#by_base[base] + 1] = monster
    end
    for _, equip in ipairs(self:equip_all_ids()) do
        local fact = self:equip_fact(equip)
        -- The game asks the RETAIL type of the card it plays as (Cards_RetailType of Cards_EffectId): a disc
        -- id is asked of the disc, own equip or not; only an own effect id goes by card_of_id.
        local as = fact.seed_as
        local monsters = disc[as ~= 0 and as or fact.base]
        if monsters then
            out[equip] = out[equip] or {}
            -- The disc's answer as the game gives it (base ids, a changed kind): the same one the file's answer
            -- and the screen's read (disc_equips).
            for monster in pairs(monsters) do
                out[equip][monster] = self:disc_equips(equip, monster) or false
                for _, each in ipairs(by_base[monster] or {}) do
                    if each ~= monster then out[equip][each] = self:disc_equips(equip, each) or false end
                end
            end
        end
    end
end

-- The table as the mod makes it: {equip = {monster = allow (true, false, or nil: nothing said)}}
-- for every equip of the disc's table or the file's, as Tables_Equip answers. An entry is one
-- order; within it a card beats a type beats "replace", the last of equals (entry_answer); the
-- latest order that matched decides.
function Project:equip_table()
    if self.equip_cache then return self.equip_cache end
    local out, decided = {}, {}
    self:equip_seed(out)
    -- The entries as the game applies them, in order: the list Save would write (equip_projected), read with the
    -- reader opening the mod uses, so the screen shows what Save writes (each order one entry, its card one of
    -- the ids it is read for; read_equips and equip_rule).
    -- A gated entry (a rule under a mod setting: entry_gated) applies only while the setting has its
    -- value (mods.c entry_used), which the editor cannot read: it is no answer of the table, and
    -- when it comes after the shown answer of its equip, the screen notes it (equip_note).
    local entries = {}
    local projected = self:equip_projected()
    -- A change Save refuses (equip_edits) is not the file's: the table is the file's entries, as they are.
    if not projected then projected = self.equip_items or {} end
    -- The list read once: a pair added makes the table again, but the file Save writes is the same
    -- until an edit changes it.
    local read = self.equip_read_cache
    if not read or read.list ~= projected then
        read = {list = projected, entries = self:read_equip_list(projected)}
        self.equip_read_cache = read
    end
    for order, entry in ipairs(read.entries) do
        entry.order = order
        entries[#entries + 1] = entry
    end
    -- The cards each entry is read for: a rule of entry E is the rule of every equip Q whose own id, base or
    -- effect id is E.card (Tables_Equip reads a rule for the equip, its base and its effect), so a rule for 2 is
    -- 4's when 4's base is 2, and a rule for 4 is not 2's.
    local by_card = {}
    for _, entry in ipairs(entries) do
        by_card[entry.card] = by_card[entry.card] or {}
        by_card[entry.card][#by_card[entry.card] + 1] = entry
    end
    for _, equip in ipairs(self:equip_all_ids()) do
        for _, id in ipairs(self:equip_ids(equip)) do
            for _, entry in ipairs(by_card[id] or {}) do
                entry.speaks = entry.speaks or {}
                entry.speaks[equip] = true
            end
        end
    end
    -- The types of the monsters, and the monsters of each type, once.
    local types, by_type = {}, {}
    for _, monster in ipairs(self:equip_all_ids()) do
        local type = self:equip_fact(monster).type
        types[monster] = type
        if type ~= nil then
            by_type[type] = by_type[type] or {}
            by_type[type][#by_type[type] + 1] = monster
        end
    end
    -- The gate noted for an equip: the setting of the latest entry speaking for it, when that entry is a
    -- gated one (an ordinary entry after it clears the note, as in the Rituals tab). Each entry's rules are
    -- applied in their file order, a card target looked up directly (the monster and those whose base it is),
    -- a type target through the monsters of that type, and "replace" over all of them -- no table made per
    -- monster and entry, only the answer kept by the latest entry that said it (tables.c equip_rule).
    local note, by_base = {}, self:monsters_by_base()
    local function apply(equip, entry, rule)
        local at = out[equip] or {}
        out[equip] = at
        local seen = decided[equip] or {}
        decided[equip] = seen
        local function say(monster)
            at[monster], seen[monster] = rule.allow, true
        end
        if rule.kind == "any" then
            for _, monster in ipairs(self:equip_all_ids()) do say(monster) end
        elseif rule.kind == "type" then
            for _, monster in ipairs(by_type[rule.target] or {}) do say(monster) end
        else
            if (rule.target >= 1 and rule.target <= self.game.count) or self:card_of_id(rule.target) then say(rule.target) end
            for _, monster in ipairs(by_base[rule.target] or {}) do
                if monster ~= rule.target then say(monster) end
            end
        end
    end
    for _, entry in ipairs(entries) do
        for equip in pairs(entry.speaks or {}) do
            if entry.gated then
                note[equip] = entry.gated
            else
                note[equip] = nil
                -- Within an entry a card is surer than a type, and a type than "replace", the last of
                -- equals winning (equip_rule): so its rules are applied in that order, each rank over the
                -- ones before it -- not in the file's order.
                if entry.replace then apply(equip, entry, {kind = "any", allow = false}) end
                for _, pass in ipairs({{kind = "type"}, {kind = "card"}}) do
                    for _, target in ipairs(entry.targets) do
                        if target.kind == pass.kind then
                            apply(equip, entry, {kind = target.kind, target = target.value, allow = target.allow})
                        end
                    end
                end
            end
        end
    end
    self.equip_cache, self.equip_decided, self.equip_gated = out, decided, note
    return out
end

-- The monsters by base id: {base = {monster, ...}}, made once per change.
function Project:monsters_by_base()
    if self.equip_by_base then return self.equip_by_base end
    local out = {}
    for _, monster in ipairs(self:equip_all_ids()) do
        local base = self:equip_fact(monster).base
        out[base] = out[base] or {}
        out[base][#out[base] + 1] = monster
    end
    self.equip_by_base = out
    return out
end

-- The note of an equip whose answer shown is not always the game's: a gated entry after it (a rule under a
-- mod setting, which applies only while the setting has its value: mods.c entry_used) takes over then. nil
-- when there is none.
function Project:equip_note(equip)
    self:equip_table()
    local setting = self.equip_gated[equip]
    if not setting then return nil end
    return "Another rule takes over while " .. tostring(setting) .. " is set"
end

-- Whether a mod entry decided a pair's answer: what the rows mark "mod" by.
function Project:equip_decided_by_mod(equip, monster)
    self:equip_table()
    local at = self.equip_decided[equip]
    return at ~= nil and at[monster] == true
end

-- The pairs shown: every (equip, monster) the mod's table fits, the disc's and the mod's, in the disc's
-- order then the mod's, each {equip =, monster =, mod = (a mod entry decided it)}. Kept until an entry
-- changes (equip_touched): the screens ask for it on every draw.
function Project:equip_rows()
    if self.equip_rows_cache then return self.equip_rows_cache end
    local table_, rows, seen = self:equip_table(), {}, {}
    local function put(equip, monster, mod)
        local key = equip .. "/" .. monster
        if seen[key] then return end
        seen[key] = true
        rows[#rows + 1] = {equip = equip, monster = monster, mod = mod}
    end
    for _, pair in ipairs(self.equip_disc_list) do
        if table_[pair[1]][pair[2]] ~= false then
            put(pair[1], pair[2], self:equip_decided_by_mod(pair[1], pair[2]))
        end
    end
    local equips = {}
    for equip in pairs(table_) do equips[#equips + 1] = equip end
    table.sort(equips)
    for _, equip in ipairs(equips) do
        local monsters = {}
        for monster in pairs(table_[equip]) do monsters[#monsters + 1] = monster end
        table.sort(monsters)
        for _, monster in ipairs(monsters) do
            if table_[equip][monster] == true then put(equip, monster, self:equip_decided_by_mod(equip, monster)) end
        end
    end
    self.equip_rows_cache = rows
    return rows
end

function Project:equip_name(id) return self:card_name(id) end

-- The name of an own card's base, or nil for a card that is not the mod's: a copy fits what its base fits.
function Project:equip_base(id)
    local item = math.type(id) == "integer" and id > self.game.count and self.added_rules and
        self.added_rules.by_id(self.added, id)
    if not item or not item.base then return nil end
    return self:card_name(item.base)
end

-- The equip cards the editor works with: every card whose type in the mod is Equip (Cards_Type, not the
-- disc's), sorted, then the mod's own ones.
function Project:equip_cards()
    if self.equip_cards_cache then return self.equip_cards_cache end
    local out = {}
    -- The mod's own cards that are Equips, first, in the added list's order: the disc's stand before them by the dozen.
    for _, item in ipairs(self:added_cards()) do
        if item.id and self:equip_fact(item.id).type == self.names.equip_type then out[#out + 1] = item.id end
    end
    for id = 1, self.game.count do
        if self:equip_fact(id).type == self.names.equip_type then out[#out + 1] = id end
    end
    self.equip_cards_cache = out
    return out
end

-- The disc's pairs as a list, in the table's order.
function Project:disc_equip_list()
    self:disc_equip_table()
    return self.equip_disc_list
end

-- The monsters an equip fits now, by number. Kept per equip until an entry changes (equip_touched): the
-- screens ask for it on every draw, and a frame sorts nothing.
function Project:equip_monsters(equip)
    self.equip_monsters_cache = self.equip_monsters_cache or {}
    local kept = self.equip_monsters_cache[equip]
    if kept then return kept end
    local at, monsters = self:equip_table()[equip], {}
    -- The disc's cards, then the mod's own ones that fit, in the added list's order.
    for monster in pairs(at or {}) do
        if at[monster] == true and monster >= 1 and monster <= self.game.count then monsters[#monsters + 1] = monster end
    end
    for _, item in ipairs(self:added_cards()) do
        if item.id and at and at[item.id] == true then monsters[#monsters + 1] = item.id end
    end
    table.sort(monsters)
    self.equip_monsters_cache[equip] = monsters
    return monsters
end

-- Whether a pair is not as the disc has it.
function Project:equip_changed(equip, monster)
    local at = self:equip_table()[equip]
    local now = at and at[monster]
    return (now == true) ~= self:disc_equips(equip, monster)
end

-- Sets whether an equip fits a monster, or nil for as the disc has it: when the file's entries changed the
-- pair, the screen gets an entry restoring the disc's answer (a later entry wins, tables.c equip_rule).
function Project:set_equip(equip, monster, fits)
    for i = #self.equip_screen, 1, -1 do
        local edit = self.equip_screen[i]
        if edit.card == equip then
            local kept = {}
            for _, target in ipairs(edit.targets) do
                if not (target.kind == "card" and target.value == monster) then kept[#kept + 1] = target end
            end
            edit.targets = kept
            -- An edit with no target left (all its pairs set back) is no edit: it would be read as saying
            -- nothing.
            if #kept == 0 and not edit.replace then table.remove(self.equip_screen, i) end
        end
    end
    -- nil is "as the disc has it", kept as it is: Save resolves it when it writes (equip_entries), against the
    -- disc as it is then -- a card that is no Equip now writes nothing (its change is kept), and the answer
    -- resolved now would be the wrong one once the type is given back.
    -- The change is the screen's, the pair as it was set. The screen reads the projected list (what Save
    -- writes), so it shows at once the answer the change gives -- the wanted one when it can be written, the
    -- real one when it cannot (a change Save refuses, a pair a card it reads as answers otherwise): it never
    -- shows more than the file will have. Nothing is written for a pair already answered as wanted
    -- (equip_edits); Save writes the card's entry after every entry that can speak for it (equip_order).
    self.equip_edit_cache = nil
    self.equip_projected_cache = nil
    local edit = self:equip_edit_for(equip)
    edit.targets[#edit.targets + 1] = {kind = "card", value = monster, allow = fits}
    self:equip_touched()
end

-- The screen's entry for an equip, made when it has none.
function Project:equip_edit_for(equip)
    for _, edit in ipairs(self.equip_screen) do
        if edit.card == equip then return edit end
    end
    local edit = {card = equip, replace = false, targets = {}, order = #self.equip_screen + 1}
    self.equip_screen[#self.equip_screen + 1] = edit
    return edit
end

-- --- rituals --------------------------------------------------------------
--
-- The disc's ritual table (yfm.cards.rituals: {ritual, tribute 1-3, result} records, the first
-- one of a ritual being what the table has; the duel answers with the last one) with the mod's
-- "rituals" entries over it, in the order the game applies them (src/pc/cards/tables.c
-- read_rituals): each entry is {"card": R} and a body the game reads -- "tributes" (one to five
-- cards or condition objects), "tributes_from" ("field", "hand" or "both"), "result" (a card, or
-- null to take the ritual away), and "setting"/"value" to switch it. The latest entry of a
-- ritual card is the one used (Tables_RitualRule, Tables_Ritual...), so the screen shows that
-- one, as the game does.
-- `ritual_file` is the file's entries as the editor reads them (each with its place `at`, and the
-- editor's own entry of a card marked `own`), and `ritual_screen` what the screen set since the mod
-- was opened or saved.

-- A rule as the entry written for it: the keys the C writer writes (editor_data.c collect_rituals,
-- in its order), a removed one as a null "result", and a table marked as a null where it is one.
local function ritual_entry(rule)
    local entry = {card = rule.card}
    if rule.removed then entry.result = false else entry.result = rule.result end
    if not rule.removed then
        local tributes = {}
        for i, tribute in ipairs(rule.tributes or {}) do tributes[i] = tribute end
        if #tributes > 0 then entry.tributes = tributes end
        -- "field" is the game's default: it is not written
        local where = rule.tributes_from or rule.from
        entry.tributes_from = where ~= "field" and where or nil
    end
    entry.setting, entry.value = rule.setting, rule.value
    -- A take-out is exactly {"card": C, "result": null}: no other key (is_editor_ritual), the
    -- null kept by the metatable as the file's own null is (push_json). The rule the C writer gets
    -- keeps `removed` (editor_data.c collect_rituals writes the null result for it): ritual_edits
    -- sets it on the rule, not on this entry.
    if rule.removed then setmetatable(entry, {__null = {result = true}}) end
    return entry
end

-- The members of an object as the file has them, duplicates too: push_json keeps every name in the
-- metatable's `__order` (a table made by a script has none, so its pairs are its members).
local function members_of(entry)
    local meta, out, seen = getmetatable(entry), {}, {}
    local order = type(meta) == "table" and meta.__order
    if type(order) == "table" then
        for _, name in ipairs(order) do out[#out + 1], seen[name] = name, true end
        for name in pairs(entry) do
            if not seen[name] then out[#out + 1] = name end
        end
        return out
    end
    for name in pairs(entry) do out[#out + 1] = name end
    table.sort(out, function(a, b) return tostring(a) < tostring(b) end)
    return out
end

-- Whether an entry of the file is one the editor wrote, exactly: its members, duplicates included, are "card",
-- "add" and "remove" -- what editor_data.c's collect_equips builds -- its card is a whole number of a card there is
-- (the disc's or the mod's own), and each list is a list of card numbers. Anything else (a "bonus", a "setting", a type or a name in a list, a card in
-- quotes, a key written twice) is hand-written, and stays as it is.
function Project:is_editor_equip(entry)
    if not entry.targets or entry.replace then return false end
    local raw, has = entry.raw or {}, {}
    for _, key in ipairs(members_of(raw)) do
        if key ~= "card" and key ~= "add" and key ~= "remove" then return false end
        if has[key] then return false end -- a key written twice: the game reads one, the screen another
        has[key] = true
    end
    -- Whether a member's value is a card as the editor writes one: a disc card as a NUMBER (a name or a number in
    -- quotes is hand-written), or one of the mod's own cards, by its id or by the text the C writes for it.
    local function own(value)
        local card = self:pool_card(value)
        return card ~= nil and card > self.game.count and self:card_of_id(card) ~= nil
    end
    local function written(value)
        if math.type(value) == "integer" then return value >= 1 and value <= self.game.count or own(value) end
        return own(value)
    end
    local function written_list(list) return self:written_card_list(list) end
    return has.card == true and has.add == true and has.remove == true and written(raw.card) and
        written_list(raw.add) and written_list(raw.remove)
end

-- Whether a list of an entry is one the editor writes: a list of cards as is_editor_equip reads a value (a disc
-- card as a number, or one of the mod's own, by its id or its text).
function Project.written_card_list(self, list)
    if type(list) ~= "table" then return false end
    for key, value in pairs(list) do
        if math.type(key) ~= "integer" or key < 1 then return false end
        if math.type(value) == "integer" then
            if value < 1 or (value > self.game.count and self:card_of_id(value) == nil) then return false end
        else
            local card = self:pool_card(value)
            if card == nil or card <= self.game.count or self:card_of_id(card) == nil then return false end
        end
    end
    return true
end

-- Whether the equip, or one of the ids it is read for (its base, its effect: Tables_Equip), is `id`: what a
-- later entry of `id` says is a later entry of the equip's too.
function Project:equip_reads_as(equip, id)
    for _, each in ipairs(self:equip_ids(equip)) do if each == id then return true end end
    return false
end

-- The file's readable entries by card, each list in the file's order (its `at`): the same entries,
-- indexed once per change, so a question reads the card's only, not every entry.
function Project:equip_file_index()
    if self.equip_file_by_card then return self.equip_file_by_card end
    local out = {}
    for _, entry in ipairs(self.equip_file) do
        if entry.targets then
            out[entry.card] = out[entry.card] or {}
            out[entry.card][#out[entry.card] + 1] = entry
        end
    end
    self.equip_file_by_card = out
    return out
end

-- The entries of the ids the equip is read for (equip_ids), in the file's order, as one list: the
-- lists of the index joined by `at`.
function Project:equip_entries_for(equip, index)
    local ids = self:equip_ids(equip)
    if #ids == 1 then return (index or self:equip_file_index())[ids[1]] or {} end
    local wanted, out = {}, {}
    for _, id in ipairs(ids) do
        for _, entry in ipairs((index or self:equip_file_index())[id] or {}) do wanted[entry.at] = entry end
    end
    for _, entry in ipairs(self.equip_file) do
        if wanted[entry.at] then out[#out + 1] = entry end
    end
    return out
end

-- What the file's entries make of one pair, over the disc: true or false, as Tables_Equip answers (the latest
-- entry that says anything deciding, of any id the equip is read for: itself, its base, its effect).
function Project:equip_file_answer(equip, monster)
    local m = self:equip_fact(monster)
    local answer, monster_type, base_monster = self:disc_equips(equip, monster), m.type, m.base
    for _, entry in ipairs(self:equip_entries_for(equip)) do
        local said = entry_answer(entry, monster, monster_type, base_monster)
        if said ~= nil then answer = said end
    end
    return answer
end

-- Where the editor's own entry of an equip is in the file (its place, 1-based, of every entry), or nil when
-- there is none. An entry is the own one only if is_editor_equip reads it, and no later entry can speak for the
-- equip: not one of the equip, nor of its base or effect id, whatever it is (gated, unreadable, unknown keys) --
-- the game reads the latest entry that says anything, so an old own entry could not speak for the equip any more.
-- A later entry speaks for the equip in either direction: of a card the equip reads as, or of a card that reads
-- as the equip.
function Project:written_equip(equip)
    local at
    for _, entry in ipairs(self.equip_file) do
        -- The text and the id are the same card (the C writes an own card's text).
        if self:pool_card(entry.card) == equip and self:is_editor_equip(entry) then at = entry.at end
    end
    if not at then return nil end
    -- Every later entry of the file, as the file has it: one the editor cannot show (a gate, an unknown key, a
    -- list it does not read) still speaks for the card the game reads it for.
    local items = self.equip_items or {}
    for i = at + 1, #items do
        local entry = items[i]
        local card = type(entry) == "table" and self:pool_card(entry.card)
        -- A later entry of a card that is no disc card (a mod's copy) may speak for the equip too: it
        -- reads as its base or its effect, either of which may be this one (defect 4 of review 3).
        if card then
            if self:equip_reads_as(equip, card) or self:equip_reads_as(card, equip) then return nil end
        elseif type(entry) == "table" and entry.card ~= nil then
            return nil
        end
    end
    return at
end

-- A requirement object's keys the game reads (tables.c ritual_requirement).
Project.RITUAL_KEYS = {"card", "type", "fusion_group", "min_attack", "min_defense", "max_attack", "max_defense",
                       "min_level", "max_level", "defense_gt_attack"}

-- The type number of a Ritual card (names.lua types: 22).
Project.RITUAL_TYPE = 22

-- The requirement values the game reads (tables.c ritual_requirement): a number from 0 to
-- CARD_STAT_MAX (9999) for the stats, 0 to 12 for a level.
Project.RITUAL_NUMBERS = {min_attack = 9999, min_defense = 9999, max_attack = 9999, max_defense = 9999,
                          min_level = 12, max_level = 12}

-- Whether a requirement's "type" is one the game reads: a monster type's name (cards.c
-- Cards_IsMonsterType: the types before the first magic one, names.lua's first_magic).
function Project:ritual_type_ok(value)
    if type(value) ~= "string" then return false end
    local first_magic = self.names.first_magic or 20
    -- The game matches the letters only (cards.c Names_SameLetters): "dragon" is Dragon,
    -- "Winged-Beast" is Winged Beast.
    for id, name in pairs(self.names.types or {}) do
        if letters(name) == letters(value) then return id < first_magic end
    end
    -- A monster type the mod itself declares (its "card_types"), as the game knows it.
    for _, name in ipairs(self.monster_types or {}) do
        if letters(name) == letters(value) then return true end
    end
    return false
end

-- Whether a requirement's "fusion_group" is one the game reads: a secondary fusion group's name
-- (cards.c Cards_FusionGroupNamed). Another mod's group is not known here, and the game drops it.
Project.RITUAL_GROUPS = {"AngelWinged", "Bugrothian", "Egg", "Elf", "FeatherFromBear", "FeatherFromHarpie",
                         "FeatherFromMachine", "Female", "Jar", "Koumorian", "MercuryMagicUser",
                         "MercurySpellcaster", "Mirror", "MusKingian", "MystElfian", "Rainbow", "Sheepian",
                         "Thronian", "Turtle", "UsableBeast"}
function Project:ritual_group_ok(value)
    if type(value) ~= "string" then return false end
    for _, name in ipairs(self.RITUAL_GROUPS) do
        if letters(name) == letters(value) then return true end
    end
    return false
end

-- Whether a requirement's number is one the game reads: a whole number in its range.
function Project:ritual_number_ok(key, value)
    return math.type(value) == "integer" and value >= 0 and value <= (self.RITUAL_NUMBERS[key] or -1)
end

-- A card a ritual names -- its entry's "card", a tribute, a result -- as the editor knows it: a disc card as
-- number_of reads it, or one of the mod's own cards by its id or by the text mod.json calls it (pool_card).
-- nil for a text that is no card of this mod.
function Project:ritual_card(value)
    if math.type(value) == "integer" and value > self.game.count then
        return self:card_of_id(value) ~= nil and value or nil
    end
    if type(value) ~= "string" or not value:find(":", 1, true) then return self:number_of(value) end
    local card = self:pool_card(value)
    return card ~= nil and card > self.game.count and self:card_of_id(card) ~= nil and card or nil
end

-- A tribute as the game reads it (tables.c ritual_requirement): a card, or a requirement object
-- whose keys are the game's and whose values it reads -- a card 1 to the disc's count, a monster
-- type by name, a fusion group by name, a number in range, a true or false -- with no bound above
-- the other. A key the game does not know is left out of it (the rest of the requirement read).
-- nil when the editor cannot show it; nil and why when the game drops the entry for it.
function Project:read_tribute(tribute)
    if type(tribute) == "table" then
        local read, keys = {}, {}
        for _, key in ipairs(members_of(tribute)) do
            if keys[key] then return nil end -- written twice: the game reads one, the screen another
            keys[key] = true
            local value = tribute[key]
            if key == "card" then
                read.card = self:ritual_card(value)
                -- A card the disc lacks may be a mod's, which the game knows: not a drop.
                if not read.card then return nil end
            elseif key == "type" then
                if not self:ritual_type_ok(value) then return nil, "a tribute's \"type\" is not a monster type" end
                read.type = value
            elseif key == "fusion_group" then
                if not self:ritual_group_ok(value) then return nil, "a tribute's \"fusion_group\" is not a known group" end
                read.fusion_group = value
            elseif key == "defense_gt_attack" then
                -- A JSON null reaches Lua as false: the game wants a JSON bool, and drops the entry
                -- for a null (tables.c ritual_requirement).
                if type(value) ~= "boolean" or is_null(tribute, key) then
                    return nil, "a tribute's \"defense_gt_attack\" is not true or false"
                end
                read.defense_gt_attack = value
            elseif self.RITUAL_NUMBERS[key] then
                -- The game reads the number as Json_Number does: a whole number, or a string
                -- (decimal or 0x hex) or a boolean it makes one of (json.c). The editor shows it
                -- as the number; a hand-written form is never the own entry (ritual_requirement_ok).
                local number = value
                if type(value) == "string" then
                    local decimal, hex = value:match("^%s*([+-]?%d+)%s*$"), value:match("^%s*([+-]?0[xX]%x+)%s*$")
                    number = decimal and math.tointeger(tonumber(decimal)) or
                             (hex and math.tointeger(tonumber(hex)))
                elseif type(value) == "boolean" and not is_null(tribute, key) then
                    number = value and 1 or 0
                end
                if math.type(number) ~= "integer" or number < 0 or number > self.RITUAL_NUMBERS[key] then
                    return nil, "a tribute's \"" .. key .. "\" is not 0 to " .. self.RITUAL_NUMBERS[key]
                end
                read[key] = number
            end -- any other key: the game notes it and leaves it out
        end
        if next(read) == nil then return nil, "a tribute has no requirement" end
        if read.min_attack and read.max_attack and read.min_attack > read.max_attack then
            return nil, "a tribute's minimum ATK is above its maximum"
        end
        if read.min_defense and read.max_defense and read.min_defense > read.max_defense then
            return nil, "a tribute's minimum DEF is above its maximum"
        end
        if read.min_level and read.max_level and read.min_level > read.max_level then
            return nil, "a tribute's minimum level is above its maximum"
        end
        return read
    end
    return self:ritual_card(tribute)
end


-- Whether a ritual entry's card may count at all (tables.c read_rituals): the card, as the mod
-- makes it, is a Ritual card, and the disc type of the card it plays by is a ritual's too.
function Project:ritual_plays(card)
    if self:type_of(card) ~= self.RITUAL_TYPE then return false end
    local effect = self:effect_of(card)
    local disc = self:disc(effect)
    return disc ~= nil and disc.type == self.RITUAL_TYPE
end

-- Whether a card is one of the mod's own that a ritual may name: an own card, typed Ritual, whose
-- played card (effect_of) has the disc type Ritual -- what ritual_plays asks of any card.
function Project:ritual_own_card(card)
    if math.type(card) ~= "integer" or card <= self.game.count then return false end
    if self:card_of_id(card) == nil then return false end
    return self:ritual_plays(card)
end

-- Every card the file's "rituals" entries name, as numbers, once each, in the file's order.
function Project:ritual_cards()
    local out, seen = {}, {}
    for _, item in ipairs(self.ritual_items or {}) do
        local card = type(item) == "table" and self:ritual_card(item.card)
        if card and not seen[card] then seen[card] = true; out[#out + 1] = card end
    end
    return out
end

-- Whether an entry names a card the editor cannot resolve: its result, or a tribute -- a plain id, a
-- string, or a requirement object's card -- that is no card of the disc (a mod's card, which the game
-- may know: tables.c Cards_Reference). A result of null or false is no card named (the second is a
-- dropped entry, no answer).
function Project:ritual_entry_unreadable(entry)
    local result = entry.result
    if result ~= nil and result ~= false and not is_null(entry, "result") and not self:ritual_card(result) then
        return true
    end
    -- A tribute the editor cannot read (read_tribute nil): a card it cannot name, a requirement it
    -- cannot parse (a null where the game wants a bool, ...). Any key is read: no key-only test.
    for _, tribute in ipairs(type(entry.tributes) == "table" and entry.tributes or {}) do
        if self:read_tribute(tribute) == nil then return true end
    end
    return false
end

-- Why a ritual card is LOCKED -- the tab shows the note and writes nothing of it (ritual_note,
-- ritual_edits) -- or nil: "effect" when the mod gives it another card's effect (the game answers it
-- with that card's ritual: Duel_CheckRitual, Cards_EffectId), "entry" when any of its entries, gated
-- or not, names a card the editor cannot resolve. Over-locking is safe: mod.json is the way to edit it.
function Project:ritual_lock(card)
    -- Any card playing by another's ritual (its mod "effect", or a copy whose base is another card):
    -- the game's answer may be that card's rule, which this tab cannot show or write safely.
    -- The mod's own Ritual cards are the exception: a rule naming the copy replaces what it plays as.
    if self:effect_of(card) ~= card and not self:ritual_own_card(card) then return "effect" end
    for _, item in ipairs(self.ritual_items or {}) do
        if type(item) == "table" and self:ritual_card(item.card) == card and self:ritual_entry_unreadable(item) then
            return "entry"
        end
    end
    return nil
end

-- The body of a ritual entry as the game reads it: {tributes = {...}, from = ..., result = ...,
-- removed = true, setting = ...}. nil when the editor cannot show it (it stays in the file).
-- `dropped` is set (with why) for an entry the game itself leaves out: it changes nothing, so it
-- is shown as the disc's recipe with the why.
function Project:read_ritual(entry, dropped)
    if type(entry) ~= "table" then return nil end
    local card = self:ritual_card(entry.card)
    if not card then
        if dropped then dropped.why = "its \"card\" is not a card the editor knows" end
        return nil
    end
    -- The game leaves the entry out when the card is no ritual played as one.
    if not self:ritual_plays(card) then
        if dropped then dropped.why = "its \"card\" is not a ritual card whose effect is a ritual's" end
        return nil
    end
    local out = {card = card, tributes = {}, setting = entry.setting, value = entry.value}
    -- A JSON null reaches Lua as false, as JSON false does: the entry's metatable keeps which
    -- members were nulls (editor_data.c push_json, project.lua's is_null). A null result takes
    -- the ritual away (tables.c read_rituals); no "result" member at all, or a false, drops the
    -- entry.
    local null_result = is_null(entry, "result")
    if null_result then
        -- The game reads the result first and ignores tributes and tributes_from with a null
        -- (tables.c read_rituals): they are not parsed, so a take-out with anything beside it is
        -- still a take-out.
        out.removed = true
        return out
    elseif entry.result == nil then
        if dropped then dropped.why = "it has no \"result\"" end
        return nil
    elseif entry.result == false then
        if dropped then dropped.why = "its \"result\" is false, not a card" end
        return nil
    else
        out.result = self:ritual_card(entry.result)
        if not out.result then
            -- A mod's card (a number past the disc's, or a stable identity like "mod:id:n") is
            -- one the game may know when that mod is on (tables.c Cards_Reference): the editor
            -- cannot show it, and it is no reason to say the game does not use the rule.
            -- It is kept, marked unread: the game may read it when that mod is on, so the tab
            -- shows it as the file's and Save writes nothing for it (ritual_unread).
            if type(entry.result) == "string" or
               (math.type(entry.result) == "integer" and entry.result > self.game.count) then
                out.unread = true
                return out
            end
            if dropped then dropped.why = "its \"result\" is not a card the disc has" end
            return nil
        end
    end
    if type(entry.tributes) ~= "table" then
        if dropped then dropped.why = "its \"tributes\" is not a list" end
        return nil
    end
    -- The game checks the count before it reads any tribute (tables.c read_rituals): six of them
    -- is dropped whatever they are.
    local given = 0
    for _ in pairs(entry.tributes) do given = given + 1 end
    if given > 5 then
        if dropped then dropped.why = "it has more than five tributes" end
        return nil
    end
    if entry.tributes_from ~= nil then
        local where = entry.tributes_from
        if where ~= "field" and where ~= "hand" and where ~= "both" then
            if dropped then dropped.why = "its \"tributes_from\" is not \"field\", \"hand\" or \"both\"" end
            return nil
        end
        out.from = where
    end
    for _, tribute in ipairs(entry.tributes) do
        local read, why = self:read_tribute(tribute)
        if not read then
            if dropped and why then dropped.why = why end
            return nil
        end
        out.tributes[#out.tributes + 1] = read
    end
    if #out.tributes > 5 then
        if dropped then dropped.why = "it has more than five tributes" end
        return nil
    end
    if #out.tributes < 1 then
        if dropped then dropped.why = "it has no tributes" end
        return nil
    end
    return out
end

-- A "rituals" list read from its start into a fresh result -- {file = the entries the editor
-- reads (each with its real place `at` and its own mark), dropped = the entries the game leaves
-- out (with why), entries = how many the list has} -- leaving the project's own state alone: the
-- screen reads the list Save would write with it, as opening the mod reads the file.
function Project:ritual_list(rituals, no_own)
    local out = {file = {}, dropped = {}, entries = 0}
    if type(rituals) ~= "table" then return out end
    -- The place of each card's last entry, in one pass: an entry of a card is the editor's own
    -- only when no entry of the same card comes after it (is_editor_ritual).
    local last_at
    if not no_own then
        last_at = {}
        for at, entry in ipairs(rituals) do
            -- By the card number it names: 10, "10" and the card's name are one card (number_of), and a mod's
            -- own card by its id or its text (ritual_card).
            local card = type(entry) == "table" and self:ritual_card(entry.card)
            if card then last_at[card] = at end
        end
    end
    for at, entry in ipairs(rituals) do
        -- An entry the game leaves out is kept too, with why: it changes nothing, and the tab
        -- shows the disc's recipe for it with that (and Save keeps it as the file has it).
        local dropped = {}
        local read = self:read_ritual(entry, dropped)
        out.entries = out.entries + 1
        if read then
            -- Its place in the file, and whether it is the editor's own entry (a later one of the
            -- card wins, so only the last one of a card is).
            read.at = out.entries
            out.file[#out.file + 1] = read
            if last_at and self:is_editor_ritual(entry, at, last_at) then read.own = true end
            -- A readable entry the game still leaves out (a false result, a tribute of no card):
            -- it changes nothing, and the tab notes why, as a reopened mod notes it. The editor's
            -- own entry is not one of them: what it writes, the game reads.
            if dropped.why and not read.own then
                out.dropped[#out.dropped + 1] = {card = read.card, why = dropped.why, at = out.entries}
            end
        elseif dropped.why then
            local card = type(entry) == "table" and self:ritual_card(entry.card)
            if card then
                out.dropped[#out.dropped + 1] = {card = card, why = dropped.why, at = out.entries}
            end
        end
    end
    return out
end

-- A "rituals" list read again from its start: `ritual_file` (each entry's real place `at` and its
-- own mark), `ritual_dropped` and `ritual_entries` are the list's, and `ritual_items` keeps the
-- list's entries themselves, for Save to rebuild it (ritual_saved).
function Project:read_rituals(rituals)
    local read = self:ritual_list(rituals)
    self.ritual_file, self.ritual_dropped, self.ritual_entries = read.file, read.dropped, read.entries
    self.ritual_items = type(rituals) == "table" and rituals or nil
end

-- The disc's ritual records, read once: {ritual, t1, t2, t3, result} each, in the table's
-- order, and the first at ritual_disc_at[ritual] (the game's table lookup is the first record:
-- Duel_CheckRitual walks it from the start, a mod's rule searched from the end).
function Project:disc_ritual_rows()
    if self.ritual_rows_disc then return self.ritual_rows_disc end
    local rows, at = {}, {}
    local source = self.game.rituals
    for _, row in ipairs(source and source() or {}) do
        rows[#rows + 1] = {ritual = row[1], tributes = {row[2], row[3], row[4]}, result = row[5]}
        if at[row[1]] == nil then at[row[1]] = rows[#rows] end
    end
    self.ritual_rows_disc, self.ritual_disc_at = rows, at
    return rows
end

-- The disc's recipe of a ritual, if it has one: the card's, or -- a card that plays by another
-- card's ritual ("effect") -- that card's.
function Project:disc_ritual(ritual)
    self:disc_ritual_rows()
    local row = self.ritual_disc_at[ritual]
    if row then return row end
    local effect = self:effect_of(ritual)
    if effect ~= ritual and self.ritual_disc_at[effect] then
        -- A card that only plays by another's ritual is no ritual itself: it is shown as that one
        -- when the mod makes it a Ritual too.
        return self:ritual_plays(ritual) and self.ritual_disc_at[effect] or nil
    end
    return nil
end

function Project:ritual_touched()
    self.ritual_cache, self.ritual_rows_cache, self.ritual_edit_cache = nil, nil, nil
    self.ritual_projection = nil
end

-- The "rituals" list Save would leave in the file: the file's entries without the own entries the
-- pending complete changes replace (own_at), then the entries Save writes, in the order it writes
-- them (mod_project.c add_rituals). nil when the file has no list (no "rituals" member).
function Project:ritual_projected()
    if self.ritual_projection then return self.ritual_projection end
    local items = self.ritual_items or {}
    local rules = self:ritual_edits()
    local function empty(rule)
        return rule.tributes == nil and rule.result == nil and not rule.removed and rule.setting == nil
    end
    local replaced = {}
    for _, rule in ipairs(rules) do
        if rule.own_at and rule.own_at > 0 then replaced[rule.own_at] = true end
    end
    local out = {}
    for i, entry in ipairs(items) do
        if not replaced[i] then out[#out + 1] = entry end
    end
    for _, rule in ipairs(rules) do
        if not empty(rule) then out[#out + 1] = ritual_entry(rule) end
    end
    self.ritual_projection = out
    return out
end

-- The table as the mod makes it: the disc's rituals, the file's entries, then the screen's.
-- Each is {ritual, tributes, from, result, removed, mod, setting}: the latest entry of a ritual
-- is the game's, the file's entries in the file's order and the screen's after them.
function Project:ritual_table()
    if self.ritual_cache then return self.ritual_cache end
    local at, list = {}, {}
    local function entry(ritual)
        if not at[ritual] then
            at[ritual] = {ritual = ritual}
            list[#list + 1] = at[ritual]
        end
        return at[ritual]
    end
    for _, row in ipairs(self:disc_ritual_rows()) do
        -- A record the disc's bytes make no card of (0 or past CARD_COUNT) is no ritual: the
        -- game's table has no row for it, so the editor shows none (and never indexes a nil card).
        -- A card the mod makes no Ritual has no ritual the game reads, the disc's table's
        -- included: the game drops any entry for it (tables.c read_rituals), so no row is shown.
        if self:disc(row.ritual) and self:ritual_plays(row.ritual) and not at[row.ritual] then
            local e = entry(row.ritual)
            e.tributes, e.result, e.disc = row.tributes, row.result, true
        end
    end
    -- A card the mod makes a ritual through its "effect" (a copy of a ritual, or one naming one)
    -- and the disc has no ritual of its own: the effect's recipe is its, as the game plays it.
    -- Every card with a mod entry or a mod "effect" (card_effects, kept off the card's fields).
    local inherited, seen = {}, {}
    for id in pairs(self.entries or {}) do seen[id] = true end
    for id in pairs(self.card_effects or {}) do seen[id] = true end
    for id in pairs(seen) do inherited[#inherited + 1] = id end
    table.sort(inherited)
    for _, id in ipairs(inherited) do
        if not at[id] and self:ritual_plays(id) then
            local row = self:disc_ritual(id)
            if row then
                local e = entry(id)
                e.tributes, e.result, e.disc = row.tributes, row.result, true
            end
        end
    end
    local function put(read, mod)
        -- A gated entry (a rule under a mod setting) applies only while the setting has its value
        -- (mods.c Mods_EntryUsed), which the editor cannot read: it is no answer of the row, and the
        -- row keeps the ungated answer before it -- with the setting noted (ritual_note).
        if self:entry_gated(read) then
            -- A gated entry is a row of its own when the card has none yet (no disc ritual, no other
            -- entry): the note says what may take over.
            local e = at[read.card]
            if e then e.gated = read.setting else entry(read.card).gated = read.setting end
            return
        end
        -- An entry the editor cannot read (a card of another mod) may still be the game's: it is no
        -- answer shown, and the row keeps the one before it. Its card is locked (ritual_lock).
        if read.unread then return end
        local e = entry(read.card)
        e.tributes, e.from, e.result, e.removed = read.tributes, read.from, read.result, read.removed
        e.mod, e.setting, e.disc = mod, nil, false
        e.gated = nil
    end
    -- The file as Save would leave it, read by the same reader that opens the mod: the rows, the
    -- notes and the dropped warnings are those after Save and after reopening, by construction.
    -- With nothing pending the file is as it is: its own reading (ritual_file) is reused, no own
    -- mark read again (the rows take no own mark).
    local file
    if #self:ritual_edits() == 0 then
        file = self.ritual_file
    else
        local projected = self:ritual_projected()
        file = projected and self:ritual_list(projected, true).file or self.ritual_file
    end
    for _, read in ipairs(file) do put(read, true) end
    -- A disc card that plays by another's ritual, with no entry and no disc recipe of its own: what the mod makes
    -- of that one is what it makes too, over the disc's recipe of it. (Before the incomplete changes: what the game
    -- makes until they are whole. An entry of its own under a setting keeps its gate.)
    for _, id in ipairs(inherited) do
        local own = self.ritual_disc_at[id] or at[id] and at[id].mod
        local from = not own and self:ritual_plays(id) and at[self:effect_of(id)]
        if from and from.mod then
            local e = entry(id)
            e.tributes, e.from, e.result, e.removed, e.gated = from.tributes, from.from, from.result, from.removed, e.gated or from.gated
        end
    end
    -- Then the changes Save cannot write yet, laid over as the incomplete rows they are, and the
    -- gate of a change that writes nothing (the row's own, kept: set_ritual).
    for _, read in ipairs(self.ritual_screen) do
        -- A change of a card no longer a ritual is not shown (its row is gone); it is kept.
        if read.incomplete and self:ritual_plays(read.card) then put(read, true) end
    end
    for _, read in ipairs(self.ritual_screen) do
        local e = read.gated and at[read.card]
        if e then e.gated = read.gated end
    end
    -- The mod's own Ritual cards, after the disc's and the file's: one with its own rule keeps that
    -- row (a take-out too); one without gets what the card it plays as makes in this mod, marked
    -- from_base so the screen can tell. A card that is no Ritual is no row.
    local making = {}
    local function own_row(id)
        if at[id] then return at[id] end
        if making[id] then return nil end
        making[id] = true
        local e = entry(id)
        e.mod = false
        local base = self:effect_of(id)
        if base ~= id then
            -- The game takes the effect's card once (Cards_EffectId): that card's own entry or its recipe on the
            -- disc, and never what it plays as itself.
            local from = at[base]
            if from and not from.mod and not self.ritual_disc_at[base] then from = nil end
            -- A base the mod makes no Ritual has no row, and no entry of it counts; the copy still plays by
            -- the disc's recipe of it (Duel_CheckRitual looks up the effect's card, not its type).
            if not from then from = self:disc_ritual_rows() and self.ritual_disc_at[base] end
            e.from_base = base
            if from then
                e.tributes, e.from, e.result, e.removed = from.tributes, from.from, from.result, from.removed
                -- The base's gate is noted on the copy's page too (ritual_note): it makes just the
                -- same. Its lock is read there, not kept on the row: the copy stays editable.
                e.from_gated = from.gated
            end
        end
        making[id] = nil
        return e
    end
    for _, item in ipairs(self:added_cards()) do
        if item.id and self:ritual_plays(item.id) then own_row(item.id) end
    end
    -- Every row is locked by ritual_lock, whatever made it (the disc's ritual, a mod entry, an
    -- inherited effect's): it says why (ritual_note), its buttons are off (the screen reads
    -- ritual_locked), and set_ritual refuses it. A card of the file with no row gets one, locked.
    for _, card in ipairs(self:ritual_cards()) do
        local why = self:ritual_lock(card)
        if why then entry(card).locked = why end
    end
    for _, e in ipairs(list) do
        local why = self:ritual_lock(e.ritual)
        if why then e.locked = why end
    end
    self.ritual_cache = list
    return list
end

-- The rituals shown, in the disc's order then the mod's own: the disc's table, the ones a mod
-- entry changes, and the ones a mod adds (a card past the disc's, a removed ritual's row).
function Project:ritual_rows()
    if self.ritual_rows_cache then return self.ritual_rows_cache end
    local rows = {}
    for _, e in ipairs(self:ritual_table()) do rows[#rows + 1] = e end
    -- The disc's, by card, then the mod's own (own ids after the disc's, in their order).
    table.sort(rows, function(a, b)
        local oa, ob = a.ritual > self.game.count, b.ritual > self.game.count
        if oa ~= ob then return ob end
        local da, db = self:disc_ritual(a.ritual) ~= nil, self:disc_ritual(b.ritual) ~= nil
        if da ~= db then return da end
        return a.ritual < b.ritual
    end)
    self.ritual_rows_cache = rows
    return rows
end

function Project:ritual_name(id)
    local name = self:card_name(id)
    return name ~= "?" and name or tostring(id)
end

-- The note of a ritual whose answer shown is not always the game's: a gated entry after it (a rule
-- under a mod setting, which applies only while the setting has its value: mods.c Mods_EntryUsed)
-- takes over then. nil when there is none.
function Project:ritual_note(ritual)
    local row = self:ritual_of(ritual)
    if not row then return nil end
    local locked, gated = row.locked, row.gated or row.from_gated
    -- A copy with no rule of its own makes what its base makes: the base's page's notes are its too.
    -- The base's lock is no lock of the copy's (ritual_lock reads the card itself): it may still get
    -- a rule of its own.
    if row.from_base then
        local base = self:ritual_of(row.from_base)
        if base then
            locked = locked or base.locked
            gated = gated or base.gated
        end
    end
    -- A locked card: the recipe shown is not what the game answers (ritual_lock).
    if locked == "effect" then return "Plays by another card's ritual (effect): edit it in mod.json" end
    if locked == "entry" then return "An entry names a card this editor does not know: edit it in mod.json" end
    if not gated then return nil end
    return "Another rule takes over while " .. tostring(gated) .. " is set"
end

-- Why the game leaves out the mod's entries for a ritual (tables.c read_rituals), in the file's
-- order: a "result" that is false, or no "result" at all. They change nothing -- the disc's
-- recipe (or an earlier entry) is what the game uses -- so the tab shows that with these, and
-- Save keeps them as the file has them.
function Project:ritual_notes(ritual)
    local out = {}
    for _, each in ipairs(self.ritual_dropped) do
        if each.card == ritual then out[#out + 1] = each.why end
    end
    return out
end

function Project:ritual_of(ritual)
    for _, row in ipairs(self:ritual_rows()) do
        if row.ritual == ritual then return row end
    end
end

-- Whether a ritual is not as the disc has it.
function Project:ritual_changed(ritual)
    local row = self:ritual_of(ritual)
    if not row then return false end
    -- An own card without a rule of its own has nothing of the mod's to take back.
    if row.from_base then return false end
    -- An own card with a rule of its own (in the file, or on the screen) is changed, whatever it
    -- says: "As its base" has to be able to delete it.
    if row.ritual > self.game.count then
        if row.mod == true then return true end
        for _, read in ipairs(self.ritual_screen or {}) do
            if read.card == row.ritual and not read.disc then return true end
        end
        return false
    end
    if row.mod ~= true then return false end
    local disc = self:disc_ritual(ritual)
    -- Taken out: a change when the disc has the ritual (a mod's own is just let go of).
    if row.removed then return disc ~= nil end
    if not disc then return true end
    -- A mod's entry the disc's own table gives the same answer for is no change shown.
    if not same(row.tributes, disc.tributes) or row.result ~= disc.result then return true end
    return (row.from or "field") ~= "field"
end

-- Sets a ritual: its tributes, where from, what it summons (nil: take it away), or "disc" for
-- as the disc has it (the disc's entries over it again). A recipe with tributes but no result yet
-- (or a result but no tributes) is kept as the screen's, marked incomplete: Save never writes it
-- (a ritual entry needs both), until the other is there.
function Project:set_ritual(ritual, tributes, from, result)
    -- A locked card writes nothing (ritual_edits): an edit of it would never be written, and a half
    -- one would keep Save blocked for ever (ritual_incomplete). Refused, nothing recorded.
    if self:ritual_lock(ritual) then return false end
    -- One edit per ritual card: the last one made is the one the screen shows. The own entry written
    -- has no gate (a gated entry is never the editor's own: mod_project.c ritual_entry_is_editor).
    for i = #self.ritual_screen, 1, -1 do
        if self.ritual_screen[i].card == ritual then table.remove(self.ritual_screen, i) end
    end
    -- A card whose row is only a gated entry's: the gate is the row's, kept while what is set
    -- writes nothing (see ritual_table).
    local row = self:ritual_of(ritual)
    local gate = row and row.gated or nil
    local edit = {card = ritual}
    if result == "disc" then edit.disc = true
    elseif result == nil and tributes == nil then edit.removed = true
    else
        edit.tributes, edit.from, edit.result = tributes, from, result
        local count = tributes and #tributes or 0
        if result == nil or count == 0 then edit.incomplete = true end
    end
    self.ritual_screen[#self.ritual_screen + 1] = edit
    self:ritual_touched()
    -- Read after the edit is the screen's: the row's gate stays while what is set writes nothing.
    if gate and not edit.incomplete then
        -- Whether the file changes for it: an own entry written (or removed), not a change the
        -- disc or the file's other entries already answer (then the row's gate stays).
        local writes = false
        for _, rule in ipairs(self:ritual_edits()) do
            if rule.card == ritual then writes = true end
        end
        if not writes then
            edit.gated = gate
            self:ritual_touched()
        end
    end
    return true
end

-- Whether the screen holds a ritual change Save cannot write yet: a recipe with no tribute or no
-- result (set_ritual).
function Project:ritual_incomplete()
    for _, read in ipairs(self.ritual_screen) do
        -- A change of a card no longer played as a ritual is kept, but blocks nothing; a locked
        -- card's is never written either (set_ritual refuses one now, an older one may stay).
        if read.incomplete and self:ritual_plays(read.card) and not self:ritual_lock(read.card) then return true end
    end
    return false
end

-- The ritual changes Save cannot write yet, each with the ritual's name and what it needs
-- ("Card 30 needs a result"): nil when there is none.
function Project:ritual_incomplete_text()
    local out = {}
    for _, read in ipairs(self.ritual_screen) do
        if read.incomplete and self:ritual_plays(read.card) and not self:ritual_lock(read.card) then
            local missing = {}
            if #(read.tributes or {}) == 0 then missing[#missing + 1] = "a tribute" end
            if read.result == nil then missing[#missing + 1] = "a result" end
            out[#out + 1] = self:ritual_name(read.card) .. " needs " .. table.concat(missing, " and ")
        end
    end
    return #out > 0 and table.concat(out, ", ") or nil
end


-- A body as the C writer reads it: every key the screen has, the tributes as the game reads them.
local function ritual_body(read)
    local body = {}
    local tributes = {}
    for i, tribute in ipairs(read.tributes or {}) do
        if type(tribute) == "table" then
            local out = {}
            for key, value in pairs(tribute) do out[key] = value end
            tributes[i] = out
        else
            tributes[i] = tribute
        end
    end
    -- A taken-out rule writes only its "result": null (and its gate): the game reads that first
    -- and the ritual is gone, so tributes beside it would say nothing.
    if not read.removed then
        if #tributes > 0 then body.tributes = tributes end
        body.tributes_from = read.from ~= "field" and read.from or nil -- "field" is the game's default
        body.result = read.result
    end
    -- A gated entry stays gated: the game leaves it out when its setting is off
    -- (src/pc/mods/mods.c Mods_EntryUsed), so the rule shown writes its gate too.
    body.setting = read.setting
    body.value = read.value
    return body
end

-- A rule as the writer and the reader make it, for comparing two: the empty tributes a removed
-- rule reads as are no part of it, and "tributes_from" is read as "from".
local function rule_key(read)
    local tributes = {}
    for i, tribute in ipairs(read.tributes or {}) do tributes[i] = tribute end
    return {card = read.card, tributes = #tributes > 0 and tributes or nil, from = read.from or read.tributes_from,
            result = read.result, removed = read.removed or nil, setting = read.setting, value = read.value}
end

-- The keys an entry the editor writes has: what the game reads of it (tables.c read_rituals), and
-- nothing else -- a "setting"/"value" makes an entry a hand-written rule under a setting (a gate the
-- game may read as one, entry_gated, or not), never the editor's own.
Project.RITUAL_ENTRY_KEYS = {card = true, tributes = true, tributes_from = true, result = true}

-- The members of an object as the file has them, duplicates too: push_json keeps every name in the
-- metatable's `__order` (a table made by a script has none, so its pairs are its members).
-- Whether a value is a card a ritual may name as a tribute, a requirement's "card" or a result: any
-- card -- a whole number the disc has (1 to its count), or one of the mod's own by its id or by the
-- text mod.json calls it (pool_card). A disc card in quotes is hand-written, never the editor's.
function Project:ritual_card_value(value)
    if math.type(value) == "integer" then return value >= 1 and value <= self.game.count or self:card_of_id(value) ~= nil end
    if type(value) ~= "string" then return false end
    local card = self:pool_card(value)
    return card ~= nil and card > self.game.count and self:card_of_id(card) ~= nil
end

-- Whether a value is a card a ritual entry's "card" may name: a card (ritual_card_value) the mod
-- makes a Ritual played as one (ritual_plays), so an own copy of a Ritual card too.
function Project:ritual_card_number(value)
    local card = self:ritual_card(value)
    -- A text is the editor's own only for an own card: a disc card is written as a number.
    if card ~= nil and type(value) == "string" and card <= self.game.count then return false end
    return card ~= nil and self:ritual_plays(card)
end

-- Whether a "result" member is a null (a removed rule) or a card.
function Project:ritual_result_ok(entry)
    if is_null(entry, "result") then return true end
    local result = entry.result
    return self:ritual_card_value(result)
end

-- Whether a requirement object is one read_ritual fully reads: only the game's keys, each value
-- of the game's type (a card 1 to the disc's count, a monster type by name, a fusion group by
-- name, a number in range, a true or false), at least one of them, and no bound above the other.
function Project:ritual_requirement_ok(tribute)
    local keys = {}
    for _, key in ipairs(members_of(tribute)) do
        if keys[key] then return false end -- written twice: the game reads one, the screen another
        keys[key] = true
        local value = tribute[key]
        if key == "card" then
            if not self:ritual_card_value(value) then return false end
        elseif key == "type" then
            if not self:ritual_type_ok(value) then return false end
        elseif key == "fusion_group" then
            if not self:ritual_group_ok(value) then return false end
        elseif key == "defense_gt_attack" then
            -- A null is no bool to the game, which drops the entry for it (a null is Lua's false).
            if type(value) ~= "boolean" or is_null(tribute, key) then return false end
        elseif self.RITUAL_NUMBERS[key] then
            if not self:ritual_number_ok(key, value) then return false end
        else
            return false
        end
    end
    if next(keys) == nil then return false end
    if keys.min_attack and keys.max_attack and tribute.min_attack > tribute.max_attack then return false end
    if keys.min_defense and keys.max_defense and tribute.min_defense > tribute.max_defense then return false end
    if keys.min_level and keys.max_level and tribute.min_level > tribute.max_level then return false end
    return true
end

-- Whether a tributes list is one read_ritual reads: one to five items, each a card of the disc or
-- a requirement object it reads.
function Project:ritual_tributes_ok(tributes)
    if type(tributes) ~= "table" then return false end
    local count = 0
    for _, tribute in ipairs(tributes) do
        count = count + 1
        if type(tribute) == "table" then
            if not self:ritual_requirement_ok(tribute) then return false end
        elseif not self:ritual_card_value(tribute) then
            return false
        end
    end
    if count < 1 or count > 5 then return false end
    if #tributes ~= count then return false end -- a list with a hole is no list the editor writes
    return true
end

-- Whether a ritual entry of the file is one the editor wrote, exactly: its keys, duplicates
-- included, are "card" and "result" (a null: a take-out), or "card", "tributes", "result" (a
-- card) and an optional "tributes_from" of the game's; its card is a whole number the disc has;
-- and no entry of the same card comes after it (the game reads the last one, Tables_RitualRule).
-- `last_at` is ritual_list's one pass over the list: the place of each card's last entry, by the
-- card number the entry names.
function Project:is_editor_ritual(entry, index, last_at)
    if type(entry) ~= "table" then return false end
    local keys, count = {}, 0
    for _, key in ipairs(members_of(entry)) do
        if keys[key] then return false end -- a duplicate key: the game reads one, the screen another
        keys[key] = true
        count = count + 1
        if not self.RITUAL_ENTRY_KEYS[key] then return false end
    end
    if count < 2 or not keys.card or not keys.result then return false end
    if not self:ritual_card_number(entry.card) then return false end
    if not self:ritual_result_ok(entry) then return false end
    -- A take-out is exactly {"card": C, "result": null}: the game reads nothing else of it, and
    -- the editor writes nothing else.
    if is_null(entry, "result") then
        if count ~= 2 then return false end
    elseif keys.tributes and not self:ritual_tributes_ok(entry.tributes) then
        return false
    elseif not keys.tributes then
        return false
    end
    if keys.tributes_from then
        local where = entry.tributes_from
        if where ~= "field" and where ~= "hand" and where ~= "both" then return false end
    end
    -- An entry of a card that is no ritual played as one never counts (the game leaves it out).
    -- A card of the mod's own is known by its id or its text (ritual_card), as last_at has it.
    local card = self:ritual_card(entry.card)
    if not card or not self:ritual_plays(card) then return false end
    return last_at[card] == index
end

-- Where the editor's own entry of a ritual is in the file (its place, 1-based, of every entry), or
-- nil when there is none.
function Project:written_ritual(card)
    local at
    for _, read in ipairs(self.ritual_file) do
        if read.card == card and read.own then at = read.at end
    end
    return at
end

-- The read entry at a place in the file, or nil.
function Project:equip_at(at)
    for _, read in ipairs(self.equip_file) do
        if read.at == at then return read end
    end
end

function Project:ritual_at(at)
    for _, read in ipairs(self.ritual_file) do
        if read.at == at then return read end
    end
end

-- What an entry read from the file says of one pair, as the game reads it: true, false or nil.
local function read_entry_answer(entry, monster, monster_type, base_monster)
    return entry_answer(entry, monster, monster_type, base_monster)
end

-- What the file says of a pair without the editor's own entry of the card (at `own`): its other entries, then
-- the disc. An entry is skipped by its real place, not by where it stands among the readable ones.
function Project:equip_answer_without(equip, monster, own, entries)
    local m = self:equip_fact(monster)
    local answer, monster_type, base_monster = self:disc_equips(equip, monster), m.type, m.base
    -- The entries of the equip's ids, indexed by card (a list given instead is read as it is, in its order).
    local list = entries or self:equip_entries_for(equip)
    for at, entry in ipairs(list) do
        local place = entry.at or at
        if place ~= own then
            local said = read_entry_answer(entry, monster, monster_type, base_monster)
            if said ~= nil then answer = said end
        end
    end
    return answer
end

-- What the file's entries say of a ritual without the editor's own entry (at `own`): its other
-- entries, in the file's order, then the disc. A gated entry is no answer, as in ritual_table.
function Project:ritual_answer_without(card, own)
    local answer = self:disc_ritual(card)
    for _, read in ipairs(self.ritual_file) do
        -- An entry the editor cannot read is kept, not an answer: its card is locked (ritual_lock).
        if read.at ~= own and read.card == card and not read.unread and not self:entry_gated(read) then answer = read end
    end
    return answer
end

-- Whether an own card of the mod's was removed since the last Save: it kept its id, but is no card any more
-- (added_rules.by_id gives nothing for a removed one, so type_of gives -1).
function Project:equip_removed_own(id)
    if math.type(id) ~= "integer" or id <= self.game.count then return false end
    for _, item in ipairs(self.added or {}) do
        if item.removed and item.id == id then return true end
    end
    return false
end

-- The place of the editor's own entry of the equip in the file, read from the file's items as they are: the one
-- written_equip cannot find any more once the card is removed (the entry names it by text, and pool_card gives no
-- removed card). The removed item of that id is taken from the added list, its text from it, and the entry is one
-- whose "card" is that text (or the id) and whose shape is the editor's own: exactly "card", "add" and "remove",
-- the two lists as is_editor_equip reads them.
function Project:own_equip_at(equip)
    local text
    for _, item in ipairs(self.added or {}) do
        if item.removed and item.id == equip then text = self.added_rules.text(item, self:mod_id()) end
    end
    for at, raw in ipairs(type(self.equip_items) == "table" and self.equip_items or {}) do
        if type(raw) == "table" and (raw.card == equip or (text ~= nil and raw.card == text)) then
            local has, ok = {}, true
            for _, key in ipairs(members_of(raw)) do
                if (key ~= "card" and key ~= "add" and key ~= "remove") or has[key] then ok = false end
                has[key] = true
            end
            if ok and has.card and has.add and has.remove and self:written_card_list(raw.add) and
               self:written_card_list(raw.remove) then return at end
        end
    end
end

-- The equips the screen touched, in the order Save writes them: an equip after every edited card it reads as
-- (its own ids: itself, its base, the card it plays as -- Tables_Equip reads a rule for all of them), so that its
-- entry is the later one and wins for it. A card that is no Equip any more is left out (its pending change is
-- kept, not written, equip_saved) -- but an own card removed since the last Save is kept, its entry emptied.
-- Ties (a cycle: cards that read as each other) go by id, and the ids are sorted first, so the order is the same
-- every time (no pairs() order).
function Project:equip_order()
    local touched = {}
    for _, edit in ipairs(self.equip_screen) do
        -- An own card removed since the last Save is no Equip any more (type_of -1), but its entry in the file
        -- must still be emptied: it is touched too.
        if self:equip_fact(edit.card).type == self.names.equip_type or self:equip_removed_own(edit.card) then touched[edit.card] = true end
    end
    local equips = {}
    for equip in pairs(touched) do equips[#equips + 1] = equip end
    table.sort(equips)
    -- after[card] = the most edited cards that must come before it, a chain of them long. Worked out once per
    -- card: the most of a card is 1 + the most of the cards it reads as. In a cycle a card being read is met
    -- again: it says nothing more, its chain is read or being read (no exponential walk).
    local ids_cache, after, reading = {}, {}, {}
    local function ids(card)
        ids_cache[card] = ids_cache[card] or self:equip_ids(card)
        return ids_cache[card]
    end
    local function depth(card)
        if after[card] then return after[card] end
        if reading[card] then return 0 end
        reading[card] = true
        local most = 0
        for _, id in ipairs(ids(card)) do
            if id ~= card and touched[id] then
                local down = depth(id) + 1
                if down > most then most = down end
            end
        end
        reading[card] = nil
        after[card] = most
        return most
    end
    for _, equip in ipairs(equips) do depth(equip) end
    table.sort(equips, function(a, b)
        if after[a] ~= after[b] then return after[a] < after[b] end
        return a < b
    end)
    return equips
end

-- The answer of a list of entries read (read_equip_list) for one pair: the disc's, then the game's rule (the
-- latest entry that says anything deciding), of the ids the equip reads as. `answer` is what came before the
-- list, when the caller read it already (the disc's answer otherwise).
function Project:equip_answer_in(list, equip, monster, answer)
    local m = self:equip_fact(monster)
    local type_m, base_m = m.type, m.base
    if answer == nil then answer = self:disc_equips(equip, monster) end
    local ids = {}
    for _, id in ipairs(self:equip_ids(equip)) do ids[id] = true end
    for _, entry in ipairs(list) do
        -- The ids first: an entry of another card says nothing, and its rules are not read (entry_answer).
        if ids[entry.card] then
            -- The game reads no entry of a card that is not an Equip (read_equips, "card" is not an equip card).
            if math.type(entry.card) == "integer" and self:equip_fact(entry.card).type == self.names.equip_type then
                local said = entry_answer(entry, monster, type_m, base_m)
                if said ~= nil then answer = said end
            end
        end
    end
    return answer
end

-- The pairs the screen changed of one equip, {[monster] = fits}, a nil rule resolved as Save resolves it (the
-- disc's answer now: the card is an Equip).
function Project:equip_screen_pairs(equip)
    local out = {}
    for _, edit in ipairs(self.equip_screen) do
        if edit.card == equip then
            local resolved = {replace = edit.replace, targets = {}}
            for _, target in ipairs(edit.targets or {}) do
                local allow = target.allow
                if allow == nil then allow = self:disc_equips(equip, target.value) end
                resolved.targets[#resolved.targets + 1] = {kind = target.kind, value = target.value, allow = allow}
            end
            for _, monster in ipairs(self:equip_all_ids()) do
                local m = self:equip_fact(monster)
                local said = entry_answer(resolved, monster, m.type, m.base)
                if said ~= nil then out[monster] = said end
            end
        end
    end
    return out
end

-- The entries Save writes for one order of the touched cards (`order`, equip_order): MERGE(old, screen) of each
-- card, its pairs read on the file's entries less the old own entries of every rewritten card, then the entries
-- made before it, then its own so far.
function Project:equip_entries(order)
    local out = {}
    -- The entries Save writes before the one being made, in this order: a card after them is read with them, as
    -- the game reads the list.
    local made = {}
    -- The old own entries of the cards being rewritten: Save leaves every one of them out, so each card's
    -- entry is computed against the list as Save will write it, not with a later card's old entry still in it.
    local rewritten = {}
    for _, equip in ipairs(order) do
        -- A removed own card's entry is the file's too: found by text (own_equip_at), as written_equip cannot.
        local own = self:written_equip(equip) or (self:equip_removed_own(equip) and self:own_equip_at(equip)) or nil
        if own then rewritten[own] = true end
    end
    -- The file's entries Save keeps: all but the old own entries of the rewritten cards.
    local replaced_list = {}
    for i, item in ipairs(type(self.equip_items) == "table" and self.equip_items or {}) do
        if not rewritten[i] then replaced_list[#replaced_list + 1] = item end
    end
    local projected = self:read_equip_list(replaced_list)
    for _, equip in ipairs(order) do
        -- A card the mod no longer makes an Equip (a type changed on the Cards tab) has no rule the game
        -- reads: nothing of it is written. Its change is kept for a type given back -- but an own card removed
        -- since the last Save still has its entry in the file, which is emptied (add {}, remove {}), once.
        local removed_own = self:equip_removed_own(equip)
        if self:equip_fact(equip).type == self.names.equip_type or removed_own then
            local own = self:written_equip(equip) or (removed_own and self:own_equip_at(equip)) or nil
            local old = own and self:equip_at(own) or nil
            local merged, keys = {}, {}
            if old then
                for _, target in ipairs(old.targets) do
                    local key = target_key(target.kind, target.value)
                    if merged[key] == nil then keys[#keys + 1] = key end
                    merged[key] = target.allow
                end
            end
            for _, edit in ipairs(self.equip_screen) do
                if edit.card == equip then
                    -- The person's rules, in their order: the last of a target is the one kept. A nil rule is
                    -- "as the disc has it", resolved here -- when Save writes -- and not when it was made.
                    for _, target in ipairs(edit.targets or {}) do
                        local key = target_key(target.kind, target.value)
                        if merged[key] == nil then keys[#keys + 1] = key end
                        merged[key] = target.allow
                        if target.allow == nil then merged[key] = self:disc_equips(equip, target.value) end
                    end
                end
            end
            local add, remove = {}, {}
            local extras
            -- The list before this entry, once: the file's entries, then the entries made before it. What it
            -- answers is the same from one question to the next, only this entry's own rules change (its adds
            -- then its removes): read once for a monster, it is now's answer with this entry read after it.
            local before, starting = {}, {}
            for _, entry in ipairs(projected) do before[#before + 1] = entry end
            for _, entry in ipairs(made) do before[#before + 1] = entry end
            local function now(value)
                if starting[value] == nil then starting[value] = self:equip_answer_in(before, equip, value) end
                local read = {card = equip, targets = {}}
                for _, v in ipairs(add) do read.targets[#read.targets + 1] = {kind = "card", value = v, allow = true} end
                for _, v in ipairs(remove) do read.targets[#read.targets + 1] = {kind = "card", value = v, allow = false} end
                return self:equip_answer_in({read}, equip, value, starting[value])
            end
            -- The adds first, then the removes: the game reads an entry's adds before its removes, and a
            -- remove of the same rank wins (read_equips, equip_rule), so a remove is decided against the
            -- adds -- a copy wanted out, its base wanted in, is removed after the add of its base.
            for _, key in ipairs(keys) do
                if merged[key] == true then
                    local value = tonumber(key:sub(2))
                    if now(value) ~= true then add[#add + 1] = value end
                end
            end
            for _, key in ipairs(keys) do
                if merged[key] ~= true then
                    local value = tonumber(key:sub(2))
                    if now(value) ~= false then remove[#remove + 1] = value end
                end
            end
            -- A pair this entry cannot hold any more (a remove it reads after an add of the same rank, or a
            -- rule of a card it reads as written after it) is a change Save cannot write: refused, and the
            -- pair is left out of the entry (the file's answer for it stays).
            local refuses
            for _, key in ipairs(keys) do
                local value = tonumber(key:sub(2))
                if merged[key] ~= now(value) then
                    refuses = refuses or {}
                    refuses[#refuses + 1] = value
                end
            end
            if refuses then
                local kept_add, kept_remove = {}, {}
                for _, value in ipairs(add) do
                    local bad = false
                    for _, refused in ipairs(refuses) do
                        if refused == value then bad = true end
                    end
                    if not bad then kept_add[#kept_add + 1] = value end
                end
                for _, value in ipairs(remove) do
                    local bad = false
                    for _, refused in ipairs(refuses) do
                        if refused == value then bad = true end
                    end
                    if not bad then kept_remove[#kept_remove + 1] = value end
                end
                add, remove = kept_add, kept_remove
                -- The refused pairs in an entry of their own, after this one: an entry says one answer a pair,
                -- and a remove of a card is a rule for the monsters whose base it is too -- but another entry
                -- after it says the refused pair last, so the pair the person wanted is the one the game
                -- reads. (A pair refused with no rule of its own would change nothing, so only those wanted.)
                extras = {}
                local extra_add, extra_remove = {}, {}
                for _, value in ipairs(refuses) do
                    if merged[target_key("card", value)] == true then extra_add[#extra_add + 1] = value
                    else extra_remove[#extra_remove + 1] = value end
                end
                if #extra_add + #extra_remove > 0 then
                    table.sort(extra_add)
                    table.sort(extra_remove)
                    extras[1] = {card = equip, add = extra_add, remove = extra_remove}
                end
            end
            table.sort(add)
            table.sort(remove)
            -- Nothing left and no own entry to take away: no entry.
            if #add > 0 or #remove > 0 or own then
                out[#out + 1] = {card = equip, add = add, remove = remove, own_at = own or 0}
            end
            -- The entry as the game reads it, for the cards after it (now).
            if #add > 0 or #remove > 0 then
                local read = {card = equip, targets = {}}
                for _, v in ipairs(add) do read.targets[#read.targets + 1] = {kind = "card", value = v, allow = true} end
                for _, v in ipairs(remove) do read.targets[#read.targets + 1] = {kind = "card", value = v, allow = false} end
                made[#made + 1] = read
            end
            -- The refused pairs' entry after this one, as the game reads it too.
            for _, extra in ipairs(extras or {}) do
                out[#out + 1] = extra
                local read = {card = equip, targets = {}}
                for _, v in ipairs(extra.add) do read.targets[#read.targets + 1] = {kind = "card", value = v, allow = true} end
                for _, v in ipairs(extra.remove) do read.targets[#read.targets + 1] = {kind = "card", value = v, allow = false} end
                made[#made + 1] = read
            end
        end
    end
    return out
end

-- The entries Save writes, of the order Save writes the touched cards in (equip_order). A rule has `own_at`:
-- the real place of the own entry it replaces (0 for none), which the writer leaves out. A rule with nothing
-- left writes no entry.
function Project:equip_edits()
    if self.equip_edit_cache then return self.equip_edit_cache end
    local out = self:equip_entries(self:equip_order())
    self.equip_edit_cache = out
    return out
end

-- The file's "equips" as Save would write it, and Save reads it: the file's items without the own entries the
-- pending changes replace (own_at), plus the entries Save would write, in the writer's order (mod_project.c
-- add_equips: the file's entries in place, then the edits). What the Equips screen shows is read from this list
-- with the same reader opening the mod uses, so the screen shows what Save writes.
-- A pending change Save cannot write yet (its card is no Equip now) is not the file's: it stays the screen's,
-- out of this list, so that Save keeps it (equip_saved).
function Project:equip_projected()
    if self.equip_projected_cache then return self.equip_projected_cache end
    local edits, why = self:equip_edits()
    if not edits then return nil, why end
    self.equip_projected_cache = self:equip_list_with(edits)
    return self.equip_projected_cache
end

-- The file's entries as Save would write them with `edits`: the own entries they replace (own_at) left out,
-- `skip_at` too, then the edits with something to write, in their order.
function Project:equip_list_with(edits, skip_at)
    local replaced, out = {}, {}
    for _, entry in ipairs(edits) do
        if entry.own_at and entry.own_at > 0 then replaced[entry.own_at] = true end
    end
    for _, step in ipairs(self:bonus_steps()) do
        if step.entry ~= nil and not (step.at > 0 and (replaced[step.at] or step.at == skip_at)) then out[#out + 1] = step.entry end
    end
    for _, entry in ipairs(edits) do
        if #(entry.add or {}) + #(entry.remove or {}) > 0 then
            out[#out + 1] = {card = entry.card, add = entry.add or {}, remove = entry.remove or {}}
        end
    end
    return out
end

-- The entries Save wrote are the file's now: the file it wrote is the projected list (equip_projected), read
-- again with read_equips, and the screen cleared, so that the project equals one opened on the saved mod.
-- A change Save could not write (a card that is no Equip now) is still the screen's: it stays, and only it.
-- `projected` is the list this Save wrote (given by Project:save, read before the added cards were dropped):
-- without one, the projected list is worked out now.
function Project:equip_saved(projected)
    if projected == nil then projected = self:equip_projected() end
    local pending = {}
    for _, edit in ipairs(self.equip_screen) do
        -- An own id that is no card of the mod any more (a removed card: its id is never used again) is dropped;
        -- a disc card, or an own card still there, that is no Equip now stays pending.
        local gone = edit.card > self.game.count and self:card_of_id(edit.card) == nil
        if not gone and self:type_of(edit.card) ~= self.names.equip_type then pending[#pending + 1] = edit end
    end
    self.equip_screen = pending
    for _, equip in ipairs(self:bonus_cards()) do self.bonus_edits[equip] = nil end
    self:read_equips(projected or {})
    self.equip_written = {}
    for _, entry in ipairs(self.equip_file) do self.equip_written[#self.equip_written + 1] = entry end
    self:equip_touched()
end

-- What an entry says of a ritual, for comparing two: its recipe (or its take-out) and its tributes.
-- A take-out says only that it is one: the game reads nothing else of it. "tributes_from": "field"
-- is the game's default (tables.c read_rituals), so it is none.
local function ritual_answer(read)
    if not read then return nil end
    if read.removed then return {removed = true} end
    local tributes = {}
    for i, tribute in ipairs(read.tributes or {}) do tributes[i] = tribute end
    local where = read.from or read.tributes_from
    if where == "field" then where = nil end
    return {tributes = tributes, from = where, result = read.result}
end

-- What a rule the screen shows is written as: nothing for one the own entry has already (a gate is
-- never the editor's own: an entry with one is a hand-written rule, kept as the file has it).
local function ritual_empty(rule)
    return rule.tributes == nil and rule.result == nil and not rule.removed and rule.setting == nil
end

-- Whether an own card of the mod's was removed since the last Save: it kept its id, but is no card any more
-- (added_rules.by_id gives nothing for a removed one, so type_of gives -1).
function Project:ritual_removed_own(id)
    if math.type(id) ~= "integer" or id <= self.game.count then return false end
    for _, item in ipairs(self.added or {}) do
        if item.removed and item.id == id then return true end
    end
    return false
end

-- The place of the editor's own entry of an own ritual no longer a card, read from the file's items as they are
-- (written_ritual cannot find it: the entry names it by text, and pool_card gives no removed card), the way
-- own_equip_at finds an equip's: its "card" is the removed item's text (or its id) and its keys the editor's.
function Project:own_ritual_at(ritual)
    local text
    for _, item in ipairs(self.added or {}) do
        if item.removed and item.id == ritual then text = self.added_rules.text(item, self:mod_id()) end
    end
    for at, raw in ipairs(type(self.ritual_items) == "table" and self.ritual_items or {}) do
        if type(raw) == "table" and (raw.card == ritual or (text ~= nil and raw.card == text)) then
            local keys, ok, count = {}, true, 0
            for _, key in ipairs(members_of(raw)) do
                if keys[key] or not self.RITUAL_ENTRY_KEYS[key] then ok = false end
                keys[key], count = true, count + 1
            end
            if ok and keys.card and keys.result and count >= 2 then return at end
        end
    end
end

-- The rules Save writes: for each ritual card the screen touched, MERGE(old, screen) -- the rule of
-- the card's current own entry (the last entry with only the keys the editor writes), overridden by
-- what the screen says of it -- less what the file's other entries and the disc already answer. The
-- own entry is written after every other entry of the card (mod_project.c add_rituals: `own_at` is
-- the old one's place, so it is not written again), and taken away when nothing of it is left (a
-- rule with no body: {card = C, own_at = its place}). A rule the editor cannot read is left in the
-- file, untouched.
function Project:ritual_edits()
    if self.ritual_edit_cache then return self.ritual_edit_cache end
    local out = {}
    local edited = {}
    for _, read in ipairs(self.ritual_screen) do edited[read.card] = read end
    local cards = {}
    for card in pairs(edited) do cards[#cards + 1] = card end
    table.sort(cards)
    for _, card in ipairs(cards) do
        local screen = edited[card]
        -- A card the mod no longer makes a ritual (a type changed on the Cards tab) has no ritual
        -- the game reads: nothing of it is written. Its change is kept for a type given back -- but an
        -- own card removed since the last Save still has its entry in the file, which leaves it.
        local removed_own = self:ritual_removed_own(card)
        if not self:ritual_plays(card) and not removed_own then
            -- nothing
        elseif removed_own then
            local own = self:written_ritual(card) or self:own_ritual_at(card)
            if own then out[#out + 1] = {card = card, own_at = own} end
        elseif self:ritual_lock(card) then
            -- A locked card: nothing is written, and nothing of the file's is taken away.
        elseif screen.incomplete then
            -- Saved when both are there: what is missing is the screen's to say.
        else
            local own = self:written_ritual(card)
            local old = own and self:ritual_at(own) or nil
            local merged, done
            if screen.disc then
                if card > self.game.count then
                    -- An own card as the disc has it: the mod's rule for it is gone (its own entry
                    -- leaves the file, nothing written in its place).
                    if own then out[#out + 1] = {card = card, own_at = own} end
                    done = true
                else
                -- As on the disc: the disc's own recipe; for a ritual only the mod has, nothing when no
                -- other entry of the file answers it, else a take-out (the file's entries stay).
                local disc = self:disc_ritual(card)
                if disc then
                    merged = {card = card, tributes = disc.tributes, result = disc.result}
                elseif self:ritual_answer_without(card, own) then
                    merged = {card = card, removed = true}
                end
                end
            else
                -- The screen's change is the whole recipe it wants (set_ritual filled it from
                -- the row shown): it is written as it is, not merged with the old own entry.
                merged = {card = card, tributes = screen.tributes, from = screen.from,
                          result = screen.result, removed = screen.removed}
            end
            -- What the old own entry already says is not written again.
            if not done and not (old and same(ritual_answer(merged), ritual_answer(old))) then
                local without = ritual_answer(self:ritual_answer_without(card, own))
                -- A ritual the disc has none of and no other entry answers gets no row back: a take-out
                -- would leave one (the row would show as removed, as the screen does not).
                local only_mod = self:disc_ritual(card) == nil and without == nil
                if merged and ((only_mod and not merged.removed) or (not only_mod and
                               not same(ritual_answer(merged), without))) then
                    local e = ritual_entry(merged)
                    e.own_at = own or 0
                    -- The C writer writes the null result for a rule that says removed; the
                    -- entry's own keys stay the file's (no "removed" member).
                    e.removed = merged.removed
                    out[#out + 1] = e
                elseif old then
                    out[#out + 1] = {card = card, own_at = own} -- nothing left: the own entry goes
                end
            end
        end
    end
    self.ritual_edit_cache = out
    return out
end

-- The rules Save wrote are the file's now. The file it wrote is rebuilt from what it wrote -- the
-- file's entries less the own entries the rules replaced (own_at), then the rules' bodies -- and
-- read again with read_rituals, so that the project equals one opened on the saved mod: the same
-- places (a dropped or unreadable entry keeps its own), the same own marks, warnings and notes.
-- A rule with no body took its own entry away and wrote nothing in its place.
-- `projected` is the list this Save wrote (given by Project:save, read before the added cards were
-- dropped): without one, the projected list is worked out now.
function Project:ritual_saved(projected)
    -- The list Save leaves is the projected one (ritual_projected: the file's entries less the
    -- own entries the rules replaced, then the rules). A rule with no body took its own entry
    -- away and wrote nothing in its place.
    if projected == nil then projected = self:ritual_projected() end
    if not projected then return end
    -- A change Save could not write yet (an incomplete recipe) is still the screen's: it stays,
    -- and only it -- everything else is the file's now, as opening the mod shows it. An edit that
    -- wrote nothing new is gone too (the rule was the own entry's already, or nothing was left).
    -- A change of a card locked now (its effect another's, an entry naming a card the editor
    -- cannot) writes nothing: it stays, for the lock to go.
    local pending = {}
    for _, read in ipairs(self.ritual_screen) do
        -- A change of an id that is no card any more (an own card removed, its entry gone) is
        -- dropped: the file has nothing of it to keep.
        -- Asked of the cards there are: the removed ones are forgotten by now (added_rules.saved).
        local gone = read.card > self.game.count and self:card_of_id(read.card) == nil
        if not gone and
           (read.incomplete or not self:ritual_plays(read.card) or self:ritual_lock(read.card)) then
            pending[#pending + 1] = read
        end
    end
    self.ritual_screen = pending
    self:read_rituals(projected)
    self:ritual_touched()
end

-- --- duelists -------------------------------------------------------------
--
-- The mod's "duelists" (src/pc/free_duel/duelists.c): a list of identity entries, each a copy of
-- one of the disc's duelists (its base) or a replacement of one, read one by one (read_one_duelist,
-- ~723-1009) and placed once every mod is read (place_pending, ~1221-1265). They are IDENTITIES,
-- edited in place, not last-wins rules: an entry keeps every key it has (unlock, ai, ranks,
-- portrait, ...), the editor edits only who it is (its id, base, kind, name), and a Save writes the
-- list back with those entries as they were.
--
-- What the tab shows is what Duelists_Build makes of this mod's entries: the ones the game refuses,
-- with its reason; the name the game shows (its own, else its base's); which stock duelist a
-- replace takes over; and that slots depend on the other installed mods (the tab promises none).
-- No Mods_EntryUsed gating: the game has none for duelists.
--
-- Only the mod.json list is written. A "duelists" given as a file name, or one that is not a list,
-- is LOCKED: nothing here is read or written. The duelists/ folder is not read either (the editor's
-- Lua side cannot list a mod's files: editor_data.c reads mod.json only), and duelists/<id>.json is
-- edited in the file. Over-locking is safe.
--
-- `duelist_items` is the file's list as it is, `duelist_name_edits[key]` what the screen renamed,
-- `duelist_removed[place]` what it took away of the file's, `duelist_adds` what it made (an added
-- entry removed before Save is dropped from it, its edits too); `duelist_projected` is the list Save
-- hands to C.

-- duelists.c KEY_MAX: an id is under it (63 letters at most).
Project.DUELIST_KEY_MAX = 64
-- duelists.c DUELIST_NAME_MAX: the game keeps 31 letters of a name (snprintf).
Project.DUELIST_NAME_MAX = 32
-- card_constants.h DUELIST_TABLE_COUNT: the places there are, the stock duelists' and 0 among them.
Project.DUELIST_PLACES = 128

-- The stock duelists the editor knows: yfm.pools (editor_data.c install_pools, tables.c
-- Tables_DuelistNames). In the game 0 to 39 (0 is Deck Build, never an opponent).
function Project:stock_count() return self:opponents() end

function Project:stock_name(id)
    local name = (self.pools.names or {})[id]
    return type(name) == "string" and name or tostring(id)
end

-- A stock duelist named by a value, as Duelists_Named reads one (duelists.c ~676-692): only a
-- text resolves (read_one_duelist reads copy and replace with Json_String, so a number is no
-- name at all), a text of digits is that id, and any other text is matched by its letters
-- against the stock names, the lowest id first ("a stock duelist a mod renamed still answers to
-- the name the disc gave it"). A name only a mod's rename makes is not matched here: the entry is
-- refused, and over-refusing is safe.
function Project:duelist_named(value)
    if type(value) ~= "string" then return nil end
    if value:match("^%d+$") then
        local id = math.tointeger(tonumber(value))
        return id and id >= 1 and id <= self:stock_count() and id or nil
    end
    for id = 1, self:stock_count() do
        if letters(self:stock_name(id)) == letters(value) then return id end
    end
    return nil
end

-- Whether a value is a JSON list: a table whose members are 1 to n, in order, and nothing else. An object
-- read from a file has its names in the metatable's `__order` (push_json), which is no 1, 2, 3...; one a
-- script made has its names as keys. (The one check of a list, as names_in_order makes it.)
local function is_list(value)
    if type(value) ~= "table" then return false end
    local count = 0
    for _ in pairs(value) do count = count + 1 end
    return count == #value
end

-- The mod's id, as the game knows it: mod.json's "id" (a text, 1 to 63 letters, digits, hyphens or
-- underscores), else the folder's name (mods.c read_manifest). It is the first half of a duelist's
-- identity, "<mod>:<key>" (duelists.c read_one_duelist), which pools name too.
function Project:mod_id()
    local id = self.manifest_id
    if type(id) == "string" and id ~= "" and #id < 64 and id:match("^[%w_-]+$") then return id end
    return (tostring(self.folder):gsub("^.*/", ""))
end

function Project:read_duelists(duelists)
    self.duelist_items = is_list(duelists) and duelists or nil
    if type(duelists) == "string" then
        self.duelist_lock, self.duelist_file_name = "file", duelists
    elseif duelists ~= nil and not is_list(duelists) then
        self.duelist_lock = "not a list"
    end
    self:duelist_touched()
end

-- The note of a "duelists" the tab cannot edit: a file name, or a value that is not a list.
function Project:duelists_note()
    if self.duelist_lock == "file" then
        return string.format("Edit %s: a duelists file is not read here", self.duelist_file_name)
    end
    if self.duelist_lock then return "Edit the duelists in mod.json: \"duelists\" is not a list" end
    return nil
end

-- What the tab says of the folder, which it cannot see (nothing is locked in the rows: they are
-- not there).
function Project:duelists_folder_note()
    return "The duelists/ folder is not read here: a duelist in duelists/<id>.json is edited there"
end

function Project:duelist_touched()
    self.duelist_rows_cache, self.duelist_projection, self.duelist_keys = nil, nil, nil
    self:pools_forget()
end

-- An entry with its "name" and "portrait" as edited (nil: as it is, false: none), as a copy: the file's entry is
-- never changed, and its metatable (the file's order and nulls) is shared, never changed.
local function with_edits(entry, name, face)
    if name == nil and face == nil then return entry end
    local out = {}
    for key, value in pairs(entry) do out[key] = value end
    if name ~= nil then out.name = name or nil end
    if face ~= nil then out.portrait = face or nil end
    return setmetatable(out, getmetatable(entry))
end

-- The "duelists" list Save would write: the file's entries less the removed ones, each renamed
-- as the screen says, then the added ones. `duelist_keys` is each one's key (the file's place,
-- "f3", or an added one's, "a2"), which the edits are kept by.
function Project:duelist_projected()
    if self.duelist_projection then return self.duelist_projection end
    local out, keys = {}, {}
    for at, item in ipairs(self.duelist_items or {}) do
        if not self.duelist_removed[at] then
            local key = "f" .. at
            out[#out + 1] = with_edits(item, self.duelist_name_edits[key], self.duelist_face_edits[key])
            keys[#keys + 1] = key
        end
    end
    for i, add in ipairs(self.duelist_adds) do
        local key = "a" .. i
        out[#out + 1] = with_edits(add, self.duelist_name_edits[key], self.duelist_face_edits[key])
        keys[#keys + 1] = key
    end
    self.duelist_projection, self.duelist_keys = out, keys
    return out
end

-- The edits Save hands to C (mod_project.c add_duelists): one for each entry the screen changed,
-- {place = (the file's place, 1-based), name = (the new name; none for no "name"), keep_name = (it is not
-- edited), face = (the new "portrait"; false for none), present = false for a removed entry}, then the added ones, {entry = the entry to append}. nil when there is
-- nothing to write (no edit, or a list the tab cannot edit).
function Project:duelist_value()
    if self.duelist_lock then return nil end
    local edits = {}
    for at = 1, #(self.duelist_items or {}) do
        local edit, face = self.duelist_name_edits["f" .. at], self.duelist_face_edits["f" .. at]
        if self.duelist_removed[at] then
            edits[#edits + 1] = {place = at, present = false}
        elseif edit ~= nil or face ~= nil then
            edits[#edits + 1] = {place = at, name = edit or nil, keep_name = edit == nil, face = face}
        end
    end
    for i, add in ipairs(self.duelist_adds) do
        edits[#edits + 1] = {entry = with_edits(add, self.duelist_name_edits["a" .. i], self.duelist_face_edits["a" .. i])}
    end
    if #edits == 0 then return nil end
    return edits
end

-- Whether the duelists are what is unsaved.
function Project:duelist_unsaved()
    return next(self.duelist_removed) ~= nil or next(self.duelist_name_edits) ~= nil or
        next(self.duelist_face_edits) ~= nil or #self.duelist_adds > 0
end

function Project:duelist_saved()
    local written = self:duelist_value()
    if written then self.duelist_items = self:duelist_projected() end
    self.duelist_removed, self.duelist_name_edits, self.duelist_face_edits, self.duelist_adds = {}, {}, {}, {}
    self:duelist_touched()
end

-- The reason the game gives, as it notes it (Mods_Note: "duelists[%d]: ...", the place 0-based).
local function duelist_reason(index, text) return string.format("duelists[%d]: %s", index, text) end

-- One entry as read_one_duelist reads it, `index` 0-based and `taken` the identities spoken for
-- by the entries before it. A row: {at = its place (1-based), index =, key =, added =,
-- identity =, base =, kind = "copy"|"replace", target = (the stock duelist a replace takes),
-- name = (the name the game shows), own_name =, stock_name = (its base's),
-- badges = (the keys the editor does not edit, the file's order), notes = (what the game says of
-- it without refusing it), refused = (why the game leaves it out), locked =, locked_why =}.
function Project:read_duelist(entry, index, taken, key, added)
    local row = {at = index + 1, index = index, key = key, added = added, notes = {}, badges = {},
                 positional = not (type(entry) == "table" and type(entry.id) == "string")}
    if type(entry) ~= "table" then
        row.identity = "#" .. index
        row.refused = duelist_reason(index, "an object, with a copy and a name")
        row.locked, row.locked_why = true, row.refused
        return row
    end
    local seen = {}
    for _, member in ipairs(members_of(entry)) do
        if member ~= "id" and member ~= "copy" and member ~= "replace" and member ~= "name" and not seen[member] then
            seen[member] = true
            row.badges[#row.badges + 1] = member
        end
    end
    -- if (key && strlen(key) >= KEY_MAX) { Mods_Note(...); return; } -- Json_String: a text id only
    local id = type(entry.id) == "string" and entry.id or nil
    row.identity = id or ("#" .. index)
    if id and #id >= Project.DUELIST_KEY_MAX then
        row.refused = duelist_reason(index, string.format("id %.20s... is longer than %d letters", id,
                                                          Project.DUELIST_KEY_MAX - 1))
        row.locked, row.locked_why = true, row.refused
        return row
    end
    -- if (over) { target = Duelists_Named(Json_String(over)); if (target <= 0 || target >= COUNT) { note; return; }
    --             if (copy) Mods_Note(replace and copy together); }
    local over = entry.replace
    if over ~= nil then
        local target = self:duelist_named(over)
        if not target then
            row.refused = duelist_reason(index, string.format("replace names no stock duelist (1-%d)", self:stock_count()))
            row.locked, row.locked_why = true, row.refused
            return row
        end
        if type(entry.copy) == "string" then
            row.notes[#row.notes + 1] = duelist_reason(index, "replace and copy together; copy is left out")
        end
        row.kind, row.target = "replace", target
        row.base = target
    end
    -- base = over ? target : Duelists_Named(copy); if (base <= 0 || base >= COUNT) { note; return; }
    if not row.base then row.base = self:duelist_named(entry.copy) end
    if not row.base then
        row.refused = duelist_reason(index, string.format("copy names no retail duelist (1-%d)", self:stock_count()))
        row.locked, row.locked_why = true, row.refused
        return row
    end
    row.kind = row.kind or "copy"
    row.stock_name = self:stock_name(row.base)
    -- Its own name when it has one (Json_String), else Duelists_Name: its base's. An empty name is no
    -- name: duelists.c keeps it in one.name, and Duelists_Name shows the base's (`one->name[0]`), and
    -- read_one_duelist makes the base's glyphs for it (`if (!one.glyphs ...)`).
    if type(entry.name) == "string" and entry.name ~= "" then row.name, row.own_name = entry.name, true
    else row.name = row.stock_name end
    row.slot = number_in(entry.slot)
    -- What the game notes of it without refusing it: the keys the editor keeps as they are.
    if entry.slot ~= nil and row.kind == "replace" then
        row.notes[#row.notes + 1] = duelist_reason(index, "a replacement keeps its duelist's place; slot is left out")
    elseif entry.slot ~= nil then
        row.notes[#row.notes + 1] = "Its place on the grid depends on the other installed mods: the screen does not promise a slot"
    end
    -- if (taken_identity(one.identity)) { Mods_Note(... is already taken); release; return; }
    if taken[row.identity] then
        row.refused = duelist_reason(index, row.identity .. " is already taken")
        row.locked, row.locked_why = true, row.refused
        return row
    end
    taken[row.identity] = true
    -- "An entry without an id of its own is identified by its place, which moves when the list is edited;
    -- saves are the reason to give one." Its name is edited in place (a name changes no entry's place),
    -- but taking it away would renumber the entries after it (remove_duelist refuses that).
    return row
end

-- One row per entry of the list Save would write, in its order: {identity, base, kind, name, ...}
-- as read_duelist reads it. A "duelists" given as a file, or not a list, has no rows (duelists_note).
function Project:duelist_rows()
    if self.duelist_rows_cache then return self.duelist_rows_cache end
    local rows, taken = {}, {}
    if not self.duelist_lock then
        for i, entry in ipairs(self:duelist_projected()) do
            local key = self.duelist_keys[i]
            rows[#rows + 1] = self:read_duelist(entry, i - 1, taken, key, key:sub(1, 1) == "a")
        end
    end
    self.duelist_rows_cache = rows
    return rows
end

-- The first row of an identity that the tab may edit (not refused, not locked), or nil.
function Project:duelist_editable(identity)
    for _, row in ipairs(self:duelist_rows()) do
        if row.identity == identity and not row.locked then return row end
    end
    return nil
end

-- The row of an identity that a name edit may take: the first one the game does not refuse. A refused
-- duplicate of another's id is the second row of it, and the first is the one read.
function Project:duelist_named_row(identity)
    for _, row in ipairs(self:duelist_rows()) do
        if row.identity == identity and not row.refused then return row end
    end
    return nil
end

-- Its name: a text (31 letters at most, the game's), or nil for its base's. False when the row is
-- locked or the name is no text the game can show.
function Project:set_duelist_name(identity, name)
    if name ~= nil and (not is_text(name) or #name >= Project.DUELIST_NAME_MAX) then return false end
    local row = self:duelist_named_row(identity)
    if not row then return false end
    -- false is "no name" (the entry's name is taken away), nil is "nothing edited": not
    -- `name == nil and false or name`, which gives nil for a taken-away name, and loses the edit.
    return self:change_duelists(function()
        self.duelist_name_edits[row.key] = name ~= nil and name or false
        return true
    end)
end

-- The row that gives an opponent of the Decks screen its face: its own entry, or for a stock duelist the last one that
-- replaces it, nil for none.
function Project:face_row(opponent)
    if type(opponent) ~= "string" then return self:replacement(opponent) end
    for _, row in ipairs(self:duelist_rows()) do
        if not row.refused and row.kind == "copy" and self:mod_id() .. ":" .. row.identity == opponent then return row end
    end
    return nil
end

-- The picture mod.json names for an opponent's face ("portrait"), or nil.
function Project:face(opponent)
    local row = self:face_row(opponent)
    local entry = row and self:duelist_projected()[row.at]
    return entry and is_text(entry.portrait) and entry.portrait or nil
end

-- Its face: a PNG of the mod's, or nil for none. A stock duelist no entry replaces gets one that is only a face
-- (duelists.c, face_entry.h), and such an entry goes with its picture. False when it cannot be.
function Project:set_face(opponent, path)
    if self.duelist_lock or path ~= nil and not is_text(path) then return false end
    local row = self:face_row(opponent)
    if not row then
        if not path or type(opponent) ~= "number" then return false end
        return self:change_duelists(function()
            self.duelist_adds[#self.duelist_adds + 1] = {replace = self:stock_name(opponent), portrait = path}
            return true
        end)
    end
    local only = not path
    for key in pairs(self:duelist_projected()[row.at]) do only = only and (key == "replace" or key == "portrait") end
    if only and self:remove_duelist(row.identity) then return true end
    return self:change_duelists(function()
        self.duelist_face_edits[row.key] = path or false
        return true
    end)
end

-- The files the duelists' faces are, {[path] = true}.
function Project:faces()
    local out = {}
    for _, entry in ipairs(self:duelist_projected()) do
        if type(entry) == "table" and is_text(entry.portrait) then out[entry.portrait] = true end
    end
    return out
end

-- Takes an entry away whole: the file's list loses it, an added one is dropped.
function Project:remove_duelist(identity)
    if self.duelist_lock then return false end
    local rows = self:duelist_rows()
    local at, row
    for i, each in ipairs(rows) do
        if each.identity == identity and not each.locked then at, row = i, each end
    end
    if not row then return false end
    -- A later entry that keeps its place identity is known by its place ("<mod>:#<index>", read_one_duelist),
    -- or is refused and never placed: taking this one away would renumber it, so it is refused while one
    -- follows.
    for i = at + 1, #rows do
        if rows[i].positional or rows[i].refused then
            row.remove_why = "Removing it would renumber the entries after it"
            return false
        end
    end
    row.remove_why = nil
    return self:change_duelists(function() return self:take_duelist(row) end)
end

function Project:take_duelist(row)
    local n = tonumber(row.key:sub(2))
    if row.added then
        -- An added entry is not in the file: it is dropped whole (its rename too), and the adds after
        -- it move up a place with their edits, so that its id may be added again.
        table.remove(self.duelist_adds, n)
        for _, edits in ipairs({self.duelist_name_edits, self.duelist_face_edits}) do
            for i = n, #self.duelist_adds + 1 do edits["a" .. i] = edits["a" .. (i + 1)] end
        end
    else
        self.duelist_removed[n] = true
    end
    return true
end

-- Adds a duelist: a copy of stock duelist `base` (1 to the stock count), or a replacement of it
-- (`replace` true), with `id` (a text, under 64 letters, not one the mod has) and `name`. Its id
-- and kind are fixed once made: the entry is edited by its id only. False when it cannot be made.
function Project:add_duelist(base, id, name, replace)
    if self.duelist_lock then return false end
    if math.type(base) ~= "integer" or base < 1 or base > self:stock_count() then return false end
    if not is_text(id) or #id >= Project.DUELIST_KEY_MAX then return false end
    if name ~= nil and (not is_text(name) or #name >= Project.DUELIST_NAME_MAX) then return false end
    for _, row in ipairs(self:duelist_rows()) do
        if row.identity == id then return false end
    end
    -- An identity is the whole mod's: a refused entry (another's id) and a pending add hold theirs too. That of an
    -- entry taken away is free again: Save writes the new one in its stead.
    for _, entry in ipairs(self.duelist_adds) do
        if type(entry) == "table" and entry.id == id then return false end
    end
    local entry = {id = id}
    if replace then entry.replace = self:stock_name(base) else entry.copy = self:stock_name(base) end
    if name then entry.name = name end
    return self:change_duelists(function()
        self.duelist_adds[#self.duelist_adds + 1] = entry
        return true
    end)
end

-- The cards of a pool its author edited, {card = true}: on the screen, and in the opponent's own entries unless the
-- pool was put back as the disc has it.
function Project:touched_cards(opponent, pool)
    local state, out = self:pool_state(opponent, pool), {}
    if state.from == state.file then
        for _, each in ipairs(self:entries_of(TABLE_OF[pool], opponent)) do
            for _, edit in ipairs(each.own and each.entry.pools[pool] or {}) do
                for card in pairs(edit) do if math.type(card) == "integer" then out[card] = true end end
            end
        end
    end
    for card in pairs(state.listed) do out[card] = true end
    return out
end

-- What Save writes of a pool: the author's own edit, or the shortest one, that, applied over its base, deals what the
-- screen shows, or nil when they are the same.
function Project:drop_edit(opponent, pool)
    local base = self:file_pool(opponent, pool, true)
    local edit, replace = self.pools.edit_for(base, self:shown_pool(opponent, pool), pool == "deck",
                                              self:touched_cards(opponent, pool))
    if edit and replace then edit.replace = true end
    return edit
end

-- What the file is to have of a pool: that edit, with the cards the disc lacks as the file gives them (the mod's own
-- cards, which the game may know by name: tables.c read_pool, Cards_Named). {} for nothing. One that only the others'
-- entries give is still theirs, its weight going with the rest of the pool's, but a "replace" has to have it too; and
-- one of theirs that the opponent's own entry took out stays out.
function Project:written_edit(opponent, pool)
    local edit = self:drop_edit(opponent, pool) or {}
    local now = self:unknown_cards(opponent, pool)
    for card, each in pairs(now) do
        if each.own or edit.replace then edit[card] = each.weight end
    end
    if not edit.replace then
        for card in pairs(self:unknown_cards(opponent, pool, true)) do
            if not now[card] then edit[card] = 0 end
        end
    end
    return edit
end

-- What Save is to write of a pool after the screen changed it: nothing when it is what the file makes of it. A fixed
-- deck the game uses is kept as written.
function Project:settle(opponent, pool)
    local key = key_of(opponent, pool)
    local same = self:pool_read_only(opponent, pool) or
        self.pools.same(self:shown_pool(opponent, pool), self:pool_state(opponent, pool).file)
    self.drop_pools[key] = not same and self:written_edit(opponent, pool) or nil
end

function Project:set_weight(opponent, pool, card, weight)
    if self:pool_read_only(opponent, pool) then return end
    self:pool_state(opponent, pool).listed[card] = weight
    self:settle(opponent, pool)
end

function Project:take_out(opponent, pool, card)
    self:set_weight(opponent, pool, card, 0)
end

-- The pool back as the disc has it. The cards the disc lacks are not the screen's to take away: they stay as the file
-- has them. Where an entry that is not the opponent's own changes the pool, the disc's has to be written, and the game
-- scales what it reads to 2048.
function Project:reset_pool(opponent, pool)
    if self:pool_read_only(opponent, pool) then return end
    local state, disc = self:pool_state(opponent, pool), self:disc_pool_capped(opponent, pool)
    if not self.pools.same(self:file_pool(opponent, pool, true), disc) then disc = self.pools.scaled(disc) or disc end
    state.from, state.listed = disc, {}
    self:settle(opponent, pool)
end

local function pool_spelling(name)
    for pool, spellings in pairs(POOL_SPELLINGS) do
        for _, spelling in ipairs(spellings) do
            if letters(spelling) == letters(name) then return pool end
        end
    end
end

-- One pool of the file as the game reads it: {[card] = weight, replace =}, nil when it is not an object. A card it
-- has twice has its last weight. A card the disc lacks is kept under its name (the game may know it: tables.c
-- read_pool, Cards_Named), a weight the game cannot use is left out.
function Project:read_pool(body)
    if not is_object(body) then return nil end
    local edit, members = {}, {}
    if is_true(body.replace) then edit.replace = true end
    if getmetatable(body) then members = self:members_in_order(body)
    else
        for card, weight in pairs(body) do members[#members + 1] = {card, weight} end -- a script's table
    end
    for _, member in ipairs(members) do
        local card, weight = member[1], member[2]
        if card ~= "replace" and card ~= "fixed" and math.type(weight) == "integer" and weight >= 0 then
            local id = self:pool_card(card)
            if id or is_text(card) then edit[id or card] = capped(weight) end
        end
    end
    return edit
end

-- The manifest's "drops", as far as the editor reads it: what it cannot read stays in the file and is not shown.
-- The game's loader applies every entry in turn, the "all" one to every opponent and the others in the file's
-- order, so the screen folds them the same way (tools/pc/fm_editor/manifest.py read_pools): what it shows is what
-- the game will use. Only the pools it read are rewritten by Save; the rest of the file stays as it is.
-- "decks" is read after: a deck is one pool of the duelist, {card = weight}, or a fixed deck, {fixed = true,
-- card = copies}, which is the whole 40 cards and is kept as written (read-only here). A "decks" that names a
-- file is not read either, as in the FM Editor: its table stays a name.
function Project:read_drops(drops)
    if not is_object(drops) then return end
    -- In the file's order, as the game reads it: Json keeps the members' order (json.c parse_container), and yfm
    -- gives it to Lua in the table's metatable (members_in_order).
    for _, member in ipairs(self:members_in_order(drops)) do
        local name, value = member[1], member[2]
        local entry = self:read_key("drops", name)
        -- The pools in the file's order too: two spellings of one pool ("pow" and "S/A-POW") apply one after the
        -- other, as the game applies them.
        entry.plain = not is_object(value)
        entry.rest = entry.plain
        for _, each in ipairs(not entry.plain and self:members_in_order(value) or {}) do
            local pool = pool_spelling(each[1])
            if pool then
                local edits = entry.pools[pool] or {}
                entry.pools[pool] = edits
                edits[#edits + 1] = self:read_pool(each[2])
            else
                entry.rest = true
            end
        end
    end
end

-- An entry of the file's "drops" or "decks". This script is the only place that decides whose an entry is
-- (entries_of): Save hands C the names, and C looks for those texts and no others.
function Project:read_key(table_, name)
    local entry = {name = name, key = type(name) == "string" and name or nil, all = letters(name) == "all", pools = {},
                   rest = false}
    table.insert(self.pool_file[table_], entry)
    return entry
end

-- A table's names in the order the game reads them: the file's, first to last (Json_At walks the members as the
-- file has them). Lua's table does not keep that order, so yfm.project.read gives it in the table's metatable
-- (`__order`, editor_data.c push_json). A table made by a script has none: its names are sorted, "all" first as
-- the FM Editor writes it.
function Project:names_in_order(table_)
    local names, ordered = {}, true
    for name in pairs(table_) do names[#names + 1] = name end
    table.sort(names)
    for i, name in ipairs(names) do if name ~= i then ordered = false end end
    if ordered then return names end -- 1, 2, 3...: an array, in its order
    local meta = getmetatable(table_)
    local file = type(meta) == "table" and meta.__order
    if type(file) == "table" then
        -- The file's order for the names it has; one added since goes after them, sorted.
        local out, had = {}, {}
        for _, name in ipairs(file) do
            if table_[name] ~= nil and not had[name] then
                out[#out + 1] = name
                had[name] = true
            end
        end
        for _, name in ipairs(names) do if not had[name] then out[#out + 1] = name end end
        return out
    end
    table.sort(names, function(a, b)
        local all_a, all_b = letters(a) == "all", letters(b) == "all"
        if all_a ~= all_b then return all_a end
        return a < b
    end)
    return names
end

-- A table's members in the order the game reads them, {{name, value}, ...}: those of a name the file has twice too
-- (`__again`, editor_data.c push_json), where the table itself has the first one's value.
function Project:members_in_order(table_)
    if type(table_) ~= "table" then return {} end
    local meta = getmetatable(table_)
    local order, again = type(meta) == "table" and meta.__order, type(meta) == "table" and meta.__again
    local out = {}
    if type(order) ~= "table" or type(again) ~= "table" or next(again) == nil then
        for _, name in ipairs(self:names_in_order(table_)) do out[#out + 1] = {name, table_[name]} end
        return out
    end
    for at, name in ipairs(order) do
        local value = again[at]
        if value == nil then value = table_[name] end
        out[#out + 1] = {name, value}
    end
    return out
end

-- Whether a "fixed" member is one the game reads: true, false or a number (tables.c read_deck_entry). One it is
-- not (a null, a text) drops the whole entry, its cards too, so the editor applies nothing of it either.
function Project:fixed_read(entry)
    local fixed = entry.fixed
    if is_null(entry, "fixed") then return false end
    return fixed == nil or type(fixed) == "boolean" or math.type(fixed) == "integer"
end

-- The manifest's "decks": each opponent's deck, as the loader reads it, in the file's order.
function Project:read_decks(decks)
    if not is_object(decks) then return end
    for _, member in ipairs(self:members_in_order(decks)) do
        local name, raw = member[1], member[2]
        -- A "fixed" deck is read by read_fixed_deck and is no weights, be it one the game uses or not; with "fixed":
        -- false (or 0) it is the weighted pool the game deals from, and one the game cannot read (fixed_read) is no
        -- entry at all.
        local weighted = is_object(raw) and self:fixed_read(raw) and not is_true(raw.fixed)
        local edit = weighted and self:read_pool(raw)
        local entry = self:read_key("decks", name)
        entry.raw = is_object(raw) and raw or nil
        if edit then entry.pools.deck = {edit} end
    end
end

-- What the file's deck entries say of an opponent's fixed deck: {used = the entry the game deals (the latest it read:
-- Tables_FixedDeck; a later weighted one does not unset it), cards = its copies, entry = the one the screen speaks of}.
function Project:fixed_state(opponent)
    local state = self.fixed_states[opponent]
    if state then return state end
    state = {}
    for _, each in ipairs(self:entries_of("decks", opponent)) do
        local raw = each.entry.raw
        if raw and not self:fixed_read(raw) then
            -- The game drops the whole entry, and nothing read before it is taken away: the screen says why only when
            -- the opponent has no fixed deck that was read.
            if not state.read then state.entry = raw end
        elseif raw and self:is_fixed_deck(raw) then
            state.read, state.entry = true, raw
            if self:fixed_why_of(raw) == nil then state.used, state.cards = raw, self:fixed_deck(raw) end
        end
    end
    self.fixed_states[opponent] = state
    return state
end

-- A fixed deck's cards and their copies, as the game reads it (tables.c read_fixed_deck): {card: copies}. A card
-- the disc lacks or a count the game cannot use is left out; a count of 0 is no card of the deck (the screen
-- shows only the cards with copies), while the game adds it to the 40 it checks.
function Project:fixed_deck(entry)
    local out = {}
    for _, each in ipairs(self:fixed_copies(entry)) do
        local card, copies = each[1], each[2]
        if copies > 0 and self:pool_has(card) then
            out[card] = (out[card] or 0) + copies
        end
    end
    return out
end

-- The names the file has for an opponent: `own` its own entries', `also` the others' that reach it.
function Project:entry_names(table_, opponent)
    local own, also = {}, {}
    for _, each in ipairs(self:entries_of(table_, opponent)) do
        local list = each.own and own or also
        list[#list + 1] = each.entry.key
    end
    return own, also
end

-- The last of an opponent's own entries, where Save writes its edits (nil: a new one), and whether an entry of the
-- others comes after it, so that Save moves it to the end.
function Project:last_own(table_, opponent)
    local last, moves
    for _, each in ipairs(self:entries_of(table_, opponent)) do
        if each.own then last, moves = each.entry, false elseif last then moves = true end
    end
    return last, moves
end

-- The pool edits Save hands C, {{name = (what a new entry is under), pool =, body =, own = {names}, also = {names}}, ...}. An entry that moves
-- past the others' takes its other pools along, which were applied before them: those are written as they are shown.
function Project:pool_edits()
    local out = {}
    if next(self.drop_pools) == nil then return out end
    for _, opponent in ipairs(self:opponent_list()) do
        for _, table_ in ipairs({"drops", "decks"}) do
            local bodies, any = {}, false
            for pool in pairs(TABLE_OF) do
                if TABLE_OF[pool] == table_ then
                    bodies[pool] = self.drop_pools[key_of(opponent, pool)]
                    any = any or bodies[pool] ~= nil
                end
            end
            local last, moves = self:last_own(table_, opponent)
            if any and moves then
                for pool, edits in pairs(last.pools) do
                    if #edits > 0 then bodies[pool] = bodies[pool] or self:written_edit(opponent, pool) end
                end
            end
            local own, also = self:entry_names(table_, opponent)
            for _, pool in ipairs({"pow", "bcd", "tec", "deck"}) do
                if bodies[pool] then
                    -- A stock name is another's when the mod gives it to a duelist before it: the number is sure.
                    local name = type(opponent) == "string" and opponent or self:stock_name(opponent)
                    if self:opponent_of(name) ~= opponent then name = tostring(opponent) end
                    out[#out + 1] = {name = name, opponent = opponent, pool = pool, body = bodies[pool], own = own, also = also}
                end
            end
        end
    end
    return out
end

-- The file has the pool edits now: its entries are what C made of them (mod_project.c add_table), and each pool is
-- what they make of it.
function Project:pools_saved(edits)
    local tables = {drops = {}, decks = {}}
    for _, edit in ipairs(edits) do
        local of = tables[TABLE_OF[edit.pool]]
        if not of[edit.name] then
            local keeper, moves = self:last_own(TABLE_OF[edit.pool], edit.opponent)
            of[edit.name] = {keeper = keeper, moves = moves, bodies = {}, name = edit.name, opponent = edit.opponent}
            of[#of + 1] = of[edit.name]
        end
        of[edit.name].bodies[edit.pool] = edit.body
    end
    for table_, of in pairs(tables) do
        local stay, held, by_opponent = {}, {}, {}
        for _, edit in ipairs(of) do by_opponent[edit.opponent] = edit end
        for _, entry in ipairs(self.pool_file[table_]) do
            local edit = entry.owner and by_opponent[entry.owner]
            if edit then
                local mine, taken = entry == edit.keeper, table_ == "decks"
                for pool, body in pairs(edit.bodies) do
                    taken = taken or entry.pools[pool] ~= nil
                    entry.pools[pool] = mine and next(body) ~= nil and {body} or nil
                end
                -- A deck's entry is its pool; a value that was no object is gone once there are pools in its place.
                local empty = next(entry.pools) == nil
                if table_ == "decks" then entry.raw = not empty and entry.pools.deck[1] or nil end
                if entry.plain and not empty then entry.rest, entry.plain = false, false end
                if not empty or entry.rest or not taken then
                    local list = mine and edit.moves and held or stay
                    list[#list + 1] = entry
                end
            else
                stay[#stay + 1] = entry
            end
        end
        self.pool_file[table_] = stay
        for _, edit in ipairs(of) do
            local pools = {}
            for pool, body in pairs(edit.bodies) do pools[pool] = next(body) ~= nil and {body} or nil end
            if not edit.keeper and next(pools) ~= nil then
                local entry = self:read_key(table_, edit.name)
                entry.pools, entry.raw = pools, pools.deck and pools.deck[1]
            end
        end
        for _, entry in ipairs(held) do stay[#stay + 1] = entry end
    end
    -- Every pool is read anew, those not written too: a weight the game refused is not in the file, and is forgotten.
    self.pool_states, self.drop_pools = {}, {}
    self:pools_forget()
end

-- What was worked out of whose the entries are is worked out again.
function Project:pools_forget()
    self.pool_reach, self.fixed_states, self.added_cache, self.placed_cache = {}, {}, nil, nil
    for _, entries in pairs(self.pool_file) do
        for _, entry in ipairs(entries) do entry.owner = nil end
    end
    for opponent in pairs(self.disc_pools) do
        if type(opponent) == "string" then self.disc_pools[opponent] = nil end
    end
end

-- What makes a pool, as a text: it is the same while the same entries reach it, from the same base.
function Project:pool_signature(opponent, pool)
    local out = {tostring(self:pool_base(opponent)), tostring(self:pool_lock(opponent, pool))}
    for _, each in ipairs(self:entries_of(TABLE_OF[pool], opponent)) do
        out[#out + 1] = (each.own and "own " or "also ") .. tostring(each.entry)
    end
    return table.concat(out, "\n")
end

-- Makes a change of the mod's duelists (`change` is a function that does it, false when it cannot). Names decide whose
-- an entry is, so a change may give a pool other entries: one with an edit not saved yet would no longer be what the
-- screen showed, and the change is refused, with why. The edits of a duelist that goes are dropped.
function Project:change_duelists(change)
    local before = {}
    for key in pairs(self.pool_states) do
        local opponent, pool = key:match("^(.*)/(%a+)$")
        opponent = math.tointeger(tonumber(opponent)) or opponent
        before[key] = {opponent = opponent, pool = pool, signature = self:pool_signature(opponent, pool)}
    end
    local function copy(of)
        local out = {}
        for key, value in pairs(of) do out[key] = value end
        return out
    end
    local names, removed, adds = copy(self.duelist_name_edits), copy(self.duelist_removed), copy(self.duelist_adds)
    local faces = copy(self.duelist_face_edits)
    if not change() then return false end
    self:duelist_touched()
    for key, each in pairs(before) do
        each.gone = type(each.opponent) == "string" and not self:added_row(each.opponent)
        each.other = each.gone or self:pool_signature(each.opponent, each.pool) ~= each.signature
        if each.other and not each.gone and self.drop_pools[key] then
            self.duelist_name_edits, self.duelist_removed, self.duelist_adds = names, removed, adds
            self.duelist_face_edits = faces
            self:duelist_touched()
            return false, string.format("The drops or deck of %s has changes this would undo: save them first",
                                        self:opponent_name(each.opponent))
        end
    end
    for key, each in pairs(before) do
        if each.other then self.pool_states[key], self.drop_pools[key] = nil, nil end
    end
    return true
end

-- The helpers added_cards.lua's rules are made with: this file's own functions, and the disc's cards.
function Project:added_helpers()
    return {names = self.names, is_text = is_text, is_true = is_true, index_of = index_of, named = named,
            star = star, read_frame = read_frame, letters = letters, copied_from_base = COPIED_FROM_BASE,
            copied_from_base_of = function(item) return self:copy_base_of(item) end,
            -- The card with the mod's changes over it: an added card is made from its base as the mod's "replace"
            -- of it left it, not from the disc's own (for the copied fields: copy_base_of).
            base = function(id) return id and self:card(id) or nil end,
            number_of = function(value) return self:number_of(value) end}
end

-- The added cards still there, in the list's order: none without the rules.
function Project:added_cards()
    local out = {}
    for _, item in ipairs(self.added or {}) do
        if not item.removed then out[#out + 1] = item end
    end
    return out
end

-- An added card as the game makes it.
function Project:added_card(item)
    return self.added_rules and self.added_rules.card(item) or nil
end

-- A new added card, a copy of disc card `base` with `name`; it is changed at once.
function Project:new_card(base, name)
    if not self.added_rules then return nil end
    local item = self.added_rules.new(self.added, base, name)
    self:equip_touched()
    return item
end

-- A field of an added card set, nil to take it out: true when it was.
function Project:set_added(item, field, value)
    if not self.added_rules then return false end
    local done = self.added_rules.set(item, field, value)
    if done and (field == "type" or field == "effect") then self:equip_touched() end
    return done
end

-- An added card taken out: true when it was. A card the pools or the manifest still name is not.
function Project:remove_added(item)
    if not self.added_rules then return false end
    local uses = self:card_uses(item)
    if #uses > 0 then
        local more = #uses > 1 and string.format(" (+%d more)", #uses - 1) or ""
        return false, "Still in " .. uses[1] .. more
    end
    local done = self.added_rules.remove(self.added, item)
    if done then self:equip_touched() end
    return done
end

-- Where a card of the mod's is used: the pools and fixed decks that have it, then the mod's own entries ("cards") that
-- name it, then the manifest's other members in which its text stands as a key or a value, at any depth: "mod.json's
-- \"fusions\"". The sections the screen edits are walked as it has them now, not as the file was opened.
function Project:card_uses(item)
    local text, out = self.added_rules.text(item, self:mod_id()), {}
    local short = text:match("^(.*):1$")
    local POOL_TITLES = {pow = "S/A-POW", bcd = "B/C/D", tec = "S/A-TEC", deck = "deck"}
    for _, opponent in ipairs(self:opponent_list()) do
        for _, pool in ipairs({"pow", "bcd", "tec", "deck"}) do
            if self:pool(opponent, pool)[item.id] then
                out[#out + 1] = string.format("the %s of %s", POOL_TITLES[pool], self:opponent_name(opponent))
            end
        end
    end
    local manifest = self.manifest
    -- Whether a key or a value names the card. Only a "copy" may leave the ":1" off (cards.c).
    local function names(value, copy)
        if value == text then return true end
        return copy and short ~= nil and value == short
    end
    -- A card of an entry that makes several, or a locked one, has no id: the file names it "mod:key:n", and only
    -- in the sections a screen writes it in (drops, decks, fusions), so any of its cards there is a use of it.
    local prefix = item.id == nil and (self.added_rules.text(item, self:mod_id()):gsub(":%d+$", "")) .. ":" or nil
    local function names_any(value)
        if type(value) ~= "string" or not prefix then return false end
        if value:sub(1, #prefix) ~= prefix then return false end
        local rest = value:sub(#prefix + 1)
        return rest ~= "" and rest:match("^%d+$") ~= nil
    end
    -- Whether a table has it, at any depth, each table once.
    local function walk(value, seen, copy_ok)
        if type(value) ~= "table" then return false end
        if seen[value] then return false end
        seen[value] = true
        for key, each in pairs(value) do
            if names(key) or names_any(key) then return true end
            if type(each) == "table" then
                if walk(each, seen, copy_ok) then return true end
            elseif names(each, copy_ok and key == "copy") or names_any(each) then return true end
        end
        return false
    end
    -- The entries that may name it: the file's "replace" ones, and those of the added cards still there but this one.
    -- A removed card's is not looked in: the manifest is the file as it was opened.
    local entries = {}
    for _, member in ipairs(self:members_in_order(manifest)) do
        if member[1] == "cards" then
            for _, entry in ipairs(type(member[2]) == "table" and member[2] or {}) do
                if is_object(entry) and entry.copy == nil then
                    local base = self:number_of(entry.replace)
                    local name = base and self:card_name(base) or "another entry of \"cards\""
                    entries[#entries + 1] = {entry = entry, name = name ~= "?" and "the mod's change of " .. name or
                        "another entry of \"cards\""}
                end
            end
        end
    end
    for _, other in ipairs(self:added_cards()) do
        if other ~= item and other.entry then
            entries[#entries + 1] = {entry = other.entry, name = self.added_rules.card(other).name}
        end
    end
    for _, each in ipairs(entries) do
        if walk(each.entry, {}, true) then out[#out + 1] = "the card " .. each.name end
    end
    -- The fusions as the screen has them now: a rule naming it as a material or as a result.
    for _, row in ipairs(self:fusion_rows()) do
        if row.a == item.id or row.b == item.id then
            out[#out + 1] = "a fusion with " .. self:fusion_name(row.a == item.id and row.b or row.a)
        elseif row.result == item.id then
            out[#out + 1] = "a fusion that makes it"
        end
    end
    -- The rituals the FILE would have if Save ran now (ritual_projected: the file's own entries Save leaves, and the
    -- editor's), walked as they are: a card as an id or as its text exactly -- the entry's "card", each tribute (plain
    -- or its "card"), its "result" -- is a use, whether the recipe fits now or not. An item with no id (locked, or
    -- an entry of several cards) is not walked here: the manifest's "rituals" is, below.
    local ritual_seen = {}
    local function ritual_use(card)
        if card == nil then return end
        local said = "a ritual of " .. self:ritual_name(card)
        if not ritual_seen[said] then ritual_seen[said] = true; out[#out + 1] = said end
    end
    local function ritual_names(value)
        if item.id == nil or value == nil then return false end
        if item.id ~= nil and value == item.id then return true end
        return names(value)
    end
    local projected = self:ritual_projected()
    for _, raw in ipairs(projected or self.ritual_items or {}) do
        if type(raw) == "table" then
            local card = raw.card
            local used = ritual_names(card)
            for _, tribute in ipairs(type(raw.tributes) == "table" and raw.tributes or {}) do
                local value = type(tribute) == "table" and tribute.card or tribute
                if ritual_names(value) then used = true end
            end
            if not is_null(raw, "result") and ritual_names(raw.result) then used = true end
            if used then ritual_use(self:ritual_card(card)) end
        end
    end
    -- The equips the FILE names after a Save of the present state: the entries equip_projected gives (the file's
    -- own entries Save leaves, and the editor's), walked as they are -- a card as an id or as its text -- with no
    -- pair table asked: an own id in "add" or "remove", or as "card", is a use, whether it fits now or not.
    local paired = {}
    local function pair_use(text)
        if not paired[text] then
            paired[text] = true
            out[#out + 1] = text
        end
    end
    -- Whether a value of an entry (an id, or a text) names the card.
    local function names_card(value)
        if item.id ~= nil then
            return (math.type(value) == "integer" and value or self:pool_card(value)) == item.id
        end
        return names(value) or names_any(value)
    end
    local function mod_targets(card, targets)
        for _, target in ipairs(targets or {}) do
            -- A pair the mod added or removed names the card too: either is a use (a remove is as much one).
            if target.kind == "card" then
                if item.id ~= nil and target.value == item.id then
                    pair_use("the equip " .. self:equip_name(card))
                elseif card == item.id then
                    pair_use("an equip of " .. self:card_name(target.value))
                end
            end
        end
    end
    local projected = self:equip_projected()
    if not projected then projected = self.equip_items or {} end
    for _, raw in ipairs(projected) do
        if type(raw) == "table" then
            local card = math.type(raw.card) == "integer" and raw.card or self:pool_card(raw.card)
            local targets = {}
            for _, key in ipairs({"add", "remove"}) do
                for _, value in ipairs(type(raw[key]) == "table" and raw[key] or {}) do targets[#targets + 1] = value end
            end
            if card then
                if names_card(card) then
                    for _, value in ipairs(targets) do
                        local target = math.type(value) == "integer" and value or self:pool_card(value)
                        if target then pair_use("an equip of " .. self:card_name(target)) end
                    end
                end
                for _, value in ipairs(targets) do
                    if names_card(value) then pair_use("the equip " .. self:equip_name(card)) end
                end
            end
        end
    end
    local members = {}
    for _, name in ipairs(Project.MEMBERS) do members[name] = true end
    for _, name in ipairs(Project.MEMBERS) do
        if walk(self:member(name), {}, false) then out[#out + 1] = string.format("mod.json's \"%s\"", name) end
    end
    for _, member in ipairs(self:members_in_order(manifest)) do
        local name, value = member[1], member[2]
        -- The equips and rituals of an item with an id are the ones above, not the manifest's.
        if name ~= "cards" and name ~= "drops" and name ~= "decks" and name ~= "fusions" and not members[name] and
           not (name == "equips" and item.id ~= nil) and not (name == "rituals" and item.id ~= nil) then
            if walk(value, {}, false) then out[#out + 1] = string.format("mod.json's \"%s\"", tostring(name)) end
        elseif prefix and (name == "drops" or name == "decks" or name == "fusions" or name == "rituals") then
            if walk(value, {}, false) then out[#out + 1] = string.format("mod.json's \"%s\"", name) end
        end
    end
    return out
end

-- Whether an added card was touched since the mod was opened or saved.
function Project:added_touched()
    for _, item in ipairs(self.added or {}) do if item.touched then return true end end
    return false
end

-- Writes the cards, drops, fusions, equips, rituals and duelists changed since the mod was opened
-- or saved: true, or nil and why.
function Project:save(write)
    local cards, drops = {}, self:pool_edits()
    -- What drops are written as: the mod's own cards by text, as mod.json has them. An own id whose card is gone is left
    -- out, and the edits kept inside (pools_saved) keep the integers.
    local function named_cards(self, edits)
        local out = {}
        for at, edit in ipairs(edits) do
            local copy = {}
            for key, value in pairs(edit) do copy[key] = value end
            copy.body = {}
            for card, weight in pairs(edit.body) do
                if math.type(card) == "integer" and card > self.game.count then
                    local item = self.added_rules and self.added_rules.by_id(self.added, card)
                    if item then copy.body[self.added_rules.text(item, self:mod_id())] = weight end
                else
                    copy.body[card] = weight
                end
            end
            out[at] = copy
        end
        return out
    end
    local written_drops = named_cards(self, drops)
    for id in pairs(self.touched) do cards[id] = self:fields(id) end
    local fusions = self:fusion_edits()
    local edits, why_equips = self:equip_edits()
    if not edits then return nil, why_equips end
    -- The list as a bonus changes it goes beside the pairs' entries, which are the cache's.
    local equips = {table.unpack(edits)}
    if #self:bonus_cards() > 0 then
        equips.steps = {}
        for _, step in ipairs(self:bonus_steps()) do if step.entry ~= nil then table.insert(equips.steps, step) end end
    end
    local rituals = self:ritual_edits()
    local about = self.info_edits
    local passwords = self:password_edits()
    local added = self.added_rules and self.added_rules.edits(self.added) or nil
    if added and #added == 0 then added = nil end
    -- The fusions name the mod's own cards by text: their id as the editor has it, and what mod.json calls it. A card
    -- removed since the last Save is there too: the file being read still names it.
    local own = nil
    for _, item in ipairs(self.added or {}) do
        if not item.locked and item.id then
            own = own or {}
            own[item.id] = self.added_rules.text(item, self:mod_id())
        end
    end
    local ok, also = write(self.folder, (self.is_new or about.name) and self.name or nil, cards, written_drops, fusions, equips, rituals,
                        self:duelist_value(), next(about) ~= nil and about or nil, passwords,
                        next(self.member_edits) ~= nil and self.member_edits or nil, added, own)
    if not ok then return nil, also end
    -- The written manifest, when the writer hands it back (yfm.project.save): its "cards" list is
    -- what the game reads, so the copies' snapshots come from it and not from a guess here.
    local written = type(also) == "table" and also or nil
    -- What this Save wrote, read before the added cards are dropped (a removed card's emptying edit is in it).
    local projected = self:equip_projected()
    local ritual_projected = self:ritual_projected()
    if self.added_rules then
        -- The walk of Project.new, on the list the writer wrote: a copy's base as of its place there.
        -- First, because Added.saved rebuilds a touched item's entry through Added.card, which reads the
        -- snapshot: it must be the written list's. A writer that returns only true (an old one, a stub)
        -- leaves the snapshots as they are. It reads the items' keys only (never their entry or marks),
        -- and a failure of it is no failure of the Save: the file is written, the snapshots stay.
        if written then pcall(self.snapshots_from, self, written.cards) end
        self.added_rules.saved(self.added)
        self:equip_touched() -- a removed card dropped: the equips' tables are made anew
    end
    for _, key in ipairs(INFO) do
        if self.is_new and key == "version" then self.info.version = "1.0" end
        if about[key] then self.info[key] = about[key] ~= "" and about[key] or nil end
    end
    self.info_edits, self.file_name = {}, self.name
    for name, value in pairs(self.member_edits) do self.file_members[name] = value or nil end
    self.member_edits = {}
    self.touched, self.written, self.is_new = {}, {}, false
    self:pools_saved(drops)
    self:password_saved(passwords)
    self:fusion_saved(fusions)
    self:equip_saved(projected)
    self:ritual_saved(ritual_projected)
    self:duelist_saved()
    return true
end

-- After a Save: the copies' snapshots, from the "cards" list the writer wrote (the written manifest,
-- which yfm.project.save hands back). The walk of Project.new is made again, whole, on a THROWAWAY
-- project of that list alone -- same game, names, folder, name and pools, and this project's own rules
-- passed in (never the global Project.Added) -- so the rule is one rule: a copy takes its base as the
-- entries before it left it, from the disc as the walk starts. It must not be this project: the walk's
-- read_entry changes what it reads (entries, trap points, effects, notes). Each item of self.added takes
-- the snapshot of the throwaway item of its key (the first one of a key wins, as Added.read gives one
-- item an entry); its `at` is that one's, so the next Save matches the same way. An item whose key is
-- not in the written list keeps no snapshot (it is no card of the file any more). Nothing else of this
-- project is touched: ids are not. All or nothing: everything that may fail (the walk, the keys) is done
-- before the first item is written, so a failure leaves every snapshot and `at` as they were.
function Project:snapshots_from(cards)
    -- Project.new already walks the list (once): its added cards have the snapshots of that walk.
    local fresh = Project.new(self.game, self.names, self.folder, self.name,
                              {cards = type(cards) == "table" and cards or {}}, self.pools, self.added_rules)
    local first, matches = {}, {}
    for _, item in ipairs(fresh.added) do
        if first[item.key] == nil then first[item.key] = item end
    end
    for at, item in ipairs(self.added) do
        local match = first[item.key]
        matches[at] = match and {snapshot = match.snapshot, at = match.at} or false
    end
    for at, found in pairs(matches) do
        self.added[at].snapshot = found and found.snapshot or nil
        if found then self.added[at].at = found.at end
    end
end

return Project
