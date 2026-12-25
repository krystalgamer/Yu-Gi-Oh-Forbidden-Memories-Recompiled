-- Tests editor/monster_effects.lua without the game:
-- ./tmp/luatest.exe tests/pc/editor_monster_effects_test.lua editor/monster_effects.lua editor/names.lua
-- What the game takes is monster_effects.c: MonsterEffect_Allowed and read_one, written out here.
local module_path, names_path = ...
local Names = dofile(names_path)
local ME = dofile(module_path)(Names, {})

local WHEN = {"summon", "flip", "draw", "combat", "destroyed", "destroy_opponent", "face_up"}
local DO = {"magic", "boost", "heal", "damage", "destroy", "change_field", "battle_immunity", "piercing",
            "destroy_both", "destroy_both_non_battle_immune", "multiple_attacks"}
local TARGET = {"self", "own", "others", "opponent", "all", "battle"}
local FIGHTING = {}
for i = 7, #DO do FIGHTING[DO[i]] = true end
-- The default target of an entry without one (MonsterEffect_DefaultTarget).
local function default_target(when, action)
    if FIGHTING[action] then return "self" end
    if action == "destroy" then return when == "flip" and "battle" or "opponent" end
    return when == "destroyed" and "own" or "self"
end
-- MonsterEffect_Allowed, written out again: the table below is the test of the module against this.
local function allowed(when, action, target)
    if action == "change_field" then return when ~= "face_up" and when ~= "combat" end
    if when == "face_up" then
        return (action == "boost" and target ~= "battle") or (FIGHTING[action] and target == "self")
    end
    if FIGHTING[action] then return false end
    if when == "combat" then
        return action == "heal" or action == "damage" or
               (action == "boost" and (target == "self" or target == "battle"))
    end
    if target == "battle" and when ~= "flip" then return false end
    if action == "destroy" then return target == "opponent" or target == "battle" end
    if action ~= "boost" then return true end
    return not (when == "destroyed" and target == "self")
end

local function copy(t)
    local out = {}
    for k, v in pairs(t or {}) do out[k] = v end
    return out
end
local function same(a, b)
    if type(a) ~= "table" or type(b) ~= "table" then return a == b end
    for k, v in pairs(a) do if not same(v, b[k]) then return false end end
    for k in pairs(b) do if a[k] == nil then return false end end
    return true
end
local function has_choice(field, value)
    for _, c in ipairs(field.choices or {}) do if c.value == value then return true end end
    return false
end

-- An effect the game takes, of each action, with every member a game value.
local function good(when, action, target)
    local e = {when = when, ["do"] = action}
    if action ~= "change_field" then e.target = target or default_target(when, action) end
    if action == "magic" then
        e.card = 320
    elseif action == "boost" then
        e.attack, e.defense = 300, -200
    elseif action == "destroy" then
        e.type, e.attribute = 0, 0
    elseif action == "heal" or action == "damage" then
        e.amount = 800
    elseif action == "change_field" then
        e.field = 1
    elseif action == "multiple_attacks" then
        e.amount = 3
    elseif action == "battle_immunity" or action == "piercing" then
        e.modifier = action == "piercing" and "attacks_stat" or "attacked_by_stat"
        e.attacker_stat, e.attacker_amount = "atk", 1500
        e.defender_stat, e.defender_amount = "def", 1200
    end
    return e
end

-- One "when" x "do" x "target" for each of the table's answers.
local function test_allowed()
    local count = 0
    for _, when in ipairs(WHEN) do
        for _, action in ipairs(DO) do
            for _, target in ipairs(TARGET) do
                local e = good(when, action, target)
                local problem = ME.problem(e)
                local why = ("%s x %s x %s"):format(when, action, target)
                if allowed(when, action, target) then
                    assert(problem == nil, why .. " should be taken: " .. tostring(problem))
                else
                    assert(problem ~= nil, why .. " should not be taken")
                end
                count = count + 1
            end
        end
    end
    assert(count == #WHEN * #DO * #TARGET)
    -- An entry without a target has the default one.
    for _, when in ipairs(WHEN) do
        for _, action in ipairs(DO) do
            local e = good(when, action)
            e.target = nil
            local target = default_target(when, action)
            assert(e.when == when)
            assert((ME.problem(e) == nil) == not not allowed(when, action, target),
                   "default target of " .. when .. " " .. action)
        end
    end
end

-- Names read as the game reads them ("Face Up", "face-up", "SUMMON"), and the wrong ones.
local function test_names()
    assert(ME.problem({when = "Face Up", ["do"] = "Boost", target = "Self", attack = 100}) == nil)
    assert(ME.problem({when = "face-up", ["do"] = "BOOST", target = "self", attack = 100}) == nil)
    assert(ME.problem({when = "summon ", ["do"] = "boost", attack = 100}) ~= nil, "no trimming")
    assert(ME.problem({when = "nowhere", ["do"] = "boost", attack = 100}) ~= nil)
    assert(ME.problem({when = "summon", ["do"] = "fly", attack = 100}) ~= nil)
    assert(ME.problem({when = "summon", ["do"] = "boost", target = "everyone", attack = 100}) ~= nil)
    assert(ME.problem({when = "summon", ["do"] = "boost", attack = 100}) == nil, "the default target")
    assert(ME.problem("not an effect") ~= nil)
    assert(ME.problem({when = "summon", ["do"] = "boost", attack = 100, something = "kept"}) == nil, "unknown stays")
end

-- Each kind of wrong value the C refuses, and the good one it takes.
local function test_values()
    local function refused(e, why)
        assert(ME.problem(e) ~= nil, "should be refused: " .. tostring(why))
    end
    local function taken(e, why)
        assert(ME.problem(e) == nil, "should be taken: " .. tostring(why) .. ": " .. tostring(ME.problem(e)))
    end
    -- attack and defense: -9999 to 9999, a whole number.
    taken({when = "summon", ["do"] = "boost", attack = -9999}, "the lowest attack")
    taken({when = "summon", ["do"] = "boost", defense = 9999}, "the highest defense")
    refused({when = "summon", ["do"] = "boost", attack = 10000}, "attack too high")
    refused({when = "summon", ["do"] = "boost", attack = "300"}, "attack as text")
    refused({when = "summon", ["do"] = "boost"}, "a boost of nothing")
    -- amount: 1 to 9999 for heal and damage.
    taken({when = "destroyed", ["do"] = "damage", amount = 1})
    taken({when = "destroyed", ["do"] = "heal", amount = 9999})
    refused({when = "destroyed", ["do"] = "damage"})
    refused({when = "destroyed", ["do"] = "damage", amount = 0})
    refused({when = "destroyed", ["do"] = "heal", amount = 10000})
    -- multiple_attacks: 2 to 5.
    taken({when = "face_up", ["do"] = "multiple_attacks", amount = 2})
    taken({when = "face_up", ["do"] = "multiple_attacks", amount = 5})
    refused({when = "face_up", ["do"] = "multiple_attacks", amount = 1})
    refused({when = "face_up", ["do"] = "multiple_attacks", amount = 6})
    -- magic: a disc magic card with an effect.
    taken({when = "summon", ["do"] = "magic", card = 320})
    refused({when = "summon", ["do"] = "magic", card = 1})
    refused({when = "summon", ["do"] = "magic"})
    -- change_field: a field.
    taken({when = "summon", ["do"] = "change_field", field = 1})
    taken({when = "summon", ["do"] = "change_field", field = "Forest"})
    refused({when = "summon", ["do"] = "change_field", field = 0})
    refused({when = "summon", ["do"] = "change_field"})
    -- type and attribute of a boost or a destroy.
    taken({when = "summon", ["do"] = "destroy", target = "opponent", type = 0, attribute = 0})
    refused({when = "summon", ["do"] = "destroy", target = "opponent", type = 20}, "Magic is no monster type")
    refused({when = "summon", ["do"] = "destroy", target = "opponent", type = 255}, "255 filters nothing")
    refused({when = "summon", ["do"] = "destroy", target = "opponent", attribute = 6}, "6 is no attribute")
    refused({when = "summon", ["do"] = "destroy", target = "opponent", attribute = 256})
    -- battle_immunity and piercing: their modifiers and sides.
    taken({when = "face_up", ["do"] = "battle_immunity", modifier = "attacked_by_type", attacker_type = 0})
    taken({when = "face_up", ["do"] = "piercing", modifier = "attacks_level", defender_level = 4})
    refused({when = "face_up", ["do"] = "battle_immunity", modifier = "attacks_type"}, "a piercing modifier")
    refused({when = "face_up", ["do"] = "battle_immunity", reset = "never"})
    refused({when = "face_up", ["do"] = "battle_immunity", attacker_level = 13})
    refused({when = "face_up", ["do"] = "battle_immunity", attacker_stat_op = "!="})
    refused({when = "face_up", ["do"] = "battle_immunity", attacker_amount = -1})
    -- for_each: only a boost, heal or damage, an object with a known whose and filter.
    taken({when = "summon", ["do"] = "boost", attack = 100, for_each = {whose = "own", type = 0}})
    taken({when = "destroyed", ["do"] = "damage", amount = 100, for_each = {}})
    refused({when = "summon", ["do"] = "destroy", target = "opponent", for_each = {}})
    refused({when = "summon", ["do"] = "boost", attack = 100, for_each = 3})
    refused({when = "summon", ["do"] = "boost", attack = 100, for_each = {whose = "both"}})
    refused({when = "summon", ["do"] = "boost", attack = 100, for_each = {type = 20}})
    -- conditions: only face_up, at most four, each one the game takes.
    local function condition(fields)
        return {when = "face_up", ["do"] = "boost", attack = 100, conditions = {fields}}
    end
    taken(condition({type = "named_card", card = 320}), "a named card")
    taken(condition({type = "lowest_atk"}), "no member")
    taken(condition({type = "field_spell", field = 335}), "a field spell by its card")
    taken(condition({type = "control_level", level = 3}), "a level")
    refused(condition({type = "none"}), "the none type")
    refused(condition({type = "named_card"}), "no card")
    refused(condition({type = "control_level"}), "no level")
    refused(condition({type = "control_level", level = 13}))
    refused(condition({type = "field_spell", field = 336}))
    refused(condition({type = "field_spell", field = true}))
    refused(condition({type = "stat_threshold", op = "="}), "an op that is not one")
    refused(condition("not an object"))
    local e = {when = "face_up", ["do"] = "boost", attack = 100, conditions = {{type = "lowest_atk"},
                                                                               {type = "highest_atk"},
                                                                               {type = "fewer_monsters"},
                                                                               {type = "more_monsters"},
                                                                               {type = "lower_lp"}}}
    refused(e, "five conditions")
    refused({when = "summon", ["do"] = "boost", attack = 100, conditions = {}}, "conditions off face_up")
    refused({when = "face_up", ["do"] = "boost", attack = 100, condition_mode = "either"})
    refused({when = "face_up", ["do"] = "boost", attack = 100, conditions = "one"})
end

-- Every field of every "when" x "do" offers only choices set() takes, and the same for the conditions.
local function test_fields()
    local checked = 0
    for _, when in ipairs(WHEN) do
        for _, action in ipairs(DO) do
            local e = good(when, action)
            local base = ME.problem(e)
            for _, field in ipairs(ME.fields(e)) do
                local allowed_values = {}
                if field.kind == "choice" then
                    for _, choice in ipairs(field.choices) do allowed_values[#allowed_values + 1] = choice.value end
                    assert(has_choice(field, field.value), field.key .. " shows a value it does not offer")
                elseif field.kind == "number" then
                    assert(field.value >= field.min and field.value <= field.max, field.key .. " out of range")
                    allowed_values = {field.min, field.max}
                end
                for _, value in ipairs(allowed_values) do
                    local set = ME.set(e, field.key, value)
                    assert(ME.problem(set) == nil or base ~= nil,
                           ("set(%s, %s, %s) gives %s"):format(when .. "/" .. action, field.key, tostring(value),
                                                              tostring(ME.problem(set))))
                    checked = checked + 1
                end
            end
            -- The conditions of a face_up effect.
            if when == "face_up" then
                local types = {named_card = {card = 320}, stat_threshold = {}, lowest_atk = {},
                               highest_atk = {}, fewer_monsters = {}, more_monsters = {}, control_stat = {},
                               control_level = {level = 4}, control_type = {card_type = 0},
                               control_attribute = {attribute = 0}, field_spell = {}, lower_lp = {},
                               higher_lp = {}}
                for c_type, members in pairs(types) do
                    local cond = copy(members)
                    cond.type = c_type
                    for _, field in ipairs(ME.condition_fields(cond)) do
                        if field.kind ~= "choice" then goto continue end
                        for _, choice in ipairs(field.choices) do
                            local set = ME.condition_set(cond, field.key, choice.value)
                            local ok = ME.problem({when = "face_up", ["do"] = "boost", attack = 100,
                                                   conditions = {set}})
                            assert(ok == nil, ("condition %s set(%s, %s) gives %s"):format(c_type, field.key,
                                                                                         tostring(choice.value),
                                                                                         tostring(ok)))
                            checked = checked + 1
                        end
                        ::continue::
                    end
                end
            end
        end
    end
    assert(checked > 100)
end

-- set() keeps the members it does not know, and never changes its argument.
local function test_set()
    local e = {when = "summon", ["do"] = "magic", card = 320, something = {a = 1}}
    local before = copy(e)
    local set = ME.set(e, "card", 329)
    assert(set.card == 329 and set.something == e.something, "an unknown member stays")
    assert(same(e, before), "the argument is not changed")
    assert(set ~= e, "a new table")
    -- The action changed: what no longer goes is taken out.
    set = ME.set(e, "do", "boost")
    assert(set["do"] == "boost" and set.card == nil, "a magic card is no boost's")
    assert(set.attack ~= nil and ME.problem(set) == nil, "a boost gets an attack")
    -- The when changed: conditions go with face_up.
    e = {when = "face_up", ["do"] = "boost", attack = 100, conditions = {{type = "lowest_atk"}}}
    set = ME.set(e, "when", "summon")
    assert(set.conditions == nil and e.conditions ~= nil)
    -- The target changed: a battle target only on flip.
    e = {when = "summon", ["do"] = "boost", attack = 100}
    set = ME.set(e, "target", "battle")
    assert(set.target ~= "battle" and ME.problem(set) == nil, "battle is no summon's")
    -- Nested keys.
    e = {when = "summon", ["do"] = "boost", attack = 100}
    set = ME.set(e, "for_each.whose", "own")
    assert(set.for_each.whose == "own" and e.for_each == nil)
    set = ME.set(set, "for_each.whose", false)
    assert(set.for_each == nil, "Once takes the counting out")
    -- false and nil take a member out.
    set = ME.set({when = "summon", ["do"] = "boost", attack = 100, defense = 50}, "defense", false)
    assert(set.defense == nil)
    -- A condition's own set.
    local cond = ME.condition_set({type = "control_stat", stat = "def"}, "stat", "atk")
    assert(cond.stat == "atk")
    cond = ME.condition_set({type = "named_card", card = 320}, "type", "control_level")
    assert(cond.type == "control_level" and cond.card == nil and cond.level ~= nil, "a level is put back")
end

-- A dozen effects in words, as monster_effects.py describe says them.
local function test_words()
    local cases = {
        {{when = "summon", ["do"] = "magic", card = 320}, "#320 (its effect)"},
        {{when = "face_up", ["do"] = "boost", target = "others", attack = 500, defense = 300},
         "Its owner's other monsters: +500 ATK +300 DEF"},
        {{when = "combat", ["do"] = "boost", target = "battle", attack = -500},
         "The monster it battles: -500 ATK for the battle"},
        {{when = "destroyed", ["do"] = "damage", amount = 800}, "The opponent loses 800 LP"},
        {{when = "summon", ["do"] = "heal", amount = 500, for_each = {whose = "own"}},
         "Its owner gains 500 LP for each face-up monster on its owner's field"},
        {{when = "flip", ["do"] = "destroy", target = "battle"}, "Destroy the monster it battles"},
        {{when = "summon", ["do"] = "change_field", field = 1}, "Change the field to 1"},
        {{when = "face_up", ["do"] = "multiple_attacks", amount = 3}, "Attacks 3 times a turn"},
        {{when = "summon", ["do"] = "destroy_both"}, "Its battles destroy both monsters"},
        {{when = "face_up", ["do"] = "piercing", modifier = "attacks_stat", defender_stat = "atk",
          defender_amount = 1500}, "Inflicts piercing damage when attacking a monster with higher ATK than 1500"},
        {{when = "face_up", ["do"] = "battle_immunity", modifier = "attacked_by_type", attacker_type = 0},
         "Cannot be destroyed by battle if attacked by a Dragon monster"},
        {{when = "face_up", ["do"] = "boost", attack = 100, conditions = {{type = "named_card", card = 320}}},
         "This card: +100 ATK (if #320 is on the field)"},
    }
    for _, case in ipairs({
        -- The names in any spelling the game takes, an amount with no stat, and what it leaves out, with no Lua error.
        {{when = "Face Up", ["do"] = "Boost", attack = 5, type = 3}, "This card (Warrior only): +5 ATK"},
        {{when = "face_up", ["do"] = "battle_immunity", modifier = "attacked_by_monster", attacker_type = 3, attacker_amount = 9,
          attacker_stat_op = "<="}, "Cannot be destroyed by battle if attacked by a Warrior with ATK <= 9"},
        {{when = "summon", ["do"] = "heal", amount = 5, for_each = setmetatable({}, {__list = true})}, "Heal its owner's LP"},
        {{when = "summon", ["do"] = "magic", card = {}}, "Magic card effect"},
        {{when = "never", ["do"] = "dance"}, "dance"}, {{}, "Nothing the game knows"}, {7, "Not an effect"},
    }) do cases[#cases + 1] = case end
    assert(ME.condition_words({type = "nothing"}) == "Not a condition" and ME.condition_words(3) == "Not a condition")
    for _, case in ipairs(cases) do
        local words = ME.words(case[1])
        assert(words == case[2], ("words: %q, wanted %q"):format(words, case[2]))
    end
    -- A card's name from env.
    local named = dofile(module_path)(Names, {card_name = function(id) return "Card " .. id end})
    assert(named.words({when = "summon", ["do"] = "magic", card = 320}) == "Card 320 (its effect)")
end

test_allowed()
test_names()
test_values()
test_fields()
test_set()
test_words()
print("monster effects: all tests passed")
