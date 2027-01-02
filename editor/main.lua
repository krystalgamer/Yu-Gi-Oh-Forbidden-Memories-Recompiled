-- The in-game editor (Game > Editor...): the functions the game calls (src/pc/platform/editor_window.h), the bar at
-- the top and which screen is under it. notes/in-game-editor.md.
local ui = yfm.ui
local W = ui.include("widgets.lua")

local app = {
    ui = ui,
    w = W.new(ui),
    colors = W.colors,
    names = ui.include("names.lua"),
    Project = ui.include("project.lua"),
    project = nil,   -- the mod open now
    message = "",    -- one line at the bar's middle
    asking = nil,    -- the question up: "leave" or "play"
    -- The card or duelist the game shows behind the editor, read once as it opens (cards_on_screen.h): the
    -- first mod opened starts on it, and is the last to.
    on_screen = yfm.cards.on_screen,
    on_screen_own = yfm.cards.on_screen_own,
    on_screen_duelist = yfm.cards.on_screen_duelist,
    on_screen_duelist_own = yfm.cards.on_screen_duelist_own,
    on_screen_ui = yfm.cards.on_screen_ui,
    on_screen_pack = yfm.cards.on_screen_pack,
    on_screen_tower = yfm.cards.on_screen_tower,
    on_screen_place = yfm.cards.on_screen_place,
    edit_now = yfm.cards.edit_now,
    copies = {},     -- the pictures chosen into this mod's folder: {path = , saved = bool}
}
app.Project.Added = ui.include("added_cards.lua") -- the rules of the cards a mod adds (project.lua cannot include it)
local drops = ui.include("drops.lua")
app.pane = ui.include("picture_pane.lua")(app)
app.levels = ui.include("level_rules.lua") -- how strong the AI plays for an opponent
app.level_pane = ui.include("level_pane.lua")(app)
local screens = {
    mods = ui.include("mods.lua")(app),
    cards = ui.include("cards.lua")(app),
    drops = drops(app),
    decks = drops(app, "decks"),
    fusions = ui.include("fusions.lua")(app),
    equips = ui.include("equips.lua")(app),
    rituals = ui.include("rituals.lua")(app),
    duelists = ui.include("duelists.lua")(app),
    starter = ui.include("starter.lua")(app),
    stars = ui.include("stars.lua")(app),
    packs = ui.include("packs.lua")(app),
    tower = ui.include("tower.lua")(app),
    map = ui.include("map.lua")(app),
    values = ui.include("values.lua")(app),
    info = ui.include("info.lua")(app),
}
local screen = "mods"

-- The screens of a mod -- its cards, drops, decks, fusions, equips and rituals -- switched between in the bar.
local TABS = {{name = "cards", title = "Cards"}, {name = "drops", title = "Drops"}, {name = "decks", title = "Decks"},
              {name = "fusions", title = "Fusions"}, {name = "equips", title = "Equips"},
              {name = "rituals", title = "Rituals"}, {name = "duelists", title = "Duelists"},
              {name = "starter", title = "Starter"}, {name = "packs", title = "Packs"}, {name = "tower", title = "Tower"}, {name = "map", title = "Map"}, {name = "stars", title = "Stars"}, {name = "values", title = "Values"}, {name = "info", title = "Mod"}}

-- The pools the editor works with: the game's disc and names, the editor's own arithmetic (pools.lua).
local Pools = ui.include("pools.lua")

function app.pools()
    local pools = {apply = Pools.apply, edit_for = Pools.edit_for, same = Pools.same, scaled = Pools.scaled,
                   total = Pools.total}
    if yfm.pools then
        pools.names, pools.count, pools.disc = yfm.pools.names, yfm.pools.count, yfm.pools.disc
    else
        pools.names, pools.count, pools.disc = {}, 0, function() return nil end
    end
    return pools
end

function app.show(name)
    screen = name
    app.w:focus(nil)
    if screens[name].shown then screens[name].shown() end
end

-- The first mod opened in this run of the editor: only it starts on the opponent the game showed (mods.lua open).
local first_project
function app.first_mod_opened()
    if not first_project then first_project = app.project end
end

-- The pictures chosen are copied into the mod as they are chosen (app.copies, {path =, saved =}): one that is not kept
-- goes again. After a save, `named` has the files the mod names: any other copy goes. Without it the mod is being left,
-- and what was saved stays, as the file on the disk names it still.
local function settle_copies(named)
    local kept = {}
    for _, copy in ipairs(app.copies) do
        if named and named[copy.path] then
            copy.saved = true
            kept[#kept + 1] = copy
        elseif named or not copy.saved then
            ui.folder(app.project.folder)
            ui.drop_picture(copy.path)
        end
    end
    app.copies = kept
end

-- Save writes through the game, which can refuse or fail: either way the bar says what happened,
-- and the editor goes on with the mod as it was, never crashing. A ritual change that is not
-- complete is not written: the complete ones are, and the bar names the ritual and what it needs,
-- the editor saying the mod is not all saved (false), so leaving or playing waits for it.
function app.save()
    local ok, saved, why = pcall(app.project.save, app.project, yfm.project.save)
    if not ok then
        app.message = "Not saved: " .. tostring(saved)
        return nil
    end
    local incomplete = app.project:ritual_incomplete_text()
    if saved then
        local named = {} -- the files the mod's cards, packs, duelists and stars name now, as the one written does
        for _, pictures in pairs(app.project.card_pictures) do
            if pictures.art then named[pictures.art] = true end
            if pictures.thumbnail then named[pictures.thumbnail] = true end
        end
        -- The added cards' too: their given pictures are the mod's files.
        for _, item in ipairs(app.project:added_cards()) do
            if item.given.art then named[item.given.art] = true end
            if item.given.thumbnail then named[item.given.thumbnail] = true end
        end
        for path in pairs(ui.include("pack_rules.lua").images(app.project)) do named[path] = true end
        for path in pairs(app.project:faces()) do named[path] = true end
        for path in pairs(ui.include("star_rules.lua").icons(app.project)) do named[path] = true end
        settle_copies(named)
    end
    if saved and incomplete then
        app.message = "Saved, but " .. incomplete .. " before it can be saved."
        return false
    end
    if saved and yfm.project.apply then
        local apply_ok, applied, apply_why = pcall(yfm.project.apply, app.project.folder)
        if not apply_ok then
            app.message = "Saved."
        elseif applied then
            app.message = "Saved. The game shows it now."
            -- The honest result: when the card on the Cards screen has other numbers in the
            -- running game than in this mod, another mod sets it there, and the player is told.
            -- Only for a monster, and only when both numbers are known on both sides.
            -- A name the mod gives a disc card likewise: another mod's, or one with a letter the game has not.
            pcall(function()
                if not yfm.cards.game or not screens.cards.shown_card then return end
                local shown, mine = screens.cards.shown_card()
                if not shown or not mine then return end
                local game = yfm.cards.game(shown)
                if not game then return end
                local given = type(shown) == "number" and mine.name ~= app.project:disc(shown).name and mine.name or ""
                if game.name and given ~= "" and not given:find("{", 1, true) and game.name ~= given then
                    app.message = "Saved, but the game says " .. game.name .. "."
                    return
                end
                if not app.project:is_monster(mine) then return end -- a spell or a trap has no ATK or DEF shown
                if not game.attack or not game.defense then return end
                -- The game keeps both in tens: a file's 1905 is its 1900, and no other mod's.
                if mine.attack // 10 == game.attack // 10 and mine.defense // 10 == game.defense // 10 then return end
                -- Short, both: the bar cuts what is longer than its room beside the buttons.
                app.message = "Saved, but another mod sets it: " .. game.attack .. " / " .. game.defense .. "."
            end)
        else
            app.message = "Saved for the next start: " .. tostring(apply_why) .. "."
        end
    else
        app.message = saved and "Saved." or tostring(why)
    end
    return saved
end

-- Leaves the mod, or the editor from the list of mods. Asks first when something is not saved.
local function leave(discard)
    if app.project and app.project:unsaved() and not discard then
        -- The question says only that there are changes: an older message is not about it (a
        -- Save that did not save it all sets its own again).
        app.asking, app.message = "leave", ""
        return
    end
    app.asking, app.message = nil, ""
    if app.project then
        settle_copies()
        ui.folder() -- a file chooser still open has no mod to put its picture in (editor_window.c)
        app.project = nil
        app.show("mods") -- also before closing: the panel may draw once more, with no mod open
        -- "Edit this card" skipped the list of mods, so leaving goes back to the game past it too.
        if app.direct then ui.close() end
    else
        ui.close()
    end
end

-- The card the first mod opened starts on: the one the game showed, then none.
local start_card = app.on_screen
function app.start_card()
    local card = start_card
    start_card = nil
    return card
end

-- The opponent the first mod opened starts on, as the Decks and Drops tabs know one (Project:opponent_list): the
-- number of one of the disc's, the "mod-id:id" of one a mod adds. nil for none, and in any other mod.
function app.start_opponent()
    if not app.project or app.project ~= first_project then return nil end
    local number, own = app.on_screen_duelist, app.on_screen_duelist_own
    if own then return app.project:added_row(own) and own or nil end
    return number and number <= app.project:stock_count() and number or nil
end

-- The duel UI element the first mod opened starts on, then none.
local start_ui = app.on_screen_ui
function app.start_ui()
    local ui_name = start_ui
    start_ui = nil
    return ui_name
end

-- The pack the first mod opened starts on: its own id (after the first ":"), then none.
local start_pack = type(app.on_screen_pack) == "string" and app.on_screen_pack:match("^[^:]+:(.+)$") or nil
function app.start_pack()
    if not app.project or app.project ~= first_project then return nil end
    local pack = start_pack
    start_pack = nil
    return pack
end

-- The tower's floor the first mod opened starts on: its place in the mod's floors, then none.
local start_floor = math.tointeger(tonumber(tostring(app.on_screen_tower or ""):match("^[^:]+:(%d+)$")))
function app.start_floor()
    if not app.project or app.project ~= first_project then return nil end
    local floor = start_floor
    start_floor = nil
    return floor
end

-- The campaign map's place (1 to 16, i.e. 0..15 + 1) the first mod opened starts on, then nil.
local start_place = app.on_screen_place
function app.start_place()
    if not app.project or app.project ~= first_project then return nil end
    local place = start_place
    start_place = nil
    return place
end

-- The editor opened by "Edit this card" opens the card's or the duelist's mod by itself (mods.lua). Last of the
-- opening: open() shows the Cards or Decks screen at once, which says what is on the screen, and calls its shown().
if app.edit_now then screens.mods.open_on_screen() end

local function bar(width)
    local w, u = app.w, ui.unit
    local h, gap = w.row, 8 * u
    local button = ui.text_width("Keep editing") + 24 * u
    local right = width - gap
    ui.fill(0, 0, width, h + 2 * gap, app.colors.panel)
    local function put(id, text, options)
        right = right - button
        w:button(id, right, gap, button, text, options)
        right = right - gap
    end
    if app.asking == "play" then
        put("keep", "Cancel")
        put("play_now", "Restart", {accent = true})
        -- What the last Save did, when it did not save it all (an incomplete ritual, a write that
        -- failed): the question says it.
        local said = app.message ~= "" and app.message or
                     "The game restarts with this mod on. What you did not save in it is lost."
        w:label(2 * gap, gap, right - 2 * gap, said, app.colors.text)
    elseif app.asking then
        put("keep", "Keep editing")
        put("discard", "Discard")
        put("save_leave", "Save", {accent = true})
        -- What the last Save did, when it did not save it all (an incomplete ritual, a write that
        -- failed): the question says it, else only that there are changes.
        local said = app.message ~= "" and app.message or "This mod has changes that are not saved."
        w:label(2 * gap, gap, right - 2 * gap, said, app.colors.text)
    else
        put("leave", app.project and not app.direct and "Back" or "Close")
        if app.project then
            local unsaved = app.project:unsaved()
            put("play", "Play it", {disabled = app.project.is_new and not unsaved})
            put("save", "Save", {accent = unsaved, disabled = not unsaved})
        end
        local title = app.project and app.project.name or "Editor"
        local room = math.min(ui.text_width(title) + 2 * gap, right // 2)
        w:label(2 * gap, gap, room, title, app.colors.text)
        w:label(2 * gap + room, gap, right - room - 2 * gap, app.message, app.colors.muted)
    end
end

-- The mod's screens, its cards, drops, decks, fusions and rituals: a row of their own under the bar, so the bar's
-- message keeps its width. The one shown looks chosen (its accent colour, its text as usual); pressing it does
-- nothing. Returns the height it took.
-- A window too narrow for them all has the ones that fit, from `tab_first` on, and "More" for the next.
local tab_first, tab_next = 1, 1
local function tabs(width, top)
    if not app.project then return 0 end
    local w, u, gap = app.w, ui.unit, 8 * ui.unit
    local x, row, room = 2 * gap, w.row, width - 4 * gap
    local words = 0
    for _, tab in ipairs(TABS) do words = words + ui.text_width(tab.title) end
    if room - words < #TABS * 24 * u + (#TABS - 1) * gap then gap = 4 * u end -- closer, before any is left out
    local pad = math.min(24 * u, (room - words - (#TABS - 1) * gap) // #TABS)
    local last, more = #TABS, nil
    if pad < 16 * u then -- a button's own room on each side of its text
        pad, more = 16 * u, ui.text_width("More") + 16 * u
        local used = more
        last = tab_first - 1
        while last < #TABS and used + gap + ui.text_width(TABS[last + 1].title) + pad <= room do
            last = last + 1
            used = used + gap + ui.text_width(TABS[last].title) + pad
        end
        tab_next = last < #TABS and last + 1 or 1
    else tab_first = 1 end
    for i = tab_first, last do
        local tab = TABS[i]
        local tab_width = ui.text_width(tab.title) + pad
        w:button("tab_" .. tab.name, x, top, tab_width, tab.title, {accent = screen == tab.name})
        x = x + tab_width + gap
    end
    if more then w:button("tabs_more", x, top, more, "More") end
    return row + gap
end

-- Where a finger's keyboard begins: it covers a little over the lower half of the window.
function app.above_keyboard(height) return height * 9 // 20 end

function draw(width, height)
    -- A field of several lines needs the room above the keyboard: the tabs give way while it is written in.
    local writing = ui.touch > 0 and app.w:writing()
    app.writing = writing -- for the screens, which ask while the last draw is already gone
    -- A picker with a finger's keyboard up takes the window: no tabs, no bar, so that its search and rows are above
    -- the keyboard (draw_picker of the screens).
    local whole = not app.asking and screens[screen].whole and screens[screen].whole() or false
    app.w:begin()
    local top = app.w.row + 16 * ui.unit
    if not writing and not whole then top = top + tabs(width, top) end
    screens[screen].draw(top, width, height)
    if app.asking then app.w:shut() end
    if not whole then bar(width) end
    app.w:finish()
    local waiting = app.w.waiting
    if #waiting > 0 or writing ~= (ui.touch > 0 and app.w:writing()) then
        if #waiting > 0 then -- one at a time: it may give the focus to another field not drawn yet
            app.w.waiting = {}
            event(table.remove(waiting, 1))
            table.move(waiting, 1, #waiting, #app.w.waiting + 1, app.w.waiting)
        end
        ui.fill(0, 0, width, height, app.colors.background) -- over this draw, the window being cleared once
        draw(width, height)
    end
end

local function act(action)
    if not action then return end
    act(action.before)
    local id = action.id
    if id == "leave" then leave(false)
    elseif id == "keep" then app.asking = nil
    elseif id == "play" then app.asking = "play"
    elseif id == "play_now" then
        -- The game restarts only with everything saved: a change Save cannot write yet (an
        -- incomplete ritual) keeps the question up, with its bar saying what is missing.
        if not app.project:unsaved() or app.save() then
            app.asking = nil
            local _, why = yfm.project.play(app.project.folder)
            app.message = why
        end
    elseif id == "discard" then leave(true)
    elseif id == "save" then app.save()
    elseif id == "save_leave" then
        -- The question stays while a change is not saved (an incomplete ritual): its bar says
        -- what is missing. Discard leaves.
        if app.save() then
            app.asking = nil
            leave(false)
        end
    elseif id == "tabs_more" then tab_first = tab_next
    elseif id and id:match("^tab_") then
        app.show(id:sub(5))
    else screens[screen].act(action) end
end

function event(e)
    -- The picture chooser's answer, whatever screen is shown: it is the screen's that asked for one.
    if e.type == "picture" then
        if app.project and app.asked then app.pane.answer(e)
        elseif app.project then screens.cards.picture(e) end
        return true
    end
    -- The on-screen keyboard hidden by the system (sdl.c's panel_after): not a key of the screen's. True only when
    -- it changed something (a field was left), so the panel redraws only then, and nothing at all while a question
    -- is up (it answers the next key first, as Escape does) or while events wait for the next draw (they may change
    -- the field): the field keeps its focus.
    if e.type == "keyboard" then
        if e.shown or app.asking or #app.w.waiting > 0 then return false end
        return keyboard_hidden()
    end
    if #app.w.waiting > 0 then -- behind what waits for the next draw
        app.w.waiting[#app.w.waiting + 1] = e
        return true
    end
    if e.type == "key" and e.key == "escape" then
        if app.asking then app.asking = nil
        elseif app.w:focused() then
            act(app.w:focus(nil)) -- what was typed counts
        elseif not (screens[screen].back and screens[screen].back()) then leave(false) end
        return true
    end
    local action, redraw = app.w:event(e)
    act(action)
    return redraw or action ~= nil
end

function grabs(x, y) return app.w:grabs(x, y) end
function text_focus() return app.w:focused() ~= nil end
-- The field focused, as a number, so that C tells one field from another (0: none). panel_after (sdl.c) starts the
-- keyboard again only when it changes.
function text_field() return app.w:field_number() end

-- The system's on-screen keyboard hid itself (a phone's first Back does that): the field focused is left exactly as
-- one Escape leaves it -- its done, without enter, so a picker stays open and a typed search keeps its text. sdl.c
-- delivers it only for the field it started the keyboard for (panel_text_field), so nothing else is checked here.
function keyboard_hidden()
    if not app.w:focused() then return false end
    act(app.w:focus(nil))
    return true
end

-- The window's close button: 1 closes now.
function request_close()
    if app.project and app.project:unsaved() then
        app.asking = "leave"
        return false
    end
    if app.project then settle_copies() end
    return true
end
