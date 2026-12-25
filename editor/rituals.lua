-- The rituals of the mod open: the disc's table with the mod's rules over it, on one list, the
-- ritual chosen below it with its tributes and what it summons, each changed by a picker.
return function(app)
    local ui, w, names = app.ui, app.w, app.names
    local selected = nil                -- the ritual chosen in the list
    local search, pick_search = "", ""
    local picking = nil                 -- what the picker is for: "tribute3" or "result"
    local screen = {}

    function screen.shown()
        selected, search, pick_search, picking = nil, "", "", nil
    end

    -- Escape leaves the picker, then the screen.
    function screen.back()
        if not picking then return false end
        picking = nil
        return true
    end

    local function name(id) return id and app.project:ritual_name(id) or "" end

    -- A card's row: its disc number (three digits) and its name, or "+  name" for one the mod adds.
    local function card_row(id)
        if type(id) ~= "number" then return "" end
        local text = name(id)
        if id > app.project.game.count then return "+  " .. text end
        return string.format("%03d  %s", id, text)
    end

    -- A tribute as one reads it: a card's name, or what a condition asks for.
    local CONDITION_KEYS = {"card", "type", "fusion_group", "min_attack", "min_defense", "max_attack",
                            "max_defense", "min_level", "max_level", "defense_gt_attack"}
    local function tribute_text(tribute)
        if type(tribute) ~= "table" then return name(tribute) end
        local parts = {}
        for _, key in ipairs(CONDITION_KEYS) do
            local value = tribute[key]
            if value ~= nil then
                if key == "card" then parts[#parts + 1] = name(value)
                elseif key == "type" then parts[#parts + 1] = names.types[value] or tostring(value)
                else parts[#parts + 1] = key:gsub("_", " ") .. " " .. tostring(value) end
            end
        end
        return table.concat(parts, ", ")
    end

    -- The list: every ritual of the mod's table whose name has the search in it.
    local function rows()
        local list, wanted, own = {}, search:lower(), {}
        for _, row in ipairs(app.project:ritual_rows()) do
            -- A ritual the mod added and then took away leaves nothing to show.
            if not (row.removed and not app.project:disc_ritual(row.ritual)) then
                local text = name(row.ritual)
                if wanted == "" or text:lower():find(wanted, 1, true) or tostring(row.ritual) == wanted then
                    -- The mod's own first, then the disc's.
                    if row.ritual > app.project.game.count then own[#own + 1] = row else list[#list + 1] = row end
                end
            end
        end
        for i = #own, 1, -1 do table.insert(list, 1, own[i]) end
        return list
    end

    local function row_of(list, ritual)
        if not ritual then return nil end
        for i, row in ipairs(list) do
            if row.ritual == ritual then return i end
        end
    end

    local function chosen()
        return selected and app.project:ritual_of(selected)
    end

    -- A condition is edited in mod.json: the screen shows it as it is, read-only.
    local function conditional(row)
        for _, tribute in ipairs(row and row.tributes or {}) do
            if type(tribute) == "table" then return true end
        end
        return false
    end

    -- Whether the picker takes the window: open, with its search focused and a finger's keyboard up (main.lua draws
    -- no tabs and no bar then). A picker opened by a key press gets the focus after the draw that opened it.
    function screen.whole() return picking ~= nil and w:typing("pick_search") end

    -- The picker: a search and the cards it finds -- the mod's own first (pool_search).
    local function draw_picker(x, y, room, height, gap, width)
        local u = ui.unit
        local tag = ui.text_width("Search") + 8 * u
        local cancel = ui.text_width("Cancel") + 24 * u
        local found = app.project:pool_search(pick_search)
        if screen.whole() then
            -- From the window's top, over its own background, as far as the keyboard and no further than one row
            -- under the search needs at least: the search and the rows are all above it.
            x, y, room = gap, gap // 2, width - 2 * gap
            ui.fill(0, 0, width, height, app.colors.background)
            height = math.max(math.min(height, app.above_keyboard(height)), y + w.row + gap // 2 + w.row)
        end
        w:label(x, y, tag, "Search", app.colors.muted)
        w:field("pick_search", x + tag, y, room - tag - cancel - gap, pick_search,
                {max = 30, keeps = true, placeholder = "A name or number"})
        w:button("cancel_pick", x + room - cancel, y, cancel, "Cancel")
        y = y + w.row + gap // 2
        -- As many whole rows as the room has: a row only begun is not drawn (its text would be under the keyboard).
        local rows_height = screen.whole() and math.max((height - y) // w.row * w.row, w.row) or
            math.max(height - y - gap, w.row)
        w:list("pick_found", x, y, room, rows_height, #found, function(i)
            return card_row(found[i])
        end, found[1])
    end

    local CAPTION = "The disc's rituals with this mod's rules; other mods' are not shown"

    -- The lines under the buttons: the recipe, then what the file or the game says of it. The one
    -- Save cannot write yet is marked, to be shown first where room is short.
    local function text_lines(row)
        local lines = {}
        if row then
            local tributes = {}
            for i, tribute in ipairs(row.tributes or {}) do tributes[i] = tribute_text(tribute) end
            local line = (row.removed and "Taken away" or (row.result and name(row.result) or "never"))
            if #tributes > 0 then line = table.concat(tributes, " + ") .. " = " .. line end
            lines[#lines + 1] = {text = line}
            -- What Save cannot write yet: a ritual entry needs tributes and a result.
            local screen_edit
            for _, each in ipairs(app.project.ritual_screen or {}) do
                if each.card == row.ritual then screen_edit = each end
            end
            if screen_edit and screen_edit.incomplete then
                local missing = {}
                if #(row.tributes or {}) == 0 then missing[#missing + 1] = "a tribute" end
                if row.result == nil then missing[#missing + 1] = "a result" end
                lines[#lines + 1] = {text = "Not saved yet: it needs " .. table.concat(missing, " and "), early = true}
            end
            if conditional(row) then
                lines[#lines + 1] = {text = "This ritual's tributes have conditions: edit conditions in mod.json"}
            end
            if row.from_base then
                lines[#lines + 1] = {text = "It makes what " .. name(row.from_base) .. " makes, as its copy"}
            end
            if row.from and row.from ~= "field" then
                lines[#lines + 1] = {text = "Tributes from the " .. row.from}
            end
            -- A gated rule after the answer shown: the game applies it only while its setting is
            -- set (mods.c Mods_EntryUsed), which the editor cannot read.
            local note = app.project:ritual_note(row.ritual)
            if note then lines[#lines + 1] = {text = note} end
            -- The mod's entries the game leaves out: the disc's recipe shown above is what it
            -- uses, and these change nothing (kept as the file has them).
            for _, why in ipairs(app.project:ritual_notes(row.ritual)) do
                lines[#lines + 1] = {text = "this rule is not used by the game: " .. why}
            end
        else
            lines[#lines + 1] = {text = "Pick a ritual"}
        end
        return lines
    end

    function screen.draw(top, width, height)
        local u, gap = ui.unit, 12 * ui.unit
        local x, room = gap, width - 2 * gap
        local y = top + gap // 2
        local tag = ui.text_width("Search") + 8 * u
        -- short: the list, drawn where it is today under five lines, would show less than three rows.
        local short = height - (top + gap // 2 + 5 * (w.row + gap // 2)) - gap < 3 * w.row

        -- The search, with its label or alone across the column; the y under it.
        local function draw_search(fx, fy, froom, labelled)
            if labelled then
                w:label(fx, fy, tag, "Search", app.colors.muted)
                fx, froom = fx + tag, froom - tag
            end
            w:field("search", fx, fy, froom, search, {max = 30, keeps = true, placeholder = "Card name or number"})
            return fy + w.row + gap // 2
        end

        -- The picker is drawn as it is, over the whole width, where the search was: it has its own
        -- search, so the screen's is not drawn while it is open (its text stays).
        if picking then return draw_picker(x, y, room, height, gap, width) end
        local list = rows()
        -- The chosen row may be gone since (a Take out hides a ritual the disc does not have).
        if selected and not row_of(list, selected) then selected = nil end
        local row = chosen()
        -- A locked card: the tab cannot edit it safely (ritual_note says why), so its buttons are off.
        local locked = row ~= nil and row.locked ~= nil
        local given = row and #(row.tributes or {}) or 0
        -- A row only a gated entry gives has nothing to take out or put back: the entry is a
        -- hand-written rule under a setting, and neither button would change the file.
        local only_gated = row ~= nil and row.gated ~= nil and row.result == nil and not row.removed and
                            not row.mod and app.project:disc_ritual(row.ritual) == nil

        local function tribute_button(i, bx, by, bwidth)
            local tribute = row and row.tributes and row.tributes[i]
            local text = tribute ~= nil and tribute_text(tribute) or "Tribute " .. i
            -- A condition is edited in mod.json: its button is shown, read-only. A place past
            -- the next free one is disabled (a ritual with one tribute: Tribute 2 works, 3 not).
            w:button("pick_tribute" .. i, bx, by, bwidth, text,
                     {accent = tribute ~= nil,
                      disabled = locked or row == nil or row.removed or type(tribute) == "table" or i > given + 1})
        end

        local function result_button(bx, by, bwidth)
            w:button("pick_result", bx, by, bwidth,
                     row and (row.removed and "Taken away" or (row.result and name(row.result) or "Result")) or "Result",
                     {accent = row ~= nil and not row.removed, disabled = locked or row == nil or row.removed})
        end

        local function take_out_button(bx, by, bwidth)
            w:button("take_out", bx, by, bwidth, "Take out", {disabled = locked or row == nil or only_gated})
        end

        local function reset_button(bx, by, bwidth)
            local own = selected ~= nil and selected > app.project.game.count
            w:button("reset", bx, by, bwidth, own and "As its base" or "As on the disc",
                     {disabled = locked or only_gated or not (selected and app.project:ritual_changed(selected))})
        end

        local function draw_list(lx, ly, lroom, lheight)
            w:list("rituals", lx, ly, lroom, math.max(lheight - ly - gap, w.row), #list, function(i)
                local each = list[i]
                local result = each.removed and "taken away" or
                               (each.result and card_row(each.result) or "never")
                return card_row(each.ritual), (each.mod and "mod " or "") .. result
            end, row_of(list, selected))
        end

        local lines = text_lines(row)

        -- Short: two columns, as the Cards screen has them.
        if short then
            local left = room * 9 // 20
            local right, right_room = x + left + gap, room - left - gap
            local half = (right_room - gap) // 2
            local ly = draw_search(x, y, left, false)
            draw_list(x, ly, left, height)
            tribute_button(1, right, y, half)
            tribute_button(2, right + half + gap, y, half)
            local ry = y + w.row + gap // 2
            tribute_button(3, right, ry, half)
            result_button(right + half + gap, ry, half)
            ry = ry + w.row + gap // 2
            take_out_button(right, ry, half)
            reset_button(right + half + gap, ry, half)
            ry = ry + w.row + gap // 2
            -- The lines: "Not saved yet" first, then the others as today, as many as fit.
            local ordered = {}
            for _, line in ipairs(lines) do if line.early then ordered[#ordered + 1] = line end end
            for _, line in ipairs(lines) do if not line.early then ordered[#ordered + 1] = line end end
            ordered[#ordered + 1] = {text = CAPTION}
            local step = 24 * u
            for _, line in ipairs(ordered) do
                -- w:label centres the text in w.row: it is placed to stand in its own 24 * ui.unit,
                -- and the lines stop only when that one would pass height - gap.
                local line_y = ry + (step - w.row) // 2
                if ry + step > height - gap then break end
                w:label(right, line_y, right_room, line.text, app.colors.muted)
                ry = ry + step
            end
            return
        end

        y = draw_search(x, y, room, true)
        local button = (room - 2 * gap) // 3
        for i = 1, 3 do tribute_button(i, x + (i - 1) * (button + gap), y, button) end
        y = y + w.row + gap // 2
        result_button(x, y, button)
        take_out_button(x + button + gap, y, button)
        reset_button(x + 2 * (button + gap), y, button)
        y = y + w.row + gap // 2
        for _, line in ipairs(lines) do
            w:label(x, y, room, line.text, app.colors.muted)
            y = y + w.row
        end
        y = y + gap // 2
        w:label(x, y, room, CAPTION, app.colors.muted)
        y = y + w.row + gap // 2
        draw_list(x, y, room, height)
    end

    -- A card picked in the picker: it becomes the tribute or the result. A row with no recipe yet
    -- (only a gated entry of the card, or none) starts from an empty one.
    local function picked(id)
        local row = chosen()
        if not row then return end
        if picking == "result" then
            app.project:set_ritual(selected, row.tributes, row.from, id)
        else
            local at, tributes = tonumber(picking:sub(8)), {}
            for i, tribute in ipairs(row.tributes or {}) do tributes[i] = tribute end
            if at <= #tributes then tributes[at] = id
            elseif at == #tributes + 1 then tributes[#tributes + 1] = id end
            app.project:set_ritual(selected, tributes, row.from, row.result)
        end
        picking = nil
    end

    function screen.act(action)
        local key, kind = action.id, action.kind
        if yfm.log then yfm.log(string.format("rituals: %s %s %s row %s", key, kind or "", picking or "-", tostring(action.row))) end
        if key == "search" then
            if kind == "change" then search = action.text end
        elseif key == "pick_search" then
            if kind == "change" then pick_search = action.text end
            -- Enter takes the first card found, as a tap on its row would (Escape's done has no enter).
            if kind == "done" and action.enter then
                local found = app.project:pool_search(pick_search)
                -- With nothing found the search keeps the focus (Enter gave it up, widgets.lua): the keyboard stays.
                if found[1] then screen.act({id = "pick_found", kind = "row", row = 1})
                else w:focus("pick_search") end
            end
        elseif key == "cancel_pick" then
            picking = nil
        elseif key == "pick_found" and action.row then
            local found = app.project:pool_search(pick_search)
            if found[action.row] then picked(found[action.row]) end
        elseif key and key:match("^pick_tribute%d$") then
            picking, pick_search = key:sub(6), ""
            w:focus("pick_search")
        elseif key == "pick_result" then
            picking, pick_search = "result", ""
            w:focus("pick_search")
        elseif key == "take_out" and selected then
            app.project:set_ritual(selected, nil, nil, nil)
            if not row_of(rows(), selected) then selected = nil end
        elseif key == "reset" and selected then
            app.project:set_ritual(selected, nil, nil, "disc")
            if not row_of(rows(), selected) then selected = nil end
        elseif key == "rituals" and action.row then
            local row = rows()[action.row]
            if row then selected = row.ritual end
        end
    end

    return screen
end
