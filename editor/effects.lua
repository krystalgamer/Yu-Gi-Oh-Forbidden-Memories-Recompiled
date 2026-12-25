-- What a monster does on the field ("monster_effects"): the card's effects, the lines of one, and the conditions of one. What
-- an effect may hold is monster_effects.lua's to say; here it is drawn and pressed.
--
-- It is a stack of panes, the last one open: {kind = "effects"|"lines"|"conditions"|"choice"|"number"|"card", effect = which
-- of the list, cond = which of its conditions, line = the line of them being given a value, row = the row lit}. Each is a list
-- of rows, so that a phone, which shows four, scrolls it. What they show is read from the project at each draw.
return function(app)
    local ui, w = app.ui, app.w
    local make_rules = ui.include("monster_effects.lua")
    local panes, id, rules, typed, search = {}, nil, nil, nil, ""
    local effects = {}

    local function letters(text) return (tostring(text):lower():gsub("[^a-z0-9]", "")) end
    local function named(names, value)
        for number, name in pairs(names) do
            if number == value or type(value) == "string" and letters(name) == letters(value) then return number end
        end
    end

    local function rules_now()
        local project = app.project
        if not rules or rules.project ~= project then
            rules = make_rules(app.names, {
                card = function(value) return project:number_of(value) end,
                card_name = function(card) return project:disc(card) and project:disc(card).name or tostring(card) end,
                type = function(value)
                    local number = named(app.names.types, value)
                    return number and number < app.names.first_magic and number or nil
                end,
                attribute = function(value) return named(app.names.attributes, value) end,
            })
            rules.project = project
        end
        return rules
    end

    local function list() return app.project:monster_effects(id) or {} end
    local function put(items)
        app.project:set(id, "monster_effects", #items > 0 and setmetatable(items, {__list = true}) or nil)
    end

    local function top() return panes[#panes] end
    local function push(pane)
        typed, search = nil, ""
        panes[#panes + 1] = pane
        w:keys_to("fx_rows")
        w:scroll_to("fx_rows", pane.row or 1)
    end
    local function pop()
        typed, search = nil, ""
        panes[#panes] = nil
        if top() then
            w:keys_to("fx_rows")
            w:scroll_to("fx_rows", top().row or 1)
        end
    end

    -- The items a pane of them works on, the card's effects or an effect's conditions, and what puts them back.
    local function conditions(pane) return rules_now().conditions(list()[pane.effect]) end
    local function items_of(pane) return pane.kind == "effects" and list() or conditions(pane) end
    local function put_effect(at, effect)
        local items = {table.unpack(list())}
        items[at] = effect
        put(items)
    end
    local function put_items(pane, items)
        if pane.kind == "effects" then return put(items) end
        put_effect(pane.effect, rules_now().set(list()[pane.effect], "conditions", items))
    end

    local function lines_of(pane)
        if pane.cond then return rules_now().condition_fields(conditions(pane)[pane.cond]) end
        return rules_now().fields(list()[pane.effect])
    end
    local function set_line(pane, key, value)
        if not pane.cond then return put_effect(pane.effect, rules_now().set(list()[pane.effect], key, value)) end
        local items = {table.unpack(conditions(pane))}
        items[pane.cond] = rules_now().condition_set(items[pane.cond], key, value)
        put_effect(pane.effect, rules_now().set(list()[pane.effect], "conditions", items))
    end

    local function card_text(card) return card and string.format("%03d  %s", card, app.project:disc(card).name) or "None" end
    local function line_text(line)
        if line.kind == "conditions" then return #line.value > 0 and tostring(#line.value) or "None" end
        if line.kind == "card" then return card_text(line.value) end
        for _, choice in ipairs(line.choices or {}) do if choice.value == line.value then return choice.label end end
        return tostring(line.value)
    end

    -- The line whose value is being given, as it is now.
    local function given(pane)
        for _, line in ipairs(lines_of(pane)) do if line.key == pane.line then return line end end
    end

    local function cards_of(line)
        return line.cards or app.project:ranked(yfm.cards.count, function(card) return app.project:disc(card).name end, search)
    end

    -- The rows of a pane: how many, the text and the right text of each.
    local function rows_of(pane)
        if pane.kind == "effects" then
            local items = list()
            return #items, function(i)
                local when = rules_now().fields(items[i])[1]
                return rules_now().words(items[i]),
                    rules_now().problem(items[i]) and "the game leaves it out" or when and line_text(when) or nil
            end
        elseif pane.kind == "conditions" then
            local items = conditions(pane)
            return #items, function(i) return rules_now().condition_words(items[i]) end
        elseif pane.kind == "lines" then
            local lines = lines_of(pane)
            return #lines, function(i) return lines[i].title, line_text(lines[i]) end
        end
        local line = given(pane)
        if pane.kind == "choice" then return #line.choices, function(i) return line.choices[i].label end end
        local cards = cards_of(line)
        return #cards, function(i) return card_text(cards[i]) end
    end

    local TITLES = {effects = "What it does on the field", conditions = "Only while"}
    local function title_of(pane)
        if TITLES[pane.kind] then return TITLES[pane.kind] end
        if pane.kind == "lines" then
            return pane.cond and rules_now().condition_words(conditions(pane)[pane.cond]) or rules_now().words(list()[pane.effect])
        end
        return given(pane).title
    end

    -- --- what the card's screen asks ------------------------------------------

    function effects.open(card) panes, id = {}, card push({kind = "effects", row = 1}) end
    function effects.is_open() return #panes > 0 end
    function effects.shut() panes, typed, search = {}, nil, "" end
    function effects.back()
        if #panes == 0 then return false end
        pop()
        return true
    end

    -- What the card's button says of them.
    function effects.said(card)
        local items = app.project:monster_effects(card)
        if not items then return "No effects" end
        if #items == 0 then return "No effects, whatever another mod gives" end
        return #items == 1 and rules_now().words(items[1]) or #items .. " effects"
    end

    -- --- drawing ---------------------------------------------------------------

    local function draw_buttons(x, y, width, gap, buttons)
        local each = (width - (#buttons - 1) * gap) // #buttons
        for i, button in ipairs(buttons) do
            w:button(button[1], x + (i - 1) * (each + gap), y, each, button[2], {disabled = button[3]})
        end
    end

    function effects.draw(x, y, width, height)
        while top().line and not given(top()) do pop() end -- its line is gone with what it went with
        local u, pane = ui.unit, top()
        local gap = 8 * u
        local button = ui.text_width("Done") + 24 * u
        local writes = pane.kind == "number" or pane.kind == "card" and not given(pane).cards
        local label = writes and width // 2 or width - button - gap
        w:label(x, y, label, title_of(pane))
        if pane.kind == "number" then
            local line = given(pane)
            w:field("fx_number", x + label, y, width - label - button - gap, typed or tostring(line.value),
                    {digits = true, signed = line.min < 0, max = 6})
        elseif writes then
            w:field("fx_search", x + label, y, width - label - button - gap, search, {max = 30, keeps = true, placeholder = "A name or number"})
        end
        w:button("fx_done", x + width - button, y, button, "Done")
        if pane.kind == "number" then
            local line = given(pane)
            w:label(x, y + w.row + gap, width, line.min .. " to " .. line.max, app.colors.muted)
            return
        end
        y, height = y + w.row + gap, height - w.row - gap
        local items = (pane.kind == "effects" or pane.kind == "conditions") and items_of(pane)
        if items then height = height - w.row - gap end
        local count, text = rows_of(pane)
        pane.row = count > 0 and math.max(1, math.min(pane.row or 1, count)) or nil
        w:list("fx_rows", x, y, width, height, count, text, pane.row)
        if not items then return end
        if count == 0 then
            local none = pane.kind == "effects" and app.project:monster_effects(id) ~= nil
            w:label(x + gap, y, width - 2 * gap, pane.kind == "conditions" and "Always: it has no condition" or
                    none and "None, whatever another mod gives it" or "None of this mod's", app.colors.muted)
        end
        y = y + height + gap
        local most = pane.kind == "effects" and rules_now().MAX or rules_now().MAX_CONDITIONS
        local buttons = {{"fx_add", "Add", count >= most}}
        if count > 0 or pane.kind == "conditions" then
            buttons[2] = {"fx_change", "Change", count == 0}
            buttons[3] = {"fx_up", "Up", count == 0 or pane.row == 1}
            buttons[4] = {"fx_down", "Down", count == 0 or pane.row == count}
            buttons[5] = {"fx_remove", "Remove", count == 0}
        else
            local none = app.project:monster_effects(id) ~= nil
            buttons[2] = {none and "fx_leave" or "fx_none", none and "Leave another mod's" or "None at all"}
        end
        draw_buttons(x, y, width, gap, buttons)
    end

    -- --- what is pressed -------------------------------------------------------

    -- A row opened: an item's lines, or what gives a line its value.
    local function open_row(pane, at)
        if pane.kind == "effects" then return push({kind = "lines", effect = at}) end
        if pane.kind == "conditions" then return push({kind = "lines", effect = pane.effect, cond = at}) end
        local line = lines_of(pane)[at]
        if line.kind == "conditions" then return push({kind = "conditions", effect = pane.effect, row = 1}) end
        local row
        for i, choice in ipairs(line.choices or {}) do if choice.value == line.value then row = i end end
        for i, card in ipairs(line.cards or {}) do if card == line.value then row = i end end
        push({kind = line.kind, effect = pane.effect, cond = pane.cond, line = line.key, row = row})
        if line.kind == "number" then w:focus("fx_number", true) end
    end

    local function row_pressed(pane, action)
        local lit = pane.row == action.row
        pane.row = action.row
        if pane.kind == "choice" or pane.kind == "card" then
            local line = given(pane)
            if pane.kind == "choice" then set_line(pane, pane.line, line.choices[action.row].value)
            else set_line(pane, pane.line, cards_of(line)[action.row]) end
            if not action.keys then pop() end -- a press is the choice made; the keys go on moving
        elseif action.keys then return
        elseif pane.kind == "lines" or lit then open_row(pane, action.row) end
    end

    local function move(pane, by)
        local items = {table.unpack(items_of(pane))}
        local at = pane.row
        if not items[at] or not items[at + by] then return end
        items[at], items[at + by] = items[at + by], items[at]
        put_items(pane, items)
        pane.row = at + by
        w:scroll_to("fx_rows", pane.row)
    end

    function effects.act(action)
        local pane, key = top(), action.id
        if not pane or key:sub(1, 3) ~= "fx_" then return false end
        if key == "fx_done" then pop()
        elseif key == "fx_rows" then row_pressed(pane, action)
        elseif key == "fx_search" then
            if action.kind == "change" then search, pane.row = action.text, 1 end
        elseif key == "fx_number" then
            local line, number = given(pane), math.tointeger(tonumber(action.text))
            if number and number >= line.min and number <= line.max then set_line(pane, pane.line, number) end
            typed = action.kind == "change" and action.text or nil
        elseif key == "fx_add" then
            local items = {table.unpack(items_of(pane))}
            items[#items + 1] = pane.kind == "effects" and rules_now().new() or rules_now().new_condition()
            put_items(pane, items)
            pane.row = #items
            open_row(pane, pane.row)
        elseif key == "fx_change" then open_row(pane, pane.row)
        elseif key == "fx_up" then move(pane, -1)
        elseif key == "fx_down" then move(pane, 1)
        elseif key == "fx_remove" then
            local items = {table.unpack(items_of(pane))}
            table.remove(items, pane.row)
            put_items(pane, items)
            pane.row = math.max(1, math.min(pane.row, #items))
        elseif key == "fx_none" then app.project:set(id, "monster_effects", setmetatable({}, {__list = true}))
        elseif key == "fx_leave" then app.project:set(id, "monster_effects", nil) end
        return true
    end

    return effects
end
