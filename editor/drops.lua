-- The pools of the mod open: the opponents on the left, one of their pools on the right. `kind` is "drops" (the
-- default: the three drop pools) or "decks" (the deck alone, which the game deals 40 cards from).
return function(app, kind)
    local ui, w = app.ui, app.w
    local decks = kind == "decks"
    local opponent, pool, chosen = 1, decks and "deck" or "pow", nil
    local adding, search, found = false, "", {}
    local typed = {}   -- the weight field as it is being typed
    local announced = false -- the Decks tab names the duelist on the screen only the first time
    local facing = false    -- the pane of the opponent's face, on the Decks screen
    local strong = false    -- and the one of how strong its AI plays
    local screen = {}

    local POOLS = decks and {{key = "deck", title = "Deck"}} or
        {{key = "pow", title = "S/A-POW"}, {key = "bcd", title = "B/C/D"}, {key = "tec", title = "S/A-TEC"}}

    function screen.shown()
        -- The first mod opened of this run starts on the duelist the game had on the screen, when it is one of the
        -- disc's; every opponent has a row here, unlike the Duelists tab.
        local first = app.start_opponent()
        opponent, pool, chosen, adding, typed = first or 1, POOLS[1].key, nil, false, {}
        search, found, facing, strong = "", {}, false, false
        for i, each in ipairs(app.project:opponent_list()) do
            if each == opponent then w:scroll_to("opponents", i) end
        end
        if decks and first and not announced then
            announced = true
            app.message = app.project:opponent_name(first) .. " is on the screen."
        end
    end

    -- Escape leaves the search, then the screen.
    function screen.back()
        if facing or strong then facing, strong = false, false return true end
        if not adding then return false end
        adding = false
        return true
    end

    local function filter()
        found = app.project:pool_search(search)
        w:scroll_to("found", 1)
    end

    local LAST_DISC = 722   -- the disc's cards end here; the mod's own are numbered from 723

    -- A card's row: its number, or a plus for one of the mod's own, then its name.
    local function card_row(card)
        local name = app.project:card_name(card)
        if card > LAST_DISC then return "+  " .. name end
        return string.format("%03d  %s", card, name)
    end

    local function weight_of(card) return app.project:pool(opponent, pool)[card] or 0 end

    -- The chosen card in sight: its first edit takes it up among the mod's.
    local function show_chosen()
        for i, card in ipairs((app.project:pool_cards(opponent, pool))) do
            if card == chosen then w:scroll_to("drops", i) end
        end
    end

    -- Gives a field the focus, and does what the field it leaves has to do (its done is not lost).
    local function focus(id, select)
        local done = w:focus(id, select)
        if done then screen.act(done) end
    end

    -- The lines of the right side, each a function drawing itself at y: while a finger's keyboard covers the lower
    -- half, the line being typed in comes first, as cards.lua does.
    local function face_button(x, y, room)
        local level = app.level_pane.button("strength", x + room, y, opponent)
        if app.project.duelist_lock then return level end
        room = room - level - 12 * ui.unit
        local text = app.project:face(opponent) and "Face... *" or "Face..."
        local wide = ui.text_width(text) + 24 * ui.unit
        w:button("face", x + room - wide, y, wide, text)
        return wide + 12 * ui.unit + level
    end

    local function draw_lines(x, y, room, height, gap)
        if facing then
            return app.pane.draw(x, y, room, height, gap, {
                title = app.project:opponent_name(opponent), path = app.project:face(opponent), as = "face", wide = 1, high = 1,
                none = type(opponent) == "number" and "The disc's own" or "Its base's"})
        end
        if strong then return app.level_pane.draw(x, y, room, height, gap, opponent) end
        local u = ui.unit
        local focused = w:focused()
        local lines = {}
        local function line(keys, draw) lines[#lines + 1] = {keys = keys, draw = draw} end

        -- A deck is one pool, so its buttons are only where the drops have several; the warning of a deck the
        -- game would keep as it was goes in their place.
        local lock = app.project:pool_lock(opponent, pool)
        local fixed = lock ~= nil or decks and app.project:deck_read_only(opponent)
        if fixed then adding = false end -- no card is added to a pool that is only shown
        -- A fixed deck written down but not used by the game: the screen says so, and why.
        local why = decks and not fixed and app.project:fixed_why(opponent) or nil
        if not (decks and #POOLS == 1) then
            line({}, function()
                local button = (room - 2 * gap) // 3
                for i, each in ipairs(POOLS) do
                    local mark = app.project:pool_changed(opponent, each.key) and " *" or ""
                    w:button("pool_" .. each.key, x + (i - 1) * (button + gap), y, button, each.title .. mark,
                             {accent = each.key == pool})
                end
            end)
        else
            if fixed and not lock then
                line({}, function()
                    w:label(x, y, room, "This deck is fixed by the mod: 40 cards written down, so it is shown only.",
                            app.colors.muted)
                end)
                line({}, function()
                    w:label(x, y, room - face_button(x, y, room) - gap, "a fixed deck: edit it in mod.json", app.colors.muted)
                end)
            elseif not lock then
                -- What the game makes of the deck has a line of its own, when there is something to say.
                local said = why and "The fixed deck is not used: " .. why .. "; the deck below is." or
                    app.project:deck_warning(opponent) and "The game keeps the old deck under 14 cards." or nil
                if said then line({}, function() w:label(x, y, room, said, app.colors.muted) end) end
                line({}, function() face_button(x, y, room) end)
            end
        end
        if lock then
            line({}, function() w:label(x, y, room, lock, app.colors.muted) end)
            if decks then line({}, function() face_button(x, y, room) end) end
        end
        if adding then
            line({search = true}, function()
                local tag = ui.text_width("Search") + 8 * u
                local cancel = ui.text_width("Cancel") + 24 * u
                w:label(x, y, tag, "Search", app.colors.muted)
                w:field("search", x + tag, y, room - tag - cancel - gap, search,
                        {max = 30, keeps = true, placeholder = "A name or number"})
                w:button("cancel_add", x + room - cancel, y, cancel, "Cancel")
            end)
        elseif not fixed then
            line({weight = true}, function()
                local tag = ui.text_width("Weight") + 8 * u
                local text = chosen and (typed.weight or tostring(weight_of(chosen))) or ""
                w:label(x, y, tag, "Weight", app.colors.muted)
                w:field("weight", x + tag, y, room - tag, text,
                        {digits = true, max = 5, placeholder = "Pick a card"})
            end)
        end
        if not fixed then
            line({}, function()
                if adding then return end
                local button = (room - 2 * gap) // 3
                w:button("add", x, y, button, "Add a card")
                w:button("take_out", x + button + gap, y, button, "Take out", {disabled = chosen == nil or weight_of(chosen) == 0})
                w:button("reset_pool", x + 2 * (button + gap), y, button, "As on the disc",
                         {disabled = not app.project:pool_changed(opponent, pool)})
            end)
        end
        line({}, function()
            local list_height = math.max(height - y - gap, w.row)
            if adding then
                w:list("found", x, y, room, list_height, #found, function(i)
                    return card_row(found[i])
                end, #found > 0 and 1 or nil)
            else
                local cards, marks = app.project:pool_cards(opponent, pool)
                local at = {}
                for i, card in ipairs(cards) do at[card] = i end
                w:list("drops", x, y, room, list_height, #cards, function(i)
                    local card = cards[i]
                    local weight = weight_of(card)
                    -- A fixed deck's counts are copies of the whole deck: no chance of a draw is weighed there.
                    local right = decks and app.project:fixed_used(opponent) and tostring(weight) or string.format("%d  %.1f%%", weight, weight * 100 / 2048)
                    -- A card of the mod's own may be shared by others: they are counted with it.
                    local sharers = app.project:pool_sharers(card, pool)
                    if sharers > 0 and not (decks and app.project:fixed_used(opponent)) then
                        right = right .. ", shared by " .. (sharers + 1)
                    end
                    if marks[card] then right = weight > 0 and marks[card] .. "  " .. right or marks[card] end
                    return card_row(card), right
                end, chosen and at[chosen])
            end
        end)

        local first = 1
        if ui.touch > 0 then
            for i, each in ipairs(lines) do
                if each.keys[focused] then first = i end
            end
        end
        for i = first, #lines do
            lines[i].draw()
            if i < #lines then y = y + w.row + gap end
        end
    end

    function screen.draw(top, width, height)
        local gap = 12 * ui.unit
        local left = width * 2 // 5
        -- The stock opponents, then the duelists this mod adds.
        local list, at = app.project:opponent_list(), nil
        for i, each in ipairs(list) do if each == opponent then at = i end end
        if not at then opponent, chosen, adding, typed, at = 1, nil, false, {}, 1 end -- the one it was is gone
        w:list("opponents", gap, top, left - gap, height - top - gap, #list, function(i)
            if strong then return app.project:opponent_name(list[i]), app.levels.text(app.project, list[i]) end
            return app.project:opponent_name(list[i]), app.project:opponent_changed(list[i]) and "changed" or nil
        end, at)
        draw_lines(left + 2 * gap, top, width - left - 3 * gap, height, gap)
    end

    function screen.act(action)
        local key, id = action.id, action.id
        local project, whose = app.project, opponent
        if facing and app.pane.act(key, "face-" .. opponent, function(path) return project:set_face(whose, path) end) then return end
        if strong then -- another opponent may be chosen with it open: a ladder is set from one to the next
            local taken, done = app.level_pane.act(action, whose)
            if done then strong = false end
            if taken then return end
        end
        if key == "opponents" and action.row then
            opponent, chosen, typed, facing = app.project:opponent_list()[action.row] or opponent, nil, {}, false
        elseif key == "drops" and action.row then
            local cards = app.project:pool_cards(opponent, pool)
            chosen, typed = cards[action.row], {}
        elseif key and key:match("^pool_") then
            pool, chosen, typed = key:sub(6), nil, {}
            w:scroll_to("drops", 1)
        elseif key == "weight" then
            if chosen and action.kind == "change" then
                local weight = math.min(math.tointeger(tonumber(action.text)) or 0, 65535)
                app.project:set_weight(opponent, pool, chosen, weight)
                typed.weight = action.text
                show_chosen()
            elseif action.kind == "done" then
                typed = {}
            end
        elseif key == "add" then
            adding, search = true, ""
            filter()
            focus("search")
        elseif key == "cancel_add" then
            adding = false
            focus(nil)
        elseif key == "search" then
            if action.kind == "change" then
                search = action.text
                filter()
            elseif action.kind == "done" and action.enter then
                -- Enter takes the first card found; with none, the search goes on.
                if found[1] then screen.act({id = "found", kind = "row", row = 1}) else focus("search") end
            end
        elseif key == "found" and action.row then
            local card = found[action.row]
            if card then
                app.project:set_weight(opponent, pool, card, weight_of(card) > 0 and weight_of(card) or 1)
                chosen, typed, adding = card, {}, false
                focus("weight", true)
                show_chosen()
            end
        elseif key == "take_out" and chosen then
            app.project:take_out(opponent, pool, chosen)
            chosen, typed = nil, {}
        elseif key == "reset_pool" then
            app.project:reset_pool(opponent, pool)
            chosen, typed = nil, {}
        elseif key == "face" then
            facing = true
            ui.folder() -- the PNGs are read again: one may have been painted over since
        elseif key == "strength" then strong = true
        elseif key == "pane_done" then facing = false
        elseif key == "found" or key == "drops" then
            return
        end
    end

    return screen
end
