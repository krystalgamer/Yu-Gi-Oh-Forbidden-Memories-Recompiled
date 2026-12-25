-- A pane that chooses a picture of the mod's: a pack's, a duelist's face, a star's icon. The file is copied into the mod as it
-- is chosen; main.lua takes back the ones that are not kept.
return function(app)
    local ui, w = app.ui, app.w
    local pane = {}

    -- of = {title =, path = its file or nil, none = the words without one, wide =, high = its shape, as = ui.picture's
    -- 6th argument, more = {id =, text =} for one more button}.
    function pane.draw(x, y, room, height, gap, of)
        local done, step = ui.text_width("Done") + 24 * ui.unit, w.row + gap // 2
        local path, why = of.path, nil
        ui.folder(app.project.folder) -- where its picture is read, and a chosen one goes
        w:label(x, y, room - done - gap, of.title)
        w:button("pane_done", x + room - done, y, done, "Done")
        y = y + w.row + gap
        if path then
            local wide = math.max(math.min(room * 2 // 5, (height - y - gap) * of.wide // of.high), 1)
            local ok, wrong = ui.picture(x, y, wide, math.max(wide * of.high // of.wide, 1), path, of.as or false, false)
            if not ok then why = wrong end
            x, room = x + wide + gap, room - wide - gap
        end
        w:label(x, y, room, path or of.none, app.colors.muted)
        -- With a third button the two stand side by side: a phone has no room for another line.
        local half = of.more and (room - gap) // 2 or room
        w:button("pane_choose", x, y + step, half, "Choose...")
        w:button("pane_none", of.more and x + half + gap or x, y + (of.more and 1 or 2) * step, half, "Take out", {disabled = not path})
        if of.more then w:button(of.more.id, x, y + 2 * step, room, of.more.text) end
        if why then w:label(x, y + 3 * step, room, why) end
    end

    -- Its buttons: true when `key` was one. `set(path)`, nil for none, changes the mod: true, or false and why.
    function pane.act(key, stem, set)
        if key == "pane_none" then
            set(nil)
            return true
        elseif key ~= "pane_choose" then return false end
        -- The chooser's answer comes later, as an event (pane.answer).
        local ok, why = ui.choose_picture((stem:gsub("[^%w_%-]", "-"):sub(1, 80)))
        if ok then app.asked = {project = app.project, set = set} else app.message = why end
        return true
    end

    -- The chooser's answer, whatever screen is shown. What asked may be gone by now: `set` says so, and the file goes too.
    function pane.answer(e)
        local asked = app.asked
        app.asked = nil
        if not e.path then
            if e.why then app.message = e.why end
            return
        end
        ui.folder() -- the name may be one a dropped picture had: what was kept of it to draw is let go
        local taken, why
        if asked.project == app.project then taken, why = asked.set(e.path) end
        if taken then
            app.copies[#app.copies + 1] = {path = e.path} -- main.lua settle_copies
            app.message = ""
        else
            ui.folder(asked.project.folder)
            ui.drop_picture(e.path)
            if why then app.message = why end
        end
        ui.folder(app.project.folder)
    end

    return pane
end
