-- The map of the mod open: the sixteen places on the left, the lines of one chosen on the right, and over them what the
-- game leaves out. What they are is map_rules.lua's to say.
return function(app)
    local ui, w = app.ui, app.w
    local Map = ui.include("map_rules.lua")
    local disc
    local at, row, erow, open, arrow, inside, picked, typed = 0, 1, 1, nil, nil, nil, nil, nil
    local screen = {}
    local function name(n) return app.names.places[n] or tostring(n) end
    local function places() return (Map.read(app.project, disc)) end
    local function place() return places()[at + 1] end
    local function shut() open, arrow, inside, typed = nil, nil, nil, nil end
    local function set_place(key, value) Map.set(app.project, disc, at + 1, key, value) end
    local function set_exit(key, value) Map.set_exit(app.project, disc, at + 1, arrow, key, value) end
    function screen.shown()
        at, row, erow = 0, 1, 1
        disc = disc or (yfm.cards.map and yfm.cards.map())
        shut()
        local first = app.start_place()
        if first then
            at = first - 1
            w:scroll_to("map_places", at + 1)
            app.message = name(at) .. " is on the screen."
        end
    end
    -- Back closes the innermost thing open, at the line it was opened from.
    function screen.back()
        local list, from = arrow and "map_exit" or "map_lines", arrow and erow or row
        if open or inside then
            open, inside, typed = nil, nil, nil
            w:scroll_to(list, from)
            return true
        end
        if arrow then
            arrow = nil
            w:scroll_to("map_lines", row)
            return true
        end
        return false
    end
    local function directions(buttons)
        local out = {}
        for _, each in ipairs(Map.DIRECTIONS) do
            if buttons & each[2] ~= 0 then out[#out + 1] = each[1]:sub(1, 1):upper() .. each[1]:sub(2) end
        end
        return #out > 0 and table.concat(out, "+") or nil
    end
    -- The lines of a place: Confirm, its gate, the four arrows, the camera and the town's marker.
    local HEAD = {{key = "distance", title = "Camera distance"}, {key = "heading", title = "Heading"},
                  {key = "pitch", title = "Pitch"}, {key = "target_x", title = "Camera over x"},
                  {key = "target_z", title = "Camera over z"}}
    local MARKER = {{key = "marker_x", title = "Marker x", low = 0, high = 319},
                    {key = "marker_y", title = "Marker y", low = 0, high = 239}}
    local function lines()
        local out = {{kind = "confirm"}, {kind = "gate"}}
        for n = 1, Map.EXITS do out[#out + 1] = {kind = "exit", n = n} end
        for _, field in ipairs(HEAD) do
            out[#out + 1] = {kind = "number", field = {key = field.key, title = field.title, low = -32768, high = 32767}}
        end
        if at >= Map.TOWN_FIRST then
            for _, field in ipairs(MARKER) do out[#out + 1] = {kind = "number", field = field} end
        end
        return out
    end
    local function exit_text(e)
        if not Map.used(e) then return "None" end
        local kind, flag = Map.condition(e.condition)
        local out = {directions(e.buttons) or "No direction", "to " .. name(e.destination)}
        if kind ~= "always" then out[#out + 1] = (kind == "clear" and "before" or "after") .. " flag " .. flag end
        return table.concat(out, ", ")
    end
    local function line_text(line, p)
        if line.kind == "confirm" then
            return "Confirm", p.confirm == 0 and "Enters this place" or "Goes to " .. name(p.confirm)
        elseif line.kind == "gate" then
            return "Confirm waits for arrow 1", p.gate ~= 0 and "Yes" or "No"
        elseif line.kind == "exit" then
            return "Arrow " .. line.n, exit_text(p.exits[line.n])
        end
        return line.field.title, tostring(p[line.field.key])
    end
    -- An arrow's lines: where it leads, then what it takes to take it.
    local function exit_lines(e)
        local out = {{kind = "leads"}}
        if not Map.used(e) then return out end
        out[#out + 1] = {kind = "buttons"}
        out[#out + 1] = {kind = "when"}
        if Map.condition(e.condition) ~= "always" then
            out[#out + 1] = {kind = "flag", title = "Story flag", low = 1, high = 2047} -- 0 is "always"
        end
        out[#out + 1] = {kind = "picture"}
        out[#out + 1] = {kind = "number", key = "x", title = "Arrow x", low = 0, high = 319}
        out[#out + 1] = {kind = "number", key = "y", title = "Arrow y", low = 0, high = 239}
        out[#out + 1] = {kind = "number", key = "steps", title = "Frames of the move", low = 1, high = 255}
        return out
    end
    local function exit_line_text(line, e)
        local kind, flag = Map.condition(e.condition)
        if line.kind == "leads" then
            return "Leads to", Map.used(e) and name(e.destination) or "Nowhere: no arrow"
        elseif line.kind == "buttons" then
            return "Taken with", directions(e.buttons) or "None"
        elseif line.kind == "when" then
            return "When", kind == "always" and "Always" or kind == "set" and "After a flag" or "Before a flag"
        elseif line.kind == "flag" then
            return "Story flag", tostring(flag)
        elseif line.kind == "picture" then
            return "Picture", Map.ARROWS[e.arrow + 1] or tostring(e.arrow)
        end
        return line.title, tostring(e[line.key])
    end
    -- Where an arrow leads: one that was none gets what the disc's arrows have.
    local function leads(n)
        local e = place().exits[arrow]
        local was = not Map.used(e)
        set_exit("destination", n)
        if was and n ~= Map.NO_EXIT then
            if e.steps == 0 then set_exit("steps", 16) end
            if e.buttons & Map.DIRECTION_BITS == 0 then
                set_exit("buttons", (e.buttons & ~Map.DIRECTION_BITS) | 0x2000)
            end
            set_exit("arrow", 0) set_exit("x", 300) set_exit("y", 120)
        end
    end
    -- What a press on one of a place's lines does.
    local function press_line(line, p)
        if line.kind == "confirm" then
            inside, picked = "found", p.confirm + 1
            w:scroll_to("map_found", picked)
        elseif line.kind == "gate" then
            set_place("gate", p.gate ~= 0 and 0 or 1)
        elseif line.kind == "exit" then
            arrow, erow = line.n, 1
            w:scroll_to("map_exit", 1)
        else
            local field = line.field
            open = {key = field.key, title = field.title, low = field.low, high = field.high, value = p[field.key]}
            typed = nil
            w:focus("map_value", true)
        end
    end
    -- What a press on one of an arrow's lines does: the next of what it takes.
    local function press_exit(line, e)
        if line.kind == "leads" then
            inside, picked = "leads", Map.used(e) and e.destination + 2 or 1
            w:scroll_to("map_found", picked)
        elseif line.kind == "buttons" then
            local bits, now = {0x1000, 0x2000, 0x4000, 0x8000}, 0
            for i, bit in ipairs(bits) do if e.buttons & bit ~= 0 then now = i break end end
            set_exit("buttons", (e.buttons & ~Map.DIRECTION_BITS) | bits[now % 4 + 1])
        elseif line.kind == "when" then
            local kind, flag = Map.condition(e.condition)
            local next_ = kind == "always" and "set" or kind == "set" and "clear" or "always"
            set_exit("condition", next_ == "always" and 0 or Map.condition_value(next_, flag == 0 and 1 or flag))
        elseif line.kind == "picture" then
            set_exit("arrow", (e.arrow + 1) % #Map.ARROWS)
        else
            local _, flag = Map.condition(e.condition)
            open = {n = arrow, key = line.key, title = line.title, low = line.low, high = line.high,
                    value = line.key and e[line.key] or flag}
            typed = nil
            w:focus("map_value", true)
        end
    end
    local function draw_number(x, y, room, gap)
        local button = ui.text_width("Done") + 24 * ui.unit
        w:label(x, y, room - button - gap, open.title)
        w:button("map_done", x + room - button, y, button, "Done")
        y = y + w.row + gap
        if ui.touch > 0 and w:focused() == "map_value" then y = y - w.row - gap end -- above a finger's keyboard
        w:field("map_value", x, y, room - button - gap, typed or tostring(open.value),
                {digits = true, signed = open.low < 0, max = 6, placeholder = tostring(open.value)})
        w:label(x, y + w.row + gap, room, string.format("%d to %d", open.low, open.high), app.colors.muted)
    end
    local function draw_inside(x, y, room, height, gap)
        local leads_it = inside == "leads"
        -- Confirm's 0 is "enters this place", so it can lead to every place but the first.
        local count = leads_it and Map.COUNT + 1 or Map.COUNT
        w:list("map_found", x, y, room, math.max(height - y - gap, w.row), count, function(i)
            if i == 1 then return leads_it and "Nowhere: no arrow" or "Enters this place" end
            return name(leads_it and i - 2 or i - 1)
        end, picked)
    end
    local function draw_exit(x, y, room, height, gap, p)
        local e = p.exits[arrow]
        local rows = exit_lines(e)
        local button = ui.text_width("Back") + 24 * ui.unit
        w:button("map_back", x, y, button, "Back")
        y = y + w.row + gap // 2
        w:list("map_exit", x, y, room, math.max(height - y - gap, w.row), #rows, function(i)
            return exit_line_text(rows[i], e)
        end, erow)
    end
    function screen.draw(top, width, height)
        local gap = 12 * ui.unit
        local left = width * 3 // 8
        top = top + gap
        if not disc then
            ui.text(gap, top, "The disc's map cannot be read", app.colors.text)
            return
        end
        local list, messages = Map.read(app.project, disc)
        local p = list[at + 1]
        w:button("map_reset", gap, top, left - gap, "As on the disc",
                 {disabled = not Map.changed(app.project, disc, at + 1, list)})
        local y = top + w.row + gap // 2
        w:list("map_places", gap, y, left - gap, height - y - gap, Map.COUNT, function(i)
            return name(i - 1), Map.changed(app.project, disc, i, list) and "changed" or nil
        end, at + 1)
        local x = left + 2 * gap
        local room = width - x - gap
        local problem = Map.problems(app.project, disc, at + 1, list)[1]
        local note = problem and problem.text or messages[1]
        if note then
            ui.clip(x, top, room, 20 * ui.unit)
            ui.text(x, top + 10 * ui.unit, note, app.colors.text)
            ui.clip()
            top = top + 20 * ui.unit + gap // 2
        end
        if open then return draw_number(x, top, room, gap) end
        if inside then return draw_inside(x, top, room, height, gap) end
        if arrow then return draw_exit(x, top, room, height, gap, p) end
        local rows = lines()
        w:list("map_lines", x, top, room, height - top - gap, #rows, function(i)
            return line_text(rows[i], p)
        end, row)
    end
    function screen.act(action)
        if not disc then return end
        local key = action.id
        local typing, number = action.kind == "change", math.tointeger(tonumber(action.text))
        if key == "map_places" then
            at, row = action.row - 1, 1
            shut()
        elseif key == "map_reset" then
            Map.reset(app.project, disc, at + 1)
        elseif key == "map_lines" then
            row = action.row
            if not action.keys then press_line(lines()[row], place()) end
        elseif key == "map_done" then
            open, typed = nil, nil
            w:scroll_to(arrow and "map_exit" or "map_lines", arrow and erow or row)
        elseif key == "map_value" and open then
            if number and number >= open.low and number <= open.high then
                if not open.n then set_place(open.key, number)
                elseif open.key then set_exit(open.key, number)
                else set_exit("condition", Map.condition_value((Map.condition(place().exits[open.n].condition)), number)) end
                open.value = number
            end
            typed = typing and action.text or nil
        elseif key == "map_found" then
            picked = action.row
            if action.keys then return end
            if inside == "found" then set_place("confirm", picked - 1)
            elseif inside == "leads" then leads(picked == 1 and Map.NO_EXIT or picked - 2) end
            inside = nil
            w:scroll_to(arrow and "map_exit" or "map_lines", arrow and erow or row)
        elseif key == "map_back" then
            arrow = nil
            w:scroll_to("map_lines", row)
        elseif key == "map_exit" then
            erow = action.row
            local e = place().exits[arrow]
            if not action.keys then press_exit(exit_lines(e)[erow], e) end
        end
    end
    return screen
end
