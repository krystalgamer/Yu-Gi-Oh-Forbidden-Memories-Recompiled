-- Random mods, the Rituals tab against a plain reading of the game's tables: a mod.json's "rituals" entries as
-- src/pc/cards/tables.c read_rituals reads them, and the answer as Tables_RitualRule / Tables_Ritual take it
-- (the LAST read entry of the card; a null result removes the ritual). The disc is a stand-in of 30 cards, some
-- Ritual cards with a disc ritual; the mod's "cards" list changes types and effects, and its "rituals" entries
-- mix every form: cards by number, numeric string and name; gated entries (a setting on and off); null results;
-- 1 to 5 tributes; tributes_from field/hand/both; requirement objects; and entries naming a card from another
-- mod (a string or a number past the disc's), which the editor cannot resolve and which LOCK the card.
-- Then random edits of the screen on unlocked cards (a recipe, a take-out, As on the disc), and:
--   every edit holds:   after Save, the reference on the saved file answers what the edit set;
--   the screen is the saved file:  every ritual's answer before Save = after Save = the reopened project's,
--                       each = the reference's (a gated answer is the editor's best guess, not the game's),
--                       unless the mod's last entry of the card is a gated one or a dropped one (see below);
--   the untouched rituals:  a ritual no edit speaks for answers as it did before Save;
--   the file's entries:  every saved entry that is not the editor's own is byte-identical to the file's entry
--                       (same place among the kept ones), and a locked card's entries are all unchanged.
--   the rows of cards the game does not read:  a card that is not a ritual played as one (the mod types it
--                       Ritual, but its effect's disc type is not a Ritual's: read_rituals' "continue") has no
--                       row to edit: the editor's row for it is locked, with a note, or there is none.
-- The skip predicates (documented, and counted; each check prints its reasons):
--   every edit holds:
--     - an edit of a card whose saved entries are not all readable (a dropped one -- a false result, no
--       result -- or one naming a card the editor cannot): the game may read any of them, so the file's
--       last answer need not be the edit's.
--   the file's entries:
--     - an entry that was the editor's own entry before Save (its keys are the editor's): Save may replace
--       or take it away (own_at), so it is no byte-for-byte case -- the rules written are checked instead.
--   the screen is the saved file:
--     - the card's last entry in the file is gated (a declared setting with a number value): the editor
--       cannot know whether the setting is on, so it shows the ungated answer with a note, and the game
--       may answer otherwise. An earlier gated entry is no reason: a later readable one decides.
--   the untouched rituals:
--     - an edit touched the card: the screen's answer is the edit's, not the file's.
-- Run from the end of editor_project_test.lua: dofile(...)(Project, Names).
return function(Project, Names)
    -- A seeded generator of its own (a Lehmer one: every product is exact in a double).
    local seed = 91357
    local function rand(n)
        seed = (seed * 48271) % 2147483647
        return seed % n + 1
    end
    local function chance(percent) return rand(100) <= percent end
    local function pick(list) return list[rand(#list)] end

    -- The stand-in disc: 30 cards named "Card N". 3, 4, 5, 10, 11, 12 and 20 are Ritual cards (type 22),
    -- each its own effect; the rest monsters.
    local RITUALS = {[3] = true, [4] = true, [5] = true, [10] = true, [11] = true, [12] = true, [20] = true}
    local DISC = {}
    for id = 1, 30 do
        DISC[id] = {name = "Card " .. id, type = RITUALS[id] and 22 or 3, effect = id,
                    attack = id * 100, defense = id * 50, level = 4, attribute = 1, star1 = 1, star2 = 2}
    end
    local COUNT = #DISC
    -- The disc's ritual table (yfm.cards.rituals: records {ritual, t1, t2, t3, result}), in the disc's order.
    -- The game's lookup is the first record of a ritual (Duel_CheckRitual walks it from the start).
    local DISC_RITUALS = {{4, 1, 2, 3, 5}, {10, 1, 2, 3, 4}, {11, 1, 2, 3, 6}, {12, 2, 3, 4, 7}, {4, 1, 2, 3, 9}}
    local DISC_AT = {}
    for _, row in ipairs(DISC_RITUALS) do if not DISC_AT[row[1]] then DISC_AT[row[1]] = row end end
    -- Tables_HasRitual (tables.c ~994): any record of the card, in the disc's table.
    local function has_disc_ritual(card) return DISC_AT[card] ~= nil end

    local function disc_card(id)
        local out = {}
        for key, value in pairs(DISC[id] or {}) do out[key] = value end
        return out
    end
    local function disc_rituals(limit)
        local out = {}
        for i = 1, math.min(#DISC_RITUALS, limit or #DISC_RITUALS) do out[i] = DISC_RITUALS[i] end
        return out
    end
    local function new_project(manifest)
        return Project.new({count = COUNT, disc = disc_card, rituals = disc_rituals}, Names, "mods/x", "x", manifest)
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

    -- Cards_Named (cards.c) over the disc: a number, a text of digits, or a name by its letters.
    local function number_of(value)
        if type(value) == "number" then
            return math.type(value) == "integer" and value >= 1 and value <= COUNT and value or nil
        end
        if type(value) ~= "string" then return nil end
        if value:match("^%d+$") then
            local id = tonumber(value)
            return id >= 1 and id <= COUNT and id or nil
        end
        local want = value:lower():gsub("[%p%s]", "")
        for id = COUNT, 1, -1 do
            if DISC[id].name:lower():gsub("[%p%s]", "") == want then return id end
        end
        return nil
    end

    -- A mod's card as cards.c makes it: its type and its effect (Cards_EffectId: the mod's "effect" of its
    -- last entry stating one, else the disc's).
    local function card_field(manifest, id)
        local type_, effect = DISC[id].type, DISC[id].effect
        for _, entry in ipairs(manifest.cards or {}) do
            if number_of(entry.replace) == id then
                if entry.type ~= nil then
                    -- cards.c type_choice: "choice(value, type_names, CARD_TYPE_LIMIT); ... if (type < 0 &&
                    -- (text = Json_String(value, NULL))) type = Cards_TypeNamed(text);" -- a type's number or
                    -- its name; a text no type has is no type (the change is not applied: "if ((value =
                    -- type_choice(...)) >= 0)").
                    local value
                    if math.type(entry.type) == "integer" then
                        value = entry.type
                    else
                        local want = tostring(entry.type):lower()
                        for id, name in pairs(Names.types) do
                            if tostring(name):lower() == want then value = id end
                        end
                    end
                    if value ~= nil then type_ = value end
                end
                if entry.effect ~= nil then effect = number_of(entry.effect) or effect end
            end
        end
        return type_, effect
    end
    -- A card is a ritual played as one: its type is Ritual, and the disc type of the card it plays as is too.
    local function plays(manifest, card)
        local type_, effect = card_field(manifest, card)
        return type_ == 22 and DISC[effect] ~= nil and DISC[effect].type == 22
    end

    -- A JSON null reaches Lua as false: its object's metatable keeps which members were nulls.
    local function null_of(table_, key)
        local meta = getmetatable(table_)
        return type(meta) == "table" and type(meta.__null) == "table" and meta.__null[key] == true
    end
    -- Names as the game compares them (cards.c Names_SameLetters): letters and digits, no case.
    local function words(text) return tostring(text):lower():gsub("[%p%s]", "") end
    -- Json_Number (json.c): a number, a decimal or hex string, a boolean (1 or 0), else nil.
    local function json_number(value)
        if type(value) == "number" then return math.type(value) == "integer" and value or nil end
        if type(value) == "string" then
            local decimal, hex = value:match("^%s*([+-]?%d+)%s*$"), value:match("^%s*([+-]?0[xX]%x+)%s*$")
            return decimal and math.tointeger(tonumber(decimal)) or (hex and math.tointeger(tonumber(hex)))
        end
        if type(value) == "boolean" then return value and 1 or 0 end
        return nil
    end

    -- --- the plain reference: the C, read slowly ------------------------------------------------------
    -- tables.c read_rituals (~918-985), entry by entry:
    --   "if (!Mods_EntryUsed(mod, entry, where)) continue;" -- a declared setting with a value is off
    --       unless the setting is on (mods.c; `on` is the set of settings that are on: the editor cannot
    --       know it, so it is checked with none on).
    --   "ritual = card(mod, where, Json_Member(entry, "card")); if (!ritual) continue;" -- Cards_Named.
    --   "if (Cards_Type(ritual) != CARD_TYPE_RITUAL || Cards_RetailType(Cards_EffectId(ritual)) !=
    --       CARD_TYPE_RITUAL) { ... continue; }" -- a ritual played as one (cards.c Cards_Type carries the
    --       mod's type; Cards_EffectId is the mod's "effect", or the base; Cards_RetailType is the disc's).
    --   a tribute, or a result, the game cannot name: "continue" (card() of each tribute, and of the result).
    --   "result == JSON_NULL": the ritual is removed (the tributes are not read with it).
    -- Tables_RitualRule (~1037): "for (i = ritual_count - 1; i >= 0; i--) { if (rituals[i].recipe[0] != ritual)
    --   continue; if (rituals[i].removed || !rituals[i].extended) return 0; ... }" -- the LAST entry of the
    --   card answers: a later one that says nothing leaves an earlier one's answer standing.
    -- Duel_CheckRitual (duel_effect_object_pool.c ~466): "if (ritualId != Cards_EffectId(ritualId) &&
    --   !Tables_HasRitual(ritualId) && !disc_recipe(ritualId)) ritualId = Cards_EffectId(ritualId);
    --   if (Tables_RitualRule(ritualId, &rule)) return extended_match(&rule, out);" -- a card with no recipe
    --   of its own uses the effect's rule; with no rule of either, the disc's recipe (first record).
    -- The mod's monster type names (a mod.json's "card_types": {"types": [{"id":, "name":}]}) of the
    -- monster type ids, as cards.c reads them.
    local function mod_types(manifest)
        local out = {}
        for _, each in ipairs((manifest.card_types or {}).types or {}) do
            local id = each.id
            if math.type(id) == "integer" and (id < 20 or (id >= 24 and id <= 255)) then out[words(each.name)] = true end
        end
        return out
    end
    -- The disc's type names by id (names.lua): 0..19 are monsters, 20 Magic, 21 Trap, 22 Ritual, 23 Equip.
    local TYPE_NAMES = {"Dragon", "Spellcaster", "Zombie", "Warrior", "Beast-Warrior", "Beast", "Winged Beast",
        "Fiend", "Fairy", "Insect", "Dinosaur", "Reptile", "Fish", "Sea Serpent", "Machine", "Thunder", "Aqua",
        "Pyro", "Rock", "Plant", "Magic", "Trap", "Ritual", "Equip"}
    -- Cards_TypeNamed: a type by its name, the disc's first (0..19, then 20..23), then the mod's.
    local function type_named(manifest, text)
        if type(text) ~= "string" then return nil end
        local want = words(text)
        for i = 0, 19 do if words(TYPE_NAMES[i + 1]) == want then return i end end
        for i = 20, 23 do if words(TYPE_NAMES[i + 1]) == want then return i end end
        if mod_types(manifest)[want] then return 24 end -- a monster type id: only "is it a monster" is asked
        return nil
    end
    local FUSION_GROUPS = {"AngelWinged", "Bugrothian", "Egg", "Elf", "FeatherFromBear", "FeatherFromHarpie",
        "FeatherFromMachine", "Female", "Jar", "Koumorian", "MercuryMagicUser", "MercurySpellcaster", "Mirror",
        "MusKingian", "MystElfian", "Rainbow", "Sheepian", "Thronian", "Turtle", "UsableBeast"}
    local function group_named(text)
        if type(text) ~= "string" then return false end
        for _, name in ipairs(FUSION_GROUPS) do if words(name) == words(text) then return true end end
        return false
    end
    -- tables.c ritual_requirement: 1 and the tribute read ({card =} or {requirement =}), or 0.
    -- A second return says it could not be read (a card the editor cannot name).
    local function requirement(manifest, value)
        local out = {}
        if type(value) ~= "table" then
            local card = number_of(value)
            if not card then return nil, true end
            return {card = card}
        end
        if value.card ~= nil then
            local card = number_of(value.card)
            if not card then return nil, true end
            out.card = card
        end
        if value.type ~= nil then
            local type = type_named(manifest, value.type)
            -- Cards_IsMonsterType: 0..19, or 24..255 with a declared name (20..23 are Magic, Trap,
            -- Ritual and Equip).
            if not type or (type >= 20 and type <= 23) then return nil end
            out.type = value.type
        end
        if value.fusion_group ~= nil then
            if not group_named(value.fusion_group) then return nil end
            out.fusion_group = value.fusion_group
        end
        -- A JSON null reaches Lua as false, its metatable keeping the name: the game reads no
        -- number there (Json_Number of a null is its fallback, -1), so the entry is dropped.
        for _, key in ipairs({"min_attack", "min_defense", "max_attack", "max_defense"}) do
            if value[key] ~= nil then
                local n = not null_of(value, key) and json_number(value[key]) or nil
                if not n or n < 0 or n > 9999 then return nil end
                out[key] = n
            end
        end
        if out.max_attack and out.min_attack and out.min_attack > out.max_attack then return nil end
        if out.max_defense and out.min_defense and out.min_defense > out.max_defense then return nil end
        for _, key in ipairs({"min_level", "max_level"}) do
            if value[key] ~= nil then
                local n = not null_of(value, key) and json_number(value[key]) or nil
                if not n or n < 0 or n > 12 then return nil end
                out[key] = n
            end
        end
        if out.min_level and out.max_level and out.min_level > out.max_level then return nil end
        if value.defense_gt_attack ~= nil then
            if type(value.defense_gt_attack) ~= "boolean" or null_of(value, "defense_gt_attack") then return nil end
            out.defense_gt_attack = value.defense_gt_attack
        end
        local known = {card = true, type = true, fusion_group = true, min_attack = true, min_defense = true,
                       max_attack = true, max_defense = true, min_level = true, max_level = true,
                       defense_gt_attack = true}
        local keys = 0
        for key in pairs(value) do if known[key] then keys = keys + 1 end end
        if keys == 0 then return nil end
        return out
    end

    -- The entries the game reads for a card, as read_rituals makes them, in the file's order:
    -- each {removed = true} or {tributes =, from =, result =}.
    local function read_entries(manifest, card, on)
        local declared = {}
        for _, setting in ipairs(manifest.settings or {}) do declared[setting.key] = true end
        local out = {}
        for _, entry in ipairs(manifest.rituals or {}) do
            if type(entry) == "table" then
                -- Mods_EntryUsed (mods.c entry_used): "only ? current != (int)Json_Number(only, 0) : !current"
                -- -- a declared setting leaves the entry out when the setting is not what it wants:
                -- its "value" (0 too) or, with none, on (the setting is 0 or 1). Another "value" (a
                -- true, a text) or a setting the mod does not declare is warned of and used.
                local used = true
                if entry.setting ~= nil and declared[entry.setting] then
                    local current = (on or {})[entry.setting] and 1 or 0
                    if entry.value ~= nil and math.type(entry.value) ~= "integer" then used = true
                    elseif entry.value ~= nil then used = current == entry.value
                    else used = current == 1 end
                end
                if used and number_of(entry.card) == card and plays(manifest, card) then
                    local result = entry.result
                    local removed = result == false and null_of(entry, "result")
                    if removed then
                        out[#out + 1] = {removed = true, raw = entry}
                    else
                        -- Json_Count of "tributes" (a non-array is 0): one to five.
                        local tributes = type(entry.tributes) == "table" and entry.tributes or nil
                        local count = tributes and #tributes or 0
                        local from = entry.tributes_from
                        local from_ok = from == nil or from == "field" or from == "hand" or from == "both"
                        local ok = count >= 1 and count <= 5 and from_ok
                        local read, unreadable = {}, false
                        for i = 1, count do
                            local tribute, cannot = requirement(manifest, tributes[i])
                            if cannot then unreadable = true end
                            if not tribute then ok = false end
                            read[i] = tribute
                        end
                        local summoned = ok and number_of(result)
                        if ok and summoned and not unreadable then
                            out[#out + 1] = {tributes = read, from = from, result = summoned, raw = entry}
                        end
                    end
                end
            end
        end
        return out
    end

    -- Whether the game's table has a rule of the card (Tables_HasRitual: any read entry, a take-out too),
    -- or the disc's recipe has (disc_recipe).
    local function has_ritual(manifest, card, on)
        if has_disc_ritual(card) then return true end
        return #read_entries(manifest, card, on) > 0
    end

    -- The game's answer to a ritual played (Duel_CheckRitual): the last entry's answer (Tables_RitualRule),
    -- else the disc's recipe, else none.
    -- The game's answer, and the card it is read for: Duel_CheckRitual answers a card played with
    -- another's effect by that card's rule, and the editor shows it on that card's row (card 3 playing by
    -- 4's effect shows 4's recipe, 4's row).
    local function reference(manifest, card, on)
        -- Duel_CheckRitual is called for a ritual card played: a card that is no ritual played as one
        -- has no ritual at all (read_rituals drops every entry of it).
        if not plays(manifest, card) then return nil, card end
        local _, effect = card_field(manifest, card)
        -- "if (ritualId != Cards_EffectId(ritualId) && !Tables_HasRitual(ritualId) && !disc_recipe(ritualId))
        --      ritualId = Cards_EffectId(ritualId);" (duel_effect_object_pool.c ~468)
        if effect ~= card and not has_ritual(manifest, card, on) then card = effect end
        local entries = read_entries(manifest, card, on)
        for i = #entries, 1, -1 do
            local entry = entries[i]
            if entry.removed then return {removed = true}, card end
            return {tributes = entry.tributes, from = entry.from, result = entry.result}, card
        end
        local row = DISC_AT[card]
        if row then return {tributes = {row[2], row[3], row[4]}, result = row[5]}, card end
        return nil, card
    end

    -- One random mod: a "cards" list of type and effect changes, and 1 to 12 "rituals" entries.
    local RITUAL_CARDS = {3, 4, 5, 10, 11, 12, 20}
    local function random_mod()
        local manifest = {id = "m", name = "M", settings = {{key = "gate", type = "toggle"}}}
        if chance(30) then manifest.card_types = {types = {{id = 24, name = "Yokai"}}} end
        manifest.cards = {}
        for _ = 1, rand(4) do
            local entry = {replace = pick(RITUAL_CARDS)}
            if chance(60) then entry.type = pick({22, 3, "Ritual", "Dragon"}) end
            if chance(70) then entry.effect = pick({3, 4, 5, 10, 11, 12, 20, "Card 4", "Card 20"}) end
            manifest.cards[#manifest.cards + 1] = entry
        end
        -- Cards the disc has a ritual for (4, 10, 11, 12) and ones it has not (3, 5, 20): the redirect to the
        -- effect card is the game's only when neither the card nor the disc has a rule.
        local function card_value() return pick({3, 4, 5, 10, 11, 12, 20, "4", "10", "Card 4", "Card 11", "Card 20"}) end
        local function result_value() return pick({2, 3, 5, 6, 7, "3", "Card 5"}) end
        -- A tribute the game reads, and some it does not (a card it cannot name, a bad requirement):
        -- read_rituals drops the entry for those.
        local function tribute_value()
            local roll = rand(18)
            if roll == 1 then return "other_mod:card:1" end
            if roll == 2 then return 99 end
            if roll == 3 then return {type = "Dragon"} end
            if roll == 4 then return {card = pick({1, 2, "other_mod:card:1"})} end
            if roll == 5 then return {min_attack = 500, max_attack = 2500} end
            if roll == 6 then return {type = "Ritual"} end
            if roll == 7 then return {min_attack = 2000, max_attack = 1000} end
            if roll == 8 then return {min_level = 13} end
            if roll == 9 then return {defense_gt_attack = 1} end
            if roll == 10 then return {max_attack = "0x10", min_level = "4"} end
            if roll == 11 then return {fusion_group = pick({"Egg", "Nope"})} end
            if roll == 12 then return {} end
            if roll == 13 then return {type = "Yokai"} end
            if roll == 14 then return setmetatable({min_attack = false}, {__null = {min_attack = true}}) end
            if roll == 15 then return setmetatable({defense_gt_attack = false}, {__null = {defense_gt_attack = true}}) end
            return pick({1, 2, 3})
        end
        manifest.rituals = {}
        for _ = 1, rand(12) do
            local entry = {card = card_value()}
            local roll = rand(12)
            if roll == 1 then
                entry.result = setmetatable({}, {__null = {result = true}})
                entry.result = false
                setmetatable(entry, {__null = {result = true}})
            elseif roll == 2 then
                entry.result = false
            elseif roll == 3 then
                -- Six tributes: the game drops the entry for the count.
                entry.tributes = {1, 2, 3, 4, 5, 6}
                entry.result = result_value()
            else
                entry.tributes = {}
                for _ = 1, rand(5) do entry.tributes[#entry.tributes + 1] = tribute_value() end
                entry.result = chance(85) and result_value() or nil
                if chance(10) then entry.tributes_from = pick({"field", "hand", "both", "deck"})
                elseif chance(30) then entry.tributes_from = pick({"field", "hand", "both"}) end
            end
            if chance(20) then
                -- A gate: the declared setting, with its value, without one (a toggle: 0 or 1), or
                -- with one that is no number (the game warns and uses the entry).
                entry.setting = "gate"
                local choice = rand(3)
                if choice == 1 then entry.value = pick({0, 1, 2}) elseif choice == 3 then entry.value = true end
            elseif chance(10) then entry.setting = "other" end
            manifest.rituals[#manifest.rituals + 1] = entry
        end
        return manifest
    end

    -- The answers of a project, one per ritual row: the whole answer -- its tributes, from, result,
    -- removed -- and its lock.
    local function answers(project)
        local out = {}
        for _, row in ipairs(project:ritual_rows()) do
            out[row.ritual] = {tributes = row.tributes, from = row.from, result = row.result,
                               removed = row.removed, locked = row.locked}
        end
        return out
    end
    -- A tribute as one value to compare: a card id, or a requirement object's keys, normalized as the
    -- game reads them (a card's number, a type's letters, a number as Json_Number).
    local function tribute_of(tribute)
        if type(tribute) ~= "table" then return {card = number_of(tribute) or tribute} end
        local out = {}
        if tribute.card ~= nil then out.card = number_of(tribute.card) or tribute.card end
        if tribute.type ~= nil then out.type = words(tribute.type) end
        if tribute.fusion_group ~= nil then out.fusion_group = words(tribute.fusion_group) end
        for _, key in ipairs({"min_attack", "min_defense", "max_attack", "max_defense", "min_level", "max_level"}) do
            if tribute[key] ~= nil then
                local n = json_number(tribute[key])
                out[key] = n ~= nil and n or tribute[key]
            end
        end
        if tribute.defense_gt_attack ~= nil then out.defense_gt_attack = tribute.defense_gt_attack == true end
        return out
    end
    local function same_tribute(a, b)
        local x, y = tribute_of(a), tribute_of(b)
        for key, value in pairs(x) do if y[key] ~= value then return false end end
        for key in pairs(y) do if x[key] == nil then return false end end
        return true
    end
    local function same_tributes(a, b)
        a, b = a or {}, b or {}
        if #a ~= #b then return false end
        for i = 1, #a do if not same_tribute(a[i], b[i]) then return false end end
        return true
    end
    -- A row with nothing to answer (no result, no take-out, no tribute: a gated entry only) is none.
    local function empty_answer(answer)
        return answer ~= nil and not answer.removed and answer.result == nil and #(answer.tributes or {}) == 0
    end
    -- The whole answer: a take-out, or the tributes (structurally), from and result.
    local function same_answer(a, b)
        if empty_answer(a) then a = nil end
        if empty_answer(b) then b = nil end
        if a == nil or b == nil then return a == b end
        if (a.removed == true) ~= (b.removed == true) then return false end
        if a.removed then return true end
        return a.result == b.result and (a.from or "field") == (b.from or "field") and
               same_tributes(a.tributes, b.tributes)
    end
    local function same_row(a, b)
        return same_answer(a, b) and (a == nil or b == nil or a.locked == b.locked)
    end
    -- The game's answer on the row the editor shows it: a LOCKED row is no answer the editor can
    -- show (over-locking is safe: nothing is written of it), so its row against the game's is checked
    -- apart -- the row is there, says why, and the game may answer anything.
    local function same_game(row, ref)
        if row and row.locked then return true end
        return same_answer(row, ref)
    end
    local function answer_text(answer)
        if not answer then return "none" end
        if answer.removed then return "removed" end
        local tributes = {}
        for i, tribute in ipairs(answer.tributes or {}) do tributes[i] = show(tribute_of(tribute)) end
        return show({result = answer.result, from = answer.from, tributes = tributes})
    end

    local counts = {}
    local function count(check, checked, skipped)
        local each = counts[check] or {checked = 0, skipped = 0, why = {}}
        each.checked, each.skipped = each.checked + checked, each.skipped + skipped
        counts[check] = each
    end
    -- Why a check skips, one reason at a time: counts[check].why[reason].
    local function skip(check, reason, n)
        local each = counts[check] or {checked = 0, skipped = 0, why = {}}
        each.why[reason] = (each.why[reason] or 0) + (n or 1)
        counts[check] = each
    end

    -- The mod's file after Save: its "rituals" less the own entries the rules replaced (own_at), then the
    -- rules' entries as the C writer writes them (editor_data.c collect_rituals).
    local function saved_manifest(manifest, rules)
        local items, out, replaced = manifest.rituals or {}, {}, {}
        for _, rule in ipairs(rules or {}) do
            if rule.own_at and rule.own_at > 0 then replaced[rule.own_at] = true end
        end
        for i, entry in ipairs(items) do if not replaced[i] then out[#out + 1] = entry end end
        for _, rule in ipairs(rules or {}) do
            if rule.removed or rule.result ~= nil then
                local entry = {card = rule.card}
                if rule.removed then
                    entry.result = false
                    setmetatable(entry, {__null = {result = true}})
                else
                    entry.result = rule.result
                    if rule.tributes then entry.tributes = rule.tributes end
                    entry.tributes_from = rule.tributes_from
                end
                out[#out + 1] = entry
            end
        end
        local copy = {}
        for key, value in pairs(manifest) do copy[key] = value end
        copy.rituals = out
        return copy
    end

    -- A gate is a declared setting with no "value" too (mods.c entry_used: `only ? current != value : !current`):
    -- the entry is left out with the setting off, and read with it on.
    local gated_manifest = {settings = {{key = "gate", type = "toggle"}},
                            rituals = {{card = 4, tributes = {1}, result = 5, setting = "gate"}}}
    assert(#read_entries(gated_manifest, 4) == 0, "a gate with no value is left out")
    assert(#read_entries(gated_manifest, 4, {gate = true}) == 1, "and read with its setting on")
    -- The answer is the whole rule: a "tributes_from" too (the C's rule.from), not only the result.
    local from_manifest = {rituals = {{card = 4, tributes = {1}, result = 5, tributes_from = "hand"}}}
    local from_answer = reference(from_manifest, 4)
    assert(from_answer and from_answer.from == "hand", "the reference keeps the tributes' from")
    assert(not same_answer(from_answer, {tributes = {1}, result = 5}), "and two answers differing in it differ")

    -- A "value" that is no number is no gate: the entry is used (with a warning).
    local odd_gate = {settings = {{key = "gate", type = "toggle"}},
                      rituals = {{card = 4, tributes = {1}, result = 5, setting = "gate", value = true}}}
    assert(#read_entries(odd_gate, 4) == 1, [[a "value" that is no number: the entry is used]])

    for number = 1, 300 do
        local manifest = random_mod()
        local p = new_project(manifest)
        local start = answers(p)

        -- The rows of cards the game does not read: a card that is not a ritual played as one (read_rituals'
        -- "continue") has no row the tab may edit: the editor's row for it is locked, with a note, or absent.
        local rows_checked, rows_skipped = 0, 0
        for _, card in ipairs(RITUAL_CARDS) do
            if plays(manifest, card) then
                rows_skipped = rows_skipped + 1
            else
                rows_checked = rows_checked + 1
                local row = p:ritual_of(card)
                if row and not row.locked then
                    error(string.format("mod %d: card %d is no ritual the game reads, but its row is not locked\n  the mod: %s",
                        number, card, show(manifest)), 0)
                end
                if row and p:ritual_note(card) == nil then
                    error(string.format("mod %d: the locked row of %d has no note\n  the mod: %s", number, card,
                        show(manifest)), 0)
                end
            end
        end
        count("the rows of cards the game does not read", rows_checked, rows_skipped)

        -- Random edits of the screen: on unlocked cards only (a locked one writes nothing: checked below).
        local edits = {}
        for _ = 1, rand(4) do
            local card = pick(RITUAL_CARDS)
            local row = p:ritual_of(card)
            if row and not row.locked then
                local what = rand(3)
                if what == 1 then
                    local tributes = {}
                    for _ = 1, rand(3) do tributes[#tributes + 1] = pick({1, 2, 3, {type = "Dragon"}}) end
                    local result = pick({2, 5, 7, 12})
                    local from = pick({nil, "hand", "both"})
                    p:set_ritual(card, tributes, from, result)
                    edits[#edits + 1] = {card = card, tributes = tributes, from = from, result = result}
                elseif what == 2 then
                    p:set_ritual(card, nil, nil, nil)
                    edits[#edits + 1] = {card = card, removed = true}
                else
                    p:set_ritual(card, nil, nil, "disc")
                    edits[#edits + 1] = {card = card, disc = true}
                end
            end
        end
        -- The screen before Save.
        local before_save = answers(p)
        local written
        local ok, why = p:save(function(folder, name, cards, drops, fusions, equips, rituals)
            written = rituals
            return true
        end)
        if not ok then error("mod " .. number .. ": Save fails: " .. tostring(why), 0) end
        local after = answers(p)
        local saved_manifest_ = saved_manifest(manifest, written)
        local fresh = new_project(saved_manifest_)
        local reopened = answers(fresh)

        -- The file's entries: every saved entry that is not the editor's own is the file's entry, as it was.
        -- An entry the editor's own before Save may be replaced or taken away (own_at) -- but only if
        -- Save's own_at points at it: a rule of another entry replacing one the editor did not write
        -- would be a bug.
        local checked_entries, skipped_entries = 0, 0
        local old_own = {}
        for _, read in ipairs(p:ritual_list(manifest.rituals).file) do old_own[read.at] = read.own end
        local rules_by_own = {}
        for _, rule in ipairs(written or {}) do if rule.own_at and rule.own_at > 0 then rules_by_own[rule.own_at] = true end end
        local kept = 0
        for at, entry in ipairs(manifest.rituals or {}) do
            if not rules_by_own[at] then
                kept = kept + 1
                local now = saved_manifest_.rituals[kept]
                if old_own[at] then
                    skipped_entries = skipped_entries + 1
                    skip("the file's entries", "the entry was the editor's own before Save")
                else
                    checked_entries = checked_entries + 1
                    if show(now) ~= show(entry) then
                        error(string.format("mod %d: the entry %d is changed by Save\n  was: %s\n  now: %s\n  the mod: %s",
                            number, at, show(entry), show(now), show(manifest)), 0)
                    end
                end
            end
        end
        -- Save's own_at is an own entry's place: at a place the editor did not read as its own, it
        -- replaces (or takes away) an entry that is not the editor's -- the entry at that place must
        -- still be there, byte-identical.
        for _, rule in ipairs(written or {}) do
            if rule.own_at and rule.own_at > 0 and not old_own[rule.own_at] then
                error(string.format("mod %d: Save's rule %s has own_at %d, an entry the editor did not write as its own\n  the mod: %s",
                    number, show(rule), rule.own_at, show(manifest)), 0)
            end
        end
        count("the file's entries", checked_entries, skipped_entries)

        -- Locked cards: their entries are all unchanged, and Save wrote nothing for them.
        local locked_checked = 0
        for _, card in ipairs(RITUAL_CARDS) do
            local row = p:ritual_of(card)
            if row and row.locked then
                locked_checked = locked_checked + 1
                for _, rule in ipairs(written or {}) do
                    if rule.card == card then
                        error(string.format("mod %d: Save writes for the locked card %d: %s\n  the mod: %s",
                            number, card, show(rule), show(manifest)), 0)
                    end
                end
            end
        end
        count("the locked rituals", locked_checked, 0)

        -- Every edit holds: the reference on the saved file answers what the edit set, whole.
        local edit_checked, edit_skipped = 0, 0
        local last = {}
        for i, each in ipairs(edits) do last[each.card] = i end
        -- The edit of a card that is no ritual at Save is kept, not written (ritual_saved: a type
        -- changed on the Cards tab), so it is no part of this check.
        local function kept_card(card)
            for _, edit in ipairs(p.ritual_screen or {}) do if edit.card == card then return true end end
            return false
        end
        for i, each in ipairs(edits) do
            if last[each.card] == i and not kept_card(each.card) then
                -- Checked even when the card has a dropped or unreadable entry: the game always
                -- drops those (tables.c ~979-980) and the reference drops them too.
                edit_checked = edit_checked + 1
                local got = reference(saved_manifest_, each.card)
                local want
                -- As on the disc wants the disc's own recipe (the first record, DISC_AT), not the
                -- file's answer: it is written as an own entry after the file's entries.
                local disc_row = DISC_AT[each.card]
                -- A take-out or As on the disc of a card the game reads no ritual of writes nothing
                -- (no row back: ritual_edits' only_mod), so the answer stays the file's.
                local readable = plays(manifest, each.card) or has_disc_ritual(each.card)
                -- A take-out writes nothing when the file's entries already answer with a take-out
                -- (ritual_edits compares them), so the answer stays the file's.
                if each.removed then
                    local reading = plays(saved_manifest_, each.card) or has_disc_ritual(each.card)
                    if reading then
                        if got and got.removed then want = got
                        elseif has_disc_ritual(each.card) then want = {removed = true}
                        -- A take-out of a ritual only the file's entries have: the ritual is gone
                        -- (no row back) unless another entry of the card answers one.
                        elseif got then want = nil
                        else want = got end
                    else
                        want = got
                    end
                elseif each.disc then
                    want = readable and (disc_row and {tributes = {disc_row[2], disc_row[3], disc_row[4]}, result = disc_row[5]} or nil) or got
                else want = {tributes = each.tributes, from = each.from, result = each.result} end
                if not same_answer(got, want) then
                    error(string.format("mod %d: after Save, the edit of %d does not hold: the file answers %s, the edit %s" ..
                        "\n  the mod: %s\n  the saved: %s\n  the rules: %s", number, each.card, answer_text(got),
                        answer_text(want), show(manifest), show(saved_manifest_), show(written)), 0)
                end
            end
        end
        count("every edit holds", edit_checked, edit_skipped)

        -- The screen before Save = after Save = the reopened file, each = the reference, whole.
        local screen_checked, screen_skipped = 0, 0
        for _, card in ipairs(RITUAL_CARDS) do
            local row = p:ritual_of(card)
            -- The card's LAST entry the game reads of the SAVED file is a gate (a declared setting,
            -- no value or a number one): only then may the game's answer be one the editor cannot
            -- know. An entry the game drops, or one under a setting with later entries of the card,
            -- is no answer of the game either way (the later one decides). Read in the saved file,
            -- as the game reads it after Save.
            local gated_last, last_entry = false, nil
            -- Every declared setting on: the entries the game may read, a gated one too.
            local every_on = {}
            for _, setting in ipairs(saved_manifest_.settings or {}) do every_on[setting.key] = true end
            local entries = read_entries(saved_manifest_, card, every_on)
            if #entries > 0 then last_entry = entries[#entries].raw end
            if last_entry and last_entry.setting ~= nil then
                for _, setting in ipairs(saved_manifest_.settings or {}) do
                    if setting.key == last_entry.setting and
                       (last_entry.value == nil or math.type(last_entry.value) == "integer") then gated_last = true end
                end
            end
            -- Nor is the editor's answer the game's with every setting OFF (the ungated answer it
            -- shows): then the card's last read entry is gated there too.
            if not gated_last then
                local off, off_card = reference(saved_manifest_, card, {})
                if not same_game(before_save[off_card], off) then gated_last = true end
            end
            if row and gated_last then
                screen_skipped = screen_skipped + 1
                skip("the screen is the saved file", "the last entry of the card is gated")
            else
                screen_checked = screen_checked + 1
                if row and row.locked then
                    -- A locked row is checked too: it shows the lock, the note says why, and every entry
                    -- of its card is byte-identical in the saved file (nothing is written, nothing replaced).
                    if not p:ritual_note(card) then
                        error(string.format("mod %d: the locked row of %d has no note\n  the mod: %s", number, card,
                            show(manifest)), 0)
                    end
                    local kept_at = 0
                    for at, entry in ipairs(manifest.rituals or {}) do
                        local own_rule = false
                        for _, rule in ipairs(written or {}) do
                            if rule.own_at and rule.own_at == at then own_rule = true end
                        end
                        if not own_rule then
                            kept_at = kept_at + 1
                            if type(entry) == "table" and number_of(entry.card) == card and
                               show(saved_manifest_.rituals[kept_at]) ~= show(entry) then
                                error(string.format("mod %d: the locked card %d has an entry changed by Save\n  was: %s\n  now: %s\n  the mod: %s",
                                    number, card, show(entry), show(saved_manifest_.rituals[kept_at]), show(manifest)), 0)
                            end
                        end
                    end
                else
                    local ref, ref_card = reference(saved_manifest_, card)
                    local b, a, r = before_save[ref_card], after[ref_card], reopened[ref_card]
                    if not (same_row(b, a) and same_row(b, r) and same_game(b, ref)) then
                        error(string.format("mod %d: ritual %d is %s before Save, %s after, %s reopened, the game %s\n" ..
                            "  the mod: %s\n  the saved: %s", number, ref_card, answer_text(b), answer_text(a),
                            answer_text(r), answer_text(ref), show(manifest), show(saved_manifest_)), 0)
                    end
                end
            end
        end
        count("the screen is the saved file", screen_checked, screen_skipped)

        -- The untouched rituals: a ritual no edit speaks for answers as it did, whole.
        local untouched_checked, untouched_skipped = 0, 0
        local edited = {}
        for _, each in ipairs(edits) do edited[each.card] = true end
        for _, card in ipairs(RITUAL_CARDS) do
            -- Only a card an edit touched is skipped: a locked one is checked too -- Save writes nothing
            -- of it, so its row (the lock and its note in the answer) is as it was.
            if edited[card] then
                untouched_skipped = untouched_skipped + 1
                skip("the untouched rituals", "an edit touched the card")
            elseif edited[select(2, reference(saved_manifest_, card))] then
                -- It plays as a card an edit touched (its "effect"), so its answer is that one's, changed too.
                untouched_skipped = untouched_skipped + 1
                skip("the untouched rituals", "an edit touched the card it plays as")
            else
                untouched_checked = untouched_checked + 1
                if not same_row(start[card], after[card]) then
                    error(string.format("mod %d: the untouched ritual %d changed: %s ~ %s\n  the mod: %s",
                        number, card, answer_text(start[card]), answer_text(after[card]), show(manifest)), 0)
                end
            end
        end
        count("the untouched rituals", untouched_checked, untouched_skipped)
    end
    print("editor ritual random: 300 mods: the screen, the file and the game's reading agree")
    local names = {}
    for name in pairs(counts) do names[#names + 1] = name end
    table.sort(names)
    for _, name in ipairs(names) do
        print(string.format("editor ritual random: %s: %d checked, %d skipped", name, counts[name].checked,
                            counts[name].skipped))
        local reasons = {}
        for reason in pairs(counts[name].why) do reasons[#reasons + 1] = reason end
        table.sort(reasons)
        for _, reason in ipairs(reasons) do
            print(string.format("editor ritual random:   %d skipped: %s", counts[name].why[reason], reason))
        end
    end
end
