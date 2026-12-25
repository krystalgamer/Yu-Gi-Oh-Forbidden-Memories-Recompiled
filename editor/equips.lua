-- The equips of the mod open: the equip card chosen on the left, the monsters it fits on the right (the disc's
-- table with the mod's entries over it), and what changes a pair below them.
return function(app)
    local ui, w = app.ui, app.w
    local equip, search = nil, ""
    local selected = nil                 -- the monster chosen in the list
    local picking, pick_search = false, ""
    local screen = {}

    function screen.shown()
        equip, search, selected, picking, pick_search = nil, "", nil, false, ""
    end

    -- Escape leaves the picker, then the screen.
    function screen.back()
        if not picking then return false end
        picking = false
        return true
    end

    -- A card's row in a list: its disc number (three digits) and its name, or "+  name" for a card the mod adds
    -- (past the disc's count). The name is equip_name's, which knows the mod's own cards too.
    local function card_row(id)
        local number = math.type(id) == "integer" and id >= 1 and id <= app.project.game.count and string.format("%03d", id) or "+"
        return number .. "  " .. app.project:equip_name(id)
    end

    -- The cards the picker finds: what the mod's pools and the disc know (pool_search), only the monsters -- by
    -- type_of, so that the mod's own cards pass too. A number typed finds only the disc's (pool_search).
    local function pick_found()
        local out, names = {}, app.project.names
        for _, id in ipairs(app.project:pool_search(pick_search)) do
            local type_ = app.project:type_of(id)
            if type_ >= 1 and (type_ < names.first_magic or type_ > 23) then out[#out + 1] = id end
        end
        return out
    end

    -- The rows of the right side: every monster the equip fits now, the disc's pairs and the mod's, with
    -- those the mod changed marked. Kept until the table changes (the project caches it).
    local row_cache = {}
    local function rows()
        local table_ = app.project:equip_table()
        if row_cache.table == table_ and row_cache.equip == equip and row_cache.search == search then return row_cache.out end
        local out, wanted = {}, search:lower()
        if equip then
            for _, monster in ipairs(app.project:equip_monsters(equip)) do
                local text = app.project:equip_name(monster)
                if wanted == "" or text:lower():find(wanted, 1, true) or tostring(monster) == wanted then
                    out[#out + 1] = {equip = equip, monster = monster, changed = app.project:equip_changed(equip, monster)}
                end
            end
        end
        row_cache = {table = table_, equip = equip, search = search, out = out}
        return out
    end

    local function row_of(list, pair)
        if not pair then return nil end
        for i, row in ipairs(list) do
            if row.equip == pair.equip and row.monster == pair.monster then return i end
        end
    end

    local function equip_at(card)
        local list = app.project:equip_cards()
        for i, each in ipairs(list) do if each == card then return i end end
    end

    -- Whether the picker takes the window: open, with its search focused and a finger's keyboard up (main.lua draws
    -- no tabs and no bar then). A picker opened by a key press gets the focus after the draw that opened it.
    function screen.whole() return picking and w:typing("pick_search") end

    -- The picker: a search and the disc's cards it finds.
    local function draw_picker(x, y, room, height, gap, width)
        local u = ui.unit
        local tag = ui.text_width("Search") + 8 * u
        local cancel = ui.text_width("Cancel") + 24 * u
        local found = pick_found()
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
        end, #found > 0 and 1 or nil)
    end

    function screen.draw(top, width, height)
        local u, gap = ui.unit, 12 * ui.unit
        local x, room = gap, width - 2 * gap
        local y = top + gap // 2
        local tag = ui.text_width("Search") + 8 * u
        -- While the picker is open it has the only search on the screen, where this one was (a row
        -- more for its list): the text stays in `search` for when it closes.
        if picking then return draw_picker(x, y, room, height, gap, width) end
        w:label(x, y, tag, "Search", app.colors.muted)
        w:field("search", x + tag, y, room - tag, search, {max = 30, keeps = true, placeholder = "Monster name or number"})
        y = y + w.row + gap // 2
        local left = width * 2 // 5
        -- The equips on the left, the monsters it fits on the right.
        w:list("equips", x, y, left - gap, math.max(height - y - gap, w.row), #app.project:equip_cards(),
               function(i)
                   local card = app.project:equip_cards()[i]
                   local fits = #app.project:equip_monsters(card)
                   return card_row(card), fits > 0 and tostring(fits) or nil
               end, equip_at(equip))
        local right = left + 2 * gap
        local right_room = width - left - 3 * gap
        local list = rows()
        -- The chosen row may be gone since (a pair no longer fits): the buttons then act on nothing.
        if selected and not row_of(list, selected) then selected = nil end
        local at = row_of(list, selected)
        -- The hints on one line (no list is pushed down): a gated rule of the mod after the answer shown (the
        -- game applies it only while its setting is set, mods.c entry_used, which the editor cannot read), and
        -- what an own equip's copy is.
        local hints = {}
        local note = equip and app.project:equip_note(equip)
        if note then hints[#hints + 1] = note end
        if equip and equip > app.project.game.count then
            local base = app.project:equip_base(equip)
            if base then hints[#hints + 1] = "It also fits what " .. base .. " fits, as its copy" end
        end
        -- Short: three rows of the list do not fit above the three lines drawn below it, so the buttons go on
        -- one line at the bottom, the hints above them only when there are any, and the list takes the rest.
        local line = w.row + gap
        local short = height - y - 3 * line < 3 * w.row
        local columns = short and 3 or 2
        local button = (right_room - (columns - 1) * gap) // columns
        local buttons = height - (short and 1 or 2) * line
        -- The hints take a whole line, or, short, no more than their letters need (a label is drawn in the
        -- middle of a line).
        local tall = short and math.min(24 * u, w.row) or line
        local hint = buttons - tall
        local bottom = (short and #hints == 0) and buttons or hint
        w:list("monsters", right, y, right_room, math.max(bottom - y - (short and gap // 2 or 0), w.row), #list, function(i)
            local row = list[i]
            return card_row(row.monster), row.changed and "mod" or nil
        end, at)
        if #hints > 0 then w:label(right, short and hint - (w.row - tall) // 2 or hint, right_room, table.concat(hints, "  "), app.colors.muted) end
        w:button("add_monster", right, buttons, button, "Add a monster", {disabled = equip == nil})
        w:button("take_out", right + button + gap, buttons, button, "Take it out", {disabled = at == nil})
        w:button("reset", short and right + 2 * (button + gap) or right, short and buttons or buttons + line, button,
                 "As on the disc",
                 {disabled = not (selected and app.project:equip_changed(selected.equip, selected.monster))})
    end

    function screen.act(action)
        local key = action.id
        if yfm.log then yfm.log(string.format("equips: %s %s row %s text %s", key, action.kind or "", tostring(action.row), tostring(action.text))) end
        if key == "search" then
            if action.kind == "change" then search = action.text end
        elseif key == "pick_search" then
            if action.kind == "change" then pick_search = action.text end
            -- Enter takes the first card found, as a tap on its row would (Escape's done has no enter).
            if action.kind == "done" and action.enter then
                local found = pick_found()
                -- With nothing found the search keeps the focus (Enter gave it up, widgets.lua): the keyboard stays.
                if found[1] then screen.act({id = "pick_found", kind = "row", row = 1})
                else w:focus("pick_search") end
            end
        elseif key == "equips" and action.row then
            equip, selected = app.project:equip_cards()[action.row], nil
        elseif key == "monsters" and action.row then
            local row = rows()[action.row]
            if row then selected = {equip = row.equip, monster = row.monster} end
        elseif key == "add_monster" then
            picking, pick_search = true, ""
            w:focus("pick_search")
        elseif key == "cancel_pick" then
            picking = false
        elseif key == "pick_found" and action.row then
            local found = pick_found()
            if equip and found[action.row] then
                app.project:set_equip(equip, found[action.row], true)
                selected = {equip = equip, monster = found[action.row]}
            end
            picking = false
        elseif key == "take_out" and selected then
            app.project:set_equip(selected.equip, selected.monster, false)
            -- A pair the disc does not fit is not shown once taken out: nothing is chosen any more.
            if not row_of(rows(), selected) then selected = nil end
        elseif key == "reset" and selected then
            app.project:set_equip(selected.equip, selected.monster, nil)
            if not row_of(rows(), selected) then selected = nil end
        end
    end

    return screen
end
