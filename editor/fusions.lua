-- The fusions of the mod open: the disc's table with the mod's rules over it, on one list, and
-- the three cards of a rule added below it.
return function(app)
    local ui, w = app.ui, app.w
    local chosen, picking = {}, nil      -- the cards picked for a new rule; the one being picked
    local search, pick_search = "", ""
    local selected = nil                -- the pair chosen in the list
    local screen = {}

    local TITLES = {{key = "first", title = "First card"}, {key = "second", title = "Second card"},
                    {key = "result", title = "Result card"}}

    local LAST_DISC = 722   -- the disc's cards end here; the mod's own are numbered from 723

    local row_cache = {}    -- the list for a search and a table
    -- A row's joined lower-case text and its number strings, kept by the row itself: after a rule
    -- changes, the table's rows are the same tables but for the edited pairs, so only new rows are
    -- worked out. Dropped in screen.shown(), as the names are.
    local text_of = setmetatable({}, {__mode = "k"})
    local numbers_of = setmetatable({}, {__mode = "k"})
    local names = {}

    function screen.shown()
        chosen, picking, search, pick_search, selected = {}, nil, "", "", nil
        row_cache, row_of_list, row_of_pair, row_of_at = {}, nil, nil, nil
        text_of, numbers_of, names = setmetatable({}, {__mode = "k"}), setmetatable({}, {__mode = "k"}), {}
    end

    -- Escape leaves the picker, then the screen.
    function screen.back()
        if not picking then return false end
        picking = nil
        return true
    end

    local function name(id) return id and app.project:fusion_name(id) or "" end

    -- A card's row: its number, or a plus for one of the mod's own, then its name.
    local function card_row(id)
        if type(id) ~= "number" then return "" end
        local card_name = app.project:card_name(id)
        if id > LAST_DISC then return "+  " .. card_name end
        return string.format("%03d  %s", id, card_name)
    end

    -- What the list shows: every fusion of the mod's table whose cards' names (or numbers) have the
    -- search in them. The table is thousands of rows and this runs on every draw, so a card's
    -- lower-case name, a row's text and the list are worked out once per search and table (the
    -- project keeps one table until a rule changes).
    -- One lower-case name for each card: an own card is found by its own name, a number only as a disc card.
    local function lower(id)
        if type(id) ~= "number" then return "" end
        local text = names[id]
        if not text then
            text = app.project:fusion_name(id):lower()
            names[id] = text
        end
        return text
    end

    local function rows()
        local table_rows = app.project:fusion_rows()
        -- Nothing searched: the table's rows themselves.
        if search == "" then return table_rows end
        if row_cache.rows ~= table_rows then row_cache = {rows = table_rows} end
        if row_cache.search == search then return row_cache.out end
        local out = {}
        local wanted = search:lower()
        for _, row in ipairs(table_rows) do
            local text = text_of[row]
            if not text then
                text = lower(row.a) .. " " .. lower(row.b) .. " " .. (row.result and lower(row.result) or "")
                text_of[row] = text
            end
            local numbers = numbers_of[row]
            if not numbers then
                numbers = {}
                for _, id in ipairs({row.a, row.b, row.result}) do
                    if type(id) == "number" and id <= LAST_DISC then numbers[id] = tostring(id) end
                end
                numbers_of[row] = numbers
            end
            -- The search may run over two names ("elf kuri"), so it is looked for in the joined text.
            if text:find(wanted, 1, true) or numbers[row.a] == wanted or numbers[row.b] == wanted or
               numbers[row.result] == wanted then
                out[#out + 1] = row
            end
        end
        row_cache.search, row_cache.out = search, out
        return out
    end

    -- The row of the chosen pair: worked out once per list and pair (the list is the same table
    -- until the search or the rules change).
    local row_of_list, row_of_pair, row_of_at

    local function row_of(list, pair)
        if not pair then return nil end
        if row_of_list == list and row_of_pair == pair then return row_of_at end
        row_of_at = nil
        for i, row in ipairs(list) do
            if row.a == pair.a and row.b == pair.b then
                row_of_at = i
                break
            end
        end
        row_of_list, row_of_pair = list, pair
        return row_of_at
    end

    local function changed(pair)
        return pair ~= nil and app.project:fusion_changed(pair.a, pair.b)
    end

    -- The cards picked so far, as one line.
    local function picked_line()
        if not (chosen.first or chosen.second or chosen.result) then return "Pick the two cards and the result" end
        return string.format("%s + %s = %s", name(chosen.first), name(chosen.second), name(chosen.result))
    end

    -- Whether the picker takes the window: open, with its search focused and a finger's keyboard up (main.lua draws
    -- no tabs and no bar then). A picker opened by a key press gets the focus after the draw that opened it.
    function screen.whole() return picking ~= nil and w:typing("pick_search") end

    -- The picker of one card: a search and the cards it finds.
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
        end, #found > 0 and 1 or nil)
    end

    -- The fusions of the card an own card is a copy of, as a line.
    local function copy_line(id)
        if not (type(id) == "number" and id > LAST_DISC) then return nil end
        local base = app.project:fusion_base(id)
        if not base then return nil end
        return "It also makes the fusions of " .. base .. ", as its copy"
    end

    -- A card picked for the new rule that is one of the mod's own.
    local function picked_own()
        for _, each in ipairs(TITLES) do
            local id = chosen[each.key]
            if type(id) == "number" and id > LAST_DISC then return id end
        end
    end

    -- The own card the table's search has come down to: the first whose name it has in it.
    local function searched_own()
        if search == "" then return nil end
        local wanted = search:lower()
        for _, id in ipairs(app.project:pool_search(search)) do
            if type(id) == "number" and id > LAST_DISC and
               app.project:card_name(id):lower():find(wanted, 1, true) then return id end
        end
    end

    function screen.draw(top, width, height)
        local u, gap = ui.unit, 12 * ui.unit
        local x, room = gap, width - 2 * gap
        local y = top + gap // 2
        local tag = ui.text_width("Search") + 8 * u
        -- Five lines are drawn above the list: if three rows do not fit under them, the list
        -- would be off the screen, so the rest goes beside it.
        local short = height - (top + gap // 2 + 5 * (w.row + gap // 2)) - gap < 3 * w.row

        -- The chosen row may be gone since (a Take out hides a pair the disc does not
        -- fuse): the buttons then act on nothing, not on a row no longer shown. This is
        -- done before anything asks for the row.
        local list = rows()
        if selected and not row_of(list, selected) then selected = nil end
        -- The chosen row, and whether one of its cards is the mod's own.
        local sel_row = selected and list[row_of(list, selected)]
        local sel_own = sel_row ~= nil and
            ((type(sel_row.a) == "number" and sel_row.a > LAST_DISC) or
             (type(sel_row.b) == "number" and sel_row.b > LAST_DISC))

        -- Every field, button and label is written once here, and placed by either layout.
        local function search_field(fx, fy, fw)
            w:field("search", fx, fy, fw, search, {max = 30, keeps = true, placeholder = "Card name or number"})
        end
        local function pick_button(each, bx, by, bw)
            w:button("pick_" .. each.key, bx, by, bw, each.title, {accent = chosen[each.key] ~= nil})
        end
        local function add_button(bx, by, bw)
            w:button("add", bx, by, bw, "Add fusion",
                     {disabled = not (chosen.first and chosen.second and chosen.result)})
        end
        local function take_out_button(bx, by, bw)
            w:button("take_out", bx, by, bw, "Take out", {disabled = selected == nil})
        end
        local function reset_button(bx, by, bw)
            -- An own card's reset deletes the rule, so its base's fusions come back.
            w:button("reset", bx, by, bw, sel_own and "As its base" or "As on the disc",
                     {disabled = not changed(selected)})
        end
        local function picked(lx, ly, lw)
            w:label(lx, ly, lw, picked_line(), app.colors.muted)
        end
        -- The hint: the chosen row's "never", or the copy line of the picked or searched own card.
        local hint
        if sel_own and not sel_row.result then
            hint = "Never: not even its base's fusion"
        else
            hint = copy_line(picked_own() or searched_own())
        end
        local function caption(lx, ly, lw, room_for_hint)
            -- The list is the disc's fusions with this mod's rules over them: another installed mod's are not shown.
            local text = "The disc's fusions with this mod's rules; other mods' are not shown"
            -- With no room for a line of its own the hint takes the caption's place.
            if hint and not room_for_hint then text = hint end
            w:label(lx, ly, lw, text, app.colors.muted)
            if hint and room_for_hint then
                w:label(lx, ly + w.row + gap // 2, lw, hint, app.colors.muted)
                return 2 * (w.row + gap // 2)
            end
            return w.row + gap // 2
        end
        local function fusion_list(lx, ly, lw, lh)
            w:list("fusions", lx, ly, lw, lh, #list, function(i)
                local row = list[i]
                local result = row.result and card_row(row.result) or "never"
                return card_row(row.a) .. " + " .. name(row.b), (row.mod and "mod " or "") .. result
            end, row_of(list, selected))
        end


        if short and not picking then
            -- Two columns, as the Cards screen: the search and the list left, the buttons and
            -- the picked cards right.
            local left = width * 9 // 20
            local right_x = x + left + gap
            local right = width - right_x - gap
            local half = (right - gap) // 2
            search_field(x, y, left)
            local list_y = y + w.row + gap // 2
            fusion_list(x, list_y, left, math.max(height - list_y - gap, w.row))
            local ry = y
            pick_button(TITLES[1], right_x, ry, half)
            pick_button(TITLES[2], right_x + half + gap, ry, half)
            ry = ry + w.row + gap // 2
            pick_button(TITLES[3], right_x, ry, half)
            add_button(right_x + half + gap, ry, half)
            ry = ry + w.row + gap // 2
            take_out_button(right_x, ry, half)
            reset_button(right_x + half + gap, ry, half)
            ry = ry + w.row + gap // 2
            picked(right_x, ry, right)
            caption(right_x, ry + 24 * u, right, false)
        else
            -- While the picker is open it has the only search on the screen, where this one was (a row
            -- more for its list): the text stays in `search` for when it closes.
            if picking then return draw_picker(x, y, room, height, gap, width) end
            w:label(x, y, tag, "Search", app.colors.muted)
            search_field(x + tag, y, room - tag)
            y = y + w.row + gap // 2
            local button = (room - 2 * gap) // 3
            for i, each in ipairs(TITLES) do
                pick_button(each, x + (i - 1) * (button + gap), y, button)
            end
            y = y + w.row + gap // 2
            picked(x, y, room)
            y = y + w.row + gap // 2
            add_button(x, y, button)
            take_out_button(x + button + gap, y, button)
            reset_button(x + 2 * (button + gap), y, button)
            y = y + w.row + gap // 2
            -- One more line only while the list keeps a row on the screen.
            local more = height - (y + 2 * (w.row + gap // 2)) - gap >= w.row
            y = y + caption(x, y, room, more)
            fusion_list(x, y, room, math.max(height - y - gap, w.row))
        end
    end

    function screen.act(action)
        local key = action.id
        if yfm.log then yfm.log(string.format("fusions: %s %s %s row %s text %s", key, action.kind or "", picking or "-", tostring(action.row), tostring(action.text))) end
        if key == "search" then
            if action.kind == "change" then search = action.text end
        elseif key == "pick_search" then
            if action.kind == "change" then pick_search = action.text end
            -- Enter takes the first card found, as a tap on its row would (Escape's done has no enter).
            if action.kind == "done" and action.enter then
                local found = app.project:pool_search(pick_search)
                -- With nothing found the search keeps the focus (Enter gave it up, widgets.lua): the keyboard stays.
                if found[1] then screen.act({id = "pick_found", kind = "row", row = 1})
                else w:focus("pick_search") end
            end
        elseif key == "pick_first" or key == "pick_second" or key == "pick_result" then
            picking, pick_search = key:sub(6), ""
            w:focus("pick_search")
        elseif key == "cancel_pick" then
            picking = nil
        elseif key == "pick_found" and action.row then
            local found = app.project:pool_search(pick_search)
            if picking and found[action.row] then chosen[picking] = found[action.row] end
            picking = nil
        elseif key == "add" then
            if yfm.log then yfm.log(string.format("fusions: add chosen %s %s %s", tostring(chosen.first), tostring(chosen.second), tostring(chosen.result))) end
            if chosen.first and chosen.second and chosen.result then
                app.project:set_fusion(chosen.first, chosen.second, chosen.result)
                selected = {a = math.min(chosen.first, chosen.second), b = math.max(chosen.first, chosen.second)}
                chosen = {}
            end
        elseif key == "take_out" and selected then
            app.project:set_fusion(selected.a, selected.b, nil)
            -- A pair the disc does not fuse is not shown once taken out: nothing is chosen any more.
            if not row_of(rows(), selected) then selected = nil end
        elseif key == "reset" and selected then
            app.project:set_fusion(selected.a, selected.b, "disc")
            if not row_of(rows(), selected) then selected = nil end
        elseif key == "fusions" and action.row then
            local row = rows()[action.row]
            if row then selected = {a = row.a, b = row.b} end
        end
    end

    return screen
end
