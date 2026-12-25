-- Random mods, the screen's equips against a plain reading of the game's tables: the entries of a mod.json's
-- "equips" as src/pc/cards/tables.c read_equips reads them, entry by entry (equip_rule: the latest entry that
-- says anything decides; within it a card is surer than a type, and a type than "replace", the last of
-- equals), and when no entry says anything, the disc's table as src/game/duel_scene.c CardRules_Equip reads it
-- (the pair by base ids -- of the equip, or of the card it plays as -- and a card whose kind changed is out).
-- The disc is a stand-in of 10 cards; the mod's cards are a "cards" list of type changes (a disc type, the
-- mod's own "card_types" id 24, a renamed id 0) and "effect"s by number or name -- about half the mods also
-- having a card or two of their own, {copy = N, id = "key"}, which the game gives ids past the disc's
-- (added_cards.lua) -- and 1 to 8 "equips" entries mixing every form the game reads. Run from the end of
-- editor_project_test.lua: dofile(...)(Project, Names).
return function(Project, Names, Added)
    -- A seeded generator of its own (a Lehmer one: every product is exact in a double), so a run is the same
    -- every time and no math.random is used.
    local seed = 20240607
    local function rand(n)
        seed = (seed * 48271) % 2147483647
        return seed % n + 1
    end
    local function chance(percent) return rand(100) <= percent end
    local function pick(list)
        return list[rand(#list)]
    end

    -- The stand-in disc: 1..3 the equips (type 23), 4..10 monsters of three types, some cards copies of another
    -- (base), each its own effect. A card's fields are all Project:disc gives.
    local RETAIL = {}
    for id = 0, 23 do RETAIL[id] = Names.types[id] end
    local DISC = {
        {name = "Sword", type = 23, base = 1, effect = 1},
        {name = "Shield", type = 23, base = 2, effect = 2},
        {name = "Flail", type = 23, base = 3, effect = 3},
        {name = "Dragon A", type = 0, base = 4, effect = 4},
        {name = "Warrior A", type = 3, base = 5, effect = 5},
        {name = "Insect A", type = 9, base = 6, effect = 6},
        {name = "Dragon B", type = 0, base = 4, effect = 7},
        {name = "Warrior B", type = 3, base = 5, effect = 8},
        {name = "Insect B", type = 9, base = 6, effect = 9},
        {name = "Dragon C", type = 0, base = 10, effect = 10},
    }
    for id, card in ipairs(DISC) do
        card.attack, card.defense, card.level = id * 100, id * 50, 4
        card.attribute, card.star1, card.star2 = id % 6, 1, 2
    end
    local COUNT = #DISC
    -- An own card's entry, {base =, type =, effect =} (its own "type" and "effect" over its base's).
    -- The disc's equip table (yfm.cards.equips: rows {equip, monster}), a repeated row too.
    local DISC_EQUIPS = {{1, 4}, {1, 5}, {2, 6}, {3, 4}, {3, 7}, {3, 4}}
    -- How many own cards the mod being read has (added_cards.lua: the entries with a "copy" and no "replace",
    -- in the file's order): ids COUNT + 1, COUNT + 2... All the reference's tables go over them too.
    local ADDED = 0
    -- An own card's entry, {base =, type =, effect =} (its own "type" and "effect" over its base's).
    local OWN = {}
    -- An own card's text, "mod:key:1", to its id (added_cards.lua text).
    local OWN_TEXT = {}
    local function is_own(id) return math.type(id) == "integer" and id > COUNT and id <= COUNT + ADDED end
    -- Every id the tables go over: the disc's, then the mod's own.
    local function id_count() return COUNT + ADDED end
    -- A card's base id: an own card's is the disc card it copies (added_cards.lua), a disc card's its own.
    local function base_card(id) return is_own(id) and OWN[id].base or DISC[id].base end

    -- The disc, as Project:disc reads it: a copy of the card, never the table's own.
    local function disc_card(id)
        local out = {}
        for key, value in pairs(DISC[id] or {}) do out[key] = value end
        return out
    end

    -- One random mod: its "card_types" (id 24 "Yokai", id 0 renamed "Wyrm"), a "cards" list of type changes and
    -- effects, and 1 to 8 "equips" entries. A "gate" setting is declared (with "value": 1, so the game leaves
    -- the entry out until the setting is 1, which the editor cannot read: it is no answer either), "other" is
    -- not (the game warns and uses the entry).
    local function random_mod()
        local manifest = {id = "m", name = "M", settings = {{key = "gate", type = "toggle"}}}
        local declared = {}
        if chance(50) then
            manifest.card_types = manifest.card_types or {types = {}}
            manifest.card_types.types[#manifest.card_types.types + 1] = {id = 24, name = "Yokai"}
            declared[#declared + 1] = {24, "Yokai"}
        end
        if chance(50) then
            manifest.card_types = manifest.card_types or {types = {}}
            manifest.card_types.types[#manifest.card_types.types + 1] = {id = 0, name = "Wyrm"}
            declared[#declared + 1] = {0, "Wyrm"}
        end
        -- The types a card may be given: the disc's by number and name, and the mod's own.
        local type_values = {0, 3, 9, 23, "Dragon", "Warrior", "Insect", "Equip"}
        for _, spec in ipairs(declared) do
            type_values[#type_values + 1] = spec[1]
            type_values[#type_values + 1] = spec[2]
        end
        local effect_values = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, "Sword", "Shield", "Flail", "Dragon A"}
        manifest.cards = {}
        for _ = 1, rand(6) do
            local entry = {replace = rand(COUNT)}
            if chance(70) then entry.type = pick(type_values) end
            if chance(60) then entry.effect = pick(effect_values) end
            manifest.cards[#manifest.cards + 1] = entry
        end
        -- About half the mods add 1 or 2 cards of their own: a copy of one of the disc's Equip cards, and one
        -- of a monster, sometimes with a "type" of their own. The manifest has an "id", which their texts use.
        if chance(50) then
            manifest.id = "m"
            local equips = {}
            for id = 1, COUNT do if DISC[id].type == Names.equip_type then equips[#equips + 1] = id end end
            for n = 1, rand(2) do
                local entry = {copy = n == 1 and pick(equips) or rand(COUNT), id = "own" .. n}
                if chance(40) then entry.type = pick(type_values) end
                manifest.cards[#manifest.cards + 1] = entry
            end
        end
        -- What an entry may name: the disc's cards by number and name, the disc's types, the mod's types, and
        -- (for a mod with own cards) their texts, now and then in a wrong form, which names no card.
        local target_values = {}
        for id = 1, COUNT do
            target_values[#target_values + 1] = id
            target_values[#target_values + 1] = DISC[id].name
        end
        for _, id in ipairs({0, 3, 9}) do target_values[#target_values + 1] = RETAIL[id] end
        for _, spec in ipairs(declared) do target_values[#target_values + 1] = spec[2] end
        local own_values = {}
        for at, entry in ipairs(manifest.cards) do
            if type(entry) == "table" and entry.copy ~= nil and entry.replace == nil then
                local key = type(entry.id) == "string" and entry.id ~= "" and entry.id or "entry-" .. (at - 1)
                local mod = manifest.id or "x"
                own_values[#own_values + 1] = mod .. ":" .. key .. ":1"
                own_values[#own_values + 1] = mod .. ":" .. key
                own_values[#own_values + 1] = "other:" .. key .. ":1"
                own_values[#own_values + 1] = mod .. ":nokey:1"
            end
        end
        -- A value of a target: one in four an own form, the rest as before.
        local function target()
            if #own_values > 0 and chance(25) then return pick(own_values) end
            return pick(target_values)
        end
        -- A "card": the disc's, or (for a mod with own cards) an own card's text, right or wrong.
        local function card()
            if #own_values > 0 and chance(25) then return pick(own_values) end
            return chance(50) and rand(COUNT) or DISC[rand(COUNT)].name
        end
        manifest.equips = {}
        for _ = 1, rand(8) do
            local entry = {card = card()}
            if chance(30) then entry.replace = pick({true, false, 1, 0}) end
            if chance(85) then
                entry.add = {}
                for _ = 1, rand(4) do entry.add[#entry.add + 1] = target() end
            end
            if chance(75) then
                entry.remove = {}
                for _ = 1, rand(4) do entry.remove[#entry.remove + 1] = target() end
            end
            if chance(15) then entry.setting, entry.value = "gate", 1
            elseif chance(15) then entry.setting = "other" end
            manifest.equips[#manifest.equips + 1] = entry
        end
        return manifest
    end

    -- The mod as text, for a failure.
    local function show(value)
        if type(value) ~= "table" then
            if type(value) == "string" then return string.format("%q", value) end
            return tostring(value)
        end
        local keys = {}
        for key in pairs(value) do keys[#keys + 1] = key end
        table.sort(keys, function(a, b) return tostring(a) < tostring(b) end)
        local parts = {}
        for _, key in ipairs(keys) do parts[#parts + 1] = tostring(key) .. "=" .. show(value[key]) end
        return "{" .. table.concat(parts, ", ") .. "}"
    end

    -- --- the plain reference: the C, read slowly -----------------------------------------------------
    -- Cards_Named (cards.c) over the disc: a number, a text of digits, or a name by its letters.
    local function number_of(value)
        if type(value) == "number" then
            return math.type(value) == "integer" and value >= 1 and value <= id_count() and value or nil
        end
        if type(value) ~= "string" then return nil end
        -- An own card's text, "mod:key:1".
        if OWN_TEXT[value] then return OWN_TEXT[value] end
        if value:match("^%d+$") then
            local id = tonumber(value)
            return id >= 1 and id <= id_count() and id or nil
        end
        local want = value:lower():gsub("[%p%s]", "")
        for id = COUNT, 1, -1 do
            if DISC[id].name:lower():gsub("[%p%s]", "") == want then return id end
        end
        return nil
    end
    -- The mod's own "card_types" as the reference knows them: [{id, name}] in the file's order (letters), the
    -- first declaration of a name counting.
    local function own_types(manifest)
        local out, seen = {}, {}
        local types = manifest.card_types and manifest.card_types.types or {}
        for _, spec in ipairs(types) do
            local key = spec.name:lower():gsub("[%p%s]", "")
            if not seen[key] then
                seen[key] = true
                out[#out + 1] = {id = spec.id, key = key}
            end
        end
        return out
    end
    -- Cards_TypeNamed (cards.c): the first type of the game's names that has the text's letters -- the
    -- disc's by id, then a type the mod declares.
    local function type_named(manifest, text)
        if type(text) ~= "string" then return nil end
        local key = text:lower():gsub("[%p%s]", "")
        for id = 0, 23 do
            if RETAIL[id] and RETAIL[id]:lower():gsub("[%p%s]", "") == key then return id end
        end
        for _, spec in ipairs(own_types(manifest)) do
            if spec.key == key then return spec.id end
        end
        return nil
    end
    -- A mod's card as cards.c makes it: its type (type_choice) and effect (Cards_Reference).
    local function card_field(manifest, id)
        if is_own(id) then
            -- An own card: its base's fields as the mod has them, and its own type over that.
            local own = OWN[id]
            local base_type, base_effect = card_field(manifest, own.base)
            return own.type ~= nil and own.type or base_type, base_effect
        end
        local type_, effect = DISC[id].type, DISC[id].effect
        local type_entry, effect_entry
        for _, entry in ipairs(manifest.cards or {}) do
            if number_of(entry.replace) == id then
                if entry.type ~= nil then type_entry = entry.type end
                if entry.effect ~= nil then effect_entry = entry.effect end
            end
        end
        if type_entry ~= nil then
            -- type_choice: a number in range, a name, and a type the game has a name for (a spare encoding
            -- is no type, so it is left out and the disc's stays).
            local value
            if math.type(type_entry) == "integer" then value = type_entry
            else
                value = type_named(manifest, type_entry)
                if value == nil then value = math.tointeger(tonumber(type_entry)) end
            end
            local known = value ~= nil and math.type(value) == "integer" and value >= 0 and value < 256
            if known and value >= 24 then
                known = false
                for _, own in ipairs(own_types(manifest)) do
                    if own.id == value then known = true end
                end
            end
            if known then type_ = value end
        end
        if effect_entry ~= nil then effect = number_of(effect_entry) or effect end
        return type_, effect
    end
    local function kind(type_)
        if type_ == nil then return nil end
        if math.type(type_) ~= "integer" or type_ < Names.first_magic or type_ > 23 then return "monster" end
        return type_
    end

    -- What the game answers for a pair with no mod rule: CardRules_Equip (duel_scene.c), from the disc.
    -- A card's type and effect as the mod makes them (card_field), its base as the disc has it.
    local function disc_fits(manifest, equip, monster)
        local type_e, effect_e = card_field(manifest, equip)
        local type_m = card_field(manifest, monster)
        local base_e, base_m = base_card(equip), base_card(monster)
        local as = 0
        if type_e == Names.equip_type and DISC[effect_e] and DISC[effect_e].type == Names.equip_type then
            as = effect_e
        end
        -- kind_changed(a): kind(Cards_Type(a)) ~= kind(Cards_RetailType(Cards_BaseId(a)))
        local changed_e = kind(type_e) ~= kind(DISC[base_e].type)
        local changed_m = kind(type_m) ~= kind(DISC[base_m].type)
        if not (as ~= 0 or not changed_e) or changed_m then return false end
        local key = as ~= 0 and as or base_e
        for _, row in ipairs(DISC_EQUIPS) do
            if row[1] == key and row[2] == base_m then return true end
        end
        return false
    end

    -- The game's answer for a pair: Tables_Equip over the mod's entries (read_equips, equip_rule), else the
    -- disc's (CardRules_Equip). Returns the answer (true, false) and the entry that said it (nil for none).
    local function reference(manifest, equip, monster)
        local type_m = card_field(manifest, monster)
        local base_m = base_card(monster)
        local _, effect_e = card_field(manifest, equip)
        local ids = {equip, base_card(equip), effect_e}
        local best
        for order, entry in ipairs(manifest.equips or {}) do
            local card = number_of(entry.card)
            -- Mods_EntryUsed: a declared setting with "value": 1 leaves the entry out (the editor cannot read
            -- the setting, so it shows no answer of it); an undeclared one is used.
            local gated = entry.setting == "gate" and entry.value == 1
            local mine = false
            for _, id in ipairs(ids) do if id == card then mine = true end end
            if not gated and mine and card_field(manifest, card) == Names.equip_type then
                    local function rule(kind_, target, allow)
                        local match = kind_ == "any" or (kind_ == "type" and target == type_m) or
                                      (kind_ == "card" and (target == monster or target == base_m))
                        if not match then return end
                        local rank = kind_ == "card" and 2 or kind_ == "type" and 1 or 0
                        if not best or order > best.order or (order == best.order and rank >= best.rank) then
                            best = {order = order, rank = rank, allow = allow}
                        end
                    end
                    local replace = entry.replace
                    if type(replace) == "number" then replace = replace ~= 0 end
                    if replace == true then rule("any", 0, false) end
                    for _, pass in ipairs({{key = "add", allow = true}, {key = "remove", allow = false}}) do
                        for _, value in ipairs(entry[pass.key] or {}) do
                            local type_ = type(value) == "string" and type_named(manifest, value)
                            if type_ and type_ >= 0 and number_of(value) == nil then
                                rule("type", type_, pass.allow)
                            else
                                local id = number_of(value)
                                if id then rule("card", id, pass.allow) end
                            end
                        end
                    end
            end
        end
        if best then return best.allow, best.order end
        return disc_fits(manifest, equip, monster), nil
    end

    -- Two random edits of the screen, then Save through a stand-in writer (as editor_project_test's tests do).
    -- A third of the mods cross two edits through base/effect: one of equip E, and one of a card whose effect
    -- or base is E (E is among its ids, or it is among E's), both orders, sometimes with a card made no Equip
    -- in between. Every edit the person made must hold after Save (the pair answers as it was set), except a
    -- later edit of the same pair; when two edits cross, both must hold, which Save reaches by writing the
    -- card that plays as another after it.
    local exempted_edits, exempted_mods = 0, 0
    -- The pairs each check looked at, and those it left out (the 300 mods together).
    local counts = {}
    local function count(check, checked, skipped)
        local each = counts[check] or {checked = 0, skipped = 0}
        each.checked, each.skipped = each.checked + checked, each.skipped + skipped
        counts[check] = each
    end
    -- The "cards" list mod_project.c add_cards writes, from the mod's old list (`cards`) and what Save
    -- writes for each card (`written_cards`, by id): one item per old entry, an entry of a written card
    -- dropped when it is not the last of that card or the card has no fields, and it has no member left
    -- but "replace" (other_count == 0), each old entry written by add_entry -- "replace", the editor's
    -- fields of that card (every entry of it), then its other members as it had them -- and a new entry
    -- (add_new_entry) for a written card with fields and no entry, before the first item of a greater
    -- replace (insert_new). The editor's fields are
    -- ModProject_Fields (mod_project.c).
    local FIELDS = {name = true, description = true, attack = true, defense = true, type = true,
                    attribute = true, level = true, stars = true, frame = true, tags = true, effect = true}
    local function saved_cards_of(cards, written_cards)
        written_cards = written_cards or {}
    local written_ids = {}
    for id in pairs(written_cards or {}) do written_ids[#written_ids + 1] = id end
    table.sort(written_ids)
    local writing = {}
    for _, id in ipairs(written_ids) do writing[id] = true end
    local function others(entry)
        local n = 0
        for key in pairs(entry) do
            if key ~= "replace" and not FIELDS[key] then n = n + 1 end
        end
        return n
    end
    local function stripped(entry)
        local out = {replace = entry.replace}
        for key, value in pairs(entry) do
            if key ~= "replace" and not FIELDS[key] then out[key] = value end
        end
        return out
    end
    local function has_fields(id)
        local n = 0
        for _ in pairs(written_cards[id]) do n = n + 1 end
        return n > 0
    end
    -- The last entry of each card written: the one the editor's fields go on (add_entry, with_fields).
    local last_at = {}
    for i, entry in ipairs(cards or {}) do
        local id = type(entry) == "table" and number_of(entry.replace)
        if id then last_at[id] = i end
    end
    local items = {}
    for i, entry in ipairs(cards or {}) do
        local id = type(entry) == "table" and number_of(entry.replace)
        -- mod_project.c: an entry of a card written is dropped when it is not the last of that card or the
        -- card has no fields, and it has no member left but "replace" (other_count == 0).
        local dropped = id ~= nil and writing[id] and not (i == last_at[id] and has_fields(id)) and
            others(entry) == 0
        if not dropped then items[#items + 1] = {old = entry, replace = id} end
    end
    for _, id in ipairs(written_ids) do
        -- add_entry: every entry of the card has the editor's fields stripped, then the written ones added to
        -- the last of them.
        local at
        for i, item in ipairs(items) do
            if item.replace == id then
                item.old = stripped(item.old)
                at = i
            end
        end
        if at then
            for key, value in pairs(written_cards[id]) do items[at].old[key] = value end
        elseif has_fields(id) then
            -- add_new_entry: before the first item of a greater replace.
            local pos = 0
            for i, item in ipairs(items) do
                if item.replace ~= nil and item.replace < id then pos = i end
            end
            local entry = {replace = id}
            for key, value in pairs(written_cards[id]) do entry[key] = value end
            table.insert(items, pos + 1, {old = entry, replace = id})
        end
    end
    local out = {}
    for i, item in ipairs(items) do out[i] = item.old end
    return out
    end

    local function save_edits(p, number, manifest, show)
        local ids_of = {}
        for id = 1, COUNT do ids_of[id] = p:equip_ids(id) end
        local function is_equip(id) return p:type_of(id) == Names.equip_type end
        -- The types at the start of the run: a card retyped since is one the run spoke for (reads_as_edited).
        local start_types = {}
        for id = 1, COUNT do start_types[id] = p:type_of(id) end
        local function crosses(a, b)
            for _, x in ipairs(ids_of[a]) do
                for _, y in ipairs(ids_of[b]) do if x == y then return true end end
            end
            return false
        end
        local equips = {}
        for id = 1, COUNT do if is_equip(id) then equips[#equips + 1] = id end end
        local edits = {}
        local function shown(equip, monster)
            local row = p:equip_table()[equip]
            return row ~= nil and row[monster] == true
        end
        local function edit(equip, monster)
            local fits = pick({true, false, nil})
            -- What the screen showed for the pair before the edit: an edit of a card that is no Equip is
            -- kept, not written, so this is the answer that stays (the one the tab shows).
            local was = shown(equip, monster)
            p:set_equip(equip, monster, fits)
            edits[#edits + 1] = {equip = equip, monster = monster, fits = fits, equip_then = is_equip(equip),
                                was = was}
        end
        local base = {}
        for equip = 1, COUNT do
            base[equip] = {}
            for monster = 1, COUNT do base[equip][monster] = p:equip_table()[equip] ~= nil and
                p:equip_table()[equip][monster] == true end
        end
        if chance(33) and #equips > 0 then
            -- A crossing: E, then a card that reads as E (or E reads as), in either order.
            local e = pick(equips)
            -- Only an equip card can be edited on the Equips tab, so only one is the crossing's other edit.
            local partners = {}
            for id = 1, COUNT do if id ~= e and crosses(e, id) and is_equip(id) then partners[#partners + 1] = id end end
            local other = #partners > 0 and pick(partners) or e
            local pair = rand(COUNT)
            if chance(50) then
                edit(e, pair)
                edit(other, pair)
            else
                edit(other, pair)
                edit(e, pair)
            end
            -- A card made no Equip between the two edits: `other`'s type changed, the second edit made, then
            -- given back or not -- so the second edit may be of a card that was no Equip when it was made (the
            -- 731c030d33 case: the change is kept, writes nothing, and a second Save writes the same file).
            -- Given back, it is an Equip again at Save, and its edit is written and checked like any other.
            if chance(50) then
                local was = p:type_of(other)
                p:set(other, "type", Names.types[0])
                edit(other, rand(COUNT))
                if chance(50) then p:set(other, "type", was) end
            end
        else
            edit(pick(#equips > 0 and equips or {1}), rand(COUNT))
            edit(pick(#equips > 0 and equips or {1}), rand(COUNT))
        end
        -- What each edit wanted: the pair as it was set (nil: as the disc), the later edit of a pair last.
        local wanted = {}
        for equip = 1, COUNT do
            wanted[equip] = {}
            for monster = 1, COUNT do wanted[equip][monster] = base[equip][monster] end
        end
        for _, each in ipairs(edits) do
            local fits = each.fits
            if fits == nil then fits = p:disc_equips(each.equip, each.monster) end
            -- An edit of a card that is no Equip at Save is kept, not written: the screen's answer stays. One
            -- that was no Equip when it was made but is one at Save is written, and checked like any other.
            if is_equip(each.equip) then wanted[each.equip][each.monster] = fits == true
            else wanted[each.equip][each.monster] = each.was end
        end
        -- The screen before Save, every pair: it must be the screen after Save, and the reopened project's.
        local before_save = {}
        for equip = 1, COUNT do
            local row = p:equip_table()[equip]
            before_save[equip] = {}
            for monster = 1, COUNT do before_save[equip][monster] = row ~= nil and row[monster] == true end
        end
        local written, written_cards
        local ok, why = p:save(function(folder, name, cards, drops, fusions, entry_equips)
            written, written_cards = entry_equips, cards
            return true
        end)
        if not ok then error("mod " .. number .. ": Save fails: " .. tostring(why), 0) end
        if p:unsaved() then error("mod " .. number .. ": something is unsaved after Save", 0) end
        -- The file Save wrote: the project's items now (read_equips of the projected list).
        local saved = {}
        for i, entry in ipairs(p.equip_items or {}) do saved[i] = entry end
        -- The file's cards too: mod_project.c add_cards, mirrored (saved_cards_of).
        local saved_cards = saved_cards_of(manifest.cards, written_cards)
        local saved_manifest = {id = manifest.id, cards = saved_cards, card_types = manifest.card_types,
                                settings = manifest.settings, equips = saved}
        local function reference_fits(equip, monster) return reference(saved_manifest, equip, monster) == true end
        -- Every edit holds: the pair is the wanted answer, read by the slow reference on the saved file. It is
        -- exempt only where no order of the entries can hold it:
        --  - the edit's card is in a cycle of reads: another edited card reads as it and it as that one, so no
        --    order puts each entry before the other. The documented limit (equip_order).
        -- An edit of a card that is no Equip at Save is not written: its change is kept (checked below), and it
        -- is no part of a cycle -- nothing of it is in the file to read.
        local editing = {}
        for _, each in ipairs(edits) do
            if is_equip(each.equip) then editing[each.equip] = true end
        end
        local function reaches(from, to)
            local seen, stack = {[from] = true}, {from}
            while #stack > 0 do
                local now = table.remove(stack)
                -- ids_of is a list of card ids: its values, not its places.
                for _, id in ipairs(ids_of[now] or {}) do
                    if editing[id] and not seen[id] then
                        seen[id] = true
                        stack[#stack + 1] = id
                    end
                end
            end
            return seen[to] == true
        end
        local in_cycle = {}
        for card in pairs(editing) do
            for other in pairs(editing) do
                -- Not itself: a card reaches itself always, and a card alone is no cycle.
                if other ~= card and reaches(card, other) and reaches(other, card) then in_cycle[card] = true end
            end
        end
        local pairs_checked, in_cycles = 0, 0
        -- Only the last edit of a pair is checked: an earlier one was overwritten by it, so the pair's answer
        -- is the later edit's, and the earlier says nothing of the file (nor of the screen to keep).
        local last = {}
        for i, each in ipairs(edits) do last[each.equip .. "/" .. each.monster] = i end
        for i, each in ipairs(edits) do
            if last[each.equip .. "/" .. each.monster] == i then
                local kept = false
                for _, edit in ipairs(p.equip_screen or {}) do
                    if edit.card == each.equip then kept = true end
                end
                if is_equip(each.equip) then
                    local want = wanted[each.equip][each.monster]
                    pairs_checked = pairs_checked + 1
                    if reference_fits(each.equip, each.monster) ~= want then
                        if in_cycle[each.equip] then
                            in_cycles = in_cycles + 1
                        else
                            error(string.format("mod %d: after Save, the edit %d fits %d (%s) does not hold: it is %s" ..
                                "\n  the mod: %s\n  the edits: %s\n  the saved: %s",
                                number, each.equip, each.monster, tostring(each.fits),
                                tostring(reference_fits(each.equip, each.monster)), show(manifest), show(edits), show(saved)), 0)
                        end
                    end
                elseif not kept then
                    -- No Equip at Save either: nothing is written, and the change must be kept (equip_saved).
                    error(string.format("mod %d: the edit of %d, no Equip at Save, is not kept\n  the edits: %s",
                        number, each.equip, show(edits)), 0)
                end
            end
        end
        local pairs_skipped = in_cycles
        local exempted = pairs_skipped
        count("every edit holds", pairs_checked - pairs_skipped, pairs_skipped)
        -- What the screen shows after Save is what the saved file says: every equip and monster, by the slow
        -- reference (so a mutual crossing's pair is the one the last entry gives, read both ways alike).
        for equip = 1, COUNT do
            for monster = 1, COUNT do
                local at = p:equip_table()[equip]
                local shown = at ~= nil and at[monster] == true
                if reference_fits(equip, monster) ~= shown then
                    error(string.format("mod %d: after Save, %d/%d is shown %s, the file says %s\n  the mod: %s\n" ..
                        "  the edits: %s\n  the saved: %s", number, equip, monster, tostring(shown),
                        tostring(reference_fits(equip, monster)), show(manifest), show(edits), show(saved)), 0)
                end
            end
        end
        -- Every pair no edit can speak for is what it was. A pair is spoken for when
        --  (i) an edited card X (an Equip at Save, X among its equip's ids: Tables_Equip reads a rule for the
        --      equip, its base and its effect) speaks for its monster M: M is one the screen edited of X, or its
        --      base is, or M is a target of X's own entry, the one the editor read (written_equip) and Save
        --      replaces -- its card targets (M or base(M)), its type targets (M's type), its "replace" (all);
        --      an edit of X speaks for no other pair -- not the other way, an edit of a card Q reads as says
        --      nothing of Q's own pairs (no `each.equip == monster` clause: a monster's entry is not read for an
        --      equip, its type is). The file after Save is not read here: it is what the check tests;
        --  (ii) its equip or monster was retyped on the screen during this run: the type it has now is not the
        --      one it had at the start (a mod's own type change is no edit's -- DISC's type may be that one) --
        --      for the equip, or for any card it is read as (an id of ids_of: a card retyped may stop being
        --      read, its entries no longer answering for the equip). A monster's base is read for its type only
        --      through Cards_Type(monster), so a retype of base(monster) is not read.
        -- The monsters an entry can match, as entry_answer reads it.
        local function matched_by(entry)
            local cards, types, any = {}, {}, false
            local replace = type(entry) == "table" and entry.replace
            if type(replace) == "number" then replace = replace ~= 0 end
            if replace == true then any = true end
            for _, key in ipairs({"add", "remove"}) do
                for _, value in ipairs(type(entry) == "table" and entry[key] or {}) do
                    local type_ = type(value) == "string" and type_named(manifest, value)
                    local id = number_of(value)
                    if type_ and id == nil then types[type_] = true elseif id then cards[id] = true end
                end
            end
            local out = {}
            for monster = 1, COUNT do
                if any or cards[monster] or cards[DISC[monster].base] or types[p:type_of(monster)] then
                    out[monster] = true
                end
            end
            return out
        end
        -- What each edited card speaks for: the monsters of its edits, and those its own entry (the one the
        -- editor read, written_equip, as the mod's file has it) can match. None of the other entries -- a
        -- hand-written one, a gated one -- is read: the editor does not change them.
        local spoken = {}
        for _, each in ipairs(edits) do
            local x = each.equip
            if is_equip(x) then
                local set = spoken[x] or {}
                spoken[x] = set
                set[each.monster] = true
                for monster = 1, COUNT do
                    if DISC[monster].base == each.monster then set[monster] = true end
                end
            end
        end
        for x in pairs(spoken) do
            local own = p:written_equip(x)
            local entry = own and p:equip_at(own)
            if entry then
                for monster in pairs(matched_by(entry)) do spoken[x][monster] = true end
            end
        end
        local function reads_as_edited(equip, monster)
            for _, id in ipairs(ids_of[equip] or {equip}) do
                if spoken[id] and spoken[id][monster] then return true end
                if p:type_of(id) ~= start_types[id] then return true end
            end
            return p:type_of(monster) ~= start_types[monster]
        end
        local untouched_checked, untouched_skipped = 0, 0
        for equip = 1, COUNT do
            for monster = 1, COUNT do
                if reads_as_edited(equip, monster) then
                    untouched_skipped = untouched_skipped + 1
                else
                    untouched_checked = untouched_checked + 1
                    if reference_fits(equip, monster) ~= base[equip][monster] then
                        error(string.format("mod %d: after Save, the untouched %d/%d is %s, was %s\n  the mod: %s\n" ..
                            "  the edits: %s\n  the saved: %s", number, equip, monster,
                            tostring(reference_fits(equip, monster)), tostring(base[equip][monster]),
                            show(manifest), show(edits), show(saved)), 0)
                    end
                end
            end
        end
        count("the untouched pairs", untouched_checked, untouched_skipped)
        -- A freshly opened project of the saved file shows the same rows, and has nothing unsaved.
        local fresh = Project.new({count = COUNT, disc = disc_card, equips = function() return DISC_EQUIPS end},
                                  Names, "mods/x", manifest.id or "x", saved_manifest)
        local function rows(project)
            local at, out = project:equip_table(), {}
            for equip = 1, COUNT do
                for monster = 1, COUNT do
                    local row = at[equip]
                    if row ~= nil and row[monster] == true then out[#out + 1] = equip .. "/" .. monster end
                end
            end
            return table.concat(out, " ")
        end
        local screen_checked = 0
        -- The screen never lies: before Save it shows what Save then leaves, and what a reopened project reads.
        -- Every pair is checked -- a card retyped during the run too: its row is shown as the file's answer,
        -- which is what the check reads (the pending change of a card that is no Equip is checked below).
        for equip = 1, COUNT do
            for monster = 1, COUNT do
                local after = p:equip_table()[equip]
                after = after ~= nil and after[monster] == true
                local opened = fresh:equip_table()[equip]
                opened = opened ~= nil and opened[monster] == true
                screen_checked = screen_checked + 1
                if before_save[equip][monster] ~= after or before_save[equip][monster] ~= opened then
                    error(string.format("mod %d: %d/%d is shown %s before Save, %s after, %s reopened\n  the mod: %s\n" ..
                        "  the edits: %s\n  the saved: %s", number, equip, monster,
                        tostring(before_save[equip][monster]), tostring(after), tostring(opened), show(manifest),
                        show(edits), show(saved)), 0)
                end
            end
        end
        count("the screen is the saved file", screen_checked, 0)
        local function equip_rows(project)
            local out = {}
            for _, row in ipairs(project:equip_rows()) do out[#out + 1] = row.equip .. "/" .. row.monster end
            return table.concat(out, " ")
        end
        if equip_rows(p) ~= equip_rows(fresh) or fresh:unsaved() then
            error("mod " .. number .. ": the saved project is not a freshly opened one\n  saved: " .. rows(p) ..
                  "\n  opened: " .. rows(fresh), 0)
        end
        -- A card that is no Equip at Save: nothing of it was written, and its change is still pending -- the
        -- screen keeps it for a type given back (equip_saved) -- and a second Save writes nothing either.
        for _, each in ipairs(edits) do
            if not is_equip(each.equip) then
                local kept = false
                for _, edit in ipairs(p.equip_screen or {}) do if edit.card == each.equip then kept = true end end
                if not kept then
                    error(string.format("mod %d: the edit of %d, no Equip at Save, is not kept\n  the edits: %s",
                        number, each.equip, show(edits)), 0)
                end
            end
        end
        -- A second Save writes the same file.
        if #p:equip_edits() > 0 then error("mod " .. number .. ": a second Save would write the equips again", 0) end
        p:save(function() return true end)
        local again = {}
        for i, entry in ipairs(p.equip_items or {}) do again[i] = entry end
        if show(again) ~= show(saved) then
            error("mod " .. number .. ": a second Save changes the file\n  first: " .. show(saved) ..
                  "\n  second: " .. show(again), 0)
        end
        exempted_edits = exempted_edits + exempted
        if exempted > 0 then exempted_mods = exempted_mods + 1 end
    end

    -- The "cards" list Save writes, against the mirror of mod_project.c (saved_cards_of), on cases the random
    -- mods reach rarely: an old entry of a written card left with nothing but "replace" is dropped, one with a
    -- member of its own stays, at its place. `expected` is the list the C writer would leave.
    local function check_cards(label, cards, changes, expected)
        local manifest = {cards = cards, equips = {}}
        local p = Project.new({count = COUNT, disc = disc_card, equips = function() return DISC_EQUIPS end},
                              Names, "mods/x", "x", manifest)
        for _, change in ipairs(changes) do p:set(change[1], change[2], change[3]) end
        local wrote
        local ok, why = p:save(function(folder, name, saved_cards)
            wrote = saved_cards
            return true
        end)
        assert(ok, label .. ": Save fails: " .. tostring(why))
        local mirrored = saved_cards_of(cards, wrote)
        if show(mirrored) ~= show(expected) then
            error(label .. ": the mirror writes " .. show(mirrored) .. ", the C " .. show(expected), 0)
        end
        return wrote, mirrored
    end
    -- The only entry of 4, its type reverted: no field left, so it is dropped (not written at all).
    local _, reverted = check_cards("a reverted type", {{replace = 4, type = Names.equip_type}},
                                    {{4, "type", DISC[4].type}}, {})
    assert(#reverted == 0, "the only entry of a card, its field reverted: dropped")
    -- Two entries of 4: the first has nothing but "replace" after the strip, the last gets the field: the
    -- first is dropped, the last stays at its place.
    local _, two = check_cards("two entries",
                               {{replace = 5, type = Names.equip_type}, {replace = 4, type = Names.equip_type}},
                               {{4, "type", Names.types[3]}},
                               {{replace = 5, type = Names.equip_type}, {replace = 4, type = Names.types[3]}})
    assert(#two == 2 and two[2].replace == 4 and two[2].type == Names.types[3],
           "the last entry of a card written keeps its place: " .. show(two))
    -- An entry with a member of its own is no drop, even with no field left.
    local _, kept = check_cards("a member of its own", {{replace = 4, notes = "n", type = Names.equip_type}},
                                {{4, "type", DISC[4].type}}, {{replace = 4, notes = "n"}})
    assert(#kept == 1 and kept[1].notes == "n", "an entry with a member of its own stays: " .. show(kept))

    -- The mods, then each one's pairs. `Added` is added_cards.lua's rules, handed by editor_project_test.
    for number = 1, 300 do
        local manifest = random_mod()
        -- The own cards this mod adds, as the game makes them (added_cards.lua): id COUNT + 1, COUNT + 2...
        -- in the entries' order, each a copy of a disc card with its own fields over it.
        ADDED, OWN, OWN_TEXT = 0, {}, {}
        for _, entry in ipairs(manifest.cards or {}) do
            if type(entry) == "table" and entry.copy ~= nil and entry.replace == nil then
                ADDED = ADDED + 1
                local id, base = COUNT + ADDED, number_of(entry.copy)
                local type_, effect = card_field(manifest, base)
                if entry.type ~= nil then
                    local value = math.type(entry.type) == "integer" and entry.type or type_named(manifest, entry.type)
                    if value ~= nil and (value < 24 or value == 24) then type_ = value end
                end
                OWN[id] = {base = base, type = type_, effect = effect,
                           key = type(entry.id) == "string" and entry.id ~= "" and entry.id or "entry-" .. (ADDED - 1)}
                OWN_TEXT[(manifest.id or "x") .. ":" .. OWN[id].key .. ":1"] = id
            end
        end
        -- The added cards' rules for a mod with own cards, and no others.
        local had_added = Project.Added
        Project.Added = ADDED > 0 and Added or had_added
        -- The stand-in disc as the game keeps it: Project:disc copies a card, and it changes its copies only,
        -- so DISC is the disc's own and the reference reads its types as the disc's.
        local p = Project.new({count = COUNT, disc = disc_card, equips = function() return DISC_EQUIPS end},
                              Names, "mods/x", manifest.id or "x", manifest)
        local table_ = p:equip_table()
        -- The editor numbers the mod's own cards from its FIRST_ID (723), not from the disc's count: the id it
        -- knows a card by, nil for one it has locked (its entry is then no card the editor shows).
        local function editor_id(id)
            if id <= COUNT then return id end
            for _, item in ipairs(p:added_cards()) do
                if item.key == OWN[id].key then return item.id end
            end
            return nil
        end
        -- Every pair, the disc's ids and the mod's own. The editor is asked by its own ids, the reference by ours.
        for equip = 1, id_count() do
            for monster = 1, id_count() do
                local want = reference(manifest, equip, monster)
                local e, m = editor_id(equip), editor_id(monster)
                if not e or not m then
                    count("the pairs the editor has", 0, 1)
                else
                    local at = table_[e] and table_[e][m]
                    local shown = at == true
                    local file = p:equip_file_answer(e, m)
                    count("the pairs the editor has", 1, 0)
                    if shown ~= want or file ~= want then
                        error(string.format(
                            "mod %d (%s): %d fits %d -- the screen says %s, the file %s, the game %s" ..
                            "\n  the mod: %s", number, "random", equip, monster, tostring(shown), tostring(file),
                            tostring(want), show(manifest)), 0)
                    end
                end
            end
        end
        save_edits(p, number, manifest, show)
        Project.Added = had_added
    end
    -- --- rituals --------------------------------------------------------------
    -- The Rituals tab against the same reading: a mod.json's "rituals" entries as src/pc/cards/tables.c
    -- read_rituals reads them, and the answer as Tables_RitualRule / Tables_Ritual take it (the LAST read
    -- entry of a card; a null result forbids), and Duel_CheckRitual's redirect for a card that plays by
    -- another's ritual (duel_effect_object_pool.c). An entry's "card", tributes and result are read by the
    -- same text reader as the equips' (number_of, OWN_TEXT): a tribute X or {card = X} names X, read here
    -- as its id, and a wrong text names no card -- which leaves the whole entry out. The disc's Ritual
    -- cards are the disc's monsters 4..7, typed Ritual for this part only (put back at its end), with a
    -- disc ritual table; the mods are the equips part's, with own cards and 1 to 6 ritual entries.
    local RITUAL_TYPE = 22
    local disc_types = {}
    for id = 4, 7 do disc_types[id], DISC[id].type = DISC[id].type, RITUAL_TYPE end
    local DISC_RITUALS = {{4, 1, 2, 3, 5}, {5, 2, 3, 4, 6}, {4, 1, 2, 3, 9}}
    local DISC_RITUAL_AT = {}
    for _, row in ipairs(DISC_RITUALS) do if not DISC_RITUAL_AT[row[1]] then DISC_RITUAL_AT[row[1]] = row end end
    local RITUAL_IDS = {4, 5, 6, 7}
    -- A JSON null reaches Lua as false: its object's metatable keeps which members were nulls.
    local function null_of(table_, key)
        local meta = getmetatable(table_)
        return type(meta) == "table" and type(meta.__null) == "table" and meta.__null[key] == true
    end
    -- The mod's own cards, as the equips part reads them: id COUNT + 1, COUNT + 2... in the file's order,
    -- each a copy of a disc card with its own fields over it (added_cards.lua). Sets ADDED, OWN, OWN_TEXT.
    local function setup_own(manifest)
        ADDED, OWN, OWN_TEXT = 0, {}, {}
        for _, entry in ipairs(manifest.cards or {}) do
            if type(entry) == "table" and entry.copy ~= nil and entry.replace == nil then
                ADDED = ADDED + 1
                local id, base = COUNT + ADDED, number_of(entry.copy)
                local type_, effect = card_field(manifest, base)
                if entry.type ~= nil then
                    local value = math.type(entry.type) == "integer" and entry.type or type_named(manifest, entry.type)
                    if value ~= nil and (value < 24 or value == 24) then type_ = value end
                end
                OWN[id] = {base = base, type = type_, effect = effect,
                           key = type(entry.id) == "string" and entry.id ~= "" and entry.id or "entry-" .. (ADDED - 1)}
                OWN_TEXT[(manifest.id or "x") .. ":" .. OWN[id].key .. ":1"] = id
            end
        end
    end
    -- Whether a card is a ritual played as one (tables.c read_rituals): its type is Ritual, and so is the
    -- disc type of the card it plays as (its "effect", else its base's).
    local function ritual_plays(manifest, card)
        if card == nil then return false end
        local type_, effect = card_field(manifest, card)
        return type_ == RITUAL_TYPE and DISC[effect] ~= nil and DISC[effect].type == RITUAL_TYPE
    end
    -- A card a tribute names: a card value, or an object's "card".
    local function ritual_tribute(value)
        if type(value) == "table" then return value.card ~= nil and number_of(value.card) or nil end
        return number_of(value)
    end
    -- One entry as read_rituals reads it: nil (left out), {removed = true}, or {tributes =, result =}.
    local function read_entry(manifest, entry)
        if type(entry) ~= "table" then return nil end
        local card = number_of(entry.card)
        if not card or not ritual_plays(manifest, card) then return nil end
        if null_of(entry, "result") then return {card = card, removed = true} end
        if type(entry.tributes) ~= "table" then return nil end
        local count_ = #entry.tributes
        if count_ < 1 or count_ > 5 then return nil end
        local tributes = {}
        for i = 1, count_ do
            local id = ritual_tribute(entry.tributes[i])
            if not id then return nil end
            tributes[i] = id
        end
        local result = number_of(entry.result)
        if not result then return nil end
        return {card = card, tributes = tributes, result = result}
    end
    -- The entries the game has of a card, in the file's order (Tables_HasRitual: any of them).
    local function entries_of(manifest, card)
        local out = {}
        for _, entry in ipairs(manifest.rituals or {}) do
            local read = read_entry(manifest, entry)
            if read and read.card == card then out[#out + 1] = read end
        end
        return out
    end
    -- The game's answer for a ritual card (Duel_CheckRitual): a card playing by another's ritual, with no
    -- rule of its own and no disc recipe, is that card's; the LAST entry of the card answers (a take-out
    -- forbids), else the disc's first record. nil: no ritual at all.
    local function ritual_reference(manifest, card)
        if not ritual_plays(manifest, card) then return nil end
        local _, effect = card_field(manifest, card)
        if effect ~= card and #entries_of(manifest, card) == 0 and not DISC_RITUAL_AT[card] then card = effect end
        local entries = entries_of(manifest, card)
        for i = #entries, 1, -1 do
            local entry = entries[i]
            if entry.removed then return {removed = true} end
            return {tributes = entry.tributes, result = entry.result}
        end
        local row = DISC_RITUAL_AT[card]
        if row then return {tributes = {row[2], row[3], row[4]}, result = row[5]} end
        return nil
    end
    -- 1: a copy plays as 6 (its base's effect), and 6 as 5: the game takes the effect's card once, so the copy
    -- makes nothing, and never what 5 makes. 2: 6 plays as 7, a Ritual only the mod has a recipe for: 6 makes it.
    local FIXED = {
        {id = "m", name = "M", cards = {{replace = 4, effect = 6}, {replace = 6, effect = 5}, {copy = 4, id = "once"}},
         rituals = {}},
        {id = "m", name = "M", cards = {{replace = 6, effect = 7}, {copy = 7, id = "own"}},
         rituals = {{card = 7, tributes = {1, 2}, result = 9}}},
    }
    -- 6 plays as 5, and has an entry of its own under a setting: it shows what the mod makes of 5 and keeps its gate,
    -- also while a change of 5 is not whole yet.
    do
        local p = Project.new({count = COUNT, disc = disc_card, equips = function() return DISC_EQUIPS end,
                               rituals = function() return DISC_RITUALS end}, Names, "mods/x", "m",
                              {id = "m", name = "M", settings = {{key = "gate", type = "toggle"}},
                               cards = {{replace = 6, effect = 5}},
                               rituals = {{card = 5, tributes = {1, 2}, result = 9},
                                          {card = 6, tributes = {3, 3}, result = 8, setting = "gate", value = 1}}})
        for _, step in ipairs({"as opened", "with a change of 5 not whole"}) do
            local row = p:ritual_of(6)
            assert(row and row.result == 9 and #row.tributes == 2 and row.gated == "gate",
                   "6 " .. step .. ": " .. show(row))
            p:set_ritual(5, {3}, nil, nil)
        end
        assert(p:ritual_of(5).result == nil, "the change of 5 is not whole: " .. show(p:ritual_of(5)))
    end
    for number = 1, 300 do
        local manifest = random_mod()
        -- About half of the mods add 1 or 2 cards of their own more: a copy of a Ritual card (half the
        -- time) or of any disc card, now and then with a "type" of its own.
        if chance(50) then
            manifest.id = manifest.id or "m"
            for n = 1, rand(2) do
                local entry = {copy = chance(50) and pick(RITUAL_IDS) or rand(COUNT), id = "ownr" .. n}
                if chance(30) then entry.type = pick({RITUAL_TYPE, 0, "Ritual", "Dragon"}) end
                manifest.cards[#manifest.cards + 1] = entry
            end
        end
        -- The first two are made by hand: cases a run of 300 random ones may miss.
        local fixed = FIXED[number]
        if fixed then manifest = fixed end
        -- The own cards as the equips part makes them (setup_own), and their texts: the right one,
        -- "<mod>:<key>:1", and wrong ones, which name no card ("other:<key>:1", "<mod>:nokey:1",
        -- "<mod>:<key>").
        setup_own(manifest)
        -- The added cards' rules for a mod with own cards, as the equips part sets them.
        local had_added = Project.Added
        Project.Added = ADDED > 0 and Added or had_added
        local own_right, own_wrong = {}, {}
        for id = COUNT + 1, COUNT + ADDED do
            local key, mod = OWN[id].key, manifest.id or "x"
            own_right[#own_right + 1] = mod .. ":" .. key .. ":1"
            own_wrong[#own_wrong + 1] = "other:" .. key .. ":1"
            own_wrong[#own_wrong + 1] = mod .. ":nokey:1"
            own_wrong[#own_wrong + 1] = mod .. ":" .. key
        end
        -- A value an entry may name: one in four an own card's text, seldom a wrong one, else a disc card's.
        local function card_value()
            local roll = rand(20)
            if #own_right > 0 and roll <= 5 then return pick(own_right) end
            if #own_wrong > 0 and roll <= 6 then return pick(own_wrong) end
            if roll <= 14 then return rand(COUNT) end
            return DISC[rand(COUNT)].name
        end
        local by_hand = fixed and fixed.rituals
        manifest.rituals = {}
        for _ = 1, rand(6) do
            local entry = {card = card_value()}
            if chance(10) then
                entry.result = false
                setmetatable(entry, {__null = {result = true}})
            else
                entry.tributes = {}
                for _ = 1, rand(5) do
                    entry.tributes[#entry.tributes + 1] = chance(50) and card_value() or {card = card_value()}
                end
                entry.result = chance(85) and card_value() or nil
            end
            manifest.rituals[#manifest.rituals + 1] = entry
        end
        if by_hand then manifest.rituals = by_hand end
        -- Entries that name an own card (a right text), and entries a wrong text leaves out.
        local named_own, wrong_out = 0, 0
        do
            local right, wrong = {}, {}
            for _, text in ipairs(own_right) do right[text] = true end
            for _, text in ipairs(own_wrong) do wrong[text] = true end
            for _, entry in ipairs(manifest.rituals) do
                local own_named, wrong_named = false, false
                local function look(value)
                    if type(value) == "table" then value = value.card end
                    if right[value] then own_named = true elseif wrong[value] then wrong_named = true end
                end
                look(entry.card)
                for _, tribute in ipairs(type(entry.tributes) == "table" and entry.tributes or {}) do look(tribute) end
                if entry.result ~= nil and not null_of(entry, "result") then look(entry.result) end
                if own_named then named_own = named_own + 1 end
                if wrong_named and read_entry(manifest, entry) == nil then wrong_out = wrong_out + 1 end
            end
        end
        count("entries that name an own card", named_own, 0)
        count("entries left out for a wrong text", wrong_out, 0)
        local p = Project.new({count = COUNT, disc = disc_card, equips = function() return DISC_EQUIPS end,
                               rituals = function() return DISC_RITUALS end},
                              Names, "mods/x", manifest.id or "x", manifest)
        -- The editor's own id of a reference id (723 on, added_cards.lua), and back, for a project.
        local function id_maps(project)
            local to_editor, to_reference = {}, {}
            for id = 1, id_count() do
                if id <= COUNT then
                    to_editor[id], to_reference[id] = id, id
                elseif OWN[id] then
                    for _, item in ipairs(project:added_cards()) do
                        if item.key == OWN[id].key then to_editor[id], to_reference[item.id] = item.id, id end
                    end
                end
            end
            return to_editor, to_reference
        end
        local function back_of(map)
            return function(value)
                if type(value) == "table" then value = value.card end
                if math.type(value) ~= "integer" then return nil end
                return map[value] or value
            end
        end
        local editor_id, editor_of = id_maps(p)
        local reference_id = back_of(editor_of)
        -- Whether a row is the game's answer, the row's values as reference ids.
        local function agrees(row, want, to_reference)
            if want == nil then
                return row == nil or (not row.removed and row.result == nil and #(row.tributes or {}) == 0)
            end
            if row == nil then return false end
            if want.removed then return row.removed == true end
            if row.removed or row.result == nil then return false end
            if to_reference(row.result) ~= want.result or #(row.tributes or {}) ~= #want.tributes then return false end
            for i = 1, #want.tributes do
                if to_reference(row.tributes[i]) ~= want.tributes[i] then return false end
            end
            return true
        end
        local checked, skipped = 0, 0
        for card = 1, id_count() do
            local want = ritual_reference(manifest, card)
            local e = editor_id[card]
            local row = e and p:ritual_of(e) or nil
            -- A row locked since its card plays as another's ritual shows that one's answer, and is compared. One
            -- locked for an entry the editor cannot read is no answer it can show (nothing is written of it).
            if not e or (row and row.locked and row.locked ~= "effect") then
                skipped = skipped + 1
            else
                checked = checked + 1
                if not agrees(row, want, reference_id) then
                    error(string.format("mod %d: ritual %d -- the screen says %s, the game %s\n  the mod: %s",
                        number, card, show(row), show(want), show(manifest)), 0)
                end
            end
        end
        count("the rituals the editor has", checked, skipped)

        -- 1 to 3 edits of the screen, on the rows it shows unlocked (disc or own): a recipe, own cards
        -- among its tributes and result, As on the disc, or a take-out.
        local editable, names = {}, {}
        for card = 1, id_count() do
            if editor_id[card] then
                names[#names + 1] = editor_id[card]
                local row = p:ritual_of(editor_id[card])
                if row and not row.locked then editable[#editable + 1] = {card = editor_id[card], reference = card} end
            end
        end
        local edits, own_edits = {}, 0
        for _ = 1, (#editable > 0 and #names > 0) and rand(3) or 0 do
            local spot = pick(editable)
            local e, kind = spot.card, rand(10)
            local made
            if kind <= 5 then
                local tributes = {}
                for _ = 1, rand(3) do tributes[#tributes + 1] = pick(names) end
                local result, from = pick(names), pick({nil, nil, "hand", "both"})
                made = p:set_ritual(e, tributes, from, result) ~= false
                if made then edits[#edits + 1] = {card = e, reference = spot.reference, tributes = tributes,
                                                 from = from, result = result} end
            elseif kind <= 7 then
                made = p:set_ritual(e, nil, nil, "disc") ~= false
                if made then edits[#edits + 1] = {card = e, reference = spot.reference, disc = true} end
            else
                made = p:set_ritual(e, nil, nil, nil) ~= false
                if made then edits[#edits + 1] = {card = e, reference = spot.reference, removed = true} end
            end
            if made and is_own(spot.reference) then own_edits = own_edits + 1 end
        end
        -- Before Save: the screen says what the edits say (the last edit of a card is the one shown): a
        -- recipe, the disc's recipe (a card of the disc's table), or a take-out.
        local last_edit = {}
        for i, each in ipairs(edits) do last_edit[each.card] = i end
        local edit_checked, edit_skipped = 0, 0
        for i, each in ipairs(edits) do
            if last_edit[each.card] == i then
                local want
                if each.disc then
                    local disc = DISC_RITUAL_AT[each.reference]
                    want = disc and {tributes = {disc[2], disc[3], disc[4]}, result = disc[5]} or nil
                elseif each.removed then
                    want = DISC_RITUAL_AT[each.reference] and {removed = true} or nil
                else
                    local tributes = {}
                    for j, tribute in ipairs(each.tributes) do tributes[j] = reference_id(tribute) end
                    want = {tributes = tributes, result = reference_id(each.result)}
                end
                if want == nil then
                    edit_skipped = edit_skipped + 1
                else
                    edit_checked = edit_checked + 1
                    local row = p:ritual_of(each.card)
                    if not agrees(row, want, reference_id) then
                        error(string.format("mod %d: before Save, the edit of %d shows %s, not %s\n  the mod: %s",
                            number, each.card, show(row), show(want), show(manifest)), 0)
                    end
                end
            end
        end
        count("the edits before Save", edit_checked, edit_skipped)

        -- Save, through the stand-in writer: the rituals it writes, and `own`, an own id's text.
        local written_cards, written_rituals, written_own
        local ok, why = p:save(function(folder, name, cards, drops, fusions, entry_equips, rituals, duelists, about,
                                        passwords, members, added, own)
            written_cards, written_rituals, written_own = cards, rituals, own
            return true
        end)
        if not ok then error("mod " .. number .. ": Save fails: " .. tostring(why), 0) end
        -- The saved file as the C writer leaves it: the file's entries less the own ones the rules replaced
        -- (own_at), then the rules' entries, an own id named by its text (`own`).
        local function named(value)
            if math.type(value) == "integer" and written_own and written_own[value] then return written_own[value] end
            return value
        end
        local replaced = {}
        for _, rule in ipairs(written_rituals or {}) do
            if rule.own_at and rule.own_at > 0 then replaced[rule.own_at] = true end
        end
        local saved_rituals = {}
        for i, entry in ipairs(manifest.rituals or {}) do
            if not replaced[i] then saved_rituals[#saved_rituals + 1] = entry end
        end
        for _, rule in ipairs(written_rituals or {}) do
            if rule.removed or rule.result ~= nil then
                local entry = {card = named(rule.card)}
                if rule.removed then
                    entry.result = false
                    setmetatable(entry, {__null = {result = true}})
                else
                    entry.result = named(rule.result)
                    if rule.tributes then
                        entry.tributes = {}
                        for i, tribute in ipairs(rule.tributes) do
                            if type(tribute) == "table" then
                                local copy = {}
                                for key, value in pairs(tribute) do
                                    copy[key] = key == "card" and named(value) or value
                                end
                                entry.tributes[i] = copy
                            else
                                entry.tributes[i] = named(tribute)
                            end
                        end
                    end
                    local from = rule.tributes_from or rule.from
                    if from ~= nil and from ~= "field" then entry.tributes_from = from end
                end
                saved_rituals[#saved_rituals + 1] = entry
            end
        end
        local saved_manifest = {}
        for key, value in pairs(manifest) do saved_manifest[key] = value end
        saved_manifest.cards = saved_cards_of(manifest.cards, written_cards)
        saved_manifest.rituals = saved_rituals
        -- Opened again: the same id and name.
        local fresh = Project.new({count = COUNT, disc = disc_card, equips = function() return DISC_EQUIPS end,
                                   rituals = function() return DISC_RITUALS end},
                                  Names, "mods/x", manifest.id or "x", saved_manifest)
        local fresh_id, fresh_of = id_maps(fresh)
        if fresh:unsaved() then
            error("mod " .. number .. ": the saved ritual mod, opened again, is unsaved", 0)
        end
        -- After Save: the screen, the reference over the saved file and the reopened project agree.
        local after_checked, after_skipped, own_compared = 0, 0, 0
        for card = 1, id_count() do
            local want = ritual_reference(saved_manifest, card)
            local e = editor_id[card]
            local row = e and p:ritual_of(e) or nil
            local fe = fresh_id[card]
            local frow = fe and fresh:ritual_of(fe) or nil
            if not e or (row and row.locked) then
                after_skipped = after_skipped + 1
            else
                after_checked = after_checked + 1
                if is_own(card) then own_compared = own_compared + 1 end
                if not agrees(row, want, reference_id) or not agrees(frow, want, back_of(fresh_of)) then
                    error(string.format(
                        "mod %d: after Save, ritual %d -- the screen says %s, the reopened %s, the game %s\n" ..
                        "  the mod: %s\n  the saved: %s", number, card, show(row), show(frow), show(want),
                        show(manifest), show(saved_rituals)), 0)
                end
            end
        end
        count("the rituals after Save", after_checked, after_skipped)
        count("own rituals compared", own_compared, 0)
        count("edits on own rituals", own_edits, 0)
        Project.Added = had_added
    end
    -- Each of these must have happened, or the random mods stopped reaching it.
    for _, name in ipairs({"own rituals compared", "entries that name an own card",
                           "entries left out for a wrong text", "edits on own rituals"}) do
        assert(counts[name] and counts[name].checked > 0, "no case of: " .. name)
    end
    for id = 4, 7 do DISC[id].type = disc_types[id] end
    print("editor random: 300 ritual mods: the screen, the reference and the reopened file agree")
    print("editor random: 300 mods, every pair: the screen, the file and the game agree")
    print("editor random: edits exempted", exempted_edits, "in", exempted_mods, "mods")
    -- Every check, the pairs it checked and those it left out, over the 300 mods.
    local names = {}
    for name in pairs(counts) do names[#names + 1] = name end
    table.sort(names)
    for _, name in ipairs(names) do
        print(string.format("editor random: %s: %d checked, %d skipped", name, counts[name].checked,
                            counts[name].skipped))
    end
end
