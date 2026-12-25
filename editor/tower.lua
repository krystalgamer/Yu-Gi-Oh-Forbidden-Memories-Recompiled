-- The tower of the mod open: the tower and its floors on the left, the fields of one chosen on the right, and over
-- them what the game leaves out. What they are is tower_rules.lua's to say.
return function(app)
    local ui, w = app.ui, app.w
    local Tower = ui.include("tower_rules.lua")
    local Numbers = ui.include("numbers.lua")
    local at, row, open, chosen, adding, search, found, typed = 0, 1, nil, nil, nil, "", {}, nil
    local deck_open, chips_open, cards_open = false, false, false
    local screen = {}

    local function floor() return Tower.floors(app.project)[at] end
    local function shut()
        open, chosen, adding, typed, deck_open, chips_open, cards_open = nil, nil, nil, nil, false, false, false
    end
    function screen.shown()
        at, row, search, found = 0, 1, "", {}
        shut()
        local first = app.start_floor()
        if first and Tower.floors(app.project)[first] then
            at = first
            w:scroll_to("tower_rows", at + 1) -- the tower itself is the first row
            app.message = "Floor " .. at .. " is on the screen."
        end
    end
    function screen.back()
        if adding then adding = false return true end
        if not open and not deck_open and not chips_open and not cards_open then return false end
        shut()
        w:scroll_to("tower_lines", row)
        return true
    end

    -- The fields of the tower (at 0) or of a floor, and what a floor has besides.
    local function lines()
        local out = {}
        for _, field in ipairs(at == 0 and Tower.FIELDS or Tower.FLOOR_FIELDS) do out[#out + 1] = {field = field} end
        for _, own in ipairs(at > 0 and {{deck = true}, {chips = true}, {cards = true}} or {}) do out[#out + 1] = own end
        return out
    end
    local function said(field)
        local value, own = Tower.get(at == 0 and app.project:member("tower") or floor(), field)
        if field.key == "drops" and Tower.is_player(value) then return "As the player set", own end
        if type(value) == "table" then return "Conditions (kept)", own end
        if value == nil then return field.none or "None", own end
        local side = not own and field.key:match("^life_points%.(%a+)$")
        if side then -- the mod's own "limits" (the Values tab) come before the disc's 8000
            local entry = floor()
            value = Numbers.starting_life(app.project, type(entry) == "table" and app.project:opponent_of(entry.duelist) or nil, side)
        end
        if field.kind == "duelist" then
            local who = app.project:opponent_of(value)
            return who and app.project:opponent_name(who) or tostring(value), own
        end
        for _, choice in ipairs(field.choices or {}) do if choice[1] == value then return choice[2], own end end
        return tostring(value), own
    end
    local function put(field, value)
        Tower.set(app.project, at, field.key, value)
    end

    local function draw_line(x, y, room, gap, field)
        local u = ui.unit
        local button = ui.text_width("Done") + 24 * u
        local value, own = said(field)
        w:label(x, y, room - button - gap, field.title)
        w:button("tower_done", x + room - button, y, button, "Done")
        y = y + w.row + gap
        if ui.touch > 0 and w:focused() == "tower_value" then y = y - w.row - gap end -- above a finger's keyboard
        local theirs = value == "As the player set"
        w:field("tower_value", x, y, room - button - gap, typed or own and not theirs and tostring(value) or "",
                {digits = field.kind ~= "text", max = field.max or 6, placeholder = tostring(value)})
        if field.key == "drops" then
            local wide = ui.text_width("As the player set") + 24 * u
            w:button("tower_player", x, y + w.row + gap, wide, "As the player set", {disabled = theirs})
        elseif field.kind == "number" then
            local text = string.format("%d to %d; empty for %s", field.low, field.high, own and "the usual" or value)
            w:label(x, y + w.row + gap, room, text, app.colors.muted)
        end
        if field.key == "name" then
            w:label(x, y + w.row + gap, room, "Another name starts the climbs of its players over", app.colors.muted)
        end
    end

    -- A search's rows: the opponents' (with their numbers) or the cards', the mod's own without a number.
    local function found_text(who)
        if type(who) ~= "number" then return who end
        if adding == "duelist" then return string.format("%03d  %s", who, app.project:opponent_name(who)) end
        if who > app.project.game.count then return "+  " .. app.project:card_name(who) end
        return string.format("%03d  %s", who, app.project:card_name(who))
    end

    -- A card's row in a list: "+  Name" for one the mod adds, its number and name for a disc card.
    local function card_text(id, name)
        if not id then return tostring(name) end
        if id > app.project.game.count then return "+  " .. tostring(name) end
        return string.format("%03d  ", id) .. tostring(name)
    end

    local function draw_found(x, y, room, height, gap)
        local cancel = ui.text_width("Cancel") + 24 * ui.unit
        w:field("tower_search", x, y, room - cancel - gap, search,
                {max = 30, keeps = true, placeholder = "A name or number"})
        w:button("tower_cancel", x + room - cancel, y, cancel, "Cancel")
        y = y + w.row + gap // 2
        w:list("tower_found", x, y, room, math.max(height - y - gap, w.row), #found, function(i)
            return found_text(found[i])
        end, #found > 0 and 1 or nil)
    end

    local function as_list(deck)
        local meta = type(deck) == "table" and getmetatable(deck)
        return type(meta) == "table" and meta.__list == true
    end

    -- A floor's deck: a card's copies, the cards added from the disc, and the total.
    local function draw_deck(x, y, room, height, gap)
        local u, entry = ui.unit, floor()
        local cards, total, broken = Tower.deck(app.project, entry)
        local deck = type(entry) == "table" and entry.deck or nil
        local written = as_list(deck)
        local button, tag = (room - 3 * gap) // 4, ui.text_width("Copies") + 8 * u
        local copies
        for _, card in ipairs(cards) do if chosen and card.id == chosen then copies = card.copies end end
        w:label(x, y, tag, "Copies", app.colors.muted)
        w:field("tower_copies", x + tag, y, button - tag, chosen and (typed or tostring(copies or 0)) or "",
                {digits = true, max = 2, placeholder = "Pick"})
        w:button("tower_card", x + button + gap, y, button, "Add a card", {disabled = written})
        w:button("tower_out", x + 2 * (button + gap), y, button, "Take out", {disabled = written or not copies})
        w:button("tower_done", x + 3 * (button + gap), y, button, "Done")
        y = y + w.row + gap // 2
        local text = deck == nil and "The opponent's own" or string.format("%d of %d cards", total, Tower.DECK)
        if broken then text = text .. "   Wrong: " .. broken end
        w:label(x, y, room, text, app.colors.muted)
        y = y + w.row + gap // 2
        if written then
            w:label(x, y, room, "Written as a list: only a text editor changes it", app.colors.muted)
            y = y + w.row + gap // 2
        end
        local lit
        for i, card in ipairs(cards) do if chosen and card.id == chosen then lit = i end end
        w:list("tower_deck", x, y, room, math.max(height - y - gap, w.row), #cards, function(i)
            local card = cards[i]
            return card_text(card.id, card.name), tostring(card.copies)
        end, lit)
    end

    -- The first win's starchips: a number, or none.
    local function draw_chips(x, y, room, gap)
        local chips = Tower.reward(app.project, floor())
        local button = ui.text_width("Done") + 24 * ui.unit
        w:label(x, y, room - button - gap, "Starchips, first win")
        w:button("tower_done", x + room - button, y, button, "Done")
        y = y + w.row + gap
        if ui.touch > 0 and w:focused() == "tower_chips" then y = y - w.row - gap end -- above a finger's keyboard
        w:field("tower_chips", x, y, room - button - gap, typed or chips ~= nil and tostring(chips) or "",
                {digits = true, max = 6, placeholder = "None"})
        w:label(x, y + w.row + gap, room, "0 to 999999; empty for none", app.colors.muted)
    end

    -- The first win's cards: given and taken away.
    local function draw_cards(x, y, room, height, gap)
        local button, cards = (room - 2 * gap) // 3, select(2, Tower.reward(app.project, floor()))
        w:button("tower_card", x, y, button, "Add a card")
        w:button("tower_out", x + button + gap, y, button, "Take out", {disabled = not chosen})
        w:button("tower_done", x + 2 * (button + gap), y, button, "Done")
        y = y + w.row + gap // 2
        w:list("tower_reward", x, y, room, math.max(height - y - gap, w.row), #cards, function(i)
            local card = cards[i]
            return card_text(card.id, card.name)
        end, chosen)
    end

    function screen.draw(top, width, height)
        local gap = 12 * ui.unit
        local left = width * 3 // 8
        top = top + gap
        local floors = Tower.floors(app.project)
        if at > #floors then at = #floors shut() end
        local button = (left - 3 * gap) // 4
        for i, each in ipairs({{"tower_new", "New"}, {"tower_copy", "Copy", at == 0}, {"tower_up", "Up", at <= 1},
                              {"tower_remove", "Remove", at == 0}}) do
            w:button(each[1], gap + (i - 1) * (button + gap // 2), top, button, each[2], {disabled = each[3]})
        end
        local y = top + w.row + gap // 2
        w:list("tower_rows", gap, y, left - gap, height - y - gap, #floors + 1, function(i)
            if i == 1 then return "The tower" end
            local problem = Tower.problem(app.project, floors[i - 1])
            local who = Tower.get(floors[i - 1], Tower.FLOOR_FIELDS[1])
            local id = app.project:opponent_of(who)
            local name = who == nil and "None" or id and app.project:opponent_name(id) or tostring(who)
            return i - 1 .. "  " .. name, problem and "left out" or nil
        end, at + 1)
        local x = left + 2 * gap
        local room = width - x - gap
        if adding then return draw_found(x, top, room, height, gap) end
        if open then return draw_line(x, top, room, gap, open) end
        if deck_open then return draw_deck(x, top, room, height, gap) end
        if chips_open then return draw_chips(x, top, room, gap) end
        if cards_open then return draw_cards(x, top, room, height, gap) end
        local problem
        if at > 0 then problem = Tower.problem(app.project, floor()) else problem = Tower.tower_problem(app.project) end
        if not problem then problem = Tower.warning(app.project, at > 0 and floor() or nil) end
        if problem then
            ui.clip(x, top, room, 20 * ui.unit)
            ui.text(x, top + 10 * ui.unit, problem, app.colors.text)
            ui.clip()
            top = top + 20 * ui.unit + gap // 2
        end
        local rows = lines()
        w:list("tower_lines", x, top, room, height - top - gap, #rows, function(i)
            local line = rows[i]
            if line.deck then
                local _, total, broken = Tower.deck(app.project, floor())
                return "Its deck", total == 0 and not broken and "The opponent's own" or total .. " cards"
            elseif line.chips or line.cards then
                local chips, cards = Tower.reward(app.project, floor())
                if line.chips then return "Starchips, first win", chips and tostring(chips) or "None" end
                return "Cards, first win", #cards .. " cards"
            end
            local value, own = said(line.field)
            return line.field.title, own and value or value .. "  (the game's)"
        end, row)
    end

    local function focus(id, select)
        local done = w:focus(id, select)
        if done then screen.act(done) end
    end
    local function filter()
        if adding ~= "duelist" then
            found = app.project:pool_search(search)
        else
            local wanted = search:lower()
            found = {}
            for id = 1, app.project:opponents() do
                local name = app.project:opponent_name(id)
                local hit = wanted == "" or name:lower():find(wanted, 1, true) or tostring(id) == wanted
                if hit then found[#found + 1] = id end
            end
            for _, each in ipairs(app.project:added_rows()) do
                if wanted == "" or each.name:lower():find(wanted, 1, true) or each.key:lower():find(wanted, 1, true) then
                    found[#found + 1] = each.key
                end
            end
        end
        w:scroll_to("tower_found", 1)
    end

    local function press_line(line)
        if line.deck or line.chips or line.cards then
            chosen, typed = nil, nil
            deck_open, chips_open, cards_open = line.deck or false, line.chips or false, line.cards or false
            if line.deck then w:scroll_to("tower_deck", 1)
            elseif line.chips then focus("tower_chips", true) end
        elseif type(Tower.get(at == 0 and app.project:member("tower") or floor(), line.field)) == "table" then
            return -- conditions kept: a press leaves them
        elseif line.field.kind == "choice" then -- a press takes the next one
            local value = Tower.get(at == 0 and app.project:member("tower") or floor(), line.field)
            local choices, next_ = line.field.choices, 1
            for i, choice in ipairs(choices) do if choice[1] == value then next_ = i % #choices + 1 end end
            local now = choices[next_][1]
            -- Past the last: what the game does with nothing said, where it is none of the choices.
            if now == line.field.game or line.field.game == nil and value == choices[#choices][1] then now = nil end
            put(line.field, now)
        elseif line.field.kind == "duelist" then
            adding, search = "duelist", ""
            filter()
            focus("tower_search")
        else
            open = line.field
            w:focus("tower_value", line.field.kind ~= "text")
        end
    end

    function screen.act(action)
        local key, project = action.id, app.project
        local typing, number = action.kind == "change", math.tointeger(tonumber(action.text))
        if key == "tower_rows" then at, row = action.row - 1, 1 shut()
        elseif key == "tower_new" or key == "tower_copy" then
            at, row = Tower.add(project, key == "tower_copy" and at or nil), 1
            shut()
            w:scroll_to("tower_rows", at + 1)
            if key == "tower_new" then
                adding, search = "duelist", ""
                filter()
                focus("tower_search")
            end
        elseif key == "tower_up" then
            at = Tower.move(project, at, -1)
            shut()
            w:scroll_to("tower_rows", at + 1)
        elseif key == "tower_remove" then
            Tower.remove(project, at)
            at = math.max(1, at - 1)
            shut()
        elseif key == "tower_lines" then
            row = action.row
            if not action.keys then press_line(lines()[row]) end
        elseif key == "tower_done" then
            shut()
            w:scroll_to("tower_lines", row) -- back where it was pressed
        elseif key == "tower_value" and open then
            local value = action.text
            if open.kind == "number" then
                if value == "" then put(open, nil)
                elseif number and number >= (open.low or 0) and number <= (open.high or 999999) then put(open, number) end
            elseif value == "" then if open.key ~= "name" then put(open, nil) end
            else put(open, value) end
            typed = typing and action.text or nil
        elseif key == "tower_player" then
            put(open or Tower.FIELDS[6], "player")
        elseif key == "tower_copies" then
            if chosen and typing then
                if action.text == "" or number == 0 then Tower.set_copies(project, at, chosen, nil)
                elseif number and number >= 1 and number <= Tower.DECK then Tower.set_copies(project, at, chosen, number) end
            end
            typed = typing and action.text or nil
        elseif key == "tower_chips" then
            if typing and action.text == "" then Tower.set_reward_starchips(project, at, nil)
            elseif typing and number and number >= 0 and number <= Tower.STAR_MAX then
                Tower.set_reward_starchips(project, at, number)
            end
            typed = typing and action.text or nil
        elseif key == "tower_deck" then
            local cards = Tower.deck(project, floor())
            chosen, typed = not as_list(floor().deck) and cards[action.row] and cards[action.row].id or nil, nil
        elseif key == "tower_reward" then
            chosen, typed = action.row, nil
        elseif key == "tower_out" then
            if deck_open and chosen then Tower.set_copies(project, at, chosen, nil)
            elseif cards_open and chosen then
                local card = select(2, Tower.reward(project, floor()))[chosen]
                if card and card.id then Tower.set_reward_card(project, at, card.id, false) end
            end
            chosen, typed = nil, nil
        elseif key == "tower_card" then
            adding, search = "cards", ""
            filter()
            focus("tower_search")
        elseif key == "tower_cancel" then adding = nil
        elseif key == "tower_search" then
            if typing then
                search = action.text
                filter()
            elseif action.enter then
                if found[1] then screen.act({id = "tower_found", kind = "row", row = 1}) else focus("tower_search") end
            end
        elseif key == "tower_found" and found[action.row] and not action.keys then
            if adding == "cards" then
                local id = found[action.row]
                if deck_open then
                    local has = false
                    for _, card in ipairs((Tower.deck(project, floor()))) do has = has or card.id == id end
                    if not has then Tower.set_copies(project, at, id, 1) end
                    chosen, typed = id, nil
                else Tower.set_reward_card(project, at, id, true) end
                adding = nil
                if deck_open then
                    w:scroll_to("tower_deck", 1)
                    focus("tower_copies", true)
                end
            else
                local who = found[action.row]
                local written = who
                if type(who) == "number" then
                    local name = project:opponent_name(who)
                    written = project:opponent_of(name) == who and name or who
                elseif not project:added_row(who) then written = project:opponent_of(who) or who end
                Tower.set(project, at, "duelist", written) adding = nil
            end
        end
    end

    return screen
end
