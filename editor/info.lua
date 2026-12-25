-- What the mod says of itself, as the Mods window shows it: its name, author, version and description.
return function(app)
    local ui, w = app.ui, app.w
    local typed = {} -- the name as it is being typed, which may be empty, and the one it was before
    local screen = {}
    local FIELDS = {{"name", "Name", 60}, {"author", "Author", 60}, {"version", "Version", 20}}

    -- The lines of a text as wide as `room`: broken at spaces, and inside a word that has none.
    local function wrap(room)
        return function(text)
            local lines, first, space, at = {}, 1, nil, 1
            while at <= #text do
                local after = utf8.offset(text, 2, at) or #text + 1
                local letter = text:sub(at, after - 1)
                if letter == "\n" then
                    lines[#lines + 1] = {first = first, last = at - 1}
                    first, space = after, nil
                elseif letter ~= " " and at > first and ui.text_width(text:sub(first, after - 1)) > room then
                    local from = space and space + 1 or at
                    lines[#lines + 1] = {first = first, last = from - 1}
                    first, space = from, nil
                elseif letter == " " then space = at end
                at = after
            end
            lines[#lines + 1] = {first = first, last = #text}
            return lines
        end
    end

    function screen.draw(top, width, height)
        local gap, u, project = 12 * ui.unit, ui.unit, app.project
        local tag = ui.text_width("Description") + 8 * u
        local x, y, room = gap, top, width - 2 * gap
        local focused = w:focused()
        -- While a finger's keyboard covers the lower half of the window, the line being typed in comes first.
        local only = ui.touch > 0 and focused
        for _, field in ipairs(FIELDS) do
            local key, title, max = field[1], field[2], field[3]
            if not only or only == "info_" .. key then
                w:label(x, y, tag, title, app.colors.muted)
                w:field("info_" .. key, x + tag, y, room - tag, key == "name" and typed.name or project:about(key), {max = max})
                y = y + w.row + gap // 2
            end
        end
        if not only or only == "info_description" then
            local bottom = only and app.above_keyboard(height) or height - gap - w.row
            w:label(x, y, tag, "Description", app.colors.muted)
            w:area("info_description", x + tag, y, room - tag, math.max(bottom - y, 48 * u), project:about("description"),
                   wrap(room - tag - 18 * u))
            y = math.max(bottom, y + 48 * u)
        end
        if not only then
            w:label(x, y, room, "Folder and id: " .. project.folder .. ", which stay as they are.", app.colors.muted)
        end
    end

    function screen.shown() typed = {} end

    function screen.act(action)
        local key = action.id and action.id:match("^info_(%a+)$")
        if not key then return end
        if key ~= "name" then return app.project:set_about(key, action.text) end
        typed.old = typed.old or app.project:about("name") -- an emptied name is the one it had
        app.project:set_about("name", action.text ~= "" and action.text or typed.old)
        typed = action.kind == "change" and {name = action.text, old = typed.old} or {}
    end

    return screen
end
