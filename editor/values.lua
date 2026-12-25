-- The game's numbers the mod open changes: the groups on the left, the numbers of one on the right, and the one pressed over
-- them, to be typed. What they are is numbers.lua's to say.
return function(app)
    local ui, w = app.ui, app.w
    local Numbers = ui.include("numbers.lua")
    local group, row, open, typed = 1, 1, false, nil
    local screen = {}

    local function fields() return Numbers.fields(app.project, group) end

    function screen.shown()
        group, row, open, typed = 1, 1, false, nil
        local ui_name = app.start_ui()
        if ui_name then
            for i, each in ipairs(Numbers.GROUPS) do
                if each.title == "Duel screen" then
                    group = i
                    break
                end
            end
            for i, field in ipairs(fields()) do
                if field.path and field.path[3] == ui_name then
                    row = i
                    break
                end
            end
            if ui_name == "field" then
                app.message = "The FIELD box on the screen."
            else
                app.message = "The LP on the screen."
            end
        end
        w:scroll_to("numbers", row)
    end

    -- Escape leaves the number, then the screen.
    function screen.back()
        if not open then return false end
        open, typed = false, nil
        return true
    end

    local function said(field)
        local value, own = Numbers.get(app.project, field)
        if field.kind == "yes" then return value and "Yes" or "No", own end
        if field.kind == "text" then return value ~= "" and value or "Not set", own end
        return value and tostring(value) or "Not set", own
    end

    -- The colour a text is, "#RRGGBB", or nil: six of 0-9 and A-F, with or without the "#".
    local function color_of(text)
        local digits = text and text:match("^#?(%x%x%x%x%x%x)$")
        return digits and "#" .. digits:upper() or nil
    end

    -- A small square of a colour, `size` wide, at x, y.
    local function swatch(x, y, size, color)
        if not color then return end
        ui.fill(x + ui.unit, y + ui.unit, size - 2 * ui.unit, size - 2 * ui.unit, app.colors.button)
        ui.fill(x + 2 * ui.unit, y + 2 * ui.unit, size - 4 * ui.unit, size - 4 * ui.unit,
                tonumber(color:sub(2), 16))
    end

    local function draw_number(x, y, width, gap, field)
        local u = ui.unit
        local button = ui.text_width("Done") + 24 * u
        local value, own = said(field)
        if field.kind == "yes" then
            -- A yes or no: a press on a button turns it over, as the packs' choices (editor/packs.lua); a false is
            -- written false, and "As the game has it" takes the key out.
            w:label(x, y, width - button - gap, field.label)
            w:button("number_yes", x + width - button, y, button, value)
            y = y + w.row + gap
            w:label(x, y, width, field.hint, app.colors.muted)
            w:button("number_reset", x, y + w.row + gap, ui.text_width("As the game has it") + 24 * u, "As the game has it", {disabled = not own})
            return
        end
        if field.kind == "color" or field.kind == "text" then
            -- A colour takes six hex digits, with or without "#", and shows a square of it; a label takes letters.
            -- What is typed is written only when the game would take it: until then the hint says what it wants.
            local color = field.kind == "color"
            local typeable = color and color_of(typed or own and value or "") ~= nil or not color
            local typing = math.min(width // 2, ui.text_width(color and "#FF8000" or string.rep("M", 15)) + 24 * u)
            w:label(x, y, width - button - typing - (color and w.row or 0) - 3 * gap, field.label)
            if color then swatch(x + width - button - typing - gap - w.row, y, w.row, color_of(typed or value)) end
            -- As a number's field ({digits = true} selects its number whole): the file's value opens selected, so
            -- what is typed replaces it -- else it would be put after it and cut at the field's max.
            -- The max counts characters (widgets.lua type_text: utf8.len), so a word of accented letters may pass
            -- 15 of them and is cut to 15 bytes by Numbers.label in Numbers.set, below.
            w:field("number", x + width - button - typing - gap, y, typing,
                    typed or own and value or "", color and {max = 7, placeholder = value, select = true}
                    or {max = 15, placeholder = value, select = true})
            w:button("number_done", x + width - button, y, button, "Done")
            y = y + w.row + gap
            local hint = field.hint
            if color and not typeable then hint = "Six of 0-9 and A-F, as FF8000" end
            w:label(x, y, width, hint, app.colors.muted)
            w:button("number_reset", x, y + w.row + gap, ui.text_width("As the game has it") + 24 * u, "As the game has it", {disabled = not own})
            return
        end
        local typing = ui.text_width("-99999999") + 24 * u
        w:label(x, y, width - button - typing - 2 * gap, field.label)
        w:field("number", x + width - button - typing - gap, y, typing, typed or own and value or "",
                {digits = true, signed = field.low < 0, max = 8, placeholder = value})
        w:button("number_done", x + width - button, y, button, "Done")
        y = y + w.row + gap
        w:label(x, y, width, string.format("%s: %d to %d", field.hint, field.low, field.high), app.colors.muted)
        w:button("number_reset", x, y + w.row + gap, ui.text_width("As the game has it") + 24 * u, "As the game has it", {disabled = not own})
    end

    function screen.draw(top, width, height)
        local gap = 12 * ui.unit
        local left = width * 3 // 10
        local y = top + gap
        w:list("groups", gap, y, left - gap, height - y - gap, #Numbers.GROUPS, function(i)
            local count = 0
            for _, field in ipairs(Numbers.fields(app.project, i)) do
                if select(2, Numbers.get(app.project, field)) then count = count + 1 end
            end
            return Numbers.GROUPS[i].title, count > 0 and tostring(count) or nil
        end, group)
        local x, list = left + gap, fields()
        if open and list[row] then return draw_number(x, y, width - x - gap, gap, list[row]) end
        w:list("numbers", x, y, width - x - gap, height - y - gap, #list, function(i)
            local value, own = said(list[i])
            return list[i].label, own and value or value .. "  (not the mod's)"
        end, row)
    end

    function screen.act(action)
        local key = action.id
        if key == "groups" then
            group, row, open, typed = action.row, 1, false, nil
            w:scroll_to("numbers", 1)
        elseif key == "numbers" then
            row = action.row
            if not action.keys then
                open, typed = true, nil
                -- Only a page with a field focuses it: a yes page has none, and a focus no widget takes
                -- would still be seen by the C (text_focus, the keyboard) before the next draw clears it.
                if fields()[row].kind ~= "yes" then w:focus("number", true) end
            end
        elseif key == "number" then
            local field = fields()[row]
            -- Nothing typed (a kind of "done": the field closed by Done, Escape or a press elsewhere, its text
            -- as it opened): the file's value is left exactly as it is, even one the screen shows otherwise.
            -- What was typed is forgotten, as it was: the field shows the file's value again.
            if action.kind ~= "change" then typed = nil return end
            if field.kind == "color" then
                -- What is typed is written only when it is a colour: six hex digits, with or without "#".
                local color = color_of(action.text)
                if color then Numbers.set(app.project, field, color) end
            elseif field.kind == "text" then
                -- Numbers.set cuts it to the game's bytes, between letters: no byte cut here, which would split one.
                Numbers.set(app.project, field, action.text)
            else
                local number = math.tointeger(tonumber(action.text))
                if action.text == "" or number and number >= field.low and number <= field.high then
                    Numbers.set(app.project, field, number)
                end
            end
            typed = action.text -- what the field shows now, taken or not (a number past the high is not)
        elseif key == "number_yes" then
            local field = fields()[row]
            local value, own = Numbers.get(app.project, field)
            Numbers.set(app.project, field, not (own and value))
        elseif key == "number_reset" then Numbers.set(app.project, fields()[row], nil)
        elseif key == "number_done" then open, typed = false, nil end
    end

    return screen
end
