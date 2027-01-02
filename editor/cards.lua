-- The cards of the mod open: the disc's 722 on the left, the one chosen on the right.
return function(app)
    local ui, w, names = app.ui, app.w, app.names
    local Text = ui.include("card_text.lua")
    local Stars = ui.include("star_rules.lua")
    local effects = ui.include("effects.lua")(app) -- what a monster does on the field: panes of its own over the card's
    local search, rows, row = "", {}, 1
    local choosing = nil  -- the field whose value is being picked from a list, or the pane open: "more", "description", "notes"
    local asked = {}      -- what Choose was pressed for: asked.project and asked.part ("art" or "thumbnail")
    local typed = {}      -- a field as it is being typed, which may not be a value yet (an empty name)
    local screen = {}

    -- A row of the list is a disc card's number, or an item of app.project:added_cards() (a table): the two are told
    -- apart here, so that the rest of the file reads as it did.
    local DUPLICATE = "Another entry has its key" -- the reason a locked entry gives when its key is another's too
    local function is_added(row) return type(row) == "table" end
    local function card_of(row) return is_added(row) and app.project:added_card(row) or app.project:card(row) end
    local function name_of(row) return card_of(row).name end
    local function changed_of(row) return is_added(row) and row.touched or app.project:is_changed(row) end
    -- A field set, of the added card's own or of the disc card's entry: tags as a text, made a list first.
    local function set_of(row, key, value)
        if not is_added(row) then return app.project:set(row, key, value) end
        if key == "tags" and type(value) == "string" then value = app.project.read_tags(value) end
        return app.project:set_added(row, key, value)
    end
    -- What a member of the mod names an added card by ("mod-id:key:1"), as Project:own_text gives it: nil for a disc card
    -- and for added cards the game does not make (a locked one has no id).
    local function own_text_of(item)
        if not is_added(item) or not app.project or not app.project.added_rules then return nil end
        return app.project.added_rules.text(item, app.project:mod_id())
    end
    -- The modder's notes: the disc card's, or the added one's entry's when it gave none.
    local function notes_of(row)
        if not is_added(row) then return app.project:notes(row) end
        if row.given.notes ~= nil then return row.given.notes end
        local notes = type(row.entry) == "table" and row.entry.notes or nil
        return type(notes) == "string" and notes or ""
    end

    local CHOICES = {
        type = {title = "Type", names = names.types},
        attribute = {title = "Attribute", names = names.attributes},
        star1 = {title = "Guardian star 1", stars = true}, -- as the mod names them
        star2 = {title = "Guardian star 2", stars = true},
        frame = {title = "Frame", names = names.frames, pane = "more"}, -- picked from that pane, which it goes back to
    }
    CHOICES.effect = {title = "Plays as", list = function(id) return app.project:effects_for(id) end}
    local LIMITS = {attack = 5110, defense = 5110, level = 12, price = 999999}

    -- Whether a text, a name or a key, holds what is searched: all of them when nothing is.
    local function holds(text, wanted)
        return wanted == "" or tostring(text or ""):lower():find(wanted:lower(), 1, true) ~= nil
    end

    -- The added cards the search holds, in the mod's order, first; then the disc's, ranked. The row shown stays shown;
    -- with nothing shown yet the disc's first card is, an added one being no card of the disc.
    local function filter()
        local chosen = rows[row]
        rows, row = {}, 1
        for _, item in ipairs(app.project:added_cards()) do
            if holds(item.key, search) or holds(app.project:added_card(item).name, search) then rows[#rows + 1] = item end
        end
        for _, id in ipairs(app.project:ranked(yfm.cards.count, function(id) return app.project:card(id).name end,
                                             search)) do
            rows[#rows + 1] = id
        end
        for i, id in ipairs(rows) do if id == chosen then row = i end end
        -- Another row shown (another number, an item for a number or the other way round, or none): what was open is
        -- shut. The same row shown keeps its pane.
        if rows[row] ~= chosen then
            choosing, typed = nil, {}
            effects.shut()
        end
        if not chosen and search == "" then
            for i, id in ipairs(rows) do
                if not is_added(id) then
                    row = i
                    break
                end
            end
        end
        w:scroll_to("cards", row)
    end

    function screen.shown()
        search, rows, row, choosing, typed = "", {}, 1, nil, {}
        effects.shut()
        filter()
        -- The first mod opened starts on the card the game showed, and the bar says which it is.
        -- A card a mod added is not on the disc: yfm.cards.disc has nothing for it, and the
        -- rows are then left at the first card.
        -- yfm.cards.on_screen_own ("mod-id:key:1") names the added card the game showed: if this
        -- mod is its owner, start on that added card's row, and the bar says its name.
        local on_own = false
        if app.on_screen_own then
            -- An entry with a "count" makes several cards, ":1", ":2"...: one row of the list for them all.
            local function entry_of(text) return text and text:gsub(":%d+$", "") or nil end
            for i, id in ipairs(rows) do
                if is_added(id) and entry_of(own_text_of(id)) == entry_of(app.on_screen_own) then
                    row = i
                    w:scroll_to("cards", row)
                    app.message = name_of(id) .. " is on the screen."
                    on_own = true
                    break
                end
            end
        end
        if not on_own then
            local card = app.start_card()
            local disc = card and card >= 1 and card <= yfm.cards.count and yfm.cards.disc(card)
            if disc then
                for i, id in ipairs(rows) do
                    if id == card then row = i end
                end
                w:scroll_to("cards", row)
                -- Opened by "Edit this card", the mod was opened for that card: the bar only says which it is.
                if app.edit_now then
                    app.message = disc.name .. " is on the screen."
                else
                    app.message = disc.name .. " is on the screen: open or name a mod to change it."
                end
            end
        end
        -- The card the game showed starts the first mod opened, once: after it the rows are the player's.
        app.start_card()
        app.on_screen_own = nil
    end

    -- The card currently shown in the Cards screen, as app.save compares it with the running game: its disc number
    -- (1..722) or its identity text ("mod-id:key:1"), and the card as this mod has it (its ATK, DEF and level).
    function screen.shown_card()
        if row < 1 or row > #rows then return nil end
        local shown = rows[row]
        return is_added(shown) and own_text_of(shown) or shown, card_of(shown)
    end

    function screen.back()
        if effects.back() then return true end
        if not choosing then return false end
        local pane = (choosing == "description" or choosing == "notes" or choosing == "picture") and "more" or
            CHOICES[choosing] and CHOICES[choosing].pane
        choosing, typed = pane, {}
        return true
    end

    -- The chooser's answer, for the picture asked for: it may be of another card than the one shown by now.
    function screen.picture(e)
        if not app.project then return end
        local part, project, item = asked.part, asked.project, asked.item
        asked = {}
        if item then -- for an added card: the answer is its, whatever card e names
            local still = false
            for _, each in ipairs(app.project:added_cards()) do if each == item then still = true end end
            if not still then -- taken out meanwhile: the file is dropped, nothing is set
                if e.path then
                    ui.folder(project and project.folder or app.project.folder)
                    ui.drop_picture(e.path)
                    ui.folder()
                end
                return
            end
            if project and project ~= app.project then return end
            if e.path then
                app.copies[#app.copies + 1] = {path = e.path}
                ui.folder()
                ui.folder(app.project.folder)
                app.project:set_added(item, part, e.path)
                app.message = ""
            elseif e.why then app.message = e.why end
            return
        end
        if project and project ~= app.project then -- of a mod that was left: not this one's, and not to stay there
            if e.path then
                ui.folder(project.folder)
                ui.drop_picture(e.path)
                ui.folder(app.project.folder)
            end
            return
        end
        if e.path then
            app.copies[#app.copies + 1] = {path = e.path} -- in the mod's folder already: main.lua settle_copies
            -- The name may be one a dropped picture had: what was kept of it to draw is let go.
            ui.folder()
            ui.folder(app.project.folder)
            if part then app.project:set_art(e.card, part, e.path) end
            app.message = ""
        elseif e.why then app.message = e.why end
    end

    local function value_name(list, value) return list[value] or tostring(value) end
    local function effect_name(id) return string.format("%03d  %s", id, app.project:disc(id).name) end

    -- The names of a choice, 0 to the last. A star the card has and the mod no longer declares is one of them too: out of the
    -- list, the first key pressed in it would give the card another.
    local function names_of(choice, value)
        if not choice.stars then return choice.names end
        local names = Stars.names(app.project)
        if math.type(value) == "integer" and value <= Stars.MOST then
            for star = #names + 1, value do names[star] = "Star " .. star .. " (not set)" end
        end
        return names
    end

    -- The rows of the list open: how many, the name of each, and the one the card has.
    local function choice_rows(id, card)
        local choice = CHOICES[choosing]
        if not choice.list then
            local list = names_of(choice, card[choosing])
            return #list + 1, function(i) return list[i - 1] end,
                math.type(card[choosing]) == "integer" and card[choosing] + 1 or nil
        end
        local list, at = choice.list(id), nil
        for i, value in ipairs(list) do if value == app.project:effect_of(id) then at = i end end
        return #list, function(i) return effect_name(list[i]) end, at
    end

    local function draw_choices(x, y, width, height, id, card)
        local choice = CHOICES[choosing]
        if is_added(id) and choice.list then return end -- "Plays as" is the disc card's: an added one has none
        local button = ui.text_width("Cancel") + 24 * ui.unit
        w:label(x, y, width - button, choice.title, app.colors.text)
        w:button("cancel", x + width - button, y, button, "Cancel")
        y = y + w.row + 8 * ui.unit
        local count, name, at = choice_rows(id, card)
        w:list("choices", x, y, width, height - w.row - 8 * ui.unit, count, name, at)
    end

    -- A pane to write several lines in. With a finger's keyboard up the field has all the room above that, the button and the
    -- count at its left: at the right edge the phone's own bar may lie over them.
    local function draw_writing(x, y, width, height, window, key, text, lines, said, short, color)
        local u = ui.unit
        local button = ui.text_width("Done") + 24 * u
        if app.writing then
            w:button("text_done", x, y, button, "Done")
            w:label(x, y + w.row + 8 * u, button, short, color)
            w:area(key, x + button + 8 * u, y, width - button - 8 * u, math.max(app.above_keyboard(window) - y, 28 * u), text, lines)
            return
        end
        w:button("text_done", x + width - button, y, button, "Done")
        w:label(x, y, width - button, said, color)
        y, height = y + w.row + 8 * u, height - w.row - 8 * u
        w:area(key, x, y, width, math.min(height, (Text.LINES + 1) * 20 * u + 8 * u), text, lines)
    end

    -- The card's text, in the lines the game breaks it in.
    local function draw_text(x, y, width, height, window, card)
        local lines = #Text.lines(card.description or "")
        local said = string.format("Text: %d of %d lines", lines, Text.LINES)
        if lines > Text.LINES then said = string.format("Text: %d lines, the card shows %d at a time", lines, Text.LINES) end
        draw_writing(x, y, width, height, window, "description", card.description or "", function(text) return Text.lines(text) end, said,
                     lines > Text.LINES and lines .. " lines" or lines .. " of " .. Text.LINES,
                     lines > Text.LINES and app.colors.text or app.colors.muted)
    end

    -- The modder's notes on it, broken by the field's width: while writing, the button stands beside it.
    local function draw_notes(x, y, width, height, window, row)
        local room = width - (app.writing and ui.text_width("Done") + 32 * ui.unit or 0) - 16 * ui.unit
        local space = ui.text_width("a a") - ui.text_width("aa")
        draw_writing(x, y, width, height, window, "notes", notes_of(row),
                     function(text) return Text.lines(text, room, ui.text_width, space) end,
                     "Notes: yours, the game does not show them", "Notes", app.colors.muted)
    end

    -- The lines of a card: `add(line, field, choice, g)` gives them, each a function that draws it at the y it is given.
    -- While a finger's keyboard covers the lower half of the screen, the line being typed in comes first.
    local function draw_lines(x, y, width, card, add)
        local u = ui.unit
        local gap = math.max(6 * u, 2)
        local half, tag = (width - 2 * gap) // 2, math.max(ui.text_width("Attribute"), ui.text_width("Password")) + 8 * u
        local focused, first, lines = w:focused(), 1, {}
        local function line(keys, draw)
            lines[#lines + 1] = draw
            if ui.touch > 0 and keys[focused] then first = #lines end
        end
        local function field(y, column, key, title, options, value)
            local at = x + column * (half + 2 * gap)
            w:label(at, y, tag, title, app.colors.muted)
            w:field(key, at + tag, y, half - tag, typed[key] or value or tostring(card[key] or ""), options)
        end
        local function choice(y, column, key, title)
            local at = x + column * (half + 2 * gap)
            w:label(at, y, tag, title, app.colors.muted)
            w:button(key, at + tag, y, half - tag, value_name(names_of(CHOICES[key], card[key]), card[key]))
        end
        add(line, field, choice, {gap = gap, half = half, tag = tag, pad = 24 * u})
        for i = first, #lines do
            lines[i](y)
            y = y + w.row + gap
        end
    end

    -- What a card has beside its first page: what the Password screen asks for it and what it costs there, its frame, its
    -- tags and its text; for an added card, its frame, tags, text and what it may be won from.
    local function draw_more(x, y, width, row, card)
        local project, added = app.project, is_added(row)
        draw_lines(x, y, width, card, function(line, field, choice, g)
            line({}, function(y)
                local done = ui.text_width("Done") + g.pad
                local twin = not added and project:password_twin(row)
                local said = twin and project:card(twin).name .. " has this password too: the game gives " ..
                    (twin < row and "that card" or "this one")
                if twin then -- the sentence has the room the button would take
                    w:label(x, y, width - done - g.gap, said)
                else
                    local beside = added and "Take it out" or "New card from it"
                    local button = ui.text_width(beside) + g.pad
                    w:label(x, y, width - done - button - 2 * g.gap, card.name)
                    if not (added and row.locked == DUPLICATE) then
                        w:button(added and "remove_added" or "new_card", x + width - done - g.gap - button, y, button, beside)
                    end
                end
                w:button("more_done", x + width - done, y, done, "Done")
            end)
            -- A locked entry changes nothing: only its page, and Take it out there.
            if added and row.locked then return end
            if added then
                line({tags = true}, function(y)
                    choice(y, 0, "frame", "Frame")
                    field(y, 1, "tags", "Tags", {max = 200, placeholder = "god, hero"}, project.tags_text(card.tags))
                end)
                line({}, function(y)
                    local at, notes = x + g.half + 2 * g.gap, notes_of(row):gsub("%s+", " ")
                    w:label(x, y, g.tag, "Text", app.colors.muted)
                    w:button("text", x + g.tag, y, g.half - g.tag, ((card.description or ""):gsub("%s+", " ")))
                    w:label(at, y, g.tag, "Notes", app.colors.muted)
                    w:button("write_notes", at + g.tag, y, g.half - g.tag, notes ~= "" and notes or "None")
                end)
                line({}, function(y) -- three buttons sharing it evenly, so that no line is added
                    local each = (width - 2 * g.gap) // 3
                    local art = row.given.art ~= nil or row.given.thumbnail ~= nil
                    w:button("drops", x, y, each, "Can be won: " .. (card.drops and "yes" or "no"))
                    w:button("opponents", x + each + g.gap, y, each,
                             "Opponents: " .. (card.opponents and "yes" or "no"))
                    w:button("picture", x + 2 * (each + g.gap), y, each,
                             art and "Picture: the mod's" or "Picture: its base's")
                end)
                return
            end
            local id = row
            local art = project:art(id)
            local art_said = (art.big or art.small) and "The mod's" or "The disc's"
            local function picture(y, at, room, g)
                w:label(at, y, g.tag, "Picture", app.colors.muted)
                w:button("picture", at + g.tag, y, room - g.tag, art_said)
            end
            if project:is_monster(card) then
                line({}, function(y) -- half and half, as the Text and Notes line
                    w:label(x, y, g.tag, "Effects", app.colors.muted)
                    w:button("effects", x + g.tag, y, g.half - g.tag, effects.said(id))
                    picture(y, x + g.half + 2 * g.gap, g.half, g)
                end)
            else
                line({}, function(y) picture(y, x, width, g) end) -- alone: a phone has no room for another line
            end
            line({password = true, price = true}, function(y)
                if project:password_locked() then
                    w:label(x, y, width, "Passwords: the mod.json has them in a way only a text editor can change", app.colors.muted)
                    return
                end
                field(y, 0, "password", "Password", {digits = true, max = 8, placeholder = "None"})
                field(y, 1, "price", "Price", {digits = true, max = 6})
            end)
            line({tags = true}, function(y)
                choice(y, 0, "frame", "Frame")
                field(y, 1, "tags", "Tags", {max = 200, placeholder = "god, hero"}, project.tags_text(card.tags))
            end)
            line({}, function(y)
                local at, notes = x + g.half + 2 * g.gap, project:notes(id):gsub("%s+", " ")
                w:label(x, y, g.tag, "Text", app.colors.muted)
                w:button("text", x + g.tag, y, g.half - g.tag, (card.description:gsub("%s+", " ")))
                w:label(at, y, g.tag, "Notes", app.colors.muted)
                w:button("write_notes", at + g.tag, y, g.half - g.tag, notes ~= "" and notes or "None")
            end)
        end)
    end

    -- A picture of a card: the first of `paths` (the mod's PNGs) that can be read, else the disc's, as the game does.
    -- Why one before it could not, or nil.
    local function draw_picture(x, y, width, height, id, small, paths)
        local why
        for _, path in ipairs(paths) do
            local ok, said = ui.picture(x, y, width, height, path[1], small, path[2])
            if ok then return why end
            why = why or path[1] .. ": " .. said
        end
        local ok, said = ui.picture(x, y, width, height, tostring(id), small, false)
        return why or not ok and said or nil
    end

    -- An added card's pictures: its given ones; else what its base shows, as the mod has it or the disc's.
    local function added_art(item)
        local given, base = item.given, item.base
        local base_art = base and app.project:art(base) or {}
        -- "art" serves both, as Project:art does for a disc's card: a thumbnail alone leaves the big one the base's.
        local big, small = given.art or base_art.big, given.thumbnail or given.art or base_art.small
        local own = given.art ~= nil or given.thumbnail ~= nil
        return {big = big, small = small, big_see_through = given.art_transparent or false,
                small_see_through = given.art_transparent or false, own = own}
    end

    -- The card's two pictures as the game makes them: the big one at the left; beside it a block for each, with what it is
    -- for over its file, and its button; then the buttons of both, and why one could not be read. A row is a disc card's
    -- number or an added item.
    local function draw_art(x, y, width, height, row, card)
        local u = ui.unit
        local item = is_added(row) and row or nil
        local art = item and added_art(item) or app.project:art(row)
        local id = item and item.base or row -- the disc's picture is the base's
        local gap, line, pad = 8 * u, 20 * u, 24 * u
        local done, choose = ui.text_width("Done") + pad, ui.text_width("Choose...") + pad
        ui.folder(app.project.folder)
        w:label(x, y, width - done - gap, card.name)
        w:button("picture_done", x + width - done, y, done, "Done")
        local top = y + w.row + gap
        local body = math.max(height - 2 * (w.row + gap) - gap - line, 1) -- left for the pictures
        local big_w = math.max(math.min(width * 2 // 5, body * 102 // 96), 1)
        local big_h, block = math.max(big_w * 96 // 102, 1), math.max(w.row, 2 * line)
        local side, edge = x + big_w + gap, x + width - choose
        local small_w = math.max(math.min(big_w // 3, block * 40 // 32), 1)
        local small_h = math.max(small_w * 32 // 40, 1)
        local big = {art.big and {art.big, art.big_see_through}}
        local small = {art.small and {art.small, art.small_see_through}}
        if art.big and art.small ~= art.big then small[#small + 1] = big[1] end
        local second = top + block + gap
        local why = draw_picture(x, top, big_w, big_h, id, false, big)
        local why_small = draw_picture(side, second + (block - small_h) // 2, small_w, small_h, id, true, small)
        -- A line of text, not a button's height: `at` is its top.
        local function say(left, at, room, text, color)
            w:label(left, at + (line - w.row) // 2, math.max(room, 1), text, color)
        end
        local no_file = item and "Its base's" or "The disc's own"
        local function words(left, at, title, file)
            at = at + (block - 2 * line) // 2
            say(left, at, edge - gap - left, title, app.colors.muted)
            say(left, at + line, edge - gap - left, file or no_file)
        end
        local shown = item and not art.own -- what is shown is its base's: the words say so, not its path
        words(side, top, "Battle and Library", not shown and art.big or nil)
        w:button("art_choose", edge, top + (block - w.row) // 2, choose, "Choose...")
        words(side + small_w + gap, second, "Hand and field", not shown and art.small or nil)
        w:button("thumbnail_choose", edge, second + (block - w.row) // 2, choose, "Choose...")
        local none, clear = not (art.big or art.small), art.big_see_through or art.small_see_through
        local buttons = {{"art_none", item and "Its base's again" or "The disc's again", none},
                         {"art_clear", "See-through: " .. (clear and "yes" or "no"), none}}
        if not item and art.small and art.small ~= art.big and art.big then buttons[3] = {"thumbnail_none", "Small as big"} end
        -- Each as wide as its words and an even share of what is left.
        local left, at = width - (#buttons - 1) * gap, x
        for _, button in ipairs(buttons) do left = left - ui.text_width(button[2]) - pad end
        for _, button in ipairs(buttons) do
            local wide = ui.text_width(button[2]) + pad + left // #buttons
            w:button(button[1], at, top + body + gap, wide, button[2], {disabled = button[3]})
            at = at + wide + gap
        end
        if why or why_small then
            say(x, top + body + gap + w.row + gap, width, why or why_small, app.colors.text)
        end
    end

    local function draw_card(x, y, width, id, card)
        draw_lines(x, y, width, card, function(line, field, choice, g)
            line({card_name = true}, function(y)
                local reset = ui.text_width("As on the disc") + g.pad
                w:label(x, y, g.tag, "Name", app.colors.muted)
                w:field("card_name", x + g.tag, y, width - g.tag - reset - g.gap, typed.card_name or card.name, {max = 40})
                w:button("reset", x + width - reset, y, reset, "As on the disc",
                         {disabled = not app.project:is_changed(id)})
            end)
            if app.project:is_monster(card) then
                line({attack = true, defense = true}, function(y)
                    field(y, 0, "attack", "ATK", {digits = true, max = 4})
                    field(y, 1, "defense", "DEF", {digits = true, max = 4})
                end)
                line({level = true}, function(y)
                    field(y, 0, "level", "Level", {digits = true, max = 2})
                    choice(y, 1, "attribute", "Attribute")
                end)
                line({}, function(y)
                    choice(y, 0, "star1", "Star 1")
                    choice(y, 1, "star2", "Star 2")
                end)
            end
            line({}, function(y) -- one line: a phone has no room under it
                choice(y, 0, "type", "Type")
                w:button("more", x + g.half + 2 * g.gap, y, g.half,
                         app.project:is_monster(card) and "Effects, frame, text" or "Password, frame, text")
            end)
            if #app.project:effects_for(id) > 0 then
                line({}, function(y)
                    local effect = app.project:effect_of(id)
                    local plays = app.project:disc(effect)
                    w:label(x, y, g.tag, "Effect", app.colors.muted)
                    w:button("effect", x + g.tag, y, width - g.tag,
                             plays and plays.type == card.type and effect_name(effect) or "None: pick the card it plays as")
                end)
            end
            if card.type == names.equip_type then
                line({equip_attack = true, equip_defense = true}, function(y)
                    local attack, defense = app.project:equip_bonus(id)
                    field(y, 0, "equip_attack", "Adds ATK", {digits = true, signed = true, max = 6}, tostring(attack))
                    field(y, 1, "equip_defense", "Adds DEF", {digits = true, signed = true, max = 6}, tostring(defense))
                end)
                if app.project:bonus_by_type(id) then
                    line({}, function(y)
                        w:label(x, y, width, "Some types of monster get another: the mod.json's \"bonus_if\"", app.colors.muted)
                    end)
                end
            end
            if app.project:is_attack_trap(id) then
                line({trap_threshold = true}, function(y)
                    local points = app.project:trap_of(id)
                    field(y, 0, "trap_threshold", "Stops to", {digits = true, max = 5,
                          placeholder = app.project:trap_default(app.project:effect_of(id)) .. " ATK"}, points and tostring(points) or "")
                end)
            end
        end)
    end

    -- An added card's first page: the fields its entry may give, each through set_added; "" is its base's again.
    local function draw_added_card(x, y, width, item, card)
        draw_lines(x, y, width, card, function(line, field, choice, g)
            line({card_name = true}, function(y)
                local reset = ui.text_width("As its base") + g.pad
                w:label(x, y, g.tag, "Name", app.colors.muted)
                w:field("card_name", x + g.tag, y, width - g.tag - reset - g.gap, typed.card_name or card.name, {max = 40})
                w:button("reset", x + width - reset, y, reset, "As its base")
            end)
            if app.project:is_monster(card) then
                line({attack = true, defense = true}, function(y)
                    field(y, 0, "attack", "ATK", {digits = true, max = 4})
                    field(y, 1, "defense", "DEF", {digits = true, max = 4})
                end)
                line({level = true}, function(y)
                    field(y, 0, "level", "Level", {digits = true, max = 2})
                    choice(y, 1, "attribute", "Attribute")
                end)
                line({}, function(y)
                    choice(y, 0, "star1", "Star 1")
                    choice(y, 1, "star2", "Star 2")
                end)
            end
            line({}, function(y) -- one line: a phone has no room under it
                choice(y, 0, "type", "Type")
                w:button("more", x + g.half + 2 * g.gap, y, g.half, "Frame, text, drops")
            end)
        end)
    end

    -- A locked added card: its values, why it is locked under its name, and only Take it out (not for a key another
    -- entry has).
    local function draw_locked(x, y, width, item, card)
        local u = ui.unit
        w:label(x, y, width, card.name)
        y = y + w.row
        w:label(x, y, width, item.locked, app.colors.muted)
        y = y + w.row + 8 * u
        local function say(text)
            w:label(x, y, width, text, app.colors.muted)
            y = y + w.row
        end
        -- A value that is not known (no base, none given) is left out.
        local function part(title, value)
            return math.type(value) == "integer" and title .. " " .. value or nil
        end
        local function say_parts(...)
            local parts = {}
            for _, text in ipairs({...}) do if text then parts[#parts + 1] = text end end
            if #parts > 0 then say(table.concat(parts, "   ")) end
        end
        say_parts(part("ATK", card.attack), part("DEF", card.defense), part("Level", card.level))
        say_parts(part("Attribute", card.attribute), part("Star 1", card.star1), part("Star 2", card.star2))
        say_parts(part("Type", card.type), part("Frame", card.frame))
        if item.locked ~= DUPLICATE then
            local button = ui.text_width("Take it out") + 24 * u
            w:button("remove_added", x, y + 8 * u, button, "Take it out")
        end
    end

    function screen.draw(top, width, height)
        local gap = 12 * ui.unit
        local left = width * 2 // 5
        top = top + gap
        w:field("search", gap, top, left - gap, search, {max = 30, placeholder = "Search a name or number", keeps = true})
        local y = top + w.row + gap // 2
        w:list("cards", gap, y, left - gap, height - y - gap, #rows, function(i)
            local row_id = rows[i]
            if is_added(row_id) then
                local tag = row_id.touched and (row_id.new and "new" or "changed") or "added"
                return "+  " .. name_of(row_id), tag
            end
            return string.format("%03d  %s", row_id, name_of(row_id)), changed_of(row_id) and "changed" or nil
        end, #rows > 0 and row or nil)
        local row_id = rows[row]
        if not row_id then return end
        local card, x = card_of(row_id), left + 2 * gap
        if effects.is_open() then
            effects.draw(x, top, width - x - gap, height - top - gap)
        elseif choosing == "description" then
            draw_text(x, top, width - x - gap, height - top - gap, height, card)
        elseif choosing == "notes" then
            draw_notes(x, top, width - x - gap, height - top - gap, height, row_id)
        elseif choosing == "picture" then
            draw_art(x, top, width - x - gap, height - top - gap, row_id, card)
        elseif choosing == "more" then
            draw_more(x, top, width - x - gap, row_id, card)
        elseif choosing then
            draw_choices(x, top, width - x - gap, height - top - gap, row_id, card)
        elseif is_added(row_id) then
            if row_id.locked then draw_locked(x, top, width - x - gap, row_id, card)
            else draw_added_card(x, top, width - x - gap, row_id, card) end
        else
            draw_card(x, top, width - x - gap, row_id, card)
        end
    end

    -- What was typed as the field holds it: ATK and DEF go in tens, as the disc's records keep them.
    local function number(key, text)
        local value = math.min(math.tointeger(tonumber(text)) or 0, LIMITS[key])
        if key == "attack" or key == "defense" then value = value - value % 10 end
        return value
    end

    function screen.act(action)
        local row_id = rows[row]
        local added = is_added(row_id)
        local id = not added and row_id or nil -- never an item: what acts on a disc card's number
        local key = action.id
        if key == "search" then
            if action.kind == "change" then
                search = action.text
                filter()
            end
        elseif key == "cards" then
            row, choosing, typed = action.row, nil, {}
            effects.shut()
        elseif effects.act(action) then return
        elseif key == "effects" then
            if id then effects.open(id) end
        elseif key == "text" then
            choosing = "description"
            w:focus("description")
        elseif key == "write_notes" then
            choosing = "notes"
            w:focus("notes")
        elseif key == "picture" then
            if id or (added and not row_id.locked) then
                choosing = "picture"
                ui.folder() -- the PNGs are read again: one may have been painted over since
            end
        elseif key == "picture_done" then
            choosing, typed = "more", {}
        elseif key == "art_choose" or key == "thumbnail_choose" then
            -- The chooser's answer comes later, as an event: the card (or the item) and the part are kept until then.
            -- A second press while one is open is refused, and the first is still awaited.
            local ok, why
            if added then ok, why = ui.choose_picture(row_id.key) else ok, why = ui.choose_picture(id) end
            if ok then
                asked = {project = app.project, item = added and row_id or nil, part = key == "art_choose" and "art" or "thumbnail"}
                app.asked = nil -- the answer is this screen's (screen.picture), not a pane's
            else app.message = why end
        elseif key == "art_none" then
            if added then
                set_of(row_id, "art", nil)
                set_of(row_id, "thumbnail", nil)
                set_of(row_id, "art_transparent", nil)
            elseif id then
                app.project:set_art(id, "art", nil)
                app.project:set_art(id, "thumbnail", nil)
            end
        elseif key == "thumbnail_none" then
            if added then set_of(row_id, "thumbnail", nil) else app.project:set_art(id, "thumbnail", nil) end
        elseif key == "art_clear" then
            if added then
                set_of(row_id, "art_transparent", not (row_id.given.art_transparent == true))
            elseif id then
                local art = app.project:art(id)
                app.project:set_art_transparent(id, not (art.big_see_through or art.small_see_through))
            end
        elseif key == "notes" then
            set_of(row_id, key, action.text)
        elseif key == "equip_attack" or key == "equip_defense" then
            if id then
                local attack, defense = app.project:equip_bonus(id)
                local points = math.tointeger(tonumber(action.text))
                if points or action.text == "" then
                    if key == "equip_attack" then attack = points else defense = points end
                    app.project:set_equip_bonus(id, attack, defense)
                end
            end
            typed[key] = action.kind == "change" and action.text or nil
        elseif key == "trap_threshold" then
            if id then app.project:set(id, key, math.tointeger(tonumber(action.text))) end
            typed[key] = action.kind == "change" and action.text or nil
        elseif key == "description" then
            if added then
                set_of(row_id, key, action.text)
            else
                -- An emptied text is the disc's: the game shows that for a card with none.
                local text = action.kind == "done" and action.text == "" and app.project:disc(id).description or action.text
                app.project:set(id, "description", text)
            end
        elseif key == "more" or key == "text_done" then
            choosing, typed = "more", {}
        elseif key == "cancel" then
            choosing, typed = CHOICES[choosing].pane, {}
        elseif key == "more_done" then
            choosing, typed = nil, {}
        elseif key == "password" or key == "tags" then
            set_of(row_id, key, action.text)
            typed[key] = action.kind == "change" and action.text or nil -- put in order when it is done: a password's zeros
        elseif key == "choices" then
            local list = CHOICES[choosing].list
            if added then set_of(row_id, choosing, action.row - 1)
            else app.project:set(id, choosing, list and list(id)[action.row] or action.row - 1) end
            -- A row chosen with the keys moves the light; a press is the choice made.
            if not action.keys then choosing = CHOICES[choosing].pane end
        elseif key == "reset" then
            if added then
                -- Every given field but the name: the base's again.
                local rules = app.project.added_rules
                if rules then
                    for _, name in ipairs(rules.FIELDS) do
                        if name ~= "name" then app.project:set_added(row_id, name, nil) end
                    end
                end
            else
                app.project:reset(id)
            end
            typed = {}
        elseif key == "card_name" then
            -- An emptied name is the one it had before the typing.
            typed.old_name = typed.old_name or card_of(row_id).name
            set_of(row_id, "name", action.text ~= "" and action.text or typed.old_name)
            typed.card_name = action.kind == "change" and action.text or nil
            if action.kind == "done" then typed.old_name = nil end
        elseif key == "new_card" then
            if not added then
                local item = app.project:new_card(id, card_of(row_id).name .. " II")
                if item then
                    search = "" -- it is shown, whatever was searched
                    filter()
                    for i, each in ipairs(rows) do if each == item then row = i end end
                    w:scroll_to("cards", row)
                    choosing, typed = nil, {}
                    w:focus("card_name")
                end
            end
        elseif key == "remove_added" then
            if added then
                local base = row_id.base
                local removed, why = app.project:remove_added(row_id)
                if not removed then
                    app.message = why or "It could not be taken out"
                    return screen -- the same row, the same page
                end
                filter()
                for i, each in ipairs(rows) do if each == base then row = i end end
                w:scroll_to("cards", row)
                choosing, typed = nil, {}
            end
        elseif key == "drops" or key == "opponents" then
            if added then set_of(row_id, key, not card_of(row_id)[key]) end
        elseif LIMITS[key] then
            -- An emptied number of an added card is its base's again.
            -- An emptied number of an added card is its base's again: nil, not 0.
            local value
            if added and action.text == "" then value = nil else value = number(key, action.text) end
            set_of(row_id, key, value)
            typed[key] = action.kind == "change" and action.text or nil
        elseif CHOICES[key] then
            if added and CHOICES[key].list then return end -- "Plays as" does not open for an added card
            choosing = key
            w:keys_to("choices")
            local _, _, at = choice_rows(id, card_of(row_id))
            w:scroll_to("choices", at or 1)
        end
    end

    return screen
end
