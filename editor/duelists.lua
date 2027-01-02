-- The duelists of the mod open: its entries as the game reads them (duelists.c read_one_duelist),
-- one list, the entry chosen below it with what it is and what the game says of it, and the
-- buttons that add or take one away.
return function(app)
    local ui, w = app.ui, app.w
    local selected = nil             -- the key of the entry chosen ("f2", "a1")
    local adding = false
    local add_search, add_id, add_name = "", "", ""
    local add_base = 1               -- the stock duelist picked
    local add_why = nil              -- why the entry was not added
    local name_why = nil             -- why the name was not taken
    local strong = nil               -- the opponent whose AI's strength is open
    local screen = {}

    local select_on_screen -- the duelist the game shows, chosen by shown() once the rows exist

    function screen.shown()
        selected, adding, add_search, add_id, add_name, add_base, add_why, name_why = nil, false, "", "", "", 1, nil, nil
        strong = nil
        select_on_screen()
    end

    -- Escape leaves the add panel, then the screen.
    function screen.back()
        if strong then strong = nil return true end
        if not adding then return false end
        adding = false
        return true
    end

    local function rows() return app.project:duelist_rows() end

    -- The place of an entry by its key: a key is one entry's, an identity may be two's.
    local function row_at(list, key)
        if not key then return nil end
        for i, row in ipairs(list) do if row.key == key then return i end end
        return nil
    end

    -- The row of the duelist the game shows, when the first mod of this run was opened for it: a disc duelist this
    -- mod replaces. A "copy" of one adds another and leaves the disc's alone; a mod that leaves it alone has no row.
    function select_on_screen()
        local duelist = app.start_opponent()
        if not duelist then return end
        local row = app.project:replacement(duelist)
        local at = row and row_at(rows(), row.key)
        if not at then return end
        selected = row.key
        w:scroll_to("duelists", at)
    end

    -- The first row of an identity the game does not refuse: the one a name edit or a removal acts on
    -- (project.lua reads the first entry of an id, a later duplicate being refused).
    local function named_at(list, identity)
        for i, row in ipairs(list) do if row.identity == identity and not row.refused then return i end end
        return nil
    end

    -- Whether a row after `at` keeps its place identity: one without an id, or one refused and so
    -- never placed. Taking `at` away would renumber it (project.lua remove_duelist refuses that).
    local function renumbers(list, at)
        for i = at + 1, #list do if list[i].positional or list[i].refused then return true end end
        return false
    end

    -- The opponent an entry makes or changes, as the Decks screen lists it, or nil.
    local function opponent_of(row)
        if not row or row.refused or row.locked then return nil end
        local key = app.project:mod_id() .. ":" .. tostring(row.identity)
        if row.kind == "copy" then return app.project:added_row(key) and key or nil end
        return app.project:replacement(row.base) == row and row.base or nil
    end

    -- The stock duelists the search finds: their ids.
    local function found_stock()
        return app.project:ranked(app.project:stock_count(), function(id) return app.project:stock_name(id) end, add_search)
    end

    local function draw_add(x, y, room, height, gap, short)
        local u = ui.unit
        -- Short: not tall enough for the list, the fields and the buttons under each other. The search
        -- and the stock list stand left; the reason, Id and Name on one line, and the buttons right.
        if short then
            local left = room * 2 // 5
            local tag = ui.text_width("Search") + 8 * u
            w:label(x, y, tag, "Search", app.colors.muted)
            w:field("add_search", x + tag, y, left - tag, add_search,
                    {max = 30, keeps = true, placeholder = "A stock duelist's name"})
            local ly = y + w.row + gap // 2
            local found, at = found_stock(), nil
            for i, id in ipairs(found) do if id == add_base then at = i end end
            w:list("stock", x, ly, left, math.max(height - ly - gap, w.row), #found, function(i)
                return string.format("%03d  %s", found[i], app.project:stock_name(found[i]))
            end, at)
            local rx = x + left + gap
            local rroom = room - left - gap
            local ry = y
            if add_why then
                w:label(rx, ry, rroom, add_why, app.colors.muted)
                ry = ry + w.row + gap // 4
            end
            local half = (rroom - gap) // 2
            local id_tag = ui.text_width("Id") + 8 * u
            local name_tag = ui.text_width("Name") + 8 * u
            w:label(rx, ry, id_tag, "Id", app.colors.muted)
            w:field("add_id", rx + id_tag, ry, half - id_tag, add_id, {max = 63, placeholder = "An id"})
            w:label(rx + half + gap, ry, name_tag, "Name", app.colors.muted)
            w:field("add_name", rx + half + gap + name_tag, ry, half - name_tag, add_name,
                    {max = app.project.DUELIST_NAME_MAX - 1, placeholder = "A name (none: its base's)"})
            ry = ry + w.row + gap // 4
            w:button("add_duelist", rx, ry, half, "Add")
            w:button("cancel_add", rx + half + gap, ry, half, "Cancel")
            return
        end
        local tag = ui.text_width("Search") + 8 * u
        w:label(x, y, tag, "Search", app.colors.muted)
        w:field("add_search", x + tag, y, room - tag, add_search,
                {max = 30, keeps = true, placeholder = "A stock duelist's name"})
        y = y + w.row + gap // 2
        local found, at = found_stock(), nil
        for i, id in ipairs(found) do if id == add_base then at = i end end
        local list_height = math.max(height - y - 4 * (w.row + gap // 2), w.row)
        w:list("stock", x, y, room, list_height, #found, function(i)
            return string.format("%03d  %s", found[i], app.project:stock_name(found[i]))
        end, at)
        y = y + list_height + gap // 2
        local id_tag = ui.text_width("Id") + 8 * u
        w:label(x, y, id_tag, "Id", app.colors.muted)
        w:field("add_id", x + id_tag, y, room - id_tag, add_id, {max = 63, placeholder = "An id"})
        y = y + w.row + gap // 2
        local name_tag = ui.text_width("Name") + 8 * u
        w:label(x, y, name_tag, "Name", app.colors.muted)
        w:field("add_name", x + name_tag, y, room - name_tag, add_name,
                {max = app.project.DUELIST_NAME_MAX - 1, placeholder = "A name (none: its base's)"})
        y = y + w.row + gap // 2
        local button = (room - gap) // 2
        w:button("add_duelist", x, y, button, "Add")
        w:button("cancel_add", x + button + gap, y, button, "Cancel")
        y = y + w.row + gap // 2
        if add_why then w:label(x, y, room, add_why, app.colors.muted) end
    end

    function screen.draw(top, width, height)
        local u, gap = ui.unit, 12 * ui.unit
        local x, room = gap, width - 2 * gap
        local y = top + gap // 2
        -- Short: less than 8 rows under the two headings (a phone: 8 * 90 and where they end, of 720), so the
        -- list, drawn under them and the detail, would show one or two rows. The headings are then left out, the
        -- list goes left over the whole height, and what matters beside it in a column of its own.
        local body = y + 2 * w.row + gap // 2
        local short = height < 8 * w.row + body
        if not short then
            w:label(x, y, room, "This mod's duelists, as the game reads them.", app.colors.muted)
            w:label(x, y + w.row, room, "Slots depend on the other mods; duelists/<id>.json is not read here.",
                    app.colors.muted)
            y = body
        end
        if strong then return app.level_pane.draw(x, short and y or top + gap // 2, room, height, gap, strong) end
        if adding then return draw_add(x, y, room, height, gap, short) end
        local list = rows()
        local at = row_at(list, selected)
        if selected and not at then selected = nil end
        local row = at and list[at] or nil
        -- The buttons first, so the detail and the list can take what is left.
        local button = (room - gap) // 2
        local locked_list = app.project.duelist_lock ~= nil
        local refused_remove = row ~= nil and not row.locked and renumbers(list, at)
        local can_remove = row ~= nil and not row.locked and not refused_remove and named_at(list, row.identity) == at

        local function draw_short()
            local left = width * 2 // 5
            local right_x = x + left + gap
            local right_room = width - right_x - gap
            w:list("duelists", x, y, left - gap, math.max(height - y - gap, w.row), #list, function(i)
                local each = list[i]
                local right
                if each.refused then right = "refused"
                elseif each.locked then right = "locked"
                else right = (each.kind == "replace" and "replaces " or "copies ") .. tostring(each.base or "-") end
                return string.format("%s  %s", tostring(each.identity), tostring(each.name or "")), right
            end, at)
            local half = (right_room - gap) // 2
            local ry = y
            w:button("add", right_x, ry, half, "Add a duelist...", {disabled = locked_list})
            w:button("remove", right_x + half + gap, ry, half, "Remove", {disabled = not can_remove})
            ry = ry + w.row + gap // 2
            -- The reason first, then what the entry is, then its name: these are never left out.
            local reason = name_why or (row and (row.locked_why or row.refused)) or
                           (refused_remove and "Removing it would renumber the entries after it" or nil)
            if reason then
                w:label(right_x, ry, right_room, reason, app.colors.muted)
                ry = ry + w.row
            end
            if locked_list then
                w:label(right_x, ry, right_room, app.project:duelists_note() or "", app.colors.muted)
                ry = ry + w.row
            elseif row then
                local base = row.base and string.format("%d  %s", row.base, tostring(row.stock_name)) or "-"
                w:label(right_x, ry, right_room, string.format("Identity: %s, %s %s", tostring(row.identity),
                         row.kind == "replace" and "replaces" or "copies", base), app.colors.text)
                ry = ry + w.row
                -- Its name: edited only where the row is the one the game reads (not a refused duplicate).
                local opponent = opponent_of(row)
                if opponent then right_room = right_room - app.level_pane.button("strength", right_x + right_room, ry, opponent) - gap end
                if named_at(list, row.identity) == at and not row.locked then
                    local own = row.own_name and row.name or ""
                    w:field("duelist_name", right_x, ry, right_room, own,
                            {max = app.project.DUELIST_NAME_MAX - 1, placeholder = "Its name (none: its base's)"})
                else
                    w:label(right_x, ry, right_room, "Name: " .. tostring(row.name or ""), app.colors.muted)
                end
                right_room = width - right_x - gap
                ry = ry + w.row
                -- The deck line and the kept line: only while they fit.
                local deck
                if not row.refused then
                    if row.positional then
                        deck = "No id of its own: give it an id to name its deck and drops"
                    elseif row.kind == "copy" and not app.project:added_row(app.project:mod_id() .. ":" .. row.identity) then
                        deck = "The game has no place or name for a deck and drops of its own"
                    elseif row.kind == "copy" then
                        deck = "Its deck and drops start as its base's: they are in the Decks and Drops tabs"
                    else
                        deck = "Its deck and drops are its stock duelist's, in the Decks and Drops tabs"
                    end
                end
                if deck and ry + w.row <= height then
                    w:label(right_x, ry, right_room, deck, app.colors.muted)
                    ry = ry + w.row
                end
                if #row.badges > 0 and ry + w.row <= height then
                    w:label(right_x, ry, right_room, "Kept as they are: " .. table.concat(row.badges, ", "),
                            app.colors.muted)
                end
            else
                w:label(right_x, ry, right_room, "Pick an entry", app.colors.muted)
            end
        end
        if short then return draw_short() end

        w:button("add", x, y, button, "Add a duelist...", {disabled = locked_list})
        w:button("remove", x + button + gap, y, button, "Remove", {disabled = not can_remove})
        y = y + w.row + gap // 2
        if locked_list then
            w:label(x, y, room, app.project:duelists_note() or "", app.colors.muted)
            y = y + w.row
        elseif row then
            local opponent = opponent_of(row)
            local used = opponent and app.level_pane.button("strength", x + room, y, opponent) + gap or 0
            w:label(x, y, room - used, "Identity: " .. tostring(row.identity), app.colors.text)
            y = y + w.row
            local base = row.base and string.format("%d  %s", row.base, tostring(row.stock_name)) or "-"
            w:label(x, y, room, (row.kind == "replace" and "Replaces " or "Copies ") .. base, app.colors.text)
            y = y + w.row
            -- Its name: edited only where the row is the one the game reads (not a refused duplicate).
            -- The field is the entry's own name, empty when it has none (the base's is shown above).
            if named_at(list, row.identity) == at and not row.locked then
                local own = row.own_name and row.name or ""
                w:field("duelist_name", x, y, room, own,
                        {max = app.project.DUELIST_NAME_MAX - 1, placeholder = "Its name (none: its base's)"})
                if name_why then
                    y = y + w.row
                    w:label(x, y, room, name_why, app.colors.muted)
                end
            else
                w:label(x, y, room, "Name: " .. tostring(row.name or ""), app.colors.muted)
            end
            y = y + w.row
            if not row.refused then
                -- A duelist plays with its base's deck and drops until they are edited, under the key the game
                -- knows it by, "<mod>:<id>" (duelists.c read_one_duelist). An entry without an id has none.
                if row.positional then
                    w:label(x, y, room, "No id of its own: give it an id to name its deck and drops", app.colors.muted)
                elseif row.kind == "copy" and not app.project:added_row(app.project:mod_id() .. ":" .. row.identity) then
                    w:label(x, y, room, "The game has no place or name for a deck and drops of its own", app.colors.muted)
                elseif row.kind == "copy" then
                    w:label(x, y, room, "Its deck and drops start as its base's: they are in the Decks and Drops tabs",
                            app.colors.muted)
                else
                    w:label(x, y, room, "Its deck and drops are its stock duelist's, in the Decks and Drops tabs",
                            app.colors.muted)
                end
                y = y + w.row
            end
            if #row.badges > 0 then
                w:label(x, y, room, "Kept as they are: " .. table.concat(row.badges, ", "), app.colors.muted)
                y = y + w.row
            end
            local note = row.locked_why or row.refused
            if note then
                w:label(x, y, room, note, app.colors.muted)
                y = y + w.row
            end
            if refused_remove then
                w:label(x, y, room, "Removing it would renumber the entries after it", app.colors.muted)
                y = y + w.row
            end
        else
            w:label(x, y, room, "Pick an entry below", app.colors.muted)
            y = y + w.row
        end
        y = y + gap // 2
        w:list("duelists", x, y, room, math.max(height - y - gap, w.row), #list, function(i)
            local each = list[i]
            local right
            if each.refused then right = "refused"
            elseif each.locked then right = "locked"
            else right = (each.kind == "replace" and "replaces " or "copies ") .. tostring(each.base or "-") end
            return string.format("%s  %s", tostring(each.identity), tostring(each.name or "")), right
        end, at)
    end

    function screen.act(action)
        local key, kind = action.id, action.kind
        if strong then
            local _, done = app.level_pane.act(action, strong)
            if done then strong = nil end
            return
        end
        local list = rows()
        if key == "duelists" and action.row then
            selected = list[action.row] and list[action.row].key
            name_why = nil -- the note was the last row's
        elseif key == "duelist_name" and selected then
            -- Every change is the row's name at once: the field shows what the project has.
            if kind == "change" then
                local at = row_at(list, selected)
                local row = at and list[at]
                if row and named_at(list, row.identity) == at and not row.locked then
                    local renamed, why = app.levels.renaming(app.project, function()
                        return app.project:set_duelist_name(row.identity, action.text ~= "" and action.text or nil)
                    end)
                    if renamed then
                        name_why = nil
                    else
                        -- The C refuses it (32 bytes or more: collect_duelists), so the screen says so.
                        name_why = why or string.format("A name is under %d bytes", app.project.DUELIST_NAME_MAX)
                    end
                end
            end
        elseif key == "remove" and selected then
            local at = row_at(list, selected)
            local row = at and list[at]
            if row then
                local removed, why = app.levels.taking(app.project, opponent_of(row), function()
                    return app.project:remove_duelist(row.identity)
                end)
                if removed then selected, name_why = nil, nil else name_why = why end
            end
        elseif key == "strength" and selected then
            local at = row_at(list, selected)
            strong = at and opponent_of(list[at])
        elseif key == "add" then
            -- A fresh panel: what was typed for a last try is not carried into this one.
            adding, add_why, add_search, add_id, add_name = true, nil, "", "", ""
        elseif key == "cancel_add" then
            adding = false
        elseif key == "add_search" and kind == "change" then
            add_search = action.text
        elseif key == "stock" and action.row then
            add_base = found_stock()[action.row] or add_base
        elseif key == "add_id" and kind == "change" then
            add_id = action.text
        elseif key == "add_name" and kind == "change" then
            add_name = action.text
        elseif key == "add_duelist" then
            add_why = nil
            if add_id == "" then add_why = "Give it an id"
            elseif #add_id >= app.project.DUELIST_KEY_MAX then
                add_why = string.format("An id is under %d letters", app.project.DUELIST_KEY_MAX)
            elseif not utf8.len(add_id) then add_why = "An id is text the game can show"
            else
                for _, row in ipairs(list) do
                    if row.identity == add_id then add_why = "That id is taken" end
                end
            end
            if not add_why then
                local added, why = app.project:add_duelist(add_base, add_id, add_name ~= "" and add_name or nil)
                if added then
                    add_id, add_name, adding = "", "", false
                elseif add_name ~= "" and #add_name >= app.project.DUELIST_NAME_MAX then
                    -- The C refuses it (32 bytes or more: collect_duelists), so the panel says so.
                    add_why = string.format("A name is under %d bytes", app.project.DUELIST_NAME_MAX)
                else
                    add_why = why or "It could not be added"
                end
            end
        end
    end

    return screen
end
