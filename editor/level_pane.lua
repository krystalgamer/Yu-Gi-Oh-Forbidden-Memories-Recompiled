-- The pane of an opponent's strength, on the Decks and the Duelists screens: the words, a number between them, the disc's own
-- AI, or nothing said (level_rules.lua).
return function(app)
    local ui, w, Levels = app.ui, app.w, app.levels
    local pane = {}
    local typed = nil -- the number as it is being typed

    -- The rows of the list: nothing said, the disc's AI, the words.
    local function rows()
        local all = Levels.all(app.project)
        local out = {{title = "Not said by this mod", right = all ~= nil and "all: " .. tostring(all) or nil}, {title = "Original", word = "original", right = "the disc's AI"}}
        for _, each in ipairs(Levels.WORDS) do
            out[#out + 1] = {title = each.word:sub(1, 1):upper() .. each.word:sub(2), word = each.word, number = each.number,
                             right = each.number .. "  " .. each.text}
        end
        return out
    end

    -- The button that opens it, ending at `right`: how wide it is.
    function pane.button(id, right, y, opponent)
        local level = Levels.text(app.project, opponent)
        local text = level and "AI: " .. level:sub(1, 12) .. "..." or "AI strength..."
        local wide = ui.text_width(text) + 24 * ui.unit
        w:button(id, right - wide, y, wide, text)
        return wide
    end

    function pane.draw(x, y, room, height, gap, opponent)
        local lock = Levels.lock(app.project)
        local level, single = Levels.get(app.project, opponent)
        local done = ui.text_width("Done") + 24 * ui.unit
        -- While a finger's keyboard covers the lower half, the number comes first.
        if not (ui.touch > 0 and w:focused() == "level_number") then
            w:label(x, y, room - done - gap, "AI strength: " .. app.project:opponent_name(opponent))
            w:button("level_done", x + room - done, y, done, "Done")
            y = y + w.row + gap // 2
            if lock then return w:label(x, y, room, lock, app.colors.muted) end
            if #single > 0 then
                w:label(x, y, room, "Kept as they are: " .. table.concat(single, ", "), app.colors.muted)
                y = y + w.row
            end
        end
        local tag = ui.text_width("A number, 0 to 100") + 8 * ui.unit
        w:label(x, y, tag, "A number, 0 to 100", app.colors.muted)
        w:field("level_number", x + tag, y, room - tag, typed or math.type(level) == "integer" and tostring(level) or "",
                {digits = true, max = 3, placeholder = "Or a word below"})
        y = y + w.row + gap // 2
        local list, at = rows(), level == nil and 1 or nil
        for i, row in ipairs(list) do if row.word and row.word == (type(level) == "string" and level:lower() or nil) then at = i end end
        local foot = y + (#list + 1) * w.row + gap <= height and w.row or 0 -- what it takes to count, where there is room
        w:list("levels", x, y, room, math.max(height - y - gap - foot, w.row), #list, function(i) return list[i].title, list[i].right end, at)
        if foot > 0 then
            w:label(x, height - gap - foot, room, "Has no effect while AI Hard Mode is off in Mods.", app.colors.muted)
        end
    end

    -- Its parts: true when the action was one of them. `done` is whether the pane is left.
    function pane.act(action, opponent)
        if action.id == "level_done" then
            typed = nil
            return true, true
        elseif action.id == "levels" then
            local row = action.row and rows()[action.row]
            if row then
                typed = nil
                Levels.set(app.project, opponent, row.word)
            end
            return true
        elseif action.id == "level_number" then
            local number = math.tointeger(tonumber(action.text))
            if action.kind == "change" then
                typed = number and tostring(math.min(number, 100)) or action.text
                if number then Levels.set(app.project, opponent, math.min(number, 100)) end
            else typed = nil end
            return true
        end
        return false
    end

    return pane
end
