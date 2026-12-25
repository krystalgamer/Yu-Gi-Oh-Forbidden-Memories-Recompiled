-- What a new game begins with: the mod's written decks and its pools on the left, the one chosen on the right, its cards by
-- their copies or their weight. What they are is starters.lua's to say.
return function(app)
    local ui, w = app.ui, app.w
    local Starters = ui.include("starters.lua")
    local kind, at, chosen, adding, search, found, typed = "deck", 1, nil, false, "", {}, {}
    local screen = {}

    local function entry() return Starters.list(app.project, kind)[at] end
    local function cards() return Starters.cards(app.project, kind, entry()) end
    local function count_of(id)
        for _, card in ipairs((cards())) do if card.id == id then return card.count end end
        return 0
    end
    -- A card's row: its disc number, or a plus for one of the mod's own, then its name.
    local function card_row(id)
        local name = app.project:card_name(id)
        if id > app.project.game.count then return "+  " .. name end
        return string.format("%03d  %s", id, name)
    end

    function screen.shown() kind, at, chosen, adding, search, found, typed = "deck", 1, nil, false, "", {}, {} end
    function screen.back()
        if not adding then return false end
        adding = false
        return true
    end

    -- The rows of the left: the decks, then the pools.
    local function rows()
        local out = {}
        for _, each in ipairs({"deck", "pool"}) do
            for i, item in ipairs(Starters.list(app.project, each)) do out[#out + 1] = {kind = each, at = i, entry = item} end
        end
        return out
    end

    local function choose(kind_, at_)
        kind, at, chosen, adding, typed = kind_, at_, nil, false, {}
        w:scroll_to("starter_cards", 1)
    end

    local function draw_entry(x, y, room, height, gap)
        local u, item = ui.unit, entry()
        local focused, first, lines = w:focused(), 1, {}
        local half, tag = (room - gap) // 2, ui.text_width("Weight") + 8 * u
        local function line(keys, draw, tall)
            lines[#lines + 1] = {draw = draw, tall = tall or w.row}
            if ui.touch > 0 and keys[focused] then first = #lines end
        end
        if not adding then
            line({starter_name = true, starter_number = true}, function(top)
                local name, number = Starters.name(kind, item, at), tostring(Starters.number(kind, item))
                w:label(x, top, tag, "Name", app.colors.muted)
                w:field("starter_name", x + tag, top, half - tag, typed.name or name, {max = 40})
                w:label(x + half + gap, top, tag, kind == "deck" and "Weight" or "Draws", app.colors.muted)
                w:field("starter_number", x + half + gap + tag, top, half - tag, typed.number or number, {digits = true, max = 5})
            end)
            line({}, function(top)
                local _, total = cards()
                local said = Starters.problem(app.project, kind, item) or Starters.warning(app.project, kind, item)
                if not said and kind == "pool" and Starters.drawn(app.project) ~= Starters.SIZE then
                    said = string.format("The pools draw %d of %d cards: the game uses none", Starters.drawn(app.project), Starters.SIZE)
                end
                ui.clip(x, top, room, 20 * u)
                ui.text(x, top + 10 * u, said or kind == "deck" and total .. " cards" or "Its cards by their weight", said and app.colors.text or app.colors.muted)
                ui.clip()
            end, 20 * u) -- a thin one: a phone needs the room for the cards
            line({starter_count = true}, function(top)
                local button = (room - 3 * gap) // 4
                w:label(x, top, tag, kind == "deck" and "Copies" or "Weight", app.colors.muted)
                w:field("starter_count", x + tag, top, button - tag, chosen and (typed.count or tostring(count_of(chosen))) or "",
                        {digits = true, max = 5, placeholder = "Pick"})
                w:button("starter_card", x + button + gap, top, button, "Add a card")
                w:button("starter_out", x + 2 * (button + gap), top, button, "Take out", {disabled = not chosen or count_of(chosen) == 0})
                w:button("starter_remove", x + 3 * (button + gap), top, button, kind == "deck" and "Remove deck" or "Remove pool")
            end)
        else
            line({starter_search = true}, function(top)
                local cancel = ui.text_width("Cancel") + 24 * u
                w:field("starter_search", x, top, room - cancel - gap, search, {max = 30, keeps = true, placeholder = "A name or number"})
                w:button("starter_cancel", x + room - cancel, top, cancel, "Cancel")
            end)
        end
        for i = first, #lines do
            lines[i].draw(y)
            y = y + lines[i].tall + gap // 2
        end
        local tall = math.max(height - y - gap, w.row)
        if adding then
            w:list("starter_found", x, y, room, tall, #found, function(i)
                return card_row(found[i])
            end, #found > 0 and 1 or nil)
            return
        end
        local list, lit = cards(), nil
        for i, card in ipairs(list) do if chosen and card.id == chosen then lit = i end end
        w:list("starter_cards", x, y, room, tall, #list, function(i)
            return (list[i].id and card_row(list[i].id) or list[i].name), tostring(list[i].count)
        end, lit)
    end

    function screen.draw(top, width, height)
        local gap = 12 * ui.unit
        local left = width * 2 // 5
        top = top + gap
        local list, lit, button = rows(), nil, (left - 2 * gap) // 3
        for i, row in ipairs(list) do if row.kind == kind and row.at == at then lit = i end end
        if not lit and list[1] then kind, at, lit = list[1].kind, list[1].at, 1 end
        w:button("starter_deck", gap, top, button, "New deck")
        w:button("starter_pool", gap + button + gap // 2, top, button, "New pool")
        w:button("starter_copy", gap + 2 * (button + gap // 2), top, button, "Copy", {disabled = not lit})
        local y = top + w.row + gap // 2
        w:list("starters", gap, y, left - gap, height - y - gap, #list, function(i)
            local row = list[i]
            return Starters.name(row.kind, row.entry, row.at),
                Starters.problem(app.project, row.kind, row.entry) and "not dealt" or row.kind == "pool" and "draws " .. Starters.number("pool", row.entry) or "deck"
        end, lit)
        local x = left + 2 * gap
        if lit then draw_entry(x, top, width - x - gap, height, gap)
        else w:label(x, top, width - x - gap, "A new game deals the disc's starter deck", app.colors.muted) end
    end

    local function filter()
        found = app.project:pool_search(search)
        w:scroll_to("starter_found", 1)
    end
    local function focus(id, select)
        local done = w:focus(id, select)
        if done then screen.act(done) end
    end

    function screen.act(action)
        local key, project = action.id, app.project
        local typing = action.kind == "change"
        if key == "starters" then
            local row = rows()[action.row]
            if row then choose(row.kind, row.at) end
        elseif key == "starter_deck" or key == "starter_pool" then
            local new = key:sub(9)
            choose(new, Starters.add(project, new))
        elseif key == "starter_copy" then choose(kind, Starters.add(project, kind, at))
        elseif key == "starter_remove" then
            Starters.remove(project, kind, at)
            choose(kind, math.max(1, at - 1))
        elseif key == "starter_name" then
            if action.text ~= "" then Starters.set(project, kind, at, "name", action.text) end
            typed.name = typing and action.text or nil
        elseif key == "starter_number" then
            local number = math.tointeger(tonumber(action.text))
            if number and number <= Starters.NUMBER_MAX[kind] then Starters.set(project, kind, at, Starters.NUMBER[kind], number) end
            typed.number = typing and action.text or nil
        elseif key == "starter_count" then
            if chosen and typing then
                Starters.set_card(project, kind, at, chosen, math.tointeger(tonumber(action.text)) or 0)
                typed.count = action.text
            else typed.count = nil end
        elseif key == "starter_cards" then chosen, typed = cards()[action.row] and cards()[action.row].id, {}
        elseif key == "starter_out" then
            Starters.set_card(project, kind, at, chosen, 0)
            chosen, typed = nil, {}
        elseif key == "starter_card" then
            adding, search = true, ""
            filter()
            focus("starter_search")
        elseif key == "starter_cancel" then adding = false
        elseif key == "starter_search" then
            if typing then
                search = action.text
                filter()
            elseif action.enter then
                if found[1] then screen.act({id = "starter_found", kind = "row", row = 1}) else focus("starter_search") end
            end
        elseif key == "starter_found" and found[action.row] and not action.keys then
            chosen, adding, typed = found[action.row], false, {}
            if count_of(chosen) == 0 then Starters.set_card(project, kind, at, chosen, 1) end
            focus("starter_count", true)
        end
    end

    return screen
end
