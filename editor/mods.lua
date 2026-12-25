-- The first screen: the player's mods, and a new one.
return function(app)
    local ui, w = app.ui, app.w
    local list, name, row = {}, "", nil
    local screen = {}

    function screen.shown()
        row = nil
        list = yfm.project.list()
        for _, mod in ipairs(list) do
            if not utf8.len(mod.name) then mod.name = mod.folder end
        end
        table.sort(list, function(a, b) return a.name:lower() < b.name:lower() end)
    end

    -- "My Mod 2!" is kept in the folder my-mod-2, which is its id too.
    local function folder_of(text)
        return (text:lower():gsub("[^%w]+", "-"):gsub("^%-+", ""):gsub("%-+$", "")):sub(1, 40)
    end

    local function open(folder, title, manifest, tab)
        app.project = app.Project.new(yfm.cards, app.names, folder, title, manifest, app.pools())
        app.message = ""
        app.first_mod_opened() -- only the first mod opened starts on what the game showed
        -- The game knows the duelist and the file has it no more (or never read it): never another one's deck instead.
        if tab == "decks" and not app.start_opponent() then tab = "duelists" end
        app.show(tab or "cards") -- the screen "Edit this card" opens on, cards otherwise
    end

    -- Among the listed mods that are on and have cards already, the one changed last. A pack of pictures has none,
    -- however new it is.
    local function newest_mod()
        local mod
        for _, each in ipairs(list) do
            if each.on and each.cards and (not mod or (each.changed or 0) > (mod.changed or 0)) then mod = each end
        end
        return mod
    end

    -- The editor opened by "Edit this card" opens the mod of what is on the screen by itself, instead of the list:
    -- a. yfm.cards.on_screen_own ("mod-id:key:1") names a mod's own card: that mod opens, and cards.lua's shown() starts
    --    on the card and says its name.
    -- b. else with a card on the screen: among the listed mods that are on and have cards already, the one changed
    --    last opens on that card.
    -- c. with no card but a duelist on the screen, the Decks screen opens on it (drops.lua): in the mod that adds it
    --    (yfm.cards.on_screen_duelist_own, "mod-id:id"), or for one of the disc's in the mod of b. One a mod adds
    --    without an id is nobody the editor can name: nothing opens.
    -- d. with a click on the LP or the FIELD box (yfm.cards.on_screen_ui), the mod of b. opens on Values (values.lua).
    -- e. on the tower's screen (yfm.cards.on_screen_tower, "mod-id:floor"), its mod opens on that floor (tower.lua).
    -- f. no mod found: nothing opens, the list shows as today.
    function screen.open_on_screen()
        if not app.edit_now then return end
        local card, duelist, pack, place = yfm.cards.on_screen, yfm.cards.on_screen_duelist, app.on_screen_pack, app.on_screen_place
        local tower = app.on_screen_tower
        if not card and not duelist and not app.on_screen_ui and not pack and not place and not tower then return end
        local own = pack or tower or app.on_screen_own
        if not pack and not tower and not card then own = app.on_screen_duelist_own end
        own = type(own) == "string" and own:match("^([^:]+)") or nil
        if duelist and not card and not pack and not own and duelist > yfm.pools.count then return end
        local mod
        if own then
            for _, each in ipairs(list) do
                if each.id == own then
                    mod = each
                    break
                end
            end
        else
            mod = newest_mod()
        end
        if not mod then return end
        local manifest, why = yfm.project.read(mod.folder)
        if not manifest then
            app.message = why
            return
        end
        open(mod.folder, mod.name, manifest, pack and "packs" or tower and "tower" or app.on_screen_ui and "values" or
             card and "cards" or duelist and "decks" or "map")
        app.direct = true -- main.lua's leave() goes straight back to the game
    end

    local function create()
        local folder = folder_of(name)
        if folder == "" then
            app.message = "Give the new mod a name with letters or digits."
            return
        end
        for _, mod in ipairs(list) do
            if mod.folder:lower() == folder then
                app.message = "There is a mod in the folder " .. folder .. " already: open it below, or use another name."
                return
            end
        end
        if yfm.project.id_used(folder) then
            app.message = "Another mod has the id " .. folder .. " already: use another name."
            return
        end
        open(folder, name, nil)
        name = ""
    end

    function screen.draw(top, width, height)
        local u = ui.unit
        local gap = 12 * u
        local button = ui.text_width("Create") + 32 * u
        w:field("name", gap, top + gap, width - button - 3 * gap, name, {max = 60, placeholder = "A new mod's name"})
        w:button("create", width - button - gap, top + gap, button, "Create", {accent = true, disabled = name == ""})
        top = top + w.row + 2 * gap
        if #list == 0 then
            w:label(gap, top, width - 2 * gap, "No mods of yours yet. Name one above to start.", app.colors.muted)
            return
        end
        w:list("mods", gap, top, width - 2 * gap, height - top - gap, #list, function(i)
            return list[i].name, list[i].folder
        end, row)
    end

    function screen.act(action)
        if action.id == "name" then
            name = action.text
            if action.kind == "done" and action.enter then create() end
        elseif action.id == "create" then
            create()
        elseif action.id == "mods" and action.keys then
            row = action.row -- Enter opens it
        elseif action.id == "mods" and list[action.row] then
            local mod = list[action.row]
            local manifest, why = yfm.project.read(mod.folder)
            if manifest then open(mod.folder, mod.name, manifest) else app.message = why end
        end
    end

    screen.shown()
    return screen
end
