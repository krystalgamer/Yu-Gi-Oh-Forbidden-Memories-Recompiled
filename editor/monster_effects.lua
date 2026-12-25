-- The rules of a card's "monster_effects" (src/pc/cards/monster_effects.c): what the game takes, the lines the
-- editor shows for an effect, and its words, as tools/pc/fm_editor/monster_effects.py has them. Pure Lua.
--   local ME = dofile("monster_effects.lua")(Names, {card = f, card_name = f, type = f, attribute = f})
-- `names` is editor/names.lua's table; `env` is what only the game knows: a card by number or name, a card's
-- name, a monster type and an attribute. With no env, numbers are taken as they are and names are not read.
return function(names, env)
    names, env = names or {}, env or {}
    local ME = {}
    local MAX, MAX_COND, AMOUNT, BOOST, ATTACKS = 8, 4, 9999, 9999, 5
    -- The disc's magic cards whose effect a monster may use: the game asks the effect groups
    -- (MonsterEffect_MagicUsable), which the editor has not; this is the Python's list.
    local MAGIC = {320, 329, 330, 331, 332, 333, 334, 335, 336, 337, 338, 339, 340, 341, 342, 343, 344, 345, 346, 347,
                   348, 349, 350, 653, 655, 656, 660, 661, 662, 663, 664, 669, 672}
    local MAGIC_SET = {}
    for _, card in ipairs(MAGIC) do MAGIC_SET[card] = true end

    -- A copy to change: its members keep the order the file has them in, and its nulls (editor_data.c push_json).
    local ORDER = {"when", "do", "target", "card", "field", "amount", "attack", "defense", "type", "attribute", "modifier",
                   "for_each", "condition_mode", "conditions"}
    local function copy(t)
        local out = {}
        for key, value in pairs(t or {}) do out[key] = value end
        return setmetatable(out, type(t) == "table" and getmetatable(t) or nil)
    end
    local function marked(t) return type(getmetatable(t)) == "table" and getmetatable(t).__list == true end -- push_json's
    local function is_object(t) return type(t) == "table" and t[1] == nil and not marked(t) end -- a JSON object, not a list
    local function is_list(t) return type(t) == "table" and (next(t) == nil or t[1] ~= nil) end
    local function str(v) return tostring(v) end
    local function upper(v) return tostring(v):upper() end
    -- A name's letters only, in lower case: how the game compares type and field names.
    local function letters(v) return (tostring(v):lower():gsub("[^%w]", "")) end

    -- A vocabulary: "name:label" pairs in the game's order, its names, its words, and a lookup of any spelling
    -- ("Face Up" is "face_up").
    local function voc(...)
        local v = {names = {}, labels = {}, at = {}}
        for i, pair in ipairs({...}) do
            local name, label = pair:match("^(.-):(.*)$")
            name = name or pair
            v.names[i], v.labels[i], v.at[name] = name, label or pair, i
        end
        return v
    end
    local function name_of(v, value)
        return type(value) == "string" and v.names[v.at[(value:gsub("[ %-]", "_"):lower())]] or nil
    end
    local function choices(v, any)
        local out = any and {{value = false, label = "Any"}} or {}
        for i, name in ipairs(v.names) do out[#out + 1] = {value = name, label = v.labels[i]} end
        return out
    end

    -- The game's names, in its enums' order (monster_effects.c / .h), and the editor's words for them.
    local WHEN = voc("summon:On summon", "flip:On flip", "draw:On draw phase", "combat:Before combat",
                     "destroyed:When destroyed", "destroy_opponent:Destroy opponent monster",
                     "face_up:While face up")
    local DO = voc("magic:Magic card effect", "boost:Boost ATK/DEF", "heal:Heal its owner's LP",
                   "damage:Damage the opponent's LP", "destroy:Destroy monsters", "change_field:Change field",
                   "battle_immunity:Cannot be destroyed by battle", "piercing:Piercing damage",
                   "destroy_both:Its battles destroy both monsters",
                   "destroy_both_non_battle_immune:Its battles destroy both, unless immune",
                   "multiple_attacks:Attacks several times a turn")
    local TARGET = voc("self:This card", "own:Its owner's monsters", "others:Its owner's other monsters",
                       "opponent:The opponent's monsters", "all:Every monster", "battle:The monster it battles")
    local EACH = voc("own:On its owner's field", "opponent:On the opponent's field", "all:On the whole field")
    local EACH_FIELDS = {"its owner's field", "the opponent's field", "the field"}
    local COND = voc("none", "named_card:Named card on field", "stat_threshold:Compare ATK/DEF against a number",
                     "lowest_atk:Has the lowest ATK on field", "highest_atk:Has the highest ATK on field",
                     "fewer_monsters:If you control fewer monsters than opponent",
                     "more_monsters:If you control more monsters than your opponent",
                     "control_stat:Control monster with ATK/DEF", "control_level:Control monster with Level",
                     "control_type:Monster Type present on field",
                     "control_attribute:Monster Attribute present on field",
                     "field_spell:Field spell active or not active", "lower_lp:If player's LP lower than opponent's",
                     "higher_lp:If player's LP higher than opponent's")
    local FIELD = voc("any:Any field spell", "forest:Forest", "wasteland:Wasteland", "mountain:Mountain",
                      "sogen:Sogen (Meadow)", "umi:Umi (Sea)", "yami:Yami (Dark)")
    local FIELD_NAMES = {"Forest", "Wasteland", "Mountain", "Sogen", "Umi", "Yami"} -- the disc's fields 1-6
    local BATTLE_MOD = voc("always:Always", "first_attacked:The first time it is attacked",
                           "destroyed_after_2_attacks:Can only be destroyed after two attacks",
                           "destroyed_after_3_attacks:Can only be destroyed after three attacks",
                           "attacked_by_type:If attacked by monster of Type",
                           "attacked_by_attribute:If attacked by monster of Attribute",
                           "attacked_by_stat:If attacked by a monster with higher / lower ATK or DEF",
                           "attacked_by_level:If attacked by a monster with higher/lower level",
                           "attacked_by_monster:If attacked by monster (combined criteria)")
    local PIERCING_MOD = voc("always:Always", "attacks_type:If it attacks a monster of Type",
                             "attacks_attribute:If it attacks a monster of Attribute",
                             "attacks_stat:If it attacks a monster with higher / lower ATK or DEF",
                             "attacks_level:If it attacks a monster with higher/lower level",
                             "attacks_monster:If it attacks a monster (combined criteria)")
    local RESET = voc("copy:This card copy", "duel:In a duel", "turn:In a turn")
    local OPS = voc("<:Lower than (<)", "<=:Lower or equal (<=)", ">:Higher than (>)", ">=:Higher or equal (>=)",
                    "==:Equal to (=)")
    local STATS = voc("atk:ATK", "def:DEF")
    local COND_MODE = voc("all:All conditions must be met (AND)", "any:Any condition can be met (OR)")
    local PRESENCE = voc("control:You control", "not_control:You do not control")
    local SCOPE = voc("own:Any monster you control", "other:Another monster you control (exclude self)")
    local TYPE_MODE = voc("at_least_one:At least one monster of this type", "only:Only control this type")
    local FIELD_STATUS = voc("active:Is active", "not_active:Is not active")
    local COND_TYPE_CHOICES = {}
    for i = 2, #COND.names do
        COND_TYPE_CHOICES[#COND_TYPE_CHOICES + 1] = {value = COND.names[i], label = COND.labels[i]}
    end

    -- The choices of editor/names.lua's types and attributes, and of what is counted.
    local function type_choices(any)
        local out = any and {{value = false, label = "Any"}} or {}
        for id = 0, (names.first_magic or 20) - 1 do
            local name = names.types and names.types[id]
            if name then out[#out + 1] = {value = id, label = name} end
        end
        return out
    end
    local function attribute_choices(any)
        local out = any and {{value = false, label = "Any"}} or {}
        local ids = {}
        for id in pairs(names.attributes or {}) do if type(id) == "number" then ids[#ids + 1] = id end end
        table.sort(ids)
        for _, id in ipairs(ids) do out[#out + 1] = {value = id, label = names.attributes[id]} end
        return out
    end
    local function each_choices()
        local out = {{value = false, label = "Once"}}
        for i, name in ipairs(EACH.names) do out[#out + 1] = {value = name, label = EACH.labels[i]} end
        return out
    end
    local function field_choices()
        local out = {}
        for i, name in ipairs(FIELD_NAMES) do out[i] = {value = i, label = name} end
        return out
    end

    -- The actions that say how a face-up monster fights (MONSTER_DO_IS_FIGHTING): the card's own.
    local FIGHTING = {}
    for i = 7, #DO.names do FIGHTING[DO.names[i]] = true end
    -- The actions a "for_each" goes with (MonsterEffect_EachAllowed).
    local EACH_DO = {boost = true, heal = true, damage = true}

    -- What the game takes of a "when", "do" and "target" (MonsterEffect_Allowed).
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
        -- Only an attacked monster's flip has a monster it battles outside one.
        if target == "battle" and when ~= "flip" then return false end
        if action == "destroy" then return target == "opponent" or target == "battle" end
        if action ~= "boost" then return true end
        return not (when == "destroyed" and target == "self") -- a destroyed card has no self to boost
    end
    local function default_target(when, action)
        if FIGHTING[action] then return "self" end
        if action == "destroy" then return when == "flip" and "battle" or "opponent" end
        return when == "destroyed" and "own" or "self"
    end
    local function any_target(when, action)
        for _, target in ipairs(TARGET.names) do if allowed(when, action, target) then return target end end
    end
    local function can(action, when)
        if action == "change_field" then return when ~= "face_up" and when ~= "combat" end
        return any_target(when, action) ~= nil
    end

    -- The game's value readers, through env where it is given.
    local function card_value(value)
        if env.card then return env.card(value) end
        return type(value) == "number" and value or nil
    end
    local function type_value(value)
        local raw = env.type and env.type(value) or (type(value) == "number" and value or nil)
        if type(raw) ~= "number" then return nil end
        raw = math.floor(raw)
        -- Magic, Trap, Ritual and Equip are card types, not monsters (Cards_IsMonsterType).
        if raw < 0 or raw > 255 or (raw >= (names.first_magic or 20) and raw <= (names.equip_type or 23)) then
            return nil
        end
        return raw
    end
    local function attribute_value(value)
        local raw = env.attribute and env.attribute(value) or (type(value) == "number" and value or nil)
        if type(raw) ~= "number" then return nil end
        raw = math.floor(raw)
        if raw < 0 or raw > 255 or raw == 6 or raw == 7 then return nil end -- 6 and 7 are magic and trap
        return raw
    end
    local function field_value(value)
        if type(value) == "string" then
            if value:match("^%d+$") then
                value = tonumber(value)
            else
                for i, name in ipairs(FIELD_NAMES) do if letters(value) == letters(name) then return i end end
                for i, name in ipairs(FIELD.names) do if letters(value) == letters(name) then return i - 1 end end
                return nil
            end
        end
        if type(value) ~= "number" then return nil end
        local id = math.floor(value)
        return id >= 1 and id <= 255 and id or nil
    end
    local function field_spell_value(value)
        if type(value) == "number" then
            local n = math.floor(value)
            if n >= 330 and n <= 335 then return n - 329 end -- 330 is Forest ... 335 Yami
            return n >= 0 and n <= 6 and n or nil
        end
        return (name_of(FIELD, value))
    end

    -- The members of an action, of a fighting action's two sides, and of each condition type: the same data
    -- reads them (problem), shows them (fields) and sets them (set). %s is "attacker_" or "defender_".
    local ACTION_FIELDS = {
        boost = {{key = "attack", kind = "number", max = BOOST}, {key = "defense", kind = "number", max = BOOST},
                 {key = "type", kind = "type", filter = true}, {key = "attribute", kind = "attribute"}},
        destroy = {{key = "type", kind = "type", filter = true}, {key = "attribute", kind = "attribute"}},
        magic = {{key = "card", kind = "magic", cards = MAGIC, required = true}},
        change_field = {{key = "field", kind = "field", required = true}},
        heal = {{key = "amount", kind = "number", min = 1, max = AMOUNT, required = true}},
        damage = {{key = "amount", kind = "number", min = 1, max = AMOUNT, required = true}},
        multiple_attacks = {{key = "amount", kind = "number", min = 2, max = ATTACKS, default = 2}},
    }
    local FIGHT_FIELDS = {
        {key = "reset", kind = "choice", list = RESET, default = "turn"}, {key = "%stype", kind = "type"},
        {key = "%sattribute", kind = "attribute"}, {key = "%sstat", kind = "choice", list = STATS},
        {key = "%sstat_op", kind = "choice", list = OPS}, {key = "%samount", kind = "number", min = 0, max = AMOUNT},
        {key = "%slevel_op", kind = "choice", list = OPS}, {key = "%slevel", kind = "number", min = 1, max = 12},
    }
    local COND_FIELDS = { -- by type: the members the game reads
        named_card = {{key = "card", kind = "card", required = true},
                      {key = "whose", kind = "choice", list = EACH, default = "all"}},
        stat_threshold = {{key = "stat", kind = "choice", list = STATS, default = "atk"},
                          {key = "op", kind = "choice", list = OPS, default = ">="},
                          {key = "value", kind = "number", max = AMOUNT}},
        control_stat = {{key = "presence", kind = "choice", list = PRESENCE, default = "control"},
                        {key = "scope", kind = "choice", list = SCOPE, default = "own"},
                        {key = "stat", kind = "choice", list = STATS, default = "atk"},
                        {key = "op", kind = "choice", list = OPS, default = ">="},
                        {key = "value", kind = "number", max = AMOUNT}},
        control_level = {{key = "presence", kind = "choice", list = PRESENCE, default = "control"},
                         {key = "scope", kind = "choice", list = SCOPE, default = "own"},
                         {key = "op", kind = "choice", list = OPS, default = "=="},
                         {key = "level", kind = "number", min = 1, max = 12, required = true}},
        control_type = {{key = "presence", kind = "choice", list = PRESENCE, default = "control"},
                        {key = "whose", kind = "choice", list = EACH, default = "own"},
                        {key = "scope", kind = "choice", list = SCOPE, default = "own"},
                        {key = "mode", kind = "choice", list = TYPE_MODE, default = "at_least_one"},
                        {key = "card_type", kind = "type", required = true}},
        control_attribute = {{key = "presence", kind = "choice", list = PRESENCE, default = "control"},
                             {key = "whose", kind = "choice", list = EACH, default = "own"},
                             {key = "scope", kind = "choice", list = SCOPE, default = "own"},
                             {key = "mode", kind = "choice", list = TYPE_MODE, default = "at_least_one"},
                             {key = "attribute", kind = "attribute", required = true}},
        field_spell = {{key = "presence", kind = "choice", list = FIELD_STATUS, default = "active"},
                       {key = "field", kind = "field_spell", default = "any"}},
    }
    local TITLES = {when = "When", ["do"] = "Do", target = "Target", attack = "ATK", defense = "DEF",
                    type = "Type only", attribute = "Attribute only", amount = "Amount", card = "Card",
                    field = "Field", modifier = "Only if", reset = "Resets", whose = "Whose", stat = "Stat",
                    op = "Comparison", value = "Value", level = "Level", presence = "Presence", scope = "Scope",
                    mode = "Mode", card_type = "Type", condition_mode = "Conditions are met",
                    conditions = "Conditions", for_each_whose = "Counted monsters", for_each_type = "Counted type",
                    for_each_attribute = "Counted attribute"}
    local WHY = {choice = "is not one of its choices", number = "must be a whole number in range",
                 type = "must be a monster type", attribute = "must be a retail or declared attribute",
                 card = "must name a valid card", magic = "must name a magic card with an effect",
                 field = "must name a declared field", field_spell = "must name a field spell"}
    -- What a required member is given when it is missing: one the game takes.
    local FIRST = {card = function() return MAGIC[1] end, type = function() return 0 end,
                   attribute = function() return 0 end, number = function() return 1 end}

    -- A member's value as the game reads it, or nil when it is wrong.
    local function read_member(value, spec)
        local kind = spec.kind
        if kind == "choice" then return (name_of(spec.list, value)) end
        if kind == "number" then
            if type(value) ~= "number" then return nil end
            value = math.floor(value)
            if value < (spec.min or -spec.max) or value > spec.max then return nil end
            return value
        end
        if kind == "type" then return type_value(value) end
        if kind == "attribute" then return attribute_value(value) end
        if kind == "card" then return card_value(value) end
        if kind == "magic" then
            local card = card_value(value)
            return card ~= nil and MAGIC_SET[card] and card or nil
        end
        if kind == "field" then return field_value(value) end
        if kind == "field_spell" then return field_spell_value(value) end
        return value
    end
    local function member_problem(t, spec, where)
        local value = t[spec.key]
        if value == nil then return spec.required and (where .. '"' .. spec.key .. '" is needed') or nil end
        if read_member(value, spec) == nil then
            return where .. '"' .. spec.key .. '" ' .. (WHY[spec.kind] or "is wrong")
        end
        -- The filter is a byte whose 0xFF is "any": it cannot filter a monster effect.
        if spec.filter and type_value(value) == 255 then
            return where .. '"' .. spec.key .. '" 255 cannot filter a monster effect'
        end
        return nil
    end
    local function condition_problem(cond)
        if not is_object(cond) then return "a condition is not an object" end
        local c_type = name_of(COND, cond.type)
        if not c_type or c_type == "none" then return 'a condition "type" must be named_card, stat_threshold, ...' end
        for _, spec in ipairs(COND_FIELDS[c_type] or {}) do
            local why = member_problem(cond, spec, "conditions: ")
            if why then return why end
        end
        return nil
    end
    local function each_problem(effect, action)
        local each = effect.for_each
        if each == nil then return nil end
        if not EACH_DO[action] then return '"for_each" goes only with boost, heal or damage' end
        if not is_object(each) then return '"for_each" must be an object' end
        if each.whose ~= nil and name_of(EACH, each.whose) == nil then
            return '"for_each": "whose" must be own, opponent or all'
        end
        for _, spec in ipairs({{key = "type", kind = "type", filter = true},
                              {key = "attribute", kind = "attribute"}}) do
            local why = member_problem(each, spec, '"for_each": ')
            if why then return why end
        end
        return nil
    end

    -- nil when the game takes the effect, else a short text why not (read_one).
    function ME.problem(effect)
        if not is_object(effect) then return "not an effect object" end
        local when = name_of(WHEN, effect.when)
        if not when then return '"when" must be summon, flip, draw, combat, destroyed, destroy_opponent or face_up' end
        local action = name_of(DO, effect["do"])
        if not action then return '"do" must be a monster effect action' end
        local target
        if action == "change_field" then
            target = "self" -- the game takes no target for it
        elseif effect.target ~= nil then
            target = name_of(TARGET, effect.target)
            if not target then return '"target" must be self, own, others, opponent, all or battle' end
        else
            target = default_target(when, action)
        end
        if not allowed(when, action, target) then
            local what = (action == "boost" or action == "destroy") and target or action
            return '"' .. what .. '" cannot be done on "' .. when .. '"'
        end
        for _, spec in ipairs(ACTION_FIELDS[action] or {}) do
            local why = member_problem(effect, spec, "")
            if why then return why end
        end
        if action == "boost" and (effect.attack or 0) == 0 and (effect.defense or 0) == 0 then
            return 'a boost needs "attack" or "defense"'
        end
        if action == "battle_immunity" or action == "piercing" then
            local prefix = action == "piercing" and "defender_" or "attacker_"
            local mods = action == "piercing" and PIERCING_MOD or BATTLE_MOD
            if effect.modifier ~= nil and name_of(mods, effect.modifier) == nil then
                return "unknown " .. action .. " modifier"
            end
            for _, spec in ipairs(FIGHT_FIELDS) do
                local real = copy(spec)
                real.key = spec.key:gsub("%%s", prefix)
                local why = member_problem(effect, real, "")
                if why then return why end
            end
        end
        local why = each_problem(effect, action)
        if why then return why end
        if (effect.condition_mode ~= nil or effect.conditions ~= nil) and when ~= "face_up" then
            return '"conditions" goes only with "face_up"'
        end
        if effect.condition_mode ~= nil and name_of(COND_MODE, effect.condition_mode) == nil then
            return '"condition_mode" must be all or any'
        end
        if effect.conditions ~= nil then
            if not is_list(effect.conditions) then return '"conditions" must be a list' end
            if #effect.conditions > MAX_COND then return "at most 4 conditions allowed" end
            for _, cond in ipairs(effect.conditions) do
                why = condition_problem(cond)
                if why then return why end
            end
        end
        return nil
    end

    -- The members each action reads: any other known member is taken out when the action changes.
    local MEMBERS = {"attack", "defense", "type", "attribute", "card", "field", "amount", "modifier", "reset"}
    local KEPT = {attack = {"boost"}, defense = {"boost"}, type = {"boost", "destroy"},
                  attribute = {"boost", "destroy"}, card = {"magic"}, field = {"change_field"},
                  amount = {"heal", "damage", "multiple_attacks"},
                  modifier = {"battle_immunity", "piercing"}, reset = {"battle_immunity", "piercing"}}
    local ATTACK_SIDE = {"type", "attribute", "stat", "stat_op", "amount", "level_op", "level"}
    -- The members every condition type may have, so a change of type takes the others out.
    local KNOWN_COND = {}
    for _, specs in pairs(COND_FIELDS) do
        for _, spec in ipairs(specs) do KNOWN_COND[spec.key] = true end
    end
    -- A number held in its range.
    local function fit(t, specs)
        for _, spec in ipairs(specs) do
            local v = t[spec.key]
            if spec.kind == "number" and type(v) == "number" then
                t[spec.key] = math.max(spec.min or -spec.max, math.min(spec.max, math.floor(v)))
            end
        end
    end

    -- A condition with its members read by its type: what it takes out and what it puts back.
    local function settle_condition(cond)
        if not is_object(cond) then return cond end
        local out = copy(cond)
        local c_type = name_of(COND, out.type)
        if not c_type or c_type == "none" then out, c_type = {type = "named_card"}, "named_card" end
        out.type = c_type
        local specs, known = COND_FIELDS[c_type] or {}, {}
        for _, spec in ipairs(specs) do known[spec.key] = true end
        for key in pairs(out) do
            if key ~= "type" and not known[key] and KNOWN_COND[key] then out[key] = nil end
        end
        for _, spec in ipairs(specs) do
            if out[spec.key] ~= nil and read_member(out[spec.key], spec) == nil then out[spec.key] = nil end
            if out[spec.key] == nil and spec.required then out[spec.key] = FIRST[spec.kind]() end
        end
        fit(out, specs)
        return out
    end

    -- An effect made one the game takes: what no longer goes is taken out, what is missing is put back.
    local function settle(effect)
        local out = copy(effect)
        local when = name_of(WHEN, out.when) or "summon"
        local action = name_of(DO, out["do"])
        if not action or not can(action, when) then
            action = nil
            for _, name in ipairs(DO.names) do
                if can(name, when) then action = name break end
            end
        end
        out.when, out["do"] = when, action
        if action == "change_field" then
            out.target = nil
        else
            local target = out.target ~= nil and name_of(TARGET, out.target) or default_target(when, action)
            if not allowed(when, action, target) then target = any_target(when, action) end
            out.target = target ~= default_target(when, action) and target or nil
        end
        for _, key in ipairs(MEMBERS) do
            local kept = false
            for _, name in ipairs(KEPT[key]) do if name == action then kept = true end end
            if not kept then out[key] = nil end
        end
        local fighting = action == "battle_immunity" or action == "piercing"
        local mine = action == "piercing" and "defender_" or "attacker_"
        for _, prefix in ipairs({"attacker_", "defender_"}) do
            for _, key in ipairs(ATTACK_SIDE) do
                if not fighting or prefix ~= mine then out[prefix .. key] = nil end
            end
        end
        if not EACH_DO[action] then
            out.for_each = nil
        elseif is_object(out.for_each) then
            local each = copy(out.for_each)
            if name_of(EACH, each.whose) == nil or name_of(EACH, each.whose) == "all" then each.whose = nil end
            for _, key in ipairs({"type", "attribute"}) do
                if each[key] ~= nil and read_member(each[key], {kind = key}) == nil then each[key] = nil end
            end
            out.for_each = each
        end
        if when ~= "face_up" then
            out.conditions, out.condition_mode = nil, nil
        else
            if name_of(COND_MODE, out.condition_mode) ~= "any" then out.condition_mode = nil end
            if is_list(out.conditions) then
                local list = {}
                for i, cond in ipairs(out.conditions) do
                    if i <= MAX_COND then list[i] = settle_condition(cond) end
                end
                out.conditions = #list > 0 and list or nil
            else
                out.conditions = nil
            end
        end
        fit(out, ACTION_FIELDS[action] or {})
        -- The values the game needs for the effect to be one at all.
        if action == "boost" and (out.attack or 0) == 0 and (out.defense or 0) == 0 then out.attack = 1 end
        if (action == "heal" or action == "damage") and out.amount == nil then out.amount = 1 end
        if action == "magic" and read_member(out.card, {kind = "magic"}) == nil then out.card = MAGIC[1] end
        if action == "change_field" and field_value(out.field) == nil then out.field = 1 end
        if fighting then
            local mods = action == "piercing" and PIERCING_MOD or BATTLE_MOD
            if out.modifier ~= nil and name_of(mods, out.modifier) == nil then out.modifier = nil end
            if out.reset ~= nil and name_of(RESET, out.reset) == nil then out.reset = nil end
            for _, spec in ipairs(FIGHT_FIELDS) do
                local real = copy(spec)
                real.key = spec.key:gsub("%%s", mine)
                fit(out, {real})
            end
        end
        return out
    end

    -- A line of one member: what it is now, its choices or its bounds.
    local function member_line(t, spec, key, title)
        local line = {key = key or spec.key, title = title or TITLES[spec.key] or spec.key}
        local value, kind = t[spec.key], spec.kind
        if kind == "choice" then
            line.kind, line.value = "choice", name_of(spec.list, value) or spec.default or spec.list.names[1]
            line.choices = choices(spec.list)
        elseif kind == "number" then
            line.kind, line.min, line.max = "number", spec.min or -spec.max, spec.max
            line.value = read_member(value, spec) or spec.default or math.max(line.min, 0)
        elseif kind == "type" then
            line.kind, line.value, line.choices = "choice", type_value(value) or false, type_choices(not spec.required)
        elseif kind == "attribute" then
            line.kind, line.value = "choice", attribute_value(value) or false
            line.choices = attribute_choices(not spec.required)
        elseif kind == "card" or kind == "magic" then
            line.kind, line.value, line.cards = "card", card_value(value), spec.cards or MAGIC
        elseif kind == "field" then
            line.kind, line.value, line.choices = "choice", field_value(value) or 1, field_choices()
        elseif kind == "field_spell" then
            line.kind, line.value, line.choices = "choice", field_spell_value(value) or "any", choices(FIELD)
        end
        return line
    end

    -- The lines to show for an effect, in order: only what goes with its "when" and "do".
    function ME.fields(effect)
        local out = {}
        if not is_object(effect) then return out end
        local when = name_of(WHEN, effect.when) or "summon"
        local action = name_of(DO, effect["do"]) or "boost"
        out[#out + 1] = {key = "when", title = TITLES.when, kind = "choice", value = when, choices = choices(WHEN)}
        -- What the effect has may not go with its "when" (an older save, or a "when" just changed): the line
        -- then shows the first thing that does.
        local actions = {}
        for _, name in ipairs(DO.names) do
            if can(name, when) then actions[#actions + 1] = {value = name, label = DO.labels[DO.at[name]]} end
        end
        if not can(action, when) then action = actions[1].value end
        out[#out + 1] = {key = "do", title = TITLES["do"], kind = "choice", value = action, choices = actions}
        if action ~= "change_field" then
            local target = name_of(TARGET, effect.target) or default_target(when, action)
            if not allowed(when, action, target) then target = any_target(when, action) end
            -- No target at all goes with it (a combat heal of "all"): the line has nothing to offer.
            if target then
                local targets = {}
                for _, name in ipairs(TARGET.names) do
                    if allowed(when, action, name) then
                        targets[#targets + 1] = {value = name, label = TARGET.labels[TARGET.at[name]]}
                    end
                end
                out[#out + 1] = {key = "target", title = TITLES.target, kind = "choice", value = target,
                                choices = targets}
            end
        end
        for _, spec in ipairs(ACTION_FIELDS[action] or {}) do out[#out + 1] = member_line(effect, spec) end
        if action == "battle_immunity" or action == "piercing" then
            local piercing = action == "piercing"
            local mods = piercing and PIERCING_MOD or BATTLE_MOD
            out[#out + 1] = {key = "modifier", title = TITLES.modifier, kind = "choice",
                            value = name_of(mods, effect.modifier) or "always", choices = choices(mods)}
            for _, spec in ipairs(FIGHT_FIELDS) do
                local real = copy(spec)
                real.key = spec.key:gsub("%%s", piercing and "defender_" or "attacker_")
                out[#out + 1] = member_line(effect, real)
            end
        end
        if EACH_DO[action] then
            local each = is_object(effect.for_each) and effect.for_each or {}
            out[#out + 1] = {key = "for_each.whose", title = TITLES.for_each_whose, kind = "choice",
                            value = name_of(EACH, each.whose) or "all", choices = each_choices()}
            for _, key in ipairs({"type", "attribute"}) do
                out[#out + 1] = member_line(each, {key = key, kind = key}, "for_each." .. key,
                                           TITLES["for_each_" .. key])
            end
        end
        if when == "face_up" then
            local conds = ME.conditions(effect)
            out[#out + 1] = {key = "conditions", title = TITLES.conditions, kind = "conditions", value = conds,
                            max = MAX_COND, choices = COND_TYPE_CHOICES}
            if #conds > 0 then
                out[#out + 1] = {key = "condition_mode", title = TITLES.condition_mode, kind = "choice",
                                value = name_of(COND_MODE, effect.condition_mode) or "all",
                                choices = choices(COND_MODE)}
            end
        end
        return out
    end

    -- The lines of one condition.
    function ME.condition_fields(cond)
        local out = {}
        if not is_object(cond) then return out end
        local c_type = name_of(COND, cond.type)
        if not c_type or c_type == "none" then c_type = "named_card" end
        out[1] = {key = "type", title = TITLES.card_type, kind = "choice", value = c_type,
                  choices = COND_TYPE_CHOICES}
        for _, spec in ipairs(COND_FIELDS[c_type] or {}) do out[#out + 1] = member_line(cond, spec) end
        return out
    end

    -- A new effect, and a new condition: what the editor opens.
    function ME.new() return setmetatable({when = "summon", ["do"] = "boost", attack = 500}, {__order = ORDER}) end
    function ME.new_condition() return {type = "named_card", card = MAGIC[1]} end
    -- Its conditions, as a list (empty when it has none).
    function ME.conditions(effect)
        local out = {}
        if is_list(effect and effect.conditions) then
            for i, cond in ipairs(effect.conditions) do out[i] = cond end
        end
        return out
    end

    -- The effect with one member set (false or nil takes it out), and the rest made to go with it.
    function ME.set(effect, key, value)
        local out = copy(effect)
        local outer, inner = key:match("^(.-)%.(.+)$")
        if key == "for_each.whose" and value == false then
            out.for_each = nil -- "Once": the effect happens once, with no counting
        elseif outer then
            local t = is_object(out[outer]) and copy(out[outer]) or {}
            t[inner] = value ~= false and value or nil
            out[outer] = next(t) ~= nil and t or nil
        elseif key == "conditions" then
            local list = {}
            if is_list(value) then
                for i, cond in ipairs(value) do list[i] = settle_condition(cond) end
            end
            out.conditions = #list > 0 and list or nil
        else
            out[key] = value ~= false and value or nil
        end
        return settle(out)
    end
    function ME.condition_set(cond, key, value)
        local out = copy(is_object(cond) and cond or {})
        out[key] = value ~= false and value or nil
        return settle_condition(out)
    end

    -- Words ------------------------------------------------------------------------------------------------
    -- These follow the Python's describe line for line, the members' raw values and all.
    local function comparison(op, amount, what)
        if op == "<" then return "lower " .. what .. " than " .. str(amount) end
        if op == "<=" then return what .. " <= " .. str(amount) end
        if op == ">=" then return what .. " >= " .. str(amount) end
        if op == "==" then return what .. " equal to " .. str(amount) end
        return "higher " .. what .. " than " .. str(amount)
    end
    local function first_of(t, keys, otherwise)
        for _, key in ipairs(keys) do if t[key] ~= nil then return t[key] end end
        return otherwise
    end
    local function for_each_words(each)
        if not is_object(each) then return "" end
        local which = ""
        for _, key in ipairs({"attribute", "type"}) do
            if each[key] ~= nil then which = which == "" and str(each[key]) or which .. " " .. str(each[key]) end
        end
        if each.type == nil then which = which ~= "" and which .. " monster" or "monster" end
        local whose = each.whose or "all"
        local field = EACH.at[whose] and EACH_FIELDS[EACH.at[whose]] or str(whose)
        return " for each face-up " .. which .. " on " .. field
    end
    local function condition_words(cond, card_name)
        if not is_object(cond) then return "" end
        local c_type, at = cond.type, cond
        if c_type == "named_card" then
            local whose = cond.whose or "all"
            return (cond.card and card_name(cond.card) or "Card") .. " is on " ..
                   (EACH.at[whose] and EACH_FIELDS[EACH.at[whose]] or str(whose))
        end
        if c_type == "stat_threshold" then
            return upper(cond.stat or "atk") .. " " .. str(cond.comparison or cond.op or ">=") .. " " ..
                   str(cond.value or 0)
        end
        if c_type == "lowest_atk" then return "lowest ATK on field" end
        if c_type == "highest_atk" then return "highest ATK on field" end
        if c_type == "fewer_monsters" then return "you control fewer monsters than opponent" end
        if c_type == "more_monsters" then return "you control more monsters than your opponent" end
        if c_type == "lower_lp" or c_type == "lp_lower" or c_type == "fewer_lp" then
            return "your LP is lower than opponent's"
        end
        if c_type == "higher_lp" or c_type == "lp_higher" or c_type == "more_lp" then
            return "your LP is higher than opponent's"
        end
        if c_type == "control_stat" then
            return (cond.presence == "not_control" and "you do not control" or "you control") ..
                   (cond.scope == "other" and " another" or " a") .. " monster with " ..
                   upper(cond.stat or "atk") .. " " .. str(cond.comparison or cond.op or ">=") .. " " ..
                   str(cond.value or 0)
        end
        if c_type == "control_level" then
            local p = cond.presence == "not_control" and "you do not control" or "you control"
            local sc = cond.scope == "other" and " another" or " a"
            local op = cond.comparison or cond.op or "=="
            local val = cond.level ~= nil and cond.level or (cond.value or 1)
            if op == "==" or op == "=" then return p .. sc .. " Level " .. str(val) .. " monster" end
            return p .. sc .. " Level " .. str(op) .. " " .. str(val) .. " monster"
        end
        if c_type == "control_type" or c_type == "control_attribute" then
            local p = cond.presence == "not_control" or cond.presence == "not_present"
            local name
            if c_type == "control_type" then
                local raw = cond.card_type or cond.monster_type
                if raw == nil then
                    raw = (cond.type ~= nil and not COND.at[cond.type]) and cond.type or "Dragon"
                end
                name = str(raw)
            else
                name = upper(cond.attribute or "LIGHT")
            end
            local whose, only = cond.whose or cond.field or "own", cond.mode == "only"
            if whose == "opponent" then
                if only then
                    return (p and "the opponent does not only control " or "the opponent only controls ") ..
                           name .. " monsters"
                end
                return (p and "no " or "a ") .. name .. " monster is present on opponent's field"
            elseif whose == "all" or whose == "both" then
                if only then
                    return (p and "the field does not only contain " or "the field only contains ") ..
                           name .. " monsters"
                end
                return (p and "no " or "a ") .. name .. " monster is present on the field"
            end
            local sc = cond.scope == "other" and " other" or ""
            if only then
                return (p and "you do not only control" or "you only control") .. sc .. " " .. name .. " monsters"
            end
            return (p and "you do not control" or "you control") ..
                   (cond.scope == "other" and " another" or " a") .. " " .. name .. " monster"
        end
        if c_type == "field_spell" then
            local fld = cond.field ~= nil and cond.field or "any"
            local is_active = (cond.presence or "active") ~= "not_active"
            local label = FIELD.at[fld] and FIELD.labels[FIELD.at[fld]] or str(fld)
            if fld == "any" then return is_active and "a field spell is active" or "no field spell is active" end
            return is_active and label .. " is active" or label .. " is not active"
        end
        return str(c_type .. (at and "" or ""))
    end
    local function conditions_words(effect, card_name)
        local conds = effect.conditions
        if not conds then return "" end
        local connector = (effect.condition_mode or "all") == "all" and " and " or " or "
        local texts = {}
        for _, cond in ipairs(conds) do
            if is_object(cond) then
                local words = condition_words(cond, card_name)
                if words ~= "" then texts[#texts + 1] = words end
            end
        end
        if #texts == 0 then return "" end
        return " (if " .. table.concat(texts, connector) .. ")"
    end

    -- An effect or a condition with its names as the game spells them ("Face Up" is "face_up"), its types and attributes by
    -- name and its card by number: what the words are made of, whatever way the file has them.
    local VOCS = {when = WHEN, ["do"] = DO, target = TARGET, reset = RESET, condition_mode = COND_MODE, whose = EACH, stat = STATS,
                  op = OPS, mode = TYPE_MODE, scope = SCOPE}
    local function spelled(t, voc_of)
        local out = {}
        for key, value in pairs(t) do
            local voc, last = voc_of[key] or VOCS[key], type(key) == "string" and key:match("([a-z]+)$")
            if voc then value = name_of(voc, value) or value
            elseif key == "card" then value = card_value(value) or value
            elseif last == "type" and key ~= "type" or key == "type" and not voc_of.condition then
                value = names.types and names.types[type_value(value)] or value
            elseif last == "attribute" then value = names.attributes and names.attributes[attribute_value(value)] or value
            elseif last == "stat" or last == "op" then value = name_of(last == "op" and OPS or STATS, value) or value end
            out[key] = value
        end
        return out
    end
    local function spelled_condition(cond)
        local kind = name_of(COND, cond.type)
        return spelled(cond, {condition = true, type = COND, presence = kind == "field_spell" and FIELD_STATUS or PRESENCE,
                              field = kind == "field_spell" and FIELD or nil})
    end
    local function spelled_effect(effect)
        local out = spelled(effect, {modifier = name_of(DO, effect["do"]) == "piercing" and PIERCING_MOD or BATTLE_MOD})
        if is_object(out.for_each) then out.for_each = spelled(out.for_each, {}) end
        if is_list(out.conditions) then
            local conds = {}
            for i, cond in ipairs(out.conditions) do conds[i] = is_object(cond) and spelled_condition(cond) or cond end
            out.conditions = conds
        end
        return out
    end

    -- One line in English, as monster_effects.py describe says it. Of one the game leaves out, only what it would do.
    function ME.words(effect)
        if not is_object(effect) then return "Not an effect" end
        if ME.problem(effect) then
            local action = name_of(DO, effect["do"])
            return action and DO.labels[DO.at[action]] or type(effect["do"]) == "string" and effect["do"] or "Nothing the game knows"
        end
        effect = spelled_effect(effect)
        local card_name = env.card_name or function(id) return "#" .. str(id) end
        local do_ = effect["do"]
        local each = for_each_words(effect.for_each)
        local conds = conditions_words(effect, card_name)
        if do_ == "destroy_both" then return "Its battles destroy both monsters" .. conds end
        if do_ == "destroy_both_non_battle_immune" then
            return "Its battles destroy both monsters, unless immune" .. conds
        end
        if do_ == "multiple_attacks" then return "Attacks " .. str(effect.amount) .. " times a turn" .. conds end
        if do_ == "battle_immunity" or do_ == "piercing" then
            local piercing = do_ == "piercing"
            local mods = piercing and PIERCING_MOD or BATTLE_MOD
            local mod = mods.at[effect.modifier] and effect.modifier or "always"
            local p = piercing and "defender_" or "attacker_"
            local function pick(keys, otherwise) return first_of(effect, keys, otherwise) end
            local function side(key) return pick({p .. key, "target_" .. key, "attacker_" .. key}, nil) end
            local attack = piercing and "Inflicts piercing damage" or "Cannot be destroyed by battle"
            if mod == "first_attacked" or mod == "destroyed_after_2_attacks" or
               mod == "destroyed_after_3_attacks" then
                local reset = effect.reset ~= nil and effect.reset or "turn"
                if reset == "summon" then reset = "copy" end
                local scope = reset == "turn" and "this turn" or (reset == "duel" and "this duel" or "this card copy")
                local how = mod == "first_attacked" and "the first time attacked"
                    or (mod == "destroyed_after_2_attacks" and "after two attacks" or "after three attacks")
                return "Cannot be destroyed by battle " .. how .. " (" .. scope .. ")" .. conds
            end
            if mod == "attacked_by_type" or mod == "attacks_type" then
                return attack .. (piercing and " when attacking a " or " if attacked by a ") ..
                       str(side("type") or "monster") .. " monster" .. conds
            end
            if mod == "attacked_by_attribute" or mod == "attacks_attribute" then
                return attack .. (piercing and " when attacking a " or " if attacked by a ") ..
                       str(side("attribute") or "") .. " monster" .. conds
            end
            if mod == "attacked_by_stat" or mod == "attacks_stat" then
                local op = pick({p .. "stat_op", "target_stat_op", "attacker_stat_op", "comparison", "op"}, ">")
                return attack .. (piercing and " when attacking a monster with " or " if attacked by a monster with ")
                    .. comparison(op, pick({p .. "amount", "target_amount", "attacker_amount"}, 0),
                                  upper(side("stat") or "atk")) .. conds
            end
            if mod == "attacked_by_level" or mod == "attacks_level" then
                local op = pick({p .. "level_op", "target_level_op", "attacker_level_op", "comparison", "op"}, ">")
                return attack .. (piercing and " when attacking a monster with " or " if attacked by a monster with ")
                    .. comparison(op, pick({p .. "level", "target_level", "attacker_level"}, 1), "Level") .. conds
            end
            if mod == "attacked_by_monster" or mod == "attacks_monster" then
                local parts = {}
                local a, t = side("attribute"), side("type")
                if a then parts[#parts + 1] = str(a) end
                if t then parts[#parts + 1] = str(t) end
                local crit = #parts > 0 and table.concat(parts, " ") or "monster"
                local extra = {}
                local stat, amount = side("stat"), pick({p .. "amount", "target_amount", "attacker_amount"}, nil)
                if amount ~= nil then stat = stat or "atk" end -- as the game takes it (monster_effects.c)
                if stat and amount ~= nil then
                    local op = pick({p .. "stat_op", "target_stat_op", "attacker_stat_op", "comparison", "op"}, ">")
                    extra[#extra + 1] = comparison(op, amount, upper(stat))
                end
                local level = side("level")
                if level ~= nil then
                    local op = pick({p .. "level_op", "target_level_op", "attacker_level_op", "comparison", "op"},
                                    ">")
                    extra[#extra + 1] = comparison(op, level, "Level")
                end
                local with = #extra > 0 and " with " .. table.concat(extra, " and ") or ""
                return attack .. (piercing and " when attacking a " or " if attacked by a ") .. crit .. with .. conds
            end
            return attack .. conds
        end
        if do_ == "magic" then return card_name(effect.card) .. " (its effect)" .. conds end
        if do_ == "heal" then return "Its owner gains " .. str(effect.amount) .. " LP" .. each .. conds end
        if do_ == "damage" then return "The opponent loses " .. str(effect.amount) .. " LP" .. each .. conds end
        if do_ == "change_field" then return "Change the field to " .. str(effect.field) end
        local target = effect.target ~= nil and effect.target or default_target(effect.when, do_)
        local who = TARGET.at[target] and TARGET.labels[TARGET.at[target]] or str(target)
        local which = {}
        for _, key in ipairs({"attribute", "type"}) do
            if effect[key] ~= nil then which[#which + 1] = str(effect[key]) end
        end
        if #which > 0 then who = who .. " (" .. table.concat(which, " ") .. " only)" end
        if do_ == "destroy" then return "Destroy " .. who:sub(1, 1):lower() .. who:sub(2) .. conds end
        local stats = {}
        for _, pair in ipairs({{"attack", "ATK"}, {"defense", "DEF"}}) do
            local v = effect[pair[1]]
            if type(v) == "number" and v ~= 0 then stats[#stats + 1] = string.format("%+d", v) .. " " .. pair[2] end
        end
        local lasting = effect.when == "combat" and " for the battle" or ""
        return who .. ": " .. table.concat(stats, " ") .. each .. lasting .. conds
    end
    ME.MAX, ME.MAX_CONDITIONS = MAX, MAX_COND
    function ME.condition_words(cond)
        if not is_object(cond) or not name_of(COND, cond.type) then return "Not a condition" end
        return condition_words(spelled_condition(cond), env.card_name or function(id) return "#" .. str(id) end)
    end
    return ME
end
