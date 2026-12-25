-- The Guardian Stars of the mod open: the stars on the left, after what goes for all of them, and on the right the one chosen:
-- its name, its icon, and the bonus it gets attacking each of the others. What they are is star_rules.lua's to say.
return function(app)
    local ui, w = app.ui, app.w
    local Stars = ui.include("star_rules.lua")
    local star, against, both, typed = 0, nil, true, {} -- star 0 is the row of all of them
    local icon = false -- the pane of its icon
    local screen = {}
    local CHOICES = {"Ask the player", "The first star", "The better star"}

    function screen.shown() star, against, both, typed, icon = 0, nil, true, {}, false end
    function screen.back()
        if not icon then return false end
        icon = false
        return true
    end

    local function stars()
        local out = {}
        for each = 1, Stars.MOST do if Stars.declared(app.project, each) then out[#out + 1] = each end end
        return out
    end
    local function signed(points) return points > 0 and "+" .. points or tostring(points) end

    local function draw_all(x, y, room, gap)
        local tag = ui.text_width("The disc's two cycles") + 8 * ui.unit
        w:label(x, y, tag, "Default bonus", app.colors.muted)
        w:field("star_default", x + tag, y, room - tag, typed.default or tostring(Stars.default(app.project)), {digits = true, max = 5})
        y = y + w.row + gap // 2
        w:label(x, y, tag, "The disc's two cycles", app.colors.muted)
        w:button("star_cycles", x + tag, y, room - tag, Stars.cycles(app.project) and "Kept" or "Gone: every pair starts at 0")
        y = y + w.row + gap // 2
        w:label(x, y, tag, "At a summon", app.colors.muted)
        w:button("star_choice", x + tag, y, room - tag, CHOICES[Stars.choice(app.project)])
    end

    local function draw_star(x, y, room, height, gap)
        if icon then
            local path = Stars.icon(app.project, star)
            return app.pane.draw(x, y, room, height, gap, {
                title = Stars.name(app.project, star), path = path, as = "face", wide = 1, high = 1,
                none = star <= Stars.DISC and "The disc's own" or "A plain disc",
                more = path and {id = "star_colours", text = Stars.own_colours(app.project, star) and "Colours: its own" or
                                 "Colours: the stars'"}})
        end
        local focused = w:focused()
        local touched = ui.touch > 0 and focused -- the line typed in is the first, above a finger's keyboard
        local half, tag = (room - gap) // 2, ui.text_width("Against") + 8 * ui.unit
        if touched ~= "star_bonus" then
            local button = ui.text_width("Remove star") + 24 * ui.unit
            local wide = ui.text_width("Icon...") + 24 * ui.unit
            w:label(x, y, tag, "Name", app.colors.muted)
            w:field("star_name", x + tag, y, room - tag - button - wide - 2 * gap, typed.name or Stars.name(app.project, star), {max = 30})
            w:button("star_icon", x + room - button - wide - gap, y, wide, "Icon...")
            w:button("star_remove", x + room - button, y, button, "Remove star", {disabled = star <= Stars.DISC})
            y = y + w.row + gap // 2
        end
        if touched ~= "star_name" then
            local name = against and Stars.name(app.project, against)
            local bonus = against and tostring(Stars.bonus(app.project, star, against)) or ""
            w:label(x, y, half, against and "Against " .. name or "What it gets attacking:", app.colors.muted)
            local field = half // 2
            w:field("star_bonus", x + half + gap, y, field - gap, typed.bonus or bonus, {digits = true, signed = true, max = 6, placeholder = "Pick"})
            w:button("star_both", x + half + gap + field, y, half - field, both and "Both ways" or "One way")
            y = y + w.row + gap // 2
        end
        local list, all = stars(), Stars.table(app.project)
        local lit
        for i, each in ipairs(list) do if each == against then lit = i end end
        w:list("star_pairs", x, y, room, math.max(height - y - gap, w.row), #list, function(i)
            return "Attacking " .. Stars.name(app.project, list[i]), signed(all[star][list[i]]) .. "   attacked by it " .. signed(all[list[i]][star])
        end, lit)
    end

    function screen.draw(top, width, height)
        local gap = 12 * ui.unit
        local left = width * 3 // 10
        top = top + gap
        local list, lit = stars(), 1
        for i, each in ipairs(list) do if each == star then lit = i + 1 end end
        if lit == 1 then star = 0 end
        w:button("star_add", gap, top, left - gap, "New star", {disabled = #list >= Stars.MOST})
        local y = top + w.row + gap // 2
        w:list("stars", gap, y, left - gap, height - y - gap, #list + 1, function(i)
            if i == 1 then return "All of them" end
            return Stars.name(app.project, list[i - 1]), list[i - 1] > Stars.DISC and "new" or nil
        end, lit)
        local x = left + 2 * gap
        if star == 0 then draw_all(x, top, width - x - gap, gap) else draw_star(x, top, width - x - gap, height, gap) end
    end

    function screen.act(action)
        local key, project = action.id, app.project
        local typing, number = action.kind == "change", math.tointeger(tonumber(action.text))
        local whose = star
        if icon and app.pane.act(key, "star-" .. star, function(path)
            local there = Stars.declared(project, whose) -- a new one may be gone when the chooser answers
            if there then Stars.set_icon(project, whose, path) end
            return there
        end) then return end
        if key == "stars" then star, against, typed, icon = action.row > 1 and stars()[action.row - 1] or 0, nil, {}, false
        elseif key == "star_icon" then
            icon = true
            ui.folder() -- the PNGs are read again: one may have been painted over since
        elseif key == "pane_done" then icon = false
        elseif key == "star_colours" then Stars.set_own_colours(project, star, not Stars.own_colours(project, star))
        elseif key == "star_add" then
            star, against, typed, icon = Stars.add(project) or star, nil, {}, false
            for i, each in ipairs(stars()) do if each == star then w:scroll_to("stars", i + 1) end end
        elseif key == "star_remove" then
            Stars.remove(project, star)
            star, against, typed = 0, nil, {}
        elseif key == "star_default" then
            if number and number <= Stars.BONUS_MAX then Stars.set_default(project, number) end
            typed.default = typing and action.text or nil
        elseif key == "star_cycles" then Stars.set_cycles(project, not Stars.cycles(project))
        elseif key == "star_choice" then Stars.set_choice(project, Stars.choice(project) % #Stars.CHOICES + 1)
        elseif key == "star_name" then
            if action.text:find("%S") then Stars.set_name(project, star, action.text) end
            typed.name = typing and action.text or nil
        elseif key == "star_both" then both = not both
        elseif key == "star_pairs" then
            against, typed = stars()[action.row], {}
            if not action.keys then w:focus("star_bonus", true) end
        elseif key == "star_bonus" then
            if against and number and typing then
                Stars.set_bonus(project, star, against, number)
                if both and against ~= star then Stars.set_bonus(project, against, star, -number) end
            end
            typed.bonus = typing and action.text or nil
        end
    end

    return screen
end
